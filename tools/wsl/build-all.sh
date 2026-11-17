#!/bin/sh
# build-all.sh - everything the gate needs, in order, from one command.
#
#   tools/wsl/build-all.sh
#
# Linux or WSL. On WSL the miniBox source and build are moved to $HOME/mb (a
# space-free path musl's configure needs) and the guest toolchain is built if
# it is not there yet; on Linux the checkout beside the core is used as it is.
set -eu
. "$(dirname "$0")/env.sh"

if [ ! -f "$MB_BUILD/guest-sysroot/lib/libstdc++.a" ] || [ ! -f "$MB_BUILD/musl-gcc" ]; then
  echo "build-all: the guest toolchain is not built yet; building it (first time: several minutes)"
  sh "$(dirname "$0")/mb-sync.sh"
  sh "$(dirname "$0")/mb-stage1.sh"
  sh "$(dirname "$0")/fetch-gcc.sh"
  sh "$(dirname "$0")/mb-stage2.sh"
fi

export MB_SRC_DIR="$MB_SRC"
export MB_BUILD_DIR="$MB_BUILD"

sh "$WIN_CORE/waterbox/build-native.sh"
sh "$WIN_CORE/waterbox/guest-link.sh" "$WIN_CORE" "$MINIBOX" "$WIN_CORE/build/guest"
sh "$WIN_CORE/tools/wsl/guest-legs.sh" --build-only
sh "$WIN_CORE/waterbox/run-gate.sh"
