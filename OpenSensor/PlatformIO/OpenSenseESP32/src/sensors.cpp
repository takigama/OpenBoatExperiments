#include "sensors.h"

#include <Wire.h>
#include <Adafruit_BMP085.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include <QMC5883LCompass.h>

#include <TobeLog.h>

namespace Sensors {

Readings readings;

namespace {

constexpr uint8_t kMpuAddr = 0x68;
constexpr uint8_t kCompassAddr = 0x0D;
constexpr int kGpsRx = 20, kGpsTx = 21;

Adafruit_BMP085 bmp;
Adafruit_MPU6050 mpu;
QMC5883LCompass compass;
String gpsLine;
void (*s_onSentence)(const String &) = nullptr;

// The IMU and compass are quick to read; the pressure sensor blocks for ~30 ms, so it is read far less often.
constexpr uint32_t kMotionMs = 20, kBaroMs = 1000;
constexpr uint32_t kStreamMs = 200;  // how often the readings are printed when streaming
uint32_t s_lastMotion = 0, s_lastBaro = 0, s_lastMotionPrint = 0;

// Sensor lines are a data stream, so they go straight to Serial and stay out of the web log. A USB port that is
// plugged in but not being read would block the loop, so a line is dropped when there is no room for it.
void emit(const char *fmt, ...) {
    char line[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (Serial.availableForWrite() < (int)strlen(line) + 2) return;
    Serial.print(line);
    Serial.print("\r\n");
}

GpsReply s_replies[kGpsReplies];
int s_newestReply = 0;
bool s_gpsConfigured = false;

void keepReply(const String &sentence) {
    s_newestReply = (s_newestReply + 1) % kGpsReplies;
    s_replies[s_newestReply].at = millis();
    s_replies[s_newestReply].sentence = sentence;
}

void configureGps() {
    // which sentences to send
    sendGps("PMTK314,1,1,1,1,1,1,0,0,0,0,0,0,0,0,0,0,0,1,0");
    // static navigation off: otherwise the module holds the same position while it thinks it is standing still
    sendGps("PMTK386,0");
}

bool present(uint8_t address) {
    Wire.beginTransmission(address);
    return Wire.endTransmission() == 0;
}

// The MPU6050 has to be taken out of I2C master mode and put in bypass, or the compass behind it never answers.
void openCompassBypass() {
    Wire.beginTransmission(kMpuAddr);
    Wire.write(0x6A);  // USER_CTRL
    Wire.write(0x00);  // master mode off
    Wire.endTransmission();
    Wire.beginTransmission(kMpuAddr);
    Wire.write(0x37);  // INT_PIN_CFG
    Wire.write(0x02);  // bypass on
    Wire.endTransmission();
}

void gpsBegin() {
    // the loop can take well over 100 ms; at 115200 that is far more than the default receive buffer holds
    Serial1.setRxBufferSize(2048);

    // the module may be at any of these rates: ask for 115200 at each, then stay there
    Serial1.begin(9600, SERIAL_8N1, kGpsRx, kGpsTx);
    Serial1.print("\r\n\r\n$PQBAUD,W,115200*43\r\n\r\n\r\n");
    Serial1.begin(38400, SERIAL_8N1, kGpsRx, kGpsTx);
    Serial1.print("\r\n\r\n$PQBAUD,W,115200*43\r\n\r\n\r\n");
    Serial1.begin(115200, SERIAL_8N1, kGpsRx, kGpsTx);

    Serial1.print("\r\n\r\n");  // end whatever the module made of the other rates
    configureGps();
}

constexpr int kFields = 20;
constexpr float kKnotsToMs = 0.514444f;

bool checksumOk(const String &s) {
    int star = s.lastIndexOf('*');
    if (star < 1) return false;
    uint8_t sum = 0;
    for (int i = 1; i < star; i++) sum ^= (uint8_t)s[i];
    return strtol(s.c_str() + star + 1, nullptr, 16) == sum;
}

float number(const String &f) { return f.length() ? f.toFloat() : NAN; }

// NMEA "ddmm.mmmm" (or "dddmm.mmmm") plus a hemisphere letter
double nmeaDegrees(const String &f, const String &hemisphere) {
    if (!f.length()) return NAN;
    double v = f.toDouble();
    int whole = (int)(v / 100);
    double deg = whole + (v - whole * 100) / 60.0;
    return (hemisphere == "S" || hemisphere == "W") ? -deg : deg;
}

void parse(const String &sentence) {
    String type = sentence.substring(3, 6);
    bool gga = type == "GGA", rmc = type == "RMC", gsa = type == "GSA", gsv = type == "GSV";
    if (!gga && !rmc && !gsa && !gsv) return;

    String f[kFields];
    int n = 0, start = 0, end = sentence.lastIndexOf('*');
    while (n < kFields && start <= end) {
        int comma = sentence.indexOf(',', start);
        if (comma < 0 || comma > end) comma = end;
        f[n++] = sentence.substring(start, comma);
        start = comma + 1;
    }

    Gps &g = readings.gps;
    if (gsa) {
        g.fixType = f[2].toInt();
        g.pdop = number(f[15]);
        g.vdop = number(f[17]);
        return;
    }
    if (gsv) {
        if (sentence.startsWith("$GP")) g.satellitesInView = f[3].toInt();
        return;
    }
    g.at = millis();
    if (f[1].length() >= 6)
        g.secondsSinceMidnight = f[1].substring(0, 2).toInt() * 3600 + f[1].substring(2, 4).toInt() * 60 +
                                 f[1].substring(4).toFloat();
    if (gga) {
        g.quality = f[6].toInt();
        g.fix = g.quality > 0;
        g.latitude = nmeaDegrees(f[2], f[3]);
        g.longitude = nmeaDegrees(f[4], f[5]);
        g.satellites = f[7].toInt();
        g.hdop = number(f[8]);
        g.altitudeM = number(f[9]);
    } else {
        g.speedMs = number(f[7]) * kKnotsToMs;
        g.courseRad = number(f[8]) * DEG_TO_RAD;
        g.variationRad = number(f[10]) * DEG_TO_RAD * (f[11] == "W" ? -1 : 1);
        if (f[9].length() == 6)
            snprintf(g.date, sizeof(g.date), "20%.2s-%.2s-%.2s", f[9].c_str() + 4, f[9].c_str() + 2, f[9].c_str());
    }
}

void pollGps(bool stream) {
    while (Serial1.available()) {
        char c = Serial1.read();
        if (c == '\r') continue;
        if (c != '\n') {
            if (gpsLine.length() < 200) gpsLine += c;
            continue;
        }
        if (gpsLine.startsWith("$")) {
            readings.gpsSentences++;
            if (checksumOk(gpsLine)) {
                if (gpsLine.startsWith("$P")) keepReply(gpsLine);
                // send the settings again once the module is heard from, and whenever it says it has restarted
                if (!s_gpsConfigured || gpsLine.startsWith("$PMTK010,001")) {
                    s_gpsConfigured = true;
                    configureGps();
                }
                parse(gpsLine);
                if (s_onSentence) s_onSentence(gpsLine);
            }
            if (stream) emit("GPS:%s", gpsLine.c_str());
        }
        gpsLine = "";
    }
}

}  // namespace

void begin() {
    gpsBegin();

    readings.haveBaro = bmp.begin();
    readings.haveImu = mpu.begin();
    if (readings.haveImu) {
        mpu.setAccelerometerRange(MPU6050_RANGE_8_G);
        mpu.setGyroRange(MPU6050_RANGE_500_DEG);
        mpu.setFilterBandwidth(MPU6050_BAND_21_HZ);
        delay(100);
    }
    openCompassBypass();
    readings.haveCompass = present(kCompassAddr);
    if (readings.haveCompass) compass.init();

    tobe::logf("sensors: MPU6050 %s, BMP180 %s, compass %s", readings.haveImu ? "ok" : "missing",
               readings.haveBaro ? "ok" : "missing", readings.haveCompass ? "ok" : "missing");
}

void onGpsSentence(void (*fn)(const String &)) { s_onSentence = fn; }

String sendGps(const String &command) {
    String body;
    for (unsigned i = 0; i < command.length(); i++) {
        const char c = command[i];
        if (c == '*') break;
        if (c == '$' && body.isEmpty()) continue;
        if (c >= 32 && c < 127) body += c;
    }
    body.trim();
    if (body.isEmpty()) return "";

    uint8_t sum = 0;
    for (unsigned i = 0; i < body.length(); i++) sum ^= (uint8_t)body[i];
    char check[4];
    snprintf(check, sizeof(check), "*%02X", sum);
    const String sentence = "$" + body + check;
    Serial1.print(sentence + "\r\n");
    return sentence;
}

void waitGps(uint32_t ms) {
    const uint32_t start = millis();
    while (millis() - start < ms) {
        pollGps(false);
        delay(5);
    }
}

const GpsReply &gpsReply(int age) { return s_replies[(s_newestReply - age + kGpsReplies) % kGpsReplies]; }

void poll(bool stream) {
    Readings &r = readings;
    pollGps(stream);
    const uint32_t now = millis();

    if (now - s_lastMotion >= kMotionMs) {
        s_lastMotion = now;
        if (r.haveImu) {
            sensors_event_t a, g, t;
            mpu.getEvent(&a, &g, &t);
            r.ax = a.acceleration.x;
            r.ay = a.acceleration.y;
            r.az = a.acceleration.z;
            r.rx = g.gyro.x;
            r.ry = g.gyro.y;
            r.rz = g.gyro.z;
            r.imuTempC = t.temperature;
        }
        if (r.haveCompass) {
            compass.read();
            r.mx = compass.getX();
            r.my = compass.getY();
            r.mz = compass.getZ();
        }
    }
    if (stream && now - s_lastMotionPrint >= kStreamMs) {
        s_lastMotionPrint = now;
        if (r.haveCompass) emit("MAG:%d,%d,%d", r.mx, r.my, r.mz);
        if (r.haveImu)
            emit("MPU:AX:%.2f,AY:%.2f,AZ:%.2f,RX:%.2f,RY:%.2f,RZ:%.2f,T:%.2f", r.ax, r.ay, r.az, r.rx, r.ry, r.rz,
                 r.imuTempC);
    }

    if (r.haveBaro && now - s_lastBaro >= kBaroMs) {
        s_lastBaro = now;
        r.tempC = bmp.readTemperature();
        r.pressurePa = bmp.readPressure();
        r.baroAltitudeM = 44330.0f * (1.0f - powf(r.pressurePa / 101325.0f, 0.1903f));
        if (stream)
            emit("BMP:T:%.2f,P:%ld,A:%.2f,PS:%ld,AR:%.2f", r.tempC, (long)r.pressurePa, r.baroAltitudeM,
                 (long)bmp.readSealevelPressure(), bmp.readAltitude(101500));
        pollGps(stream);  // the pressure reads are slow
    }
}

String gpsSummary() {
    if (!readings.gpsSentences) return "no GPS data";
    if (!readings.gps.fix) return "no fix";
    return "fix, " + String(readings.gps.satellites) + " satellites";
}

void scanI2c() {
    int found = 0;
    for (uint8_t address = 1; address < 127; address++) {
        if (!present(address)) continue;
        tobe::console.printf("  I2C device at 0x%02X\n", address);
        found++;
    }
    tobe::console.printf("%d device(s)\n", found);
}

}  // namespace Sensors
