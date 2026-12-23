#include "signalk_manager.h"

#include <ArduinoJson.h>
#include <Preferences.h>
#include <WebSocketsClient.h>
#include <time.h>

#include <TobeLog.h>
#include <TobeWifi.h>

#include "sensors.h"

namespace SignalKManager {

namespace {

constexpr const char *kPrefsNamespace = "signalk";
constexpr const char *kSourceLabel = "opensensor";
// each attempt at a server that is not there blocks the loop (WEBSOCKETS_TCP_TIMEOUT), so not too often
constexpr uint32_t kReconnectMs = 30000;
constexpr uint32_t kEnvPeriodMs = 5000;
constexpr uint32_t kGpsSettleMs = 200;  // RMC, GGA and GSA arrive together; wait for all of them

WebSocketsClient s_ws;
Config s_cfg;
bool s_started = false, s_connected = false;
uint32_t s_gpsSent = 0, s_lastEnv = 0;

// One delta under construction: add() the values, then send().
struct Delta {
    JsonDocument doc;
    JsonArray values;
    Delta() {
        doc["context"] = "vessels.self";
        JsonObject update = doc["updates"].to<JsonArray>().add<JsonObject>();
        update["source"]["label"] = kSourceLabel;
        values = update["values"].to<JsonArray>();
    }
    JsonObject entry(const char *path) {
        JsonObject v = values.add<JsonObject>();
        v["path"] = path;
        return v;
    }
    void add(const char *path, double value) {
        if (!isnan(value)) entry(path)["value"] = value;
    }
    void send() {
        if (!values.size()) return;
        String out;
        serializeJson(doc, out);
        s_ws.sendTXT(out);
    }
};

void sendGps() {
    const Sensors::Gps &g = Sensors::readings.gps;
    if (!g.fix) return;
    Delta d;
    JsonObject position = d.entry("navigation.position")["value"].to<JsonObject>();
    position["latitude"] = serialized(String(g.latitude, 7));
    position["longitude"] = serialized(String(g.longitude, 7));
    d.add("navigation.speedOverGround", g.speedMs);
    d.add("navigation.courseOverGroundTrue", g.courseRad);
    d.add("navigation.magneticVariation", g.variationRad);
    d.add("navigation.gnss.satellites", g.satellites);
    d.add("navigation.gnss.antennaAltitude", g.altitudeM);
    d.add("navigation.gnss.horizontalDilution", g.hdop);
    d.add("navigation.gnss.positionDilution", g.pdop);
    d.entry("navigation.gnss.methodQuality")["value"] = g.quality == 2 ? "DGNSS fix" : "GNSS Fix";
    if (g.date[0] && !isnan(g.secondsSinceMidnight)) {
        const int s = (int)g.secondsSinceMidnight;
        char iso[32];
        snprintf(iso, sizeof(iso), "%sT%02d:%02d:%02dZ", g.date, s / 3600, s / 60 % 60, s % 60);
        d.entry("navigation.datetime")["value"] = iso;
    }
    d.send();
}

void sendEnvironment() {
    const Sensors::Readings &r = Sensors::readings;
    if (!r.haveBaro || !r.pressurePa) return;
    Delta d;
    d.add("environment.outside.pressure", r.pressurePa);
    d.add("environment.inside.temperature", r.tempC + 273.15);
    d.send();
}

void onEvent(WStype_t type, uint8_t *, size_t) {
    if (type == WStype_CONNECTED) {
        s_connected = true;
        tobe::logf("signalk: connected to %s:%u", s_cfg.host.c_str(), s_cfg.port);
    } else if (type == WStype_DISCONNECTED && s_connected) {
        s_connected = false;
        tobe::logf("signalk: disconnected");
    }
}

void stop() {
    if (s_started) s_ws.disconnect();
    s_started = false;
    s_connected = false;
}

}  // namespace

void begin() {
    Preferences p;
    p.begin(kPrefsNamespace, false);
    s_cfg.enabled = p.getBool("on", true);
    s_cfg.gps = p.getBool("gps", true);
    s_cfg.env = p.getBool("env", true);
    s_cfg.host = p.getString("host", "");
    s_cfg.port = p.getUShort("port", 3000);
    p.end();
}

void tick() {
    if (!s_cfg.enabled || s_cfg.host.isEmpty() || !tobe::wifi::connected()) return;
    if (!s_started) {
        s_started = true;
        s_ws.begin(s_cfg.host, s_cfg.port, "/signalk/v1/stream?subscribe=none");  // we only send
        s_ws.onEvent(onEvent);
        s_ws.setReconnectInterval(kReconnectMs);
    }
    s_ws.loop();
    if (!s_connected) return;

    const uint32_t now = millis(), at = Sensors::readings.gps.at;
    if (s_cfg.gps && at && at != s_gpsSent && now - at >= kGpsSettleMs) {
        s_gpsSent = at;
        sendGps();
    }
    if (s_cfg.env && now - s_lastEnv >= kEnvPeriodMs) {
        s_lastEnv = now;
        sendEnvironment();
    }
}

bool isConnected() { return s_connected; }

const Config &config() { return s_cfg; }

void save(const Config &cfg) {
    stop();
    s_cfg = cfg;
    if (!s_cfg.port) s_cfg.port = 3000;

    Preferences p;
    p.begin(kPrefsNamespace, false);
    p.putBool("on", s_cfg.enabled);
    p.putBool("gps", s_cfg.gps);
    p.putBool("env", s_cfg.env);
    p.putString("host", s_cfg.host);
    p.putUShort("port", s_cfg.port);
    p.end();
    tobe::logf("signalk: saved (%s:%u)", s_cfg.host.c_str(), s_cfg.port);
}

}  // namespace SignalKManager
