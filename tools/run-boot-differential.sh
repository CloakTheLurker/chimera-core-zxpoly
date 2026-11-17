#!/bin/sh
# run-boot-differential.sh - the ported machine against the reference, booted.
#
#   tools/run-boot-differential.sh [frames]
#
# Builds the Java oracle against the reference's jar, runs both machines with
# the platform's ROM for the same number of frames, and diffs the state they
# print: every CPU's registers, the module ports, and a hash of the 512K.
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

# Only the state lines: run-native also prints its frame/audio/video hashes,
# which the reference's dump does not have.
./build/native/run-native --frames "$frames" --dump-state \
  | grep -E '^(state|cpu|module)' > build/boot-native.txt
# shellcheck disable=SC2086
$runner "$java" -cp "$jar${PATH_SEPARATOR:-:}$classes" \
  BootOracle --rom core/rom/zxpolytest.prom --frames "$frames" \
  | grep -E '^(state|cpu|module)' > build/boot-reference.txt

if diff -u build/boot-reference.txt build/boot-native.txt; then
  echo "boot differential: $frames frames, the machine is the reference's"
else
  echo "boot differential: the machines differ (reference on the left)" >&2
  exit 1
fi
