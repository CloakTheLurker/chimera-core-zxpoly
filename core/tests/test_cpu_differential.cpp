/* core/tests/test_cpu_differential.cpp - the ported CPU against the reference.
 *
 * tools/cpu-oracle writes two files: cases.txt (a starting state and a program
 * for each case) and expected.txt (what the Java ZX-Poly Z80 left behind). This
 * runs the same cases through the C++ CPU and compares every register, R, IM,
 * the interrupt flags, the total and per-step T-states, and a hash of memory.
 *
 * Usage: zxpoly-cpu-differential <cases.txt> <expected.txt>
 * tools/run-cpu-differential.sh generates the files and runs it.
 */

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "../cpu.h"

using namespace zxpoly;

namespace
{

class FlatMemory final : public eMemory
{
public:
	u8 mem[0x10000];

	FlatMemory()
	{
		std::memset(mem, 0, sizeof mem);
		memory = mem;
		for(int bank = 0; bank < BANKS_AMOUNT; ++bank)
		{
			bank_read[bank] = mem + bank * PAGE_SIZE;
			bank_write[bank] = mem + bank * PAGE_SIZE;
		}
	}
};

class IdlePort final : public eDevice
{
public:
	static eDeviceId Id() { return D_KEYBOARD; }
	dword IoNeed() const override { return ION_READ | ION_WRITE; }
	bool IoRead(word) const override { return true; }
	bool IoWrite(word) const override { return true; }
	void IoRead(word, byte* v, int) override { *v = 0xFF; }
	void IoWrite(word, byte, int) override {}
};

u64 Fnv1a64(const u8* data, size_t size)
{
	u64 h = 0xCBF29CE484222325ull;
	for(size_t i = 0; i < size; ++i)
	{
		h ^= data[i];
		h *= 0x100000001B3ull;
	}
	return h;
}

struct Case
{
	int id;
	unsigned af, bc, de, hl, ix, iy, sp, pc, afx, bcx, dex, hlx;
	unsigned i, r, im, iff1, iff2, programAt;
	std::vector<u8> program;
	int steps;
	bool trace = false;
};

struct Expected
{
	unsigned af, bc, de, hl, ix, iy, sp, pc, afx, bcx, dex, hlx;
	unsigned i, r, im, iff1, iff2, haltedAt;
	long long total;
	u64 memoryHash;
	u64 timingHash;
	unsigned comparable;
};

bool ReadUnsigned(std::istream& in, unsigned& v)
{
	std::string token;
	if(!(in >> token)) return false;
	v = static_cast<unsigned>(std::strtoul(token.c_str(), nullptr, 16));
	return true;
}

int g_failures = 0;

void Report(int id, const char* what, unsigned long long got, unsigned long long want)
{
	std::printf("FAIL case %d: %s is %llu, reference %llu\n", id, what, got, want);
	++g_failures;
}

void Compare(int id, const char* what, unsigned got, unsigned want)
{
	if(got != want) Report(id, what, got, want);
}

} // namespace

