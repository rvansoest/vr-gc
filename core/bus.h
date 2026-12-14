// Adresruimte van de V60: 24 bits, little-endian, 16-bits bus.
#pragma once
#include "shim.h"

#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
static inline u16 le16(u16 v) { return __builtin_bswap16(v); }
static inline u32 le32(u32 v) { return __builtin_bswap32(v); }
#else
static inline u16 le16(u16 v) { return v; }
static inline u32 le32(u32 v) { return v; }
#endif
static inline u32 load32(const u8 *p) { u32 v; memcpy(&v, p, 4); return le32(v); }
static inline u16 load16(const u8 *p) { u16 v; memcpy(&v, p, 2); return le16(v); }

struct Machine;

struct Bus {
	const u8 *rd[256] = {};   // per 64 KB; nullptr = handler
	u8 *wr[256] = {};
	Machine *m = nullptr;
	bool yield = false;       // de V60 moet stoppen (wachtlus, fout)

	u16 io_read16(u32 a);
	void io_write16(u32 a, u16 data, u16 mask);

	u8 read_byte(u32 a) {
		a &= 0xffffff;
		if (const u8 *p = rd[a >> 16]) return p[a & 0xffff];
		return io_read16(a & ~1) >> ((a & 1) * 8);
	}
	u32 read_dword(u32 a) { return read_dword_unaligned(a); }
	u16 read_word_unaligned(u32 a) {
		a &= 0xffffff;
		const u8 *p = rd[a >> 16];
		if (p && (a & 0xffff) <= 0xfffe) return load16(p + (a & 0xffff));
		if (!p && !(a & 1)) return io_read16(a);
		u16 lo = read_byte(a); return lo | read_byte(a + 1) << 8;
	}
	u32 read_dword_unaligned(u32 a) {
		a &= 0xffffff;
		const u8 *p = rd[a >> 16];
		if (p && (a & 0xffff) <= 0xfffc) return load32(p + (a & 0xffff));
		u32 lo = read_word_unaligned(a); return lo | (u32)read_word_unaligned(a + 2) << 16;
	}
	u64 read_qword_unaligned(u32 a) { u64 lo = read_dword_unaligned(a); return lo | (u64)read_dword_unaligned(a + 4) << 32; }

	void write_byte(u32 a, u8 v) {
		a &= 0xffffff;
		if (u8 *p = wr[a >> 16]) p[a & 0xffff] = v;
		else io_write16(a & ~1, v << ((a & 1) * 8), 0xff << ((a & 1) * 8));
	}
	void write_word_unaligned(u32 a, u16 v) {
		a &= 0xffffff;
		u8 *p = wr[a >> 16];
		if (p && (a & 0xffff) <= 0xfffe) { u16 t = le16(v); memcpy(p + (a & 0xffff), &t, 2); }
		else if (!p && !(a & 1)) io_write16(a, v, 0xffff);
		else { write_byte(a, v); write_byte(a + 1, v >> 8); }
	}
	void write_dword_unaligned(u32 a, u32 v) {
		a &= 0xffffff;
		u8 *p = wr[a >> 16];
		if (p && (a & 0xffff) <= 0xfffc) { u32 t = le32(v); memcpy(p + (a & 0xffff), &t, 4); }
		else { write_word_unaligned(a, v); write_word_unaligned(a + 2, v >> 16); }
	}
	void write_qword_unaligned(u32 a, u64 v) { write_dword_unaligned(a, v); write_dword_unaligned(a + 4, v >> 32); }
};
