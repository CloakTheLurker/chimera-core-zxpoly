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
  # A harness that fails is a failed leg, not the end of the gate: the reason is
  # the leg's own report (a core that refuses a file says so on stderr).
  if ! _n=$(native_run "$@" 2>&1); then
    bad "$_leg" "the native harness failed: $_n"
    return 0
  fi
  # shellcheck disable=SC2046
  if ! _g=$(guest_run $(guest_args "$@") 2>&1); then
    bad "$_leg" "the guest harness failed: $_g"
    return 0
  fi
  _ns=$(field state "$_n")
  _gs=$(field state "$_g")
  _nt=$(field tstates "$_n")
  _gt=$(field tstates "$_g")
  _ni=$(field input "$_n")
  _gi=$(field input "$_g")
  echo "gate leg $_leg: native tstates=$_nt state=$_ns input=$_ni"
  echo "gate leg $_leg: guest  tstates=$_gt state=$_gs input=$_gi"
  if [ "$_ns" = "$_gs" ] && [ "$_nt" = "$_gt" ] && [ "$_ni" = "$_gi" ] && [ -n "$_ns" ]; then
    ok "$_leg" "the machine's picture, sound, T-states and input polling are the same in both flavors"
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

# A mounted file that is not a snapshot must be refused with a reason: Init
# answers 0 and GetLoadError says what is wrong, which the engine shows after the
# core's name instead of "could not load this file". Booting an empty machine
# instead would look like the file loaded and did nothing. The file mounted is a
# document that is in every checkout.
echo "gate: a mounted file that is not a snapshot is refused, with a reason"
if _refused=$("$GUEST_DIR/run-wbx" --frames 1 --game "$ROOT/docs/BUILDING.md" "$GUEST_DIR/core.wbx" 2>&1); then
  _refused_status=0
else
  _refused_status=$?
fi
if [ "$_refused_status" -ne 0 ] \
  && echo "$_refused" | grep -q "refused the file: the file is not a ZX-Poly snapshot"; then
  ok m0-refuse "a file that is not a .zxp is refused, and the core says why"
else
  bad m0-refuse "the refusal was not reported (status $_refused_status: $_refused)"
fi

# A savestate is the waterbox arena, so the machine must continue from it
# exactly: the second half of a run resumed from a state taken at the halfway
# point must hash the same as the second half of an uninterrupted run.
echo "gate: a savestate taken mid-run, resumed in a new process"
_straight=$("$GUEST_DIR/run-wbx" --frames 300 "$GUEST_DIR/core.wbx")
_half=$("$GUEST_DIR/run-wbx" --frames 150 --save-state build/gate-state.bin "$GUEST_DIR/core.wbx")
_resumed=$("$GUEST_DIR/run-wbx" --frames 150 --load-state build/gate-state.bin \
  --seed-bhash "$(field bhash "$_half")" --seed-mhash "$(field mhash "$_half")" \
  "$GUEST_DIR/core.wbx")
_sb=$(field bhash "$_straight")
_sm=$(field mhash "$_straight")
_st=$(field tstates "$_straight")
_rb=$(field bhash "$_resumed")
_rm=$(field mhash "$_resumed")
_rt=$(field tstates "$_resumed")
if [ "$_sb" = "$_rb" ] && [ "$_sm" = "$_rm" ] && [ "$_st" = "$_rt" ] && [ -n "$_sb" ]; then
  ok m0-state "the resumed half has the picture, sound and T-states of the uninterrupted run"
else
  bad m0-state "resuming a state differed (straight $_sb/$_sm/$_st, resumed $_rb/$_rm/$_rt)"
fi

# The same, on a running game with a button held across the save: the games are
# not in the repository, so this leg runs where one is and says why elsewhere.
game=$(ls ROMs/*.zxp 2>/dev/null | head -1)
if [ -z "$game" ]; then
  echo "gate leg m0-state-game: skipped - no ROMs/*.zxp in this checkout (the games are not in the repository)"
else
  echo "gate: a savestate taken mid-game, with a button held across it"
  _straight=$("$GUEST_DIR/run-wbx" --frames 500 --game "$game" --input-mask 0x400 \
    --input-from 350 --input-to 500 "$GUEST_DIR/core.wbx")
  _half=$("$GUEST_DIR/run-wbx" --frames 400 --game "$game" --input-mask 0x400 \
    --input-from 350 --input-to 400 --save-state build/gate-game-state.bin \
    "$GUEST_DIR/core.wbx")
  _resumed=$("$GUEST_DIR/run-wbx" --frames 100 --game "$game" --input-mask 0x400 \
    --input-from 0 --input-to 100 --load-state build/gate-game-state.bin \
    --seed-bhash "$(field bhash "$_half")" --seed-mhash "$(field mhash "$_half")" \
    "$GUEST_DIR/core.wbx")
  _sb=$(field bhash "$_straight")
  _sm=$(field mhash "$_straight")
  _st=$(field tstates "$_straight")
  _rb=$(field bhash "$_resumed")
  _rm=$(field mhash "$_resumed")
  _rt=$(field tstates "$_resumed")
  if [ "$_sb" = "$_rb" ] && [ "$_sm" = "$_rm" ] && [ "$_st" = "$_rt" ] && [ -n "$_sb" ]; then
    ok m0-state-game "the game resumes to the same picture, sound and T-states"
  else
    bad m0-state-game "resuming mid-game differed (straight $_sb/$_sm/$_st, resumed $_rb/$_rm/$_rt)"
  fi
fi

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
