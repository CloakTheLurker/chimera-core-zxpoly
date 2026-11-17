/* core/zxp.cpp - see zxp.h. */

#include "zxp.h"

namespace zxpoly
{

namespace
{

constexpr std::uint32_t kZxpMagic = 0xC0BA0100u;

bool ReadU8(const u8* data, int size, int& offset, u8& value)
{
	if(offset < 0 || offset + 1 > size) return false;
	value = data[offset++];
	return true;
}

bool ReadU16(const u8* data, int size, int& offset, u16& value)
{
	if(offset < 0 || offset + 2 > size) return false;
	value = static_cast<u16>((static_cast<u16>(data[offset]) << 8) | data[offset + 1]);
	offset += 2;
	return true;
}

bool ReadU16Array(const u8* data, int size, int& offset, u16* values)
{
	for(int i = 0; i < kModuleCount; ++i)
	{
		if(!ReadU16(data, size, offset, values[i])) return false;
	}
	return true;
}

bool ReadU8Array(const u8* data, int size, int& offset, u8* values)
{
	for(int i = 0; i < kModuleCount; ++i)
	{
		if(!ReadU8(data, size, offset, values[i])) return false;
	}
	return true;
}

} // namespace

bool ParseZxp(const u8* data, int size, ZxpSnapshot& out)
{
	if(data == nullptr || size < 10) return false;
	const std::uint32_t magic = (static_cast<std::uint32_t>(data[0]) << 24)
		| (static_cast<std::uint32_t>(data[1]) << 16)
		| (static_cast<std::uint32_t>(data[2]) << 8) | data[3];
	if(magic != kZxpMagic) return false;

	int offset = 8;  // magic and flags
	if(!ReadU8(data, size, offset, out.port3d00)) return false;
	if(!ReadU8(data, size, offset, out.portfe)) return false;

	for(auto& cpu : out.cpu)
	{
		for(auto& port : cpu.ports)
		{
			if(!ReadU8(data, size, offset, port)) return false;
		}
	}

	u16 af[kModuleCount], af_alt[kModuleCount], bc[kModuleCount], bc_alt[kModuleCount];
	u16 de[kModuleCount], de_alt[kModuleCount], hl[kModuleCount], hl_alt[kModuleCount];
	u16 ix[kModuleCount], iy[kModuleCount], ir[kModuleCount], pc[kModuleCount], sp[kModuleCount];
	u8 im[kModuleCount], iff[kModuleCount], iff2[kModuleCount];

	if(!ReadU16Array(data, size, offset, af)) return false;
	if(!ReadU16Array(data, size, offset, af_alt)) return false;
	if(!ReadU16Array(data, size, offset, bc)) return false;
	if(!ReadU16Array(data, size, offset, bc_alt)) return false;
	if(!ReadU16Array(data, size, offset, de)) return false;
	if(!ReadU16Array(data, size, offset, de_alt)) return false;
	if(!ReadU16Array(data, size, offset, hl)) return false;
	if(!ReadU16Array(data, size, offset, hl_alt)) return false;
	if(!ReadU16Array(data, size, offset, ix)) return false;
	if(!ReadU16Array(data, size, offset, iy)) return false;
	if(!ReadU16Array(data, size, offset, ir)) return false;
	if(!ReadU8Array(data, size, offset, im)) return false;
	if(!ReadU8Array(data, size, offset, iff)) return false;
	if(!ReadU8Array(data, size, offset, iff2)) return false;
	if(!ReadU16Array(data, size, offset, pc)) return false;
	if(!ReadU16Array(data, size, offset, sp)) return false;

	for(int c = 0; c < kModuleCount; ++c)
	{
		ZxpCpu& cpu = out.cpu[c];
		cpu.af = af[c];
		cpu.af_alt = af_alt[c];
		cpu.bc = bc[c];
		cpu.bc_alt = bc_alt[c];
		cpu.de = de[c];
		cpu.de_alt = de_alt[c];
		cpu.hl = hl[c];
		cpu.hl_alt = hl_alt[c];
		cpu.ix = ix[c];
		cpu.iy = iy[c];
		cpu.ir = ir[c];
		cpu.pc = pc[c];
		cpu.sp = sp[c];
		cpu.im = im[c];
		cpu.iff1 = iff[c] != 0;
		cpu.iff2 = iff2[c] != 0;
	}

	for(auto& cpu : out.cpu)
	{
		if(!ReadU8(data, size, offset, cpu.page_count)) return false;
		if(cpu.page_count > 8) return false;
		for(int p = 0; p < cpu.page_count; ++p)
		{
			if(!ReadU8(data, size, offset, cpu.page_index[p])) return false;
			if(cpu.page_index[p] > 7) return false;
			if(offset + kPageSize > size) return false;
			cpu.page_data[p] = data + offset;
			offset += kPageSize;
		}
	}
	return true;
}

} // namespace zxpoly
