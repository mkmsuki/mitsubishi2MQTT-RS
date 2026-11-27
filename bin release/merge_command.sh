#!/usr/bin/env bash
set -euo pipefail

VERSION="${1:-2025.2.0}"
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="$ROOT_DIR/.pio/build/wifikit-serial-esp32-s3"
OUT_DIR="$ROOT_DIR/bin release"
PIO_CORE="${PLATFORMIO_CORE_DIR:-$HOME/.platformio}"

BOOT_APP0="$(find "$PIO_CORE/packages" -path "*framework-arduinoespressif32*/tools/partitions/boot_app0.bin" | head -n 1)"
if [[ -z "${BOOT_APP0:-}" || ! -f "$BOOT_APP0" ]]; then
  echo "Error: boot_app0.bin not found under $PIO_CORE/packages" >&2
  exit 1
fi

for f in bootloader.bin partitions.bin firmware.bin; do
  if [[ ! -f "$BUILD_DIR/$f" ]]; then
    echo "Error: $BUILD_DIR/$f not found. Run 'pio run -e wifikit-serial-esp32-s3' first." >&2
    exit 1
  fi
done

OTA_BIN="$OUT_DIR/m2mqtt_${VERSION}-ESP32S3_OTA.bin"
MERGED_BIN="$OUT_DIR/m2mqtt_${VERSION}-ESP32S3_merged.bin"

cp "$BUILD_DIR/firmware.bin" "$OTA_BIN"

if command -v esptool.py >/dev/null 2>&1; then
  ESPTOOL=(esptool.py)
elif command -v esptool >/dev/null 2>&1; then
  ESPTOOL=(esptool)
else
  ESPTOOL=("${PYTHON_BIN:-python3}" -m esptool)
fi

"${ESPTOOL[@]}" --chip esp32s3 merge_bin \
  -o "$MERGED_BIN" \
  --flash_mode dio \
  --flash_freq 80m \
  --flash_size 8MB \
  0x0000 "$BUILD_DIR/bootloader.bin" \
  0x8000 "$BUILD_DIR/partitions.bin" \
  0xe000 "$BOOT_APP0" \
  0x10000 "$OTA_BIN"

echo "Generated:"
echo "  OTA:    $OTA_BIN"
echo "  Merged: $MERGED_BIN"
