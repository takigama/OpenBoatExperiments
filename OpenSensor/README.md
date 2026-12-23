# Open sensor

## Progress!

The first version of the board has been printed and put together and is working well.
![Bottom](https://raw.githubusercontent.com/takigama/OpenBoatExperiments/refs/heads/master/OpenSensor/Hardware/opensenceesp32/Bottom.jpg "Bottom Of The Board ")
![Top](https://raw.githubusercontent.com/takigama/OpenBoatExperiments/refs/heads/master/OpenSensor/Hardware/opensenceesp32/Top.jpg "Top Of The Board ")


## Firmware

`PlatformIO/OpenSenseESP32`, built like every other firmware in the repo (`build/build.sh OpenSensor`, see [build/README.md](../build/README.md))
on the shared [TOBE libraries](../lib/README.md). The image is `build/firmware/TOBE-OpenSensor-v<version>.bin`; use the `-factory.bin` (flash at `0x0`, erases
settings) for a board that has never had firmware.

- **Serial command line** (USB, 115200): `?` lists the commands. Besides the standard ones (`STATUS`, `WIFI`, `WEBMODE`, `UPDATE`, ...)
  there is `STREAM ON|OFF` for the sensor lines (`GPS:`, `MAG:`, `BMP:`, `MPU:`) and `SCAN` to list the I2C devices.
- **WiFi**: joins the saved network, otherwise makes an open one called `TOBE-OpenSensor-XXXX` (page at http://192.168.4.1/).
- **Web page**: current readings, a box to send sentences to the GPS, firmware update, WiFi, log and restart.
- **GPS commands**: type a sentence such as `PMTK605` in *Send to GPS*; the `$` and checksum are added. The module's
  answers are shown under the box. Changing its baud rate (`PMTK251`) cuts the board off from it.
- **Static navigation** is turned off (`PMTK386,0`), so the position is not held while the module thinks it is still.
- **Flashing over WiFi**: `build/build.sh OpenSensor` then `build/flash-wifi.sh OpenSensor <board's address>`, or upload
  the `.bin` under *Firmware* on the web page. Settings are kept.
- If the saved network is missing at boot, the board makes its own and tries the saved one again every 2 minutes.
- **Button**: hold for 10 seconds for setup mode (the same as `WEBMODE`).

### MQTT

The web page has a **Publish to MQTT** switch and a tick box for each group of data (GPS; pressure and temperature; motion and
compass; raw GPS sentences; device status). Set the broker there, or on the serial port (`MQTT on|off` is the switch): `MQTT <host> [port] [base]`, `MQTTAUTH <user> <password>`,
`MQTTRATE <gps|imu|mag|env|device> <ms>`. Each group has its own period (defaults: GPS 1000, accelerometer and
gyro 100, compass 200, pressure and temperature 5000, device 10000; 50 ms at the fastest). GPS is only sent when the
module has something new. One topic per value under the base topic (default `opensensor`), SignalK paths, SI units, as
ESP32Seatalk does it:

| Topic | Units |
|---|---|
| `status` | `online` / `offline` (retained) |
| `navigation/position/latitude`, `longitude` | decimal degrees |
| `navigation/speedOverGround` | m/s |
| `navigation/courseOverGroundTrue`, `magneticVariation` | rad |
| `navigation/gnss/satellites`, `satellitesInView`, `methodQuality`, `fixType` | counts and codes |
| `navigation/gnss/antennaAltitude` | m |
| `navigation/gnss/horizontalDilution`, `positionDilution`, `verticalDilution` | ratio |
| `navigation/datetime/date`, `secondsSinceMidnight` | UTC |
| `environment/outside/pressure` | Pa |
| `environment/inside/temperature` | K (inside the board's box) |
| `sensors/accelerometer/x,y,z` | m/s^2, board axes |
| `sensors/gyro/x,y,z` | rad/s, board axes |
| `sensors/magnetometer/x,y,z` | raw counts, uncalibrated |
| `sensors/imu/temperature` | K |
| `sensors/barometer/altitude` | m, assuming 1013.25 hPa at sea level |
| `raw/gps` | each NMEA sentence as received |
| `device/firmware`, `uptime`, `ip`, `rssi` | device status |

Position and the values with it are only sent while there is a fix.

To record the GPS output, `tools/capture-gps.sh <broker> [file]` saves the raw sentences to an NMEA file.

### SignalK

Off until a server is set (web page, or `SIGNALK <host> [port]`; `SIGNALK on|off` is the switch). Sent as deltas with
source label `opensensor`: `navigation.position`, `speedOverGround`, `courseOverGroundTrue`, `magneticVariation`,
`datetime` and `gnss.*` whenever the GPS reports **with a fix**, `environment.outside.pressure` and
`environment.inside.temperature` every 5 s. Without a fix no navigation values go out, so the server can use another
GPS. No login, so the server has to accept anonymous writes.

## Goal

10-30v input (there are a tonne of options here). Would may be worth doing 10-30v -> 5v as a buck then 5v -> 3.3v as an LDO for noise rejection.

esp32 (unspecific yet) connected to a gy-87 (MPU6050 HMC5883L BMP180) covering
 - Acceleration
 - gyro
 - magnetometer
 - pressure
 - temperature

And a quectel L80 GPS - i've had alot really good success with these, they are a supprisingly capable GPS that is heavily underrated. Mostly been used for timing in my world, but against a ublox 6 or MTK3339, the L80 is definitely supperiour is terms of stability. ublox is more configurable, but the only real parameter that ever really matter was delay propogation for the pps line and that has no purpose here (though the l80 does support it). The ublox has more configuartion around the sentences that it can send, but the L80 has enough configurability in its sentences to be good. Really wish they hadnt discontinued them.


## Updates

- 0.1 -- this version is working, but its not ideal. I put the sensors on their own i2c bus and the display uses a different i2c bus. Being a esp32-c3 chip it does only have a single i2c hardware bus and so the next version moves all the i2c stuff onto a single bus and adds a daylight sensor, driving the display in software i2c and the rest in hardware i2c makes it sloooowww. The code works fine and does what i wanted but is quite redumentry so far.

## ToDo

- autodetect/enable/disable devices on i2c bus
- settings for the sensors on the web interface (it has status, WiFi and updates now)
- add signalk and nmea 2000 outputs
- trying to device if i want to move to the esp32-c6-lcd, it has so many advantages
