#!/bin/sh
# run-trd-to-zxp.sh - turn an edition's TR-DOS disk into a .zxp snapshot.
#
#   tools/trd-to-zxp/run-trd-to-zxp.sh <disk.trd> [out.zxp]
#
# The disk's loader and its four per-CPU files are read here and the machine
# they leave behind is written as a .zxp, without a TR-DOS run. See
# tools/trd-to-zxp/TrdToZxp.java and docs/PLAN.md.
#
# Needs a JDK 22 or newer (the reference's classes are class-file version 66)
# and the reference's jar, bin/zxpoly-emul-2.4.1.jar (upstream's release; see
# extern/zxpoly.pin). Set JAVA_HOME or JAVA to the newer JDK if the default on
# PATH is older.
set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root"
trd=${1:?usage: tools/trd-to-zxp/run-trd-to-zxp.sh <disk.trd> [out.zxp]}
out=${2:-${trd%.trd}.zxp}
jar=${ZXPOLY_JAR:-bin/zxpoly-emul-2.4.1.jar}
classes=build/trd-to-zxp
java=${JAVA:-java}
javac=${JAVAC:-javac}

if [ ! -f "$jar" ]; then
  echo "run-trd-to-zxp: no reference jar at $jar" >&2
  echo "  it is the JAR from https://github.com/raydac/zxpoly/releases/tag/2.4.1" >&2
  exit 2
fi

mkdir -p "$classes"
"$javac" -cp "$jar" -d "$classes" tools/trd-to-zxp/TrdToZxp.java
"$java" -cp "$jar${PATH_SEPARATOR:-:}$classes" TrdToZxp --trd "$trd" --out "$out"
