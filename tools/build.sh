#!/bin/sh
# Builds the firmware. Needs cmake, ninja, python3, git and arm-none-eabi-gcc. The SDK and TinyUSB are fetched at the
# tested versions unless PICO_SDK_PATH and PICO_TINYUSB_PATH point to them already.
set -e
cd "$(dirname "$0")/.."
SDK=2.3.1
TINYUSB=0.22.0  # the SDK's own copy is older and lacks host fixes this needs: docs/USB-HOST-NOTES.md
if [ -z "$PICO_SDK_PATH" ]; then
  PICO_SDK_PATH=$PWD/build/deps/pico-sdk
  [ -d "$PICO_SDK_PATH" ] || git clone --depth 1 -b $SDK https://github.com/raspberrypi/pico-sdk "$PICO_SDK_PATH"
  git -C "$PICO_SDK_PATH" submodule update --init --depth 1 lib/cyw43-driver lib/lwip
fi
if [ -z "$PICO_TINYUSB_PATH" ]; then
  PICO_TINYUSB_PATH=$PWD/build/deps/tinyusb
  [ -d "$PICO_TINYUSB_PATH" ] || git clone --depth 1 -b $TINYUSB https://github.com/hathach/tinyusb "$PICO_TINYUSB_PATH"
fi
export PICO_SDK_PATH PICO_TINYUSB_PATH
cmake -G Ninja -B build/pico -DCMAKE_BUILD_TYPE=Release -DPICO_SDK_PATH="$PICO_SDK_PATH" -DPICO_TINYUSB_PATH="$PICO_TINYUSB_PATH" "$@"
ninja -C build/pico firmware
