#!/bin/sh
# build-native.sh - the machine as a host program: no sandbox, no window.
#
# One binary, build/native/run-native, the same sources the guest is built from
# (minus the guest entry), compiled by the host compiler. It is where the gate's
# reference numbers come from, and where a debugger works.
set -eu
HERE=$(dirname "$0")
ROOT=$(cd "$HERE/.." && pwd -P)
OUT="$ROOT/build/native"
mkdir -p "$OUT"

CXX=${CXX:-g++}
"$CXX" -std=c++17 -O2 -I"$ROOT" -I"$HERE" -o "$OUT/run-native" \
  "$ROOT/cpu/z80/z80.cpp" \
  "$ROOT/cpu/z80/z80_opcodes.cpp" \
  "$ROOT/cpu/z80/z80_op_tables.cpp" \
  "$ROOT/cpu/devices/device.cpp" \
  "$ROOT/core/cpu.cpp" \
  "$ROOT/core/board.cpp" \
  "$ROOT/core/debug.cpp" \
  "$ROOT/core/device_layer.cpp" \
  "$ROOT/core/sound.cpp" \
  "$ROOT/core/trdos.cpp" \
  "$ROOT/core/video.cpp" \
  "$ROOT/core/zxp.cpp" \
  "$ROOT/core/rom/zxpolytest_rom.cpp" \
  "$HERE/machine.cpp" \
  "$HERE/run-native.cpp"
echo "build-native: $OUT/run-native"
"$OUT/run-native" --frames 3
