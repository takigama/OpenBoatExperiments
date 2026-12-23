// OpenSensor - the ESP32-C3 sensor node: GY-87 (acceleration, gyro, compass, pressure) and an L80 GPS.
// The board's own little OLED (on a second I2C bus, pins 5/6) is not used.
//
// Command line, WiFi, web page and updates are the shared TOBE libraries (see ../../../../lib/README.md).
// Type ? on the serial port for the commands. Holding the button for 10 s opens setup mode, as WEBMODE does.

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <Wire.h>

#include <Tobe.h>
#include <TobeCli.h>
#include <TobeLog.h>
#include <TobeOta.h>
#include <TobeWeb.h>
#include <TobeWifi.h>

#include "mqtt_manager.h"
#include "sensors.h"
#include "signalk_manager.h"
#include "web_config.h"

constexpr const char *kNvsNamespace = "device_prefs";  // what this board has always used
constexpr int kButtonPin = 10;
constexpr int kSdaPin = 8, kSclPin = 9;
constexpr uint32_t kButtonHoldMs = 10000;
constexpr uint32_t kBootCheckDelayMs = 30000;
constexpr uint32_t kRejoinMs = 120000;

static bool s_stream = true;
static uint32_t s_loopMs = 0;

// Earlier firmware saved the network name as "device_name" and its password as "password". Move them to the names
// TobeWifi reads, once, so a board keeps its WiFi across the update.
static void migrateWifiSettings() {
    Preferences prefs;
    prefs.begin(kNvsNamespace, false);
    if (!prefs.isKey("ssid") && prefs.isKey("device_name")) {
        prefs.putString("ssid", prefs.getString("device_name"));
        prefs.putString("pass", prefs.getString("password"));
        prefs.remove("device_name");
        prefs.remove("password");
        tobe::logf("wifi: moved the saved network to the new settings names");
    }
    prefs.end();
}

static void cmdStream(const char *args) {
    if (strcasecmp(args, "on") == 0) s_stream = true;
    else if (strcasecmp(args, "off") == 0) s_stream = false;
    tobe::console.printf("sensor stream is %s\n", s_stream ? "ON" : "OFF");
}

static void cmdScan(const char *) { Sensors::scanI2c(); }

static const char *const kRateNames[MqttManager::RAW] = {"gps", "imu", "mag", "env", "device"};

static void showMqtt() {
    const MqttManager::Config &c = MqttManager::config();
    if (c.host.isEmpty()) {
        tobe::console.print("MQTT: no broker set. MQTT <host> [port] [base] sets one.\n");
        return;
    }
    tobe::console.printf("MQTT publishing %s: %s:%u, base \"%s\", %s\n", c.enabled ? "ON" : "OFF", c.host.c_str(),
                         c.port, c.base.c_str(), MqttManager::isConnected() ? "connected" : "not connected");
    tobe::console.print("  every (ms):");
    for (int i = 0; i < MqttManager::RAW; i++)
        tobe::console.printf(" %s %lu%s", kRateNames[i], (unsigned long)c.periodMs[i],
                             c.has((MqttManager::Group)i) ? "" : " (off)");
    tobe::console.print("\n");
}

static void cmdMqtt(const char *args) {
    char host[64] = "", port[8] = "", base[64] = "";
    if (sscanf(args, "%63s %7s %63s", host, port, base) >= 1) {
        MqttManager::Config c = MqttManager::config();
        if (strcasecmp(host, "on") == 0) {
            c.enabled = true;
        } else if (strcasecmp(host, "off") == 0) {
            c.enabled = false;
        } else {
            c.host = host;
            c.enabled = true;
            if (port[0]) c.port = atoi(port);
            if (base[0]) c.base = base;
        }
        MqttManager::save(c);
    }
    showMqtt();
}

static void cmdMqttAuth(const char *args) {
    char user[64] = "", pass[64] = "";
    sscanf(args, "%63s %63s", user, pass);
    MqttManager::Config c = MqttManager::config();
    c.user = user;
    c.password = pass;
    MqttManager::save(c);
}

static void cmdMqttRate(const char *args) {
    char name[8] = "";
    unsigned long ms = 0;
    if (sscanf(args, "%7s %lu", name, &ms) == 2) {
        MqttManager::Config c = MqttManager::config();
        for (int i = 0; i < MqttManager::RAW; i++)
            if (strcasecmp(name, kRateNames[i]) == 0) c.periodMs[i] = ms;
        MqttManager::save(c);
    }
    showMqtt();
}

static void showSignalK() {
    const SignalKManager::Config &c = SignalKManager::config();
    if (c.host.isEmpty()) {
        tobe::console.print("SignalK: no server set. SIGNALK <host> [port] sets one.\n");
        return;
    }
    tobe::console.printf("SignalK sending %s: %s:%u, %s\n", c.enabled ? "ON" : "OFF", c.host.c_str(), c.port,
                         SignalKManager::isConnected() ? "connected" : "not connected");
}

