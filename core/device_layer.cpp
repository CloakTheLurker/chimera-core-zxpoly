/* core/device_layer.cpp - the base classes the vendored Z80 expects.
 *
 * The Z80 in cpu/ was written for UnrealSpeccyP and reaches the machine through
 * eMemory, eRom and eUla. ZX-Poly provides its own memory and ROM, and has no
 * TR-DOS, so what is left is the small set of base-class functions the test
 * harness also stands in with (cpu/tests/shim/device_shim.cpp). The ULA here
 * draws nothing yet: the picture is milestone 3, and eZ80 only asks it to
 * notice a write's T-state.
 */
#include <climits>

#include "../cpu/std.h"
#include "../cpu/devices/memory.h"
#include "../cpu/devices/ula.h"

// ---- eMemory: the bank tables are owned and filled by ModuleMemory.

eMemory::eMemory() : memory(NULL)
{
	for(int i = 0; i < BANKS_AMOUNT; ++i)
	{
		bank_read[i] = NULL;
		bank_write[i] = NULL;
	}
}

eMemory::~eMemory() {}

void eMemory::SetPage(int, int) {}
int eMemory::Page(int) { return 0; }

// ---- eRom: paging and the TR-DOS M1 hook have no place in ZX-Poly mode.

void eRom::Init() {}
void eRom::Reset() {}
bool eRom::IoWrite(word) const { return false; }
void eRom::IoWrite(word, byte, int) {}

// ---- eUla: no screen yet.

eUla::eUla(eMemory* m)
	: memory(m), line_tacts(0), paper_start(0), border_color(0), first_screen(false)
	, base(NULL), screen(NULL), colortab(NULL), timing(NULL), prev_t(INT_MAX)
	, frame(0), mode_48k(false)
{
}

eUla::~eUla() {}
void eUla::Init() {}
void eUla::Reset() {}
void eUla::FrameUpdate() {}
bool eUla::IoRead(word) const { return false; }
bool eUla::IoWrite(word) const { return false; }
void eUla::IoRead(word, byte*, int) {}
void eUla::IoWrite(word, byte, int) {}
void eUla::UpdateRay(int) {}
