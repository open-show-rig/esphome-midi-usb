#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
USB_SRC="$DIR/../../components/midi_usb"
MIDI_SRC="${ESPHOME_MIDI_SRC:-$DIR/../../../esphome-midi/components/midi}"
BUILD="$DIR/build"
INC="$BUILD/inc"

mkdir -p "$INC/esphome/components"
ln -sfn "$MIDI_SRC" "$INC/esphome/components/midi"

CXX="${CXX:-c++}"
FLAGS=(-std=gnu++20 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer)

echo "== USB-MIDI codec & TX ring tests (host compiler)"
"$CXX" "${FLAGS[@]}" -I"$USB_SRC" -I"$INC" \
  "$DIR/test_usb_midi_codec.cpp" \
  "$USB_SRC/usb_midi_codec.cpp" \
  "$MIDI_SRC/midi_parser.cpp" \
  -o "$BUILD/test_usb_midi_codec"
"$BUILD/test_usb_midi_codec"