static void cmdSignalK(const char *args) {
    char host[64] = "", port[8] = "";
    if (sscanf(args, "%63s %7s", host, port) >= 1) {
        SignalKManager::Config c = SignalKManager::config();
        if (strcasecmp(host, "on") == 0) {
            c.enabled = true;
        } else if (strcasecmp(host, "off") == 0) {
            c.enabled = false;
        } else {
            c.host = host;
            c.enabled = true;
            if (port[0]) c.port = atoi(port);
        }
        SignalKManager::save(c);
    }
    showSignalK();
}

static const tobe::CliCommand kCommands[] = {
    {"SIGNALK", "[<host> [port] | on | off]", "SignalK: show, set the server, or turn sending on/off", cmdSignalK, 0},
    {"MQTT", "[<host> [port] [base] | on | off]", "MQTT: show, set the broker, or turn publishing on/off", cmdMqtt, 0},
    {"MQTTAUTH", "[user password]", "broker login (no arguments: none)", cmdMqttAuth, tobe::CLI_SECRET},
    {"MQTTRATE", "[gps|imu|mag|env|device <ms>]", "how often each group is published (50-60000 ms)", cmdMqttRate, 0},
    {"STREAM", "<on|off>", "sensor readings on the serial port", cmdStream, 0},
    {"SCAN", "", "list the devices on the I2C bus", cmdScan, 0},
};

static void statusHook() {
    const Sensors::Readings &r = Sensors::readings;
    tobe::console.printf("  MPU6050 %s, BMP180 %s, compass %s\n", r.haveImu ? "ok" : "missing",
                         r.haveBaro ? "ok" : "missing", r.haveCompass ? "ok" : "missing");
    tobe::console.printf("  GPS: %s (%lu sentences)\n", Sensors::gpsSummary().c_str(), (unsigned long)r.gpsSentences);
    showMqtt();
    showSignalK();
    tobe::console.printf("  stream %s, loop %lu ms\n", s_stream ? "on" : "off", (unsigned long)s_loopMs);
}

static void checkButton() {
    static uint32_t downAt = 0;
    if (digitalRead(kButtonPin) != LOW) {
        downAt = 0;
        return;
    }
    if (!downAt) {
        downAt = millis();
        tobe::logf("button: hold for %u s for setup mode", (unsigned)(kButtonHoldMs / 1000));
    } else if (millis() - downAt >= kButtonHoldMs) {
        tobe::wifi::requestSetupMode();
        tobe::restart();
    }
}

// This board is normally reached over WiFi only. If the saved network was not there at boot (a router still starting)
// it made its own one instead, and would stay like that: restart to try again, unless somebody is using it.
static void retryWifi() {
    if (tobe::wifi::mode() == tobe::wifi::Mode::AP && tobe::wifi::hasSaved() && millis() > kRejoinMs &&
        WiFi.softAPgetStationNum() == 0 && !tobe::cli.quiet()) {
        tobe::logf("wifi: trying the saved network again");
        tobe::restart();
    }
}

void setup() {
    tobe::console.begin(115200);
    delay(1000);
    tobe::logf("%s booted", tobe::titleWithVersion().c_str());

    pinMode(kButtonPin, INPUT);
    Wire.begin(kSdaPin, kSclPin, 400000);  // all three sensors are good for 400 kHz

    migrateWifiSettings();
    tobe::wifi::Config wcfg;
    wcfg.nvsNamespace = kNvsNamespace;
    wcfg.onWait = [] { tobe::cli.tick(); };
    tobe::wifi::configure(wcfg);

    tobe::cli.begin("SENSE> ", kCommands, sizeof(kCommands) / sizeof(kCommands[0]));
    tobe::cli.setStatusHook(statusHook);

    if (tobe::web::setupRequested()) {
        tobe::web::runSetupMode();  // never returns
    }

    Sensors::begin();
    MqttManager::begin();
    SignalKManager::begin();
    tobe::wifi::begin();  // join, or make the setup network
    WebConfig::begin();
}

void loop() {
    const uint32_t start = millis();

    tobe::cli.tick();
    checkButton();
    WebConfig::handleClient();
    retryWifi();
    Sensors::poll(s_stream && !tobe::cli.quiet());
    MqttManager::tick();
    SignalKManager::tick();

    static bool bootCheckDone = false;
    if (!bootCheckDone && tobe::wifi::connected() && millis() > kBootCheckDelayMs) {
        bootCheckDone = true;
        tobe::ota::check();  // logged only; the web page or UPDATE installs it
    }

    s_loopMs = millis() - start;
}
