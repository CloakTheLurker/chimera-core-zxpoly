#!/bin/sh
# CPU differential: the ported Z80 against the Java reference, case by case.
#
# The reference is the zxpoly-z80 module of the upstream tree in extern/zxpoly
# (see extern/zxpoly.pin). It is compiled with the JDK in PATH; release 17 is
# enough, the module uses nothing newer. The C++ side is the core's own CPU.
#
# Usage: tools/run-cpu-differential.sh [case count] [seed]
#
# Both files land in build/cpu-differential/. The comparison prints one line
# per difference and a summary; its exit code is the test's.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"

count=${1:-200}
seed=${2:-5A17C0DE}
work=build/cpu-differential
classes=build/java-oracle

if [ ! -d extern/zxpoly/zxpoly-z80/src/main/java ]; then
	echo "run-cpu-differential: extern/zxpoly is missing; fetch it with tools/fetch-zxpoly.sh" >&2
	exit 2
fi

if [ ! -x build/native/core/zxpoly-cpu-differential ]; then
	echo "run-cpu-differential: build first: meson setup build/native . && meson compile -C build/native" >&2
	exit 2
fi

mkdir -p "$work" "$classes"

# shellcheck disable=SC2046
javac --release 17 -nowarn -d "$classes" \
	$(find extern/zxpoly/zxpoly-z80/src/main/java -name '*.java') \
	tools/cpu-oracle/CpuOracle.java

java -cp "$classes" CpuOracle \
	--cases "$work/cases.txt" \
	--expected "$work/expected.txt" \
	--count "$count" \
	--seed "$seed"

exec ./build/native/core/zxpoly-cpu-differential "$work/cases.txt" "$work/expected.txt"
