#!/bin/sh
# Build and install the firmware over Wi-Fi.
# Usage: scripts/ota.sh [host]      (default host: flipzero.local)
# If a VPN such as Tailscale captures your LAN traffic, set IFACE=en0.
set -e
HOST="${1:-flipzero.local}"
cd "$(dirname "$0")/.."
pio run
BIN=.pio/build/esp32c3/firmware.bin
SIZE=$(stat -f%z "$BIN" 2>/dev/null || stat -c%s "$BIN")
echo "Uploading $BIN ($SIZE bytes) to $HOST..."
curl --fail-with-body --progress-bar -m 180 ${IFACE:+--interface "$IFACE"} \
  -F "firmware=@$BIN" "http://$HOST/api/ota?size=$SIZE"
echo
echo "Installed. The device is restarting."
