#!/bin/sh
# build-package.sh - the one command: build, test, and assemble the package.
#
#   ./waterbox/build-package.sh -r <chimera>
#
# Builds the native harness, the guest (core.wbx) and the host driver, runs the
# gate, stamps version/versionDate into the packaged waterbox.config (the commit,
# and the date of that commit in UTC - never the build date, which would make one
# commit two packages), lays out licenses/ and languages/, and zips
# dist/zxpoly-<version>.chimeraCore.
#
# Runs on Linux, or inside WSL from a Windows checkout (docs/BUILDING.md).
set -eu
HERE=$(dirname "$0")
ROOT=$(cd "$HERE/.." && pwd -P)
CHIMERA=""
while [ $# -gt 0 ]; do
  case "$1" in -r|--chimera) CHIMERA="$2"; shift 2;; *) echo "usage: $0 -r <chimera>" >&2; exit 1;; esac
done
if [ -z "$CHIMERA" ]; then echo "build-package: missing -r <chimera>" >&2; exit 1; fi
if [ ! -d "$CHIMERA/extern/chimera-common-minibox" ]; then
  echo "build-package: $CHIMERA/extern/chimera-common-minibox missing (recursive checkout?)" >&2
  exit 1
fi
CHIMERA=$(cd "$CHIMERA" && pwd -P)
export MINIBOX_DIR="$CHIMERA/extern/chimera-common-minibox"

sh "$ROOT/tools/wsl/build-all.sh"

COMMIT=${CORE_VERSION:-$(git -C "$ROOT" rev-parse HEAD 2>/dev/null || true)}
[ -n "$COMMIT" ] || COMMIT="+local"
if [ -n "$(git -C "$ROOT" status --porcelain --untracked-files=normal 2>/dev/null || true)" ]; then
  case "$COMMIT" in *-dirty) ;; *) COMMIT="$COMMIT-dirty" ;; esac
fi
WHEN=$(git -C "$ROOT" log -1 --format=%cI 2>/dev/null || true)
[ -n "$WHEN" ] || WHEN="unknown"

DIST="$ROOT/dist"
rm -rf "$DIST"
mkdir -p "$DIST"
cp "$HERE/waterbox.config" "$DIST/waterbox.config"
cp "$HERE/file_slots.json" "$DIST/file_slots.json"
cp "$HERE/default_keybinds.json" "$DIST/default_keybinds.json"
cp -r "$HERE/languages" "$DIST/languages"
cp "$ROOT/build/guest/core.wbx" "$DIST/core.wbx"

python3 - "$DIST/waterbox.config" "$COMMIT" "$WHEN" <<'PY'
import json, sys
path, commit, when = sys.argv[1], sys.argv[2], sys.argv[3]
with open(path) as f:
    cfg = json.load(f)
cfg["version"] = commit
cfg["versionDate"] = when
with open(path, "w") as f:
    json.dump(cfg, f, indent=2)
    f.write("\n")
print(f"build-package: stamped version={commit} versionDate={when} (commit UTC, not build time)")
PY

python3 "$MINIBOX_DIR/source/guest/package-licenses.py" "$ROOT" "$DIST"

(cd "$DIST" && python3 - "$COMMIT" <<'PY'
import json, os, sys, zipfile
commit = sys.argv[1]
files = ["waterbox.config", "core.wbx", "file_slots.json", "default_keybinds.json"]
for folder in ("licenses", "languages"):
    for dirpath, _dirs, names in os.walk(folder):
        for n in names:
            files.append(os.path.join(dirpath, n))
name = f"zxpoly-{commit}.chimeraCore"
with zipfile.ZipFile(name, "w", zipfile.ZIP_DEFLATED) as z:
    for f in files:
        z.write(f)
print(f"build-package: dist/{name} assembled ({len(files)} files)")
PY
)
echo "build-package: done."
