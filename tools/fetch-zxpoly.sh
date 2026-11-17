#!/bin/sh
# Fetch the reference tree: ZX-Poly 2.4.1, the emulator this core is a port of.
#
#   tools/fetch-zxpoly.sh [destination]
#
# It is not built and not edited: it is the specification for the machine and
# the emulator the port is compared with (tools/run-cpu-differential.sh). It is
# ignored by git because upstream carries adapted commercial game data that this
# repository must not contain. extern/zxpoly.pin records the tag and commit.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"

dest=${1:-extern/zxpoly}
tag=2.4.1
commit=5de605b26712004732e4a93d3083d8c2dc7cc91a

if [ -d "$dest/.git" ]; then
	echo "already fetched: $dest"
	exit 0
fi

if [ -e "$dest" ]; then
	echo "$dest exists and is not a git checkout" >&2
	exit 2
fi

git clone --depth 1 --branch "$tag" https://github.com/raydac/zxpoly "$dest"
have=$(git -C "$dest" rev-parse HEAD)
if [ "$have" != "$commit" ]; then
	echo "warning: $tag is $have, not the recorded $commit" >&2
fi
