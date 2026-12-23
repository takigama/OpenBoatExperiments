/**
 * signalk_manager.h - sends what SignalK has a path for, as deltas over its WebSocket stream (as ESP32Seatalk does).
 *
 *   - source label "opensensor", so the server can rank this GPS against the boat's other ones
 *   - position is one {latitude, longitude} value
 *   - without a current fix no navigation values are sent: the server can then fall back to another source
 *
 * The raw motion and compass readings have no SignalK path and go to MQTT only. No login: the server has to accept
 * anonymous writes.
 */
#pragma once

#include <Arduino.h>

namespace SignalKManager {

struct Config {
    bool enabled = true;     // send or not (the server settings are kept either way)
    bool gps = true;         // position, speed, course, fix quality: each time the GPS reports
    bool env = true;         // pressure and temperature: every 5 s
    String host;             // "" = no server set
    uint16_t port = 3000;
};

void begin();
void tick();                 // call every loop()
bool isConnected();
const Config &config();
void save(const Config &cfg);

}  // namespace SignalKManager
