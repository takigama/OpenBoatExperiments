/**
 * sensors.h - the GY-87 (MPU6050, QMC5883 compass, BMP180) on hardware I2C and the Quectel L80 GPS on Serial1.
 *
 * Each sensor is optional: one that does not answer at boot is skipped, not read. The newest readings are kept in
 * `readings` for the web page and STATUS; with streaming on they also go to Serial, one line per reading
 * (MAG: / BMP: / MPU: / GPS:).
 */
#pragma once

#include <Arduino.h>

namespace Sensors {

// What the GPS last said, from the GGA, RMC, GSA and GSV sentences. NAN = not reported.
struct Gps {
    uint32_t at = 0;                  // millis() of the last good sentence, 0 = none yet
    bool fix = false;
    double latitude = NAN, longitude = NAN;   // degrees, + = north / east
    float speedMs = NAN, courseRad = NAN, variationRad = NAN;
    float altitudeM = NAN, hdop = NAN;
    int satellites = 0;               // used in the fix
    int satellitesInView = 0;         // GPS constellation
    int quality = 0;                  // GGA: 0 none, 1 GPS, 2 differential
    int fixType = 0;                  // GSA: 1 none, 2 2D, 3 3D, 0 not reported
    float pdop = NAN, vdop = NAN;
    char date[11] = "";               // YYYY-MM-DD (UTC)
    float secondsSinceMidnight = NAN; // UTC
};

struct Readings {
    bool haveImu = false, haveBaro = false, haveCompass = false;
    float ax = 0, ay = 0, az = 0;     // m/s^2
    float rx = 0, ry = 0, rz = 0;     // rad/s
    float imuTempC = 0;
    int mx = 0, my = 0, mz = 0;       // raw compass counts
    float tempC = 0;
    int32_t pressurePa = 0;
    float baroAltitudeM = 0;          // from the standard sea level pressure, 1013.25 hPa
    uint32_t gpsSentences = 0;
    Gps gps;
};

extern Readings readings;

/** Wire.begin() must have been called. */
void begin();

/** Called with every sentence the GPS sends that passes its checksum. */
void onGpsSentence(void (*fn)(const String &sentence));

/** Read everything once. `stream` = also print the readings to Serial. */
void poll(bool stream);

/**
 * Send a sentence to the GPS, e.g. "PMTK605". A leading $ and any checksum are ignored: both are added here.
 * Returns what was sent, or "" if there was nothing to send.
 */
String sendGps(const String &command);

/** Keep reading the GPS for `ms`, so that the answer to a command is in before the caller goes on. */
void waitGps(uint32_t ms);

// The latest proprietary ($P...) sentences from the GPS: its answers to commands, and its start-up messages.
struct GpsReply {
    uint32_t at = 0;  // millis(), 0 = empty
    String sentence;
};
constexpr int kGpsReplies = 10;
const GpsReply &gpsReply(int age);  // 0 = newest

/** "no GPS data", "no fix" or "fix, 9 satellites". */
String gpsSummary();

/** Print every I2C address that answers. */
void scanI2c();

}  // namespace Sensors
