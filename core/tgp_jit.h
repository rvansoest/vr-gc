// TGP-programma bij het opstarten vertalen naar PowerPC, uit de ROM van de gebruiker (niets uit de ROM
// zit in het programma). Zelfde rekenwijze als core/mame/tgp_parts.inc.
#pragma once
#include <vector>
#include "shim.h"

struct TgpJitLayout {
	// velden van mb86233_device, als afstand tot het begin
	u32 st, a, b, d, p, pc, sp, b0, b1, x0, x1, i0, i1, vsmr, mask, m, r, rpc, c0, c1, sft, gpio0, gpio1, gpio2, gpio3, stall, stalled, icount;
	u32 ram, table;   // adres van het TGP-geheugen en van de sprongtabel
	// hulpfuncties (adressen)
	u32 dread, dwrite, ioread, iowrite, prog, conv, wreg, mant, push, pop, done;
};

// Levert de code en per programma-adres (0..0x800) de plek daarin (in instructies). false: niet te vertalen.
bool tgp_jit_compile(const u32 *rom, const TgpJitLayout &l, std::vector<u32> &code, u32 *labels);
