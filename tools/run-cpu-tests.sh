#!/bin/sh
# The whole CPU suite, about eight minutes (ZEXALL and ZEXDOC are most of it).
#
#   tools/run-cpu-tests.sh [output directory]
#
# Needs build/native (meson setup build/native . && meson compile -C build/native)
# and the SingleStep corpus (tools/link-cpu-test-data.sh). Without the corpus
# the singlestep suites say the directory is missing; the rest still runs, and a
# missing suite is not a pass.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"

out=${1:-build/cpu-tests-results}
mkdir -p "$out"

./build/native/cpu/zxpoly-cpu-tests --data cpu/tests/data/Program --report "$out"
