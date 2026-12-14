// Vast scenario: munt, start, vol gas. Zet de meting in een echte race (in MAME met
// screenshots gecontroleerd). Het dual-port RAM neemt de plaats in van het I/O-board.
#pragma once
#include "machine.h"

static inline void autoplay(Machine &m, u32 gas_from = 720)
{
	const u32 f = m.frame;
	const bool coin = f >= 600 && f < 615;
	const bool start = (f >= 700 && f < 715) || (f >= 900 && f < 915);
	m.dpram[0] = 0x80;                       // stuur in het midden
	m.dpram[1] = f >= gas_from ? 0xf0 : 0x01;     // gas
	m.dpram[2] = 0x01;                       // rem
	m.dpram[8] = 0xff & ~(coin ? 0x01 : 0) & ~(start ? 0x10 : 0);
}
