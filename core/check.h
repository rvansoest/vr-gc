// Controlesom van de toestand, gelijk op little- en big-endian als beide goed rekenen.
#pragma once
#include "machine.h"

static inline u32 state_checksum(const Machine &m)
{
	u32 h = 2166136261u;
	auto bytes = [&h](const u8 *p, size_t n) { while (n--) h = (h ^ *p++) * 16777619u; };
	bytes(m.ram_a.data(), m.ram_a.size());
	bytes(m.ram_b.data(), m.ram_b.size());
	bytes(m.disp.data(), m.disp.size());
	for (u32 v : m.m_copro_ram_data) { const u8 b[4] = {u8(v), u8(v >> 8), u8(v >> 16), u8(v >> 24)}; bytes(b, 4); }
	for (int i = 0; i < 33; i++) { const u32 v = m.cpu.reg(i); const u8 b[4] = {u8(v), u8(v >> 8), u8(v >> 16), u8(v >> 24)}; bytes(b, 4); }
	return h;
}
