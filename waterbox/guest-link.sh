#!/bin/sh
# guest-link.sh - link core.wbx on Linux (natively on a Linux host, inside WSL
# from a Windows checkout).
#
# Usage: guest-link.sh <core-root> <minibox-dir> <out-dir>   (all Linux paths)
#
# The guest toolchain (musl-gcc + emulibc + the guest libstdc++) and the frozen
# flag sets come from miniBox's source/guest/meson.build; the link recipe is
# miniBox's own tests/cpp one (the order is load-bearing). MB_SRC_DIR and
# MB_BUILD_DIR override where miniBox's source and build are: under WSL they
# live in a space-free mirror ($HOME/mb) because musl's and libstdc++'s
# configure cannot handle the space in this workspace's path.
set -eu
CORE="$1"; MINIBOX="$2"; OUT="$3"

stamp() { date "+guest-link: [%H:%M:%S] $1"; }
stamp "start"

MB_SRC="${MB_SRC_DIR:-$MINIBOX}"
MB_BUILD="${MB_BUILD_DIR:-$MINIBOX/build/meson-cpp}"
SYSROOT="$MB_BUILD/guest-sysroot"
MUSL_GCC="$MB_BUILD/musl-gcc"
EMULIBC_OBJ="$MB_BUILD/source/guest/emulibc.c.o"
CXXGLUE_OBJ="$MB_BUILD/source/guest/cxxglue.c.o"
LINKSCRIPT="$MB_SRC/source/guest/linkscript.T"

MESON_BIN="${MESON:-meson}"
NINJA_BIN="${NINJA:-ninja}"
if [ ! -f "$MB_BUILD/build.ninja" ]; then
  $MESON_BIN setup "$MB_BUILD" "$MB_SRC" -Dguest_cpp=true
fi
stamp "toolchain check"
$NINJA_BIN -C "$MB_BUILD" musl-gcc source/guest/emulibc.c.o source/guest/cxxglue.c.o libstdcxx-installed.stamp
for f in "$MUSL_GCC" "$EMULIBC_OBJ" "$CXXGLUE_OBJ" "$LINKSCRIPT"; do
  if [ ! -f "$f" ]; then echo "guest-link: missing $f after toolchain build" >&2; exit 1; fi
done

command -v g++ readelf objdump >/dev/null || { echo "guest-link: need g++ readelf objdump on PATH" >&2; exit 1; }
if [ ! -f "$SYSROOT/lib/libstdc++.a" ]; then echo "guest-link: no guest libstdc++ - configure miniBox with -Dguest_cpp=true" >&2; exit 1; fi
GCC_VER=$(g++ -dumpfullversion)
GXX_INC="$SYSROOT/include/c++/$GCC_VER"
if [ ! -d "$GXX_INC" ]; then echo "guest-link: no $GXX_INC (host g++ $GCC_VER != toolchain compiler?)" >&2; exit 1; fi

# Frozen guest flags (miniBox source/guest/meson.build: waterbox_guest_cflags).
GCFLAGS="-fvisibility=hidden -I$MB_SRC/extern/emulibc -I$MB_SRC/source/guest/include -I$MB_SRC/extern/jsmn -Wall -mcmodel=large -mno-red-zone -mstack-protector-guard=global -fno-stack-protector -fno-pic -fno-pie -fcf-protection=none -O2 -DNDEBUG"
# No thread-local storage: a TLS write with no thread pointer lands wherever
# %fs points. check-wbx.sh enforces this on the linked image.
GCFLAGS="$GCFLAGS -Dthread_local= -D_Thread_local= -D__thread="
SPECS="$SYSROOT/lib/musl-gcc.specs"
GCXXFLAGS="$GCFLAGS -specs $SPECS -I$GXX_INC -I$GXX_INC/x86_64-linux-musl -fno-exceptions -fno-rtti"
# Load-bearing link order: -lstdc++ -lgcc -lgcc_eh -lc, libc LAST; --no-relax for
# large-model GOTPCREL; -u pthread_* to force weak libgcc_eh references.
GLDFLAGS="-static -no-pie -Wl,--eh-frame-hdr,-O2,--no-relax -T $LINKSCRIPT -Wl,-u,pthread_once -Wl,-u,pthread_cond_wait -Wl,-u,pthread_cond_broadcast -Wl,-u,pthread_key_create"
GLIBS="-L$SYSROOT/lib -lstdc++ -lgcc -lgcc_eh -lc"

mkdir -p "$OUT/obj"
stamp "compiling"
n=0
compile() {
  n=$((n+1))
  # shellcheck disable=SC2086
  g++ -std=c++17 -DWBX_GUEST -D_POSIX $GCXXFLAGS -I"$CORE" -I"$CORE/waterbox" -c "$1" -o "$OUT/obj/g$n.o"
}
for f in \
  "$CORE/cpu/z80/z80.cpp" \
  "$CORE/cpu/z80/z80_opcodes.cpp" \
  "$CORE/cpu/z80/z80_op_tables.cpp" \
  "$CORE/cpu/devices/device.cpp" \
  "$CORE/core/cpu.cpp" \
  "$CORE/core/board.cpp" \
  "$CORE/core/debug.cpp" \
  "$CORE/core/device_layer.cpp" \
  "$CORE/core/sound.cpp" \
  "$CORE/core/trdos.cpp" \
  "$CORE/core/video.cpp" \
  "$CORE/core/zxp.cpp" \
  "$CORE/core/rom/zxpolytest_rom.cpp" \
  "$CORE/waterbox/machine.cpp" \
  "$CORE/waterbox/guest-syscalls.cpp" \
  "$CORE/waterbox/wbx-entry.cpp"
do
  compile "$f"
done

stamp "linking"
# shellcheck disable=SC2086
g++ $GCXXFLAGS $GLDFLAGS -o "$OUT/core.wbx" "$OUT/obj/"g*.o "$CXXGLUE_OBJ" "$EMULIBC_OBJ" $GLIBS
stamp "hygiene"
sh "$MB_SRC/source/guest/check-wbx.sh" "$OUT/core.wbx"
stamp "done"
ls -la "$OUT/core.wbx"
