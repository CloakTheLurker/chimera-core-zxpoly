# core/rom/ - the platform's ROM

`zxpolytest.prom` is ZX-Poly's own ROM image: 13,467 bytes, GPL-3.0, taken from
the reference's jar (`extern/zxpoly/.../resources/com/igormaznitsa/zxpoly/rom/`,
sha1 `3618AAD1D94CD919598215734E25EB979774EB12`). The platform's adapted games
were made against it, so it is the machine's ROM and is compiled in: the core
boots with nothing supplied.

`zxpolytest_rom.cpp` is the same bytes as a C array, so the guest needs no
filesystem. Regenerate it after replacing the `.prom`:

    python3 tools/gen-rom.py

The reference pads the image to 16K and mirrors it over the 0x0000-0x3FFF
window (`RomData` masks the address with 0x3FFF); `Board::LoadRom` pads with
zeros, and the ROM bank is the same 16K page in both halves.
