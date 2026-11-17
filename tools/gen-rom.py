#!/usr/bin/env python3
"""Regenerate core/rom/zxpolytest_rom.cpp from core/rom/zxpolytest.prom.

    python3 tools/gen-rom.py

The ROM travels as a C array so the guest build needs no filesystem for it.
"""
import pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = ROOT / "core" / "rom" / "zxpolytest.prom"
TARGET = ROOT / "core" / "rom" / "zxpolytest_rom.cpp"


def main() -> None:
    data = SOURCE.read_bytes()
    lines = [
        "/* core/rom/zxpolytest_rom.cpp - generated from zxpolytest.prom; do not edit.",
        " * See core/rom/README.md. */",
        "",
        '#include "zxpolytest_rom.h"',
        "",
        "namespace zxpoly",
        "{",
        "",
        f"const unsigned int kZxPolyTestRomSize = {len(data)};",
        "",
        "const unsigned char kZxPolyTestRom[] = {",
    ]
    for at in range(0, len(data), 16):
        chunk = data[at:at + 16]
        lines.append("\t" + " ".join(f"0x{byte:02X}," for byte in chunk))
    lines += ["};", "", "} // namespace zxpoly", ""]
    TARGET.write_text("\n".join(lines), encoding="utf-8", newline="\n")
    print(f"gen-rom: {SOURCE.name} -> {TARGET.relative_to(ROOT)} ({len(data)} bytes)")


if __name__ == "__main__":
    main()
