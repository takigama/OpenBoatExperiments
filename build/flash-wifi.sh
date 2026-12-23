#!/usr/bin/env bash
# flash-wifi.sh - send a built firmware to a running board over WiFi (its web page's firmware upload).
#
#   build/flash-wifi.sh <firmware> <address>      e.g. build/flash-wifi.sh OpenSensor 10.0.0.242
#
# <firmware> is a name from build/projects.json; build it first with build/build.sh. The board keeps its settings.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -eq 2 ]] || { sed -n '2,/^set /p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 1; }

ver="$(jq -r --arg n "$1" '.firmware[$n].version // empty' "$root/build/projects.json")"
[[ -n "$ver" ]] || { echo "error: unknown firmware '$1' (build.sh --list shows them)" >&2; exit 1; }
bin="$root/build/firmware/TOBE-$1-v$ver.bin"
[[ -f "$bin" ]] || { echo "error: $bin not built - run build/build.sh $1" >&2; exit 1; }

echo "sending $(basename "$bin") ($(stat -c %s "$bin") bytes) to $2 ..."
reply="$(curl -sS --max-time 180 -F "fw=@$bin" "http://$2/sys/upload")"
if grep -q 'Installed' <<<"$reply"; then
    echo "installed - the board is restarting"
else
    echo "error: upload failed: $(sed 's/<style>.*<\/style>//; s/<[^>]*>/ /g' <<<"$reply")" >&2
    exit 1
fi
