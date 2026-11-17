#!/bin/sh
# build-guest.sh - core.wbx through the musl guest toolchain.
#
# Requires MINIBOX_DIR (the chimera-common-minibox checkout), passed down from
# build-package.sh -r <chimera>. On Windows the link runs inside WSL; there the
# miniBox source and build must be space-free (this workspace's path has a
# space), which tools/wsl/env.sh arranges: it uses $HOME/mb, a mirror made by
# tools/wsl/mb-sync.sh. On Linux the checkout itself is used.
set -eu
HERE=$(dirname "$0")
ROOT=$(cd "$HERE/.." && pwd -P)

if [ -z "${MINIBOX_DIR:-}" ]; then
  echo "build-guest: MINIBOX_DIR is not set." >&2
  echo "  usage: MINIBOX_DIR=<chimera>/extern/chimera-common-minibox $0" >&2
  exit 1
fi
if [ ! -f "$MINIBOX_DIR/meson.build" ]; then
  echo "build-guest: MINIBOX_DIR=$MINIBOX_DIR does not look like chimera-common-minibox" >&2
  exit 1
fi

OUT="$ROOT/build/guest"
mkdir -p "$OUT"
if [ "$(uname -s)" = "Linux" ]; then
  sh "$HERE/guest-link.sh" "$ROOT" "$MINIBOX_DIR" "$OUT" > "$OUT/guest-build.log" 2>&1
  tail -n 3 "$OUT/guest-build.log"
else
  if ! command -v wsl.exe >/dev/null 2>&1; then
    echo "build-guest: the guest link needs Linux (or WSL with Ubuntu); neither found" >&2
    exit 1
  fi
  # A Windows path becomes a WSL path: /mnt/c/... for C:\...
  WSLROOT=$(cd "$ROOT" && pwd -W | tr '\\' '/' | sed 's|^\([A-Za-z]\):|/mnt/\L\1|')
  MSYS_NO_PATHCONV=1 wsl.exe -d "${WSL_DISTRO:-Ubuntu}" -- sh "$WSLROOT/tools/wsl/guest-build.sh" \
    < /dev/null > "$OUT/guest-build.log" 2>&1
  tail -n 3 "$OUT/guest-build.log"
  # The link writes into the checkout it was given, so the artifact is already
  # at $OUT/core.wbx through the /mnt/c mount.
fi
echo "build-guest: $OUT/core.wbx"
