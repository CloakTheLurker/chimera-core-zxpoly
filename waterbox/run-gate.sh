#!/bin/sh
# run-gate.sh - the core gate: native and guest, leg by leg.
#
# Every leg prints what it compared, and a leg that cannot run says why. The
# parity legs compare one hash over the picture, the sound and the T-states of
# the same frames: any difference between the two flavors fails the leg.
#
#   waterbox/run-gate.sh            (from a Linux or WSL checkout, after
#                                    waterbox/build-native.sh and build-guest.sh)
set -eu
HERE=$(dirname "$0")
ROOT=$(cd "$HERE/.." && pwd -P)
NATIVE="$ROOT/build/native/run-native"
GUEST_DIR="$ROOT/build/guest"

legs=0
fail=0
ok() { legs=$((legs+1)); echo "gate leg $1: $2"; }
bad() { legs=$((legs+1)); fail=$((fail+1)); echo "gate leg $1: FAILED - $2" >&2; }

field() { sed -n "s/.* $1=\([^ ]*\).*/\1/p" <<EOF
$2
EOF
}

if [ ! -x "$NATIVE" ]; then
  echo "gate: no $NATIVE - run waterbox/build-native.sh first" >&2
  exit 2
fi
if [ ! -f "$GUEST_DIR/core.wbx" ]; then
  echo "gate: no $GUEST_DIR/core.wbx - run waterbox/build-guest.sh first" >&2
  exit 2
fi
if [ ! -x "$GUEST_DIR/run-wbx" ]; then
  echo "gate: no $GUEST_DIR/run-wbx - run tools/wsl/guest-legs.sh --build-only" >&2
  exit 2
fi

native_run() {
  "$NATIVE" "$@"
}
guest_run() {
  "$GUEST_DIR/run-wbx" "$@" "$GUEST_DIR/core.wbx"
}

# The two harnesses name a game file differently: run-native loads it itself
# (--snapshot FILE), run-wbx mounts it as the engine does and lets the guest
# open it (--game FILE).
guest_args() {
  _out=""
  _want=""
  for _a in "$@"; do
    if [ -n "$_want" ]; then
      _out="$_out --game $_a"
      _want=""
    elif [ "$_a" = "--snapshot" ]; then
      _want=1
    else
      _out="$_out $_a"
    fi
  done
  printf '%s' "$_out"
}

compare() {
  # $1 leg name, $2+ arguments for both harnesses
  _leg=$1
  shift
  _n=$(native_run "$@")
  # shellcheck disable=SC2046
  _g=$(guest_run $(guest_args "$@"))
  _ns=$(field state "$_n")
  _gs=$(field state "$_g")
  _nt=$(field tstates "$_n")
  _gt=$(field tstates "$_g")
  echo "gate leg $_leg: native tstates=$_nt state=$_ns"
  echo "gate leg $_leg: guest  tstates=$_gt state=$_gs"
  if [ "$_ns" = "$_gs" ] && [ "$_nt" = "$_gt" ] && [ -n "$_ns" ]; then
    ok "$_leg" "the machine's picture, sound and T-states are the same in both flavors"
  else
    bad "$_leg" "native and guest disagree ($_n / $_g)"
  fi
}

echo "gate: at least one frame, no input"
compare m0-boot --frames 60

echo "gate: an input mask applied over a window of frames (a key that leaves the ROM's wait loop)"
compare m0-input --frames 500 --input-mask 0x400 --input-from 350 --input-to 500

# A .zxp built here, so the leg runs in a checkout without the games: the
# platform's ROM at 0 (7FFD 0 for every module), PC 0 and the registers a
# reset leaves. The core must load it through its own game file path - the
# guest opens what "rom.name" says - and then the two flavors must agree.
printf 'gate: a .zxp game file, loaded through the core\n'
python3 - "$ROOT/build/gate-snapshot.zxp" <<'PY'
import struct, sys

def be16(*v):
    return struct.pack(">%dH" % len(v), *v)

data = bytearray()
data += struct.pack(">II", 0xC0BA0100, 0)   # magic, flags
data += bytes([0x00, 0x00])                 # 3D00, port FE
for _ in range(4):
    data += bytes([0x00, 0, 0, 0, 0])       # 7FFD, registers 0-3
data += be16(*([0xFFFF] * 4))               # af
data += be16(*([0xFFFF] * 4))               # af'
data += be16(*([0x0000] * 4))               # bc
data += be16(*([0x0000] * 4))               # bc'
data += be16(*([0x0000] * 4))               # de
data += be16(*([0x0000] * 4))               # de'
data += be16(*([0x0000] * 4))               # hl
data += be16(*([0x0000] * 4))               # hl'
data += be16(*([0x0000] * 4))               # ix
data += be16(*([0x0000] * 4))               # iy
data += be16(*([0x0000] * 4))               # ir
data += bytes([1, 1, 1, 1])                 # im
data += bytes([0, 0, 0, 0])                 # iff1
data += bytes([0, 0, 0, 0])                 # iff2
data += be16(*([0x0000] * 4))               # pc
data += be16(*([0xFFFF] * 4))               # sp
data += bytes([0, 0, 0, 0])                 # no heap pages
open(sys.argv[1], "wb").write(bytes(data))
PY
compare m0-snapshot --frames 60 --snapshot build/gate-snapshot.zxp

echo "gate: the picture follows the frame"
_n=$("$NATIVE" --frames 2)
_g=$("$NATIVE" --frames 3)
_b1=$(field bhash "$_n")
_b2=$(field bhash "$_g")
if [ "$_b1" != "$_b2" ]; then
  ok m0-picture "two runs of different length end on different pictures, as they must"
else
  bad m0-picture "the picture did not change between frame 2 and frame 3"
fi

echo
if [ "$fail" -ne 0 ]; then
  echo "gate: $fail of $legs legs failed" >&2
  exit 1
fi
echo "gate: $legs legs passed"
