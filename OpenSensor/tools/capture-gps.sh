#!/usr/bin/env bash
# capture-gps.sh - record the GPS sentences an OpenSensor publishes to MQTT ({base}/raw/gps).
#
#   OpenSensor/tools/capture-gps.sh <broker> [file] [base-topic]
#   e.g. OpenSensor/tools/capture-gps.sh 10.0.0.30
#
# The file is plain NMEA 0183, one sentence a line, so it can be replayed into OpenCPN and the like. Default:
# ~/opensensor-gps/gps-<date>-<time>.nmea. Ctrl-C stops. "Publish to MQTT" and "Raw GPS sentences" must be ticked
# on the board's web page. Uses mosquitto_sub, or the eclipse-mosquitto Docker image if it is not installed.
#
# Positions are recorded as they come: keep the files out of the repository.
set -euo pipefail

[[ $# -ge 1 && "$1" != -h && "$1" != --help ]] || { sed -n '2,/^set /p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 1; }
broker="$1"
file="${2:-$HOME/opensensor-gps/gps-$(date +%Y%m%d-%H%M%S).nmea}"
base="${3:-opensensor}"
mkdir -p "$(dirname "$file")"

if command -v mosquitto_sub >/dev/null; then
    sub=(mosquitto_sub)
else
    name="capture-gps-$$"
    trap 'docker rm -f "$name" >/dev/null 2>&1 || true' EXIT
    sub=(docker run --rm --name "$name" --network host eclipse-mosquitto mosquitto_sub)
fi

echo "recording $base/raw/gps from $broker to $file (Ctrl-C to stop)" >&2
"${sub[@]}" -h "$broker" -t "$base/raw/gps" >>"$file"
