#!/bin/sh
# Put the SingleStep corpus in place.
#
#   tools/link-cpu-test-data.sh <path to EmulatorTestSuites-0.9.4>
#
# The corpus is 1,617 files and 106 MB (MrKWatkins' EmulatorTestSuites, GPL). It
# is too large to keep in this repository, so cpu/tests/data/Instruction/SingleStep
# is git-ignored and this script points it at a checkout: a symbolic link where
# the file system has one, a copy otherwise. The runner reads only
# SingleStep/TestCases.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"

if [ $# -lt 1 ]; then
	echo "usage: $0 <path to EmulatorTestSuites-0.9.4>" >&2
	exit 2
fi

src="$1/src/MrKWatkins.EmulatorTestSuites.Z80/Instruction/SingleStep/TestCases"
dst="cpu/tests/data/Instruction/SingleStep"

if [ ! -d "$src" ]; then
	echo "not found: $src" >&2
	exit 2
fi

if [ -e "$dst/TestCases" ]; then
	echo "already in place: $dst/TestCases"
	exit 0
fi

mkdir -p "$dst"
if ln -s "$(cd "$(dirname "$src")" && pwd)/TestCases" "$dst/TestCases" 2>/dev/null; then
	echo "linked $dst/TestCases"
else
	cp -R "$src" "$dst/TestCases"
	echo "copied $dst/TestCases"
fi
