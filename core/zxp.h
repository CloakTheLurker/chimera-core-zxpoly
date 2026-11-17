/* core/zxp.h - the .zxp snapshot: the platform's own save format.
 *
 * The layout is the reference's ZXPParser (its .jbbp script under
 * src/jbbp/snapshots/zxp, read by ZxEmlSnapshotFormat), and the files the six
 * editions ship are read with it:
 *
 *   u32 be magic (0xC0BA0100), u32 be flags
 *   u8 port3D00, u8 portFE
 *   u8 ports[5] for each of the four CPUs (7FFD then registers 0..3)
 *   u16 be af, af', bc, bc', de, de', hl, hl', ix, iy, ir: four of each
 *   u8 im[4], then iff[4] and iff2[4] as one byte each
 *   u16 be pc[4], u16 be sp[4]
 *   for each CPU: u8 count, then count x (u8 heap page index + 16K of data)
 *
 * The pages are the module's heap pages (index * 16K from its heap), and a
 * game stores only the pages its screen and code use, so the rest of the 512K
 * is whatever the machine's RAM fill left there.
 */
#pragma once

#include "zxpoly.h"

namespace zxpoly
{

struct ZxpCpu
{
	u16 af = 0;
	u16 af_alt = 0;
	u16 bc = 0;
	u16 bc_alt = 0;
	u16 de = 0;
	u16 de_alt = 0;
	u16 hl = 0;
	u16 hl_alt = 0;
	u16 ix = 0;
	u16 iy = 0;
	u16 ir = 0;   // I in the high byte, R in the low
	u16 pc = 0;
	u16 sp = 0;
	u8 im = 0;
	bool iff1 = false;
	bool iff2 = false;
	u8 ports[5] = {};   // 7FFD, register 0, 1, 2, 3
	u8 page_count = 0;
	u8 page_index[8] = {};
	const u8* page_data[8] = {};
};

struct ZxpSnapshot
{
	u8 port3d00 = 0;
	u8 portfe = 0;
	ZxpCpu cpu[kModuleCount];
};

/** Parses a snapshot. Returns false when the bytes are not one, and leaves the
 * output's page pointers into the caller's buffer. */
bool ParseZxp(const u8* data, int size, ZxpSnapshot& out);

} // namespace zxpoly
