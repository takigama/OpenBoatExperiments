#include "mqtt_manager.h"

#include <Preferences.h>
#include <PubSubClient.h>
#include <WiFi.h>

#include <Tobe.h>
#include <TobeLog.h>
#include <TobeWifi.h>

#include "sensors.h"

namespace MqttManager {

namespace {

constexpr const char *kPrefsNamespace = "mqtt";
constexpr uint32_t kReconnectMs = 5000;
// A connect to a broker that is not there blocks the loop for as long as it waits, so: a short wait, and a longer
// pause after each failure (up to 30 s).
constexpr uint32_t kConnectTimeoutMs = 1500;
constexpr uint32_t kMaxBackoffMs = 30000;
constexpr uint32_t kGpsSettleMs = 200;  // RMC, GGA and GSA arrive together; wait for all of them
constexpr uint32_t kGpsSlackMs = 100;   // so a period of 1000 does not skip fixes that arrive a little early
const char *const kPeriodKeys[] = {"i_gps", "i_imu", "i_mag", "i_env", "i_dev"};

WiFiClient s_wifiClient;
PubSubClient s_client(s_wifiClient);
Config s_cfg;
uint32_t s_delayMs = kReconnectMs;
uint32_t s_lastAttempt = 0, s_last[RAW] = {}, s_gpsSent = 0;

void publish(const char *path, const String &value, bool retain = false) {
    String topic = s_cfg.base + "/" + path;
    s_client.publish(topic.c_str(), value.c_str(), retain);
}

void number(const char *path, double value, int places = 4) {
    if (!isnan(value)) publish(path, String(value, places));
}

void publishGps() {
    const Sensors::Gps &g = Sensors::readings.gps;
    number("navigation/gnss/satellites", g.satellites, 0);
    number("navigation/gnss/satellitesInView", g.satellitesInView, 0);
    number("navigation/gnss/methodQuality", g.quality, 0);
    if (g.fixType) number("navigation/gnss/fixType", g.fixType, 0);
    // without a fix the module makes up a date (January 1980), so date and time wait for one too
    if (!g.fix) return;
    if (g.date[0]) publish("navigation/datetime/date", g.date);
    number("navigation/datetime/secondsSinceMidnight", g.secondsSinceMidnight, 0);
    number("navigation/position/latitude", g.latitude, 7);
    number("navigation/position/longitude", g.longitude, 7);
    number("navigation/speedOverGround", g.speedMs);
    number("navigation/courseOverGroundTrue", g.courseRad);
    number("navigation/magneticVariation", g.variationRad);
    number("navigation/gnss/antennaAltitude", g.altitudeM, 1);
    number("navigation/gnss/horizontalDilution", g.hdop, 2);
    number("navigation/gnss/positionDilution", g.pdop, 2);
    number("navigation/gnss/verticalDilution", g.vdop, 2);
}

void publishImu() {
    const Sensors::Readings &r = Sensors::readings;
    if (!r.haveImu) return;
    number("sensors/accelerometer/x", r.ax);
    number("sensors/accelerometer/y", r.ay);
    number("sensors/accelerometer/z", r.az);
    number("sensors/gyro/x", r.rx);
    number("sensors/gyro/y", r.ry);
    number("sensors/gyro/z", r.rz);
}

void publishCompass() {
    const Sensors::Readings &r = Sensors::readings;
    if (!r.haveCompass) return;
    number("sensors/magnetometer/x", r.mx, 0);
    number("sensors/magnetometer/y", r.my, 0);
    number("sensors/magnetometer/z", r.mz, 0);
}

void publishEnvironment() {
    const Sensors::Readings &r = Sensors::readings;
    if (r.haveImu) number("sensors/imu/temperature", r.imuTempC + 273.15, 2);
    if (!r.haveBaro || !r.pressurePa) return;
    number("sensors/barometer/altitude", r.baroAltitudeM, 1);
    number("environment/outside/pressure", r.pressurePa, 0);
    number("environment/inside/temperature", r.tempC + 273.15, 2);  // the board's own box
}

void publishDevice() {
    publish("device/firmware", tobe::titleWithVersion());
    publish("device/uptime", String(millis() / 1000));
    publish("device/ip", tobe::wifi::ip());
    publish("device/rssi", String(WiFi.RSSI()));
}

// True when group `g` is switched on and its period has passed; keeps the average rate exact.
bool due(Group g, uint32_t now) {
    if (!s_cfg.has(g)) return false;
    const uint32_t period = s_cfg.periodMs[g];
    if (now - s_last[g] < period) return false;
    s_last[g] = now - s_last[g] < 2 * period ? s_last[g] + period : now;
    return true;
}

void publishDue() {
    const uint32_t now = millis();
    // GPS goes when the module has sent something new and has finished its burst of sentences
    const uint32_t at = Sensors::readings.gps.at;
    if (s_cfg.has(GPS) && at && at != s_gpsSent && now - at >= kGpsSettleMs &&
        now - s_last[GPS] + kGpsSlackMs >= s_cfg.periodMs[GPS]) {
        s_last[GPS] = now;
        s_gpsSent = at;
        publishGps();
    }
    if (due(IMU, now)) publishImu();
    if (due(MAG, now)) publishCompass();
    if (due(ENV, now)) publishEnvironment();
    if (due(DEVICE, now)) publishDevice();
}

void publishSentence(const String &sentence) {
    if (s_cfg.enabled && s_cfg.has(RAW) && s_client.connected()) publish("raw/gps", sentence);
}

bool connect() {
    String id = "opensensor-" + String((uint32_t)(ESP.getEfuseMac() >> 16), HEX);
    String will = s_cfg.base + "/status";
    const char *user = s_cfg.user.length() ? s_cfg.user.c_str() : nullptr;
    const char *pass = user ? s_cfg.password.c_str() : nullptr;
    s_wifiClient.setConnectionTimeout(kConnectTimeoutMs);
    return s_client.connect(id.c_str(), user, pass, will.c_str(), 0, true, "offline");
}

}  // namespace

void begin() {
    Sensors::onGpsSentence(publishSentence);
    Preferences p;
    p.begin(kPrefsNamespace, false);
    s_cfg.enabled = p.getBool("on", true);
    s_cfg.groups = p.getUChar("grp", 0xFF);
    s_cfg.host = p.getString("host", "");
    s_cfg.port = p.getUShort("port", 1883);
    s_cfg.base = p.getString("base", "opensensor");
    s_cfg.user = p.getString("user", "");
    s_cfg.password = p.getString("pass", "");
    for (int i = 0; i < RAW; i++) s_cfg.periodMs[i] = p.getULong(kPeriodKeys[i], s_cfg.periodMs[i]);
    p.end();
    s_client.setSocketTimeout(2);
    if (s_cfg.host.length()) s_client.setServer(s_cfg.host.c_str(), s_cfg.port);
}

void tick() {
    if (!s_cfg.enabled || s_cfg.host.isEmpty() || !tobe::wifi::connected()) return;

    if (!s_client.connected()) {
        if (millis() - s_lastAttempt < s_delayMs) return;
        s_lastAttempt = millis();
        if (!connect()) {
            s_delayMs = min(s_delayMs * 2, kMaxBackoffMs);
            tobe::logf("mqtt: connect failed, state=%d (next try in %lu s)", s_client.state(),
                       (unsigned long)(s_delayMs / 1000));
            return;
        }
        s_delayMs = kReconnectMs;
        tobe::logf("mqtt: connected to %s:%u", s_cfg.host.c_str(), s_cfg.port);
        publish("status", "online", true);
        for (int i = 0; i < RAW; i++) s_last[i] = millis() - s_cfg.periodMs[i];  // everything at once
    }

    s_client.loop();
    publishDue();
}

bool isConnected() { return s_client.connected(); }

const Config &config() { return s_cfg; }

void save(const Config &cfg) {
    if (s_client.connected()) publish("status", "offline", true);
    s_client.disconnect();
    s_cfg = cfg;
    if (!s_cfg.port) s_cfg.port = 1883;
    if (s_cfg.base.isEmpty()) s_cfg.base = "opensensor";
    for (uint32_t &ms : s_cfg.periodMs) ms = constrain(ms, kMinPeriodMs, kMaxPeriodMs);

    Preferences p;
    p.begin(kPrefsNamespace, false);
    p.putBool("on", s_cfg.enabled);
    p.putUChar("grp", s_cfg.groups);
    p.putString("host", s_cfg.host);
    p.putUShort("port", s_cfg.port);
    p.putString("base", s_cfg.base);
    p.putString("user", s_cfg.user);
    p.putString("pass", s_cfg.password);
    for (int i = 0; i < RAW; i++) p.putULong(kPeriodKeys[i], s_cfg.periodMs[i]);
    p.end();

    if (s_cfg.host.length()) s_client.setServer(s_cfg.host.c_str(), s_cfg.port);
    s_delayMs = kReconnectMs;
    s_lastAttempt = millis() - kReconnectMs;  // try straight away
    tobe::logf("mqtt: saved (%s:%u, base \"%s\")", s_cfg.host.c_str(), s_cfg.port, s_cfg.base.c_str());
}

}  // namespace MqttManager
