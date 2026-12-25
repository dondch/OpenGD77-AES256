#!/usr/bin/env bash
# End-to-end: build the OpenGD77 MD-UV390 10W firmware, merge the AMBE codec from the
# official MD-9600 V5 donor, and flash the radio (radio must be in DFU / bootloader mode).
#
# DONOR (codec source - you must supply it, it cannot be redistributed):
#   MD9600-CSV(2571V5)-V26.45.bin   official TYT MD-9600 V5 firmware.
#   The MD-9600 shares the STM32F405 CPU and the AMBE codec with the MD-UV380/390, so OpenGD77
#   uses it as the universal codec donor. Your MD-UV390 AES firmwares are NOT valid donors.
#
# Requires: official ARM GNU toolchain on PATH; python3 with pyusb
#   (pip install -r MDUV380_firmware/tools/requirements.txt).
#
# Usage:  ./flash.sh /path/to/MD9600-CSV2571V5-V26.45.bin [PROFILE]
#         PROFILE is a build profile from `make profiles` (default: release). The firmware
#         always includes DMRA AES-256 encrypted voice (TX and RX); see BUILD.md, "Build flags".
set -euo pipefail
DONOR="${1:-}"
PROFILE="${2:-release}"
if [ -z "$DONOR" ] || [ ! -f "$DONOR" ]; then
  echo "ERROR: supply the MD-9600 V5 donor firmware (codec source)."
  echo "usage: $0 /path/to/MD9600-CSV2571V5-V26.45.bin [PROFILE]"
  exit 1
fi
DONOR="$(realpath "$DONOR")"   # the cd below would break a relative path
cd "$(dirname "$0")/MDUV380_firmware"
echo ">> Validating donor ..."
python3 tools/verify_codec_donor.py "$DONOR" || { echo "Refusing to flash with an invalid donor."; exit 1; }
# make rebuilds a file when its source changes, not when the build flags do, so switching
# profiles over an old build/ links a mix of old and new objects. Record what build/ was built
# with, and start from scratch whenever that changes.
BUILD_STAMP="build/.build-flags"
WANT_FLAGS="PROFILE=$PROFILE $(make -s flags PROFILE="$PROFILE" | tr -s '[:space:]' ' ')"
if [ -d build ] && [ "$(cat "$BUILD_STAMP" 2>/dev/null)" != "$WANT_FLAGS" ]; then
  echo ">> Build flags changed since the last build (or are unknown), cleaning build/ ..."
  make -s clean
fi
echo ">> Building firmware (PROFILE=$PROFILE) ..."
make -j"$(nproc)" PROFILE="$PROFILE"
printf '%s\n' "$WANT_FLAGS" > "$BUILD_STAMP"
echo ">> Flashing (radio must be in DFU/bootloader mode) ..."
python3 tools/opengd77_stm32_firmware_loader.py -s "$DONOR" -f build/openuv380-10w.bin -m MD-UV380

# Record which .elf this actually was, so host tools that read firmware memory resolve
# symbols against the right build. build/openuv380-10w.elf is only ever "whatever was
# built last" -- verifying a stock image for its size triple right after flashing a dev
# one leaves it disagreeing with the radio, and symbols present in both then resolve to
# the wrong address and return plausible garbage instead of failing. See tools/fwsym.py.
echo ">> Stamping the flashed .elf ..."
python3 tools/fwsym.py --stamp

echo ">> Done. The loader prints 'Patching for DMR' on success."
echo ">> Check at any time with: python3 MDUV380_firmware/tools/fwsym.py --check"