int main(int argc, char** argv)
{
	if(argc < 3)
	{
		std::printf("usage: %s <cases.txt> <expected.txt> [--trace <case>]\n", argv[0]);
		return 2;
	}
	int traceCase = -1;
	if(argc >= 5 && std::strcmp(argv[3], "--trace") == 0) traceCase = std::atoi(argv[4]);

	std::ifstream casesFile(argv[1]);
	std::ifstream expectedFile(argv[2]);
	if(!casesFile || !expectedFile)
	{
		std::printf("cannot open the comparison files\n");
		return 2;
	}

	int compared = 0;
	int skipped = 0;
	std::string line;
	while(std::getline(casesFile, line))
	{
		if(line.empty()) continue;
		std::istringstream in(line);
		Case c{};
		std::string idToken, program;
		if(!(in >> idToken)) continue;
		c.id = std::atoi(idToken.c_str());
		unsigned values[12] = {};
		for(unsigned& v : values)
		{
			std::string token;
			if(!(in >> token)) break;
			v = static_cast<unsigned>(std::strtoul(token.c_str(), nullptr, 16));
		}
		c.af = values[0]; c.bc = values[1]; c.de = values[2]; c.hl = values[3];
		c.ix = values[4]; c.iy = values[5]; c.sp = values[6]; c.pc = values[7];
		c.afx = values[8]; c.bcx = values[9]; c.dex = values[10]; c.hlx = values[11];
		{
			std::string iToken, rToken;
			if(!(in >> iToken >> rToken)) continue;
			c.i = static_cast<unsigned>(std::strtoul(iToken.c_str(), nullptr, 16));
			c.r = static_cast<unsigned>(std::strtoul(rToken.c_str(), nullptr, 16));
		}
		if(!(in >> c.im >> c.iff1 >> c.iff2 >> c.programAt >> program >> c.steps)) continue;

		c.program.resize(program.size() / 2);
		for(size_t k = 0; k < c.program.size(); ++k)
		{
			c.program[k] = static_cast<u8>(std::strtoul(program.substr(k * 2, 2).c_str(), nullptr, 16));
		}

		// The expected line for the same case id.
		Expected e{};
		{
			std::string expectedLine;
			bool found = false;
			while(std::getline(expectedFile, expectedLine))
			{
				if(expectedLine.empty()) continue;
				std::istringstream expectedStream(expectedLine);
				int wantId = -1;
				expectedStream >> wantId;
				if(wantId != c.id) continue;
				expectedStream >> std::hex;
				expectedStream >> e.af >> e.bc >> e.de >> e.hl >> e.ix >> e.iy >> e.sp >> e.pc
					>> e.afx >> e.bcx >> e.dex >> e.hlx >> e.i >> e.r;
				expectedStream >> std::dec >> e.im >> e.iff1 >> e.iff2 >> e.haltedAt >> e.total;
				expectedStream >> std::hex >> e.memoryHash >> e.timingHash >> std::dec >> e.comparable;
				found = true;
				break;
			}
			if(!found)
			{
				std::printf("FAIL case %d: no reference line\n", c.id);
				++g_failures;
				continue;
			}
		}

		if(!e.comparable)
		{
			// The program wrote a prefix or a HALT into its own stream; see
			// CpuOracle.comparable for why that case cannot be compared.
			++skipped;
			continue;
		}

		FlatMemory memory;
		for(size_t k = 0; k < c.program.size(); ++k)
		{
			memory.mem[(c.programAt + k) & 0xFFFF] = c.program[k];
		}

		eDevices devices;
		devices.Add(new eRom(&memory));
		devices.Add(new eUla(&memory));
		devices.Add(new IdlePort());
		devices.Init();

		Cpu cpu(&memory, &devices, 0);
		cpu.SetAF(static_cast<u16>(c.af));
		cpu.SetBC(static_cast<u16>(c.bc));
		cpu.SetDE(static_cast<u16>(c.de));
		cpu.SetHL(static_cast<u16>(c.hl));
		cpu.SetIX(static_cast<u16>(c.ix));
		cpu.SetIY(static_cast<u16>(c.iy));
		cpu.SetSP(static_cast<u16>(c.sp));
		cpu.SetPC(static_cast<u16>(c.pc));
		cpu.SetAFShadow(static_cast<u16>(c.afx));
		cpu.SetBCShadow(static_cast<u16>(c.bcx));
		cpu.SetDEShadow(static_cast<u16>(c.dex));
		cpu.SetHLShadow(static_cast<u16>(c.hlx));
		cpu.SetI(static_cast<u8>(c.i));
		cpu.SetR(static_cast<u8>(c.r));
		cpu.SetIM(static_cast<u8>(c.im));
		cpu.SetIFF1(c.iff1 != 0);
		cpu.SetIFF2(c.iff2 != 0);

		long long total = 0;
		u64 timingHash = 0xCBF29CE484222325ull;
		unsigned haltedAt = 0;
		const bool trace = c.id == traceCase;
		for(int step = 0; step < c.steps; ++step)
		{
			const u16 pcBefore = cpu.PC();
			const u8 opBefore = memory.mem[pcBefore];
			const int spent = cpu.StepOnce(Cpu::Signals{});
			total += spent;
			timingHash ^= static_cast<u64>(spent);
			timingHash *= 0x100000001B3ull;
			if(trace)
			{
				std::printf("TRACE %d %d %04X %02X %04X %d\n", c.id, step, pcBefore, opBefore, cpu.AF(), spent);
			}
			if(cpu.Halted())
			{
				haltedAt = static_cast<unsigned>(step + 1);
				break;
			}
		}

		++compared;
		Compare(c.id, "AF", cpu.AF(), e.af);
		Compare(c.id, "BC", cpu.BC(), e.bc);
		Compare(c.id, "DE", cpu.DE(), e.de);
		Compare(c.id, "HL", cpu.HL(), e.hl);
		Compare(c.id, "IX", cpu.IX(), e.ix);
		Compare(c.id, "IY", cpu.IY(), e.iy);
		Compare(c.id, "SP", cpu.SP(), e.sp);
		Compare(c.id, "PC", cpu.PC(), e.pc);
		Compare(c.id, "AF'", cpu.AFShadow(), e.afx);
		Compare(c.id, "BC'", cpu.BCShadow(), e.bcx);
		Compare(c.id, "DE'", cpu.DEShadow(), e.dex);
		Compare(c.id, "HL'", cpu.HLShadow(), e.hlx);
		Compare(c.id, "I", cpu.I(), e.i);
		Compare(c.id, "R", cpu.R(), e.r);
		Compare(c.id, "IM", cpu.IM(), e.im);
		Compare(c.id, "IFF1", cpu.IFF1() ? 1 : 0, e.iff1);
		Compare(c.id, "IFF2", cpu.IFF2() ? 1 : 0, e.iff2);
		Compare(c.id, "halted at", haltedAt, e.haltedAt);
		if(total != e.total) Report(c.id, "total T-states", static_cast<u64>(total), static_cast<u64>(e.total));
		const u64 memoryHash = Fnv1a64(memory.mem, sizeof memory.mem);
		if(memoryHash != e.memoryHash) Report(c.id, "memory hash", memoryHash, e.memoryHash);
		if(timingHash != e.timingHash) Report(c.id, "per-step T-states", timingHash, e.timingHash);
	}

	if(g_failures == 0)
	{
		std::printf("cpu differential: %d cases, every state equal to the reference (%d not comparable)\n",
			compared, skipped);
		return 0;
	}
	std::printf("cpu differential: %d cases compared, %d differences (%d not comparable)\n",
		compared, g_failures, skipped);
	return 1;
}
