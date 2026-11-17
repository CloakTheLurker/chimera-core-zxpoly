/* core/rom/zxpolytest_rom.h - the platform's built-in ROM, compiled in.
 *
 * ZX-Poly's emulator carries its own ROM image (zxpolytest.prom, 13,467 bytes,
 * GPL-3.0, from the reference's jar). The platform's adapted games were made
 * against it, so it is the machine's ROM and is built in: nothing has to be
 * supplied to boot. core/rom/README.md says where it comes from and how the
 * array is regenerated.
 */
#pragma once

namespace zxpoly
{

extern const unsigned char kZxPolyTestRom[];
extern const unsigned int kZxPolyTestRomSize;

} // namespace zxpoly
