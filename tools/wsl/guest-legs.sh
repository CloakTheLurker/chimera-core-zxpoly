#!/bin/sh
# guest-legs.sh - the host driver run-wbx: build it, and run it.
#
#   guest-legs.sh --build-only
#   guest-legs.sh [frames] [run-wbx arguments...]     (try --game FILE)
#
# Runs on Linux, and inside WSL from a Windows checkout. The host library is
# miniBox's own (libminiboxhost.a), built from the same tree as the guest
# toolchain.
set -eu
. "$(dirname "$0")/env.sh"
GUEST_DIR="$WIN_CORE/build/guest"
mkdir -p "$GUEST_DIR"
MB_HOST_INC="$MB_SRC/source/host"
MB_HOST_LIB="$MB_BUILD/source/host"

if [ "${1:-}" = "--build-only" ]; then
  FRAMES=""
  shift || true
else
  FRAMES=${1:-300}
  shift || true
fi

if [ ! -f "$MB_HOST_LIB/libminiboxhost.a" ]; then
  echo "guest-legs: miniBox host library missing; building it" >&2
  [ -f "$MB_BUILD/build.ninja" ] || $MESON setup "$MB_BUILD" "$MB_SRC" -Dguest_cpp=true >&2
  $NINJA -C "$MB_BUILD" source/host/libminiboxhost.a >&2
fi

gcc -O2 -I"$MB_HOST_INC" -I"$WIN_CORE/waterbox" \
  "$WIN_CORE/waterbox/run-wbx.c" -o "$GUEST_DIR/run-wbx" \
  -L"$MB_HOST_LIB" -lminiboxhost "-Wl,-rpath,$MB_HOST_LIB"

[ -n "$FRAMES" ] || { echo "guest-legs: $GUEST_DIR/run-wbx built"; exit 0; }

# shellcheck disable=SC2086
"$GUEST_DIR/run-wbx" --frames "$FRAMES" "$@" "$GUEST_DIR/core.wbx"
