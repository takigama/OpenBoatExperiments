/**
 * mqtt_manager.h - publishes everything the sensors know to MQTT.
 *
 * Same scheme as ESP32Seatalk: one topic per value under a configurable base topic ("opensensor"), named after the
 * SignalK path with slashes, a plain ASCII number in SI units. Readings SignalK has no path for (the raw motion and
 * compass values) sit under "{base}/sensors/". "{base}/status" is retained: "online", or "offline" (last will).
 *
 * Only what is real is published: nothing for a sensor that is missing, no position without a current fix.
 */
#pragma once

#include <Arduino.h>

namespace MqttManager {

// The groups of data, each switched on or off on the web page and published at its own period.
enum Group : uint8_t {
    GPS,     // position, speed, course, satellites, time
    IMU,     // accelerometer, gyro
    MAG,     // compass
    ENV,     // pressure, temperature, altitude
    DEVICE,  // firmware, uptime, WiFi
    RAW,     // every GPS sentence, as it arrives (no period)
    GROUPS
};
constexpr uint32_t kMinPeriodMs = 50, kMaxPeriodMs = 60000;

struct Config {
    bool enabled = true;          // publish or not (the broker settings are kept either way)
    uint8_t groups = 0xFF;        // one bit per Group
    String host;                  // "" = no broker set
    uint16_t port = 1883;
    String base = "opensensor";
    String user, password;        // optional
    // ms between publishes. GPS only sends when the module has said something new, about once a second.
    uint32_t periodMs[RAW] = {1000, 100, 200, 5000, 10000};

    bool has(Group g) const { return groups & (1 << g); }
};

void begin();                     // load the saved settings
void tick();                      // call every loop(): connects (with back-off) and publishes
bool isConnected();
const Config &config();
void save(const Config &cfg);     // saved to NVS and applied at once

}  // namespace MqttManager
