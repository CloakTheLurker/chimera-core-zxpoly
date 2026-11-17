#!/bin/sh
# run-sound-differential.sh - the machine's sound against the reference's,
# sample by sample.
#
#   tools/run-sound-differential.sh [frames]
#
# Both machines are driven by the same port-write script (tools/sound-test.txt,
# "frame port value"), and each frame's 960 stereo pairs are written out and
# compared. The sample count is the reference's model: SndBufferContainer's
# 48000/50 samples per frame, the level holding from the sample the last step
# reached to the one this step reaches.
#
# Needs a JDK 22 or newer (the reference's classes are class-file version 66)
# and the reference's jar, bin/zxpoly-emul-2.4.1.jar. The reference builds a
# java.awt.Robot for its mouse device, so a Linux machine with no display runs
# it under xvfb-run.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
frames=${1:-80}
script=${2:-tools/sound-test.txt}
jar=${ZXPOLY_JAR:-bin/zxpoly-emul-2.4.1.jar}
classes=build/boot-oracle
java=${JAVA:-java}
javac=${JAVAC:-javac}
runner=""
if [ -z "${DISPLAY:-}" ] && command -v xvfb-run >/dev/null 2>&1; then
  runner="xvfb-run -a"
fi

if [ ! -f "$jar" ]; then
  echo "run-sound-differential: no reference jar at $jar" >&2
  exit 2
fi
if [ ! -x build/native/run-native ]; then
  echo "run-sound-differential: build first: waterbox/build-native.sh" >&2
  exit 2
fi

mkdir -p "$classes"
"$javac" -cp "$jar" -d "$classes" tools/boot-oracle/BootOracle.java

./build/native/run-native --frames "$frames" --sound-script "$script" \
  --dump-audio build/sound-native.bin > /dev/null
# shellcheck disable=SC2086
BOOT_DUMP_AUDIO=build/sound-reference.bin BOOT_SOUND_SCRIPT="$script" \
  $runner "$java" -cp "$jar${PATH_SEPARATOR:-:}$classes" \
  BootOracle --rom core/rom/zxpolytest.prom --frames "$frames" > /dev/null

if cmp -s build/sound-native.bin build/sound-reference.bin; then
  echo "sound differential: $frames frames, $((frames * 960)) stereo pairs, identical"
  exit 0
fi
# The reference cuts a frame in the middle of a prefixed instruction, so a tone
# edge can land on the other side of a sample boundary: a pair that is the
# reference's value within two samples is the same waveform. Anything else is a
# real difference.
python3 - build/sound-native.bin build/sound-reference.bin "$frames" <<'PY'
import sys

native = open(sys.argv[1], "rb").read()
reference = open(sys.argv[2], "rb").read()
frames = int(sys.argv[3])
samples = 960


def pair(d, i):
    return d[i * 4:i * 4 + 4]


total = frames * samples
shifted = 0
hard = 0
first_hard = -1
for i in range(total):
    if pair(native, i) == pair(reference, i):
        continue
    start = (i // samples) * samples
    if any(start <= i + d < start + samples and pair(native, i) == pair(reference, i + d)
           for d in (-2, -1, 1, 2)):
        shifted += 1
    else:
        if first_hard < 0:
            first_hard = i
        hard += 1

if hard == 0 and shifted == 0:
    print("sound differential: %d frames, %d stereo pairs, identical" % (frames, total))
    sys.exit(0)
if hard == 0:
    print("sound differential: %d frames, %d stereo pairs, identical except %d pair(s) "
          "one or two samples from a boundary (the frame cut)" % (frames, total, shifted))
    sys.exit(0)
print("sound differential: %d of %d pairs differ; the first at frame %d, sample %d "
      "(and %d one or two samples from a boundary)"
      % (hard, total, first_hard // samples, first_hard % samples, shifted))
sys.exit(1)
PY
