#!/usr/bin/env bash
# Flash JARVIS to the board. Usage: ./flash.sh [/dev/ttyUSB0]
set -e
PORT="${1:-/dev/ttyUSB0}"

ESPTOOL=""
command -v esptool >/dev/null 2>&1 && ESPTOOL=esptool
[ -n "$ESPTOOL" ] || command -v esptool.py >/dev/null 2>&1 && ESPTOOL=esptool.py
if [ -z "$ESPTOOL" ]; then
  echo "esptool is not installed. Install it with:  pip install esptool"
  exit 1
fi

echo "Flashing JARVIS to $PORT ..."
"$ESPTOOL" --chip esp32s3 --port "$PORT" --baud 921600 --before default_reset --after hard_reset \
  write_flash --flash-mode dio --flash-freq 80m --flash-size 32MB \
  0x0 bootloader.bin 0x8000 partition-table.bin 0xf000 ota_data_initial.bin 0x20000 jarvis.bin
