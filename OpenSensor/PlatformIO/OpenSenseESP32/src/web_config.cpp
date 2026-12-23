#include "web_config.h"

#include <WebServer.h>

#include <TobeLog.h>
#include <TobeWeb.h>

#include "mqtt_manager.h"
#include "sensors.h"
#include "signalk_manager.h"

namespace WebConfig {

namespace {

WebServer server(80);

String row(const char *name, const String &value) { return "<tr><th>" + String(name) + "</th><td>" + value + "</td></tr>"; }

String input(const char *label, const char *name, const String &value, const char *type = "text") {
    return String(label) + "<input name=" + name + " type=" + type + " value=\"" + tobe::web::escape(value) +
           "\" autocomplete=off>";
}

struct Row {
    MqttManager::Group group;
    const char *tick, *period, *label;  // period = nullptr: no period (sent as it arrives)
};
const Row kRows[] = {
    {MqttManager::GPS, "g_gps", "p_gps", "GPS: position, speed, course, satellites, time"},
    {MqttManager::IMU, "g_imu", "p_imu", "Accelerometer and gyro"},
    {MqttManager::MAG, "g_mag", "p_mag", "Compass"},
    {MqttManager::ENV, "g_env", "p_env", "Pressure, temperature, altitude"},
    {MqttManager::DEVICE, "g_device", "p_device", "Device: firmware, uptime, WiFi"},
    {MqttManager::RAW, "g_raw", nullptr, "Raw GPS sentences, as they arrive"},
};

String checkbox(const char *name, const String &label, bool on) {
    return "<p><label><input type=checkbox name=" + String(name) + (on ? " checked" : "") + ">" + label + "</label></p>";
}

String s_typed, s_sent;  // the last command for the GPS, as typed and as sent

String gpsSection() {
    String h = "<hr><h3>Send to GPS</h3><p>The $ and checksum are added for you. Try PMTK605 (firmware version).</p>";
    h += "<form method=POST action=/gps/send>";
    h += input("Sentence", "cmd", s_typed);
    h += "<button>Send</button></form>";
    if (s_sent.length()) h += "<p>Last sent: <code>" + tobe::web::escape(s_sent) + "</code></p>";

    String replies;
    for (int i = 0; i < Sensors::kGpsReplies; i++) {
        const Sensors::GpsReply &reply = Sensors::gpsReply(i);
        if (reply.at)
            replies += row((String((millis() - reply.at) / 1000) + " s ago").c_str(),
                           "<code>" + tobe::web::escape(reply.sentence) + "</code>");
    }
    if (replies.length()) h += "<p>Replies and start-up messages from the module:</p><table>" + replies + "</table>";
    return h;
}

void handleGpsSend() {
    s_typed = server.arg("cmd");
    s_sent = Sensors::sendGps(s_typed);
    if (s_sent.length()) {
        tobe::logf("gps: sent %s", s_sent.c_str());
        Sensors::waitGps(700);  // so the reply is on the page that loads next
    }
    server.sendHeader("Location", "/");
    server.send(303);
}

String mqttSection() {
    const MqttManager::Config &c = MqttManager::config();
    String h = "<hr><h3>MQTT</h3><p>";
    h += !c.enabled ? "Publishing is off."
         : c.host.isEmpty() ? "No broker set."
         : MqttManager::isConnected() ? "<b>Connected</b>, publishing."
                                      : "Not connected.";
    h += "</p><form method=POST action=/mqtt/save>";
    h += checkbox("on", "<b>Publish to MQTT</b>", c.enabled);
    h += input("Broker host or IP", "host", c.host);
    h += input("Port", "port", String(c.port), "number");
    h += input("Base topic", "base", c.base);
    h += input("User (optional)", "user", c.user);
    h += input("Password (empty: keep)", "pass", "", "password");
    h += "<p>What to publish, and how often (ms, 50 or more):</p>";
    for (const Row &row : kRows) {
        h += checkbox(row.tick, row.label, c.has(row.group));
        if (row.period) h += "<input type=number min=50 name=" + String(row.period) + " value=" + c.periodMs[row.group] + ">";
    }
    h += "<button>Save</button></form>";
    return h;
}

void handleMqttSave() {
    MqttManager::Config c = MqttManager::config();
    c.enabled = server.hasArg("on");
    c.groups = 0;
    for (const Row &row : kRows) {
        if (server.hasArg(row.tick)) c.groups |= 1 << row.group;
        if (row.period && server.arg(row.period).toInt() > 0) c.periodMs[row.group] = server.arg(row.period).toInt();
    }
    c.host = server.arg("host");
    c.host.trim();
    c.port = server.arg("port").toInt();
    c.base = server.arg("base");
    c.base.trim();
    c.user = server.arg("user");
    if (server.arg("pass").length()) c.password = server.arg("pass");
    if (c.user.isEmpty()) c.password = "";
    MqttManager::save(c);
    server.sendHeader("Location", "/");
    server.send(303);
}

String signalkSection() {
    const SignalKManager::Config &c = SignalKManager::config();
    String h = "<hr><h3>SignalK</h3><p>";
    h += !c.enabled ? "Sending is off."
         : c.host.isEmpty() ? "No server set."
         : SignalKManager::isConnected() ? "<b>Connected</b>, sending."
                                         : "Not connected.";
    h += "</p><form method=POST action=/signalk/save>";
    h += checkbox("on", "<b>Send to SignalK</b>", c.enabled);
    h += input("Server host or IP", "host", c.host);
    h += input("Port", "port", String(c.port), "number");
    h += "<p>What to send:</p>";
    h += checkbox("gps", "GPS: position, speed, course, fix quality, time", c.gps);
    h += checkbox("env", "Pressure and temperature", c.env);
    h += "<button>Save</button></form>";
    return h;
}

void handleSignalKSave() {
    SignalKManager::Config c = SignalKManager::config();
    c.enabled = server.hasArg("on");
    c.gps = server.hasArg("gps");
    c.env = server.hasArg("env");
    c.host = server.arg("host");
    c.host.trim();
    c.port = server.arg("port").toInt();
    SignalKManager::save(c);
    server.sendHeader("Location", "/");
    server.send(303);
}

void handleRoot() {
    const Sensors::Readings &r = Sensors::readings;
    const String missing = "<small>not found</small>";

    String body = "<h3>Readings</h3><table>";
    body += row("GPS", tobe::web::escape(Sensors::gpsSummary()));
    if (r.gps.fix) body += row("Position", String(r.gps.latitude, 6) + ", " + String(r.gps.longitude, 6));
    body += row("Temperature", r.haveBaro ? String(r.tempC, 1) + " C" : missing);
    body += row("Pressure", r.haveBaro ? String(r.pressurePa / 100.0f, 1) + " hPa" : missing);
    body += row("Accel m/s&sup2;", r.haveImu ? String(r.ax) + ", " + String(r.ay) + ", " + String(r.az) : missing);
    body += row("Gyro rad/s", r.haveImu ? String(r.rx) + ", " + String(r.ry) + ", " + String(r.rz) : missing);
    body += row("Compass raw", r.haveCompass ? String(r.mx) + ", " + String(r.my) + ", " + String(r.mz) : missing);
    body += "</table><form method=GET action=/><button>Refresh</button></form>";
    body += gpsSection();
    body += mqttSection();
    body += signalkSection();
    body += tobe::web::systemSection();
    server.send(200, "text/html", tobe::web::page("Status", body));
}

}  // namespace

void begin() {
    server.on("/", HTTP_GET, handleRoot);
    server.on("/gps/send", HTTP_POST, handleGpsSend);
    server.on("/mqtt/save", HTTP_POST, handleMqttSave);
    server.on("/signalk/save", HTTP_POST, handleSignalKSave);
    tobe::web::attach(server);
    server.begin();
    tobe::logf("web: status page listening on port 80");
}

void handleClient() { server.handleClient(); }

}  // namespace WebConfig
