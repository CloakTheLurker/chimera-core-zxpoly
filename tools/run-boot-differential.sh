#!/bin/sh
# run-boot-differential.sh - the ported machine against the reference.
#
#   tools/run-boot-differential.sh [frames [mask [from [to]]]] [snapshot]
#
# Builds the Java oracle against the reference's jar, runs both machines with
# the platform's ROM (or a .zxp snapshot given as the fifth argument) for the
# same number of frames, and compares the state they print: every CPU's
# registers, the module ports, the paper, the border and the 512K itself. An
# optional button mask (the package's 45 buttons) is held from frame `from` to
# frame `to`, on both machines.
#
# The refresh register and a few stack bytes can differ after the slave
# handshake, and a frame boundary can land on a different instruction (the
# reference cuts frames in the middle of a prefixed one): docs/PLAN.md records
# both. The comparison reports which of the three outcomes it is and fails only
# on a real difference.
#
# Needs a JDK 22 or newer (the reference's classes are class-file version 66)
# and the reference's jar, bin/zxpoly-emul-2.4.1.jar (upstream's release; see
# extern/zxpoly.pin). Set JAVA_HOME or JAVA to the newer JDK if the default on
# PATH is older. The reference builds a java.awt.Robot for its mouse device, so
# a Linux machine with no display runs it under xvfb-run.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
frames=${1:-2}
mask=${2:-}
from=${3:--1}
to=${4:--1}
snapshot=${5:-}
jar=${ZXPOLY_JAR:-bin/zxpoly-emul-2.4.1.jar}
classes=build/boot-oracle
java=${JAVA:-java}
javac=${JAVAC:-javac}
runner=""
if [ -z "${DISPLAY:-}" ] && command -v xvfb-run >/dev/null 2>&1; then
  runner="xvfb-run -a"
fi

if [ ! -f "$jar" ]; then
  echo "run-boot-differential: no reference jar at $jar" >&2
  echo "  it is the JAR from https://github.com/raydac/zxpoly/releases/tag/2.4.1" >&2
  exit 2
fi
if [ ! -x build/native/run-native ]; then
  echo "run-boot-differential: build first: waterbox/build-native.sh" >&2
  exit 2
fi

mkdir -p "$classes"
"$javac" -cp "$jar" -d "$classes" tools/boot-oracle/BootOracle.java

input_args=""
if [ -n "$mask" ]; then
  input_args="--input-mask $mask --input-from $from"
  export BOOT_INPUT_MASK=$mask BOOT_INPUT_FROM=$from
  if [ "$to" -ge 0 ]; then
    input_args="$input_args --input-to $to"
    export BOOT_INPUT_TO=$to
  fi
fi
snapshot_args=""
if [ -n "$snapshot" ]; then
  snapshot_args="--snapshot $snapshot"
fi

# shellcheck disable=SC2086
./build/native/run-native --frames "$frames" --dump-state $input_args $snapshot_args \
  --dump-paper build/boot-native-paper.bin --dump-border build/boot-native-border.bin \
  --dump-ram build/boot-native-ram.bin \
  | grep -E '^(state|cpu|module)' > build/boot-native.txt

# The port's frame counter is a boundary of both machines, so the reference is
# run on to it: at a frame boundary the two can be one instruction apart.
align=$(sed -n 's/^state .* frameCounter=\([0-9]*\).*/\1/p' build/boot-native.txt)
# shellcheck disable=SC2086
BOOT_DUMP_PAPER=build/boot-reference-paper.bin \
BOOT_DUMP_BORDER=build/boot-reference-border.bin \
BOOT_DUMP_RAM=build/boot-reference-ram.bin \
  $runner "$java" -cp "$jar${PATH_SEPARATOR:-:}$classes" \
  BootOracle --rom core/rom/zxpolytest.prom --frames "$frames" $snapshot_args \
  ${align:+--align-counter "$align"} \
  | grep -E '^(state|cpu|module)' > build/boot-reference.txt

python3 - build/boot-reference.txt build/boot-native.txt "$frames" <<'PY'
import re
import sys

ref = open(sys.argv[1]).read().splitlines()
nat = open(sys.argv[2]).read().splitlines()
frames = sys.argv[3]
paper = open("build/boot-reference-paper.bin", "rb").read() == open(
    "build/boot-native-paper.bin", "rb").read()
border = open("build/boot-reference-border.bin", "rb").read() == open(
    "build/boot-native-border.bin", "rb").read()


def masked(lines):
    return [re.sub(r" r=[0-9A-F]{2}", " r=#", re.sub(r" ram=[0-9a-f]+", " ram=#", line))
            for line in lines]


ram_bytes = -1
if paper and border:
    ref_ram = open("build/boot-reference-ram.bin", "rb").read()
    nat_ram = open("build/boot-native-ram.bin", "rb").read()
    ram_bytes = sum(1 for a, b in zip(ref_ram, nat_ram) if a != b)

if ref == nat and paper and border:
    print("boot differential: %s frames, the machine is the reference's (state, paper and border)"
          % frames)
    sys.exit(0)
if masked(ref) == masked(nat) and paper and border and ram_bytes <= 8:
    print("boot differential: %s frames, the machine is the reference's (state, paper and "
          "border), except %d RAM byte(s) and the refresh register (the frame cut)"
          % (frames, ram_bytes))
    sys.exit(0)
if paper and border and ram_bytes == 0:
    print("boot differential: %s frames, the 512K and the picture are the reference's; the CPU "
          "state is at a different frame cut" % frames)
    sys.exit(0)
print("boot differential: the machines differ (paper %s, border %s, RAM byte(s) %d)"
      % (paper, border, ram_bytes))
for a, b in zip(ref, nat):
    if a != b:
        print("  reference: " + a)
        print("  port:      " + b)
sys.exit(1)
PY
