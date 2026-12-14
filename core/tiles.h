// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
// Sega System 24-tegellaag (2D: lucht, HUD, teksten) zoals Model 1 hem gebruikt, overgezet uit
// MAME sega/segaic24.cpp. Vier tilemaps van 512x512 in twee paren, per 8 pixels gemaskeerd.
#pragma once
#include "bus.h"

constexpr int SCREEN_W = 496, SCREEN_H = 384;

struct TileLayer {
	const u8 *tiles;   // 64 KB tegelram (little-endian)
	const u8 *chars;   // 512 KB tekenram
	u32 pens[0x1000];  // 0x00RRGGBB

	void init(const u8 *t, const u8 *c) { tiles = t; chars = c; }

	void palette(const u8 *pal)
	{
		for (int i = 0; i < 0x1000; i++) {
			const u16 v = load16(pal + i * 2);
			int r = v & 0x1f, g = (v >> 5) & 0x1f, b = (v >> 10) & 0x1f;
			r = (r << 3) | (r >> 2); g = (g << 3) | (g >> 2); b = (b << 3) | (b >> 2);
			if (!(v & 0x8000)) { r >>= 1; g >>= 1; b >>= 1; }
			pens[i] = r << 16 | g << 8 | b;
		}
	}

	u16 word(u32 i) const { return load16(tiles + i * 2); }

	// Stuk [x1,x2) van een schermregel uit tilemap tm, vanaf bron (sx,sy).
	template<class P>
	void span(P *dst, const P *table, int x1, int x2, int tm, u32 sx, u32 sy, int category, bool opaque, const u16 *mask) const
	{
		sy &= 511;
		const u32 map = tm * 0x1000 + (sy >> 3) * 64;
		for (int x = x1; x < x2;) {
			const u32 px = (sx + x) & 511;
			int n = 8 - (px & 7);
			if (n > x2 - x) n = x2 - x;
			const u16 v = word(map + (px >> 3));
			if (opaque || (v >> 15) == category) {
				const u8 *row = chars + (v & 0x3fff) * 32 + (sy & 7) * 4;
				const u32 bits = (u32)load16(row) << 16 | load16(row + 2);
				const P *pen = table + ((v >> 7) & 0xff) * 16;
				const int count = (bits || opaque) ? n : 0;   // lege tegelrij: niets te doen
				for (int i = 0; i < count; i++) {
					if (mask && (mask[(x + i) >> 7] & (0x8000 >> (((x + i) & 127) >> 3)))) continue;
					const int p = (bits >> (28 - 4 * ((px & 7) + i))) & 15;
					if (p || opaque) dst[x + i] = pen[p];
				}
			}
			x += n;
		}
	}

	// Een van de acht lagen van MAME (6,4,2,0 onder de 3D; 7,5,3,1 erboven) over regel y.
	template<class P>
	void line(P *dst, const P *table, int y, int layer, bool opaque) const
	{
		u16 hscr = word(0x5000 + (layer >> 1));
		u16 vscr = word(0x5004 + (layer >> 1));
		const u16 ctrl = word(0x5004 + ((layer >> 1) & 2));
		const u32 maskbase = layer & 4 ? 0x6800 : 0x6000;
		const int category = layer & 1;
		int tm = layer >> 1;
		if (vscr & 0x8000) return;   // laag uit

		if (ctrl & 0x6000) {         // gesplitst beeld / venster
			if (tm & 1) return;
			const int mode = (ctrl & 0x6000) >> 13;
			const u32 sy = y + (vscr & 0x1ff);
			if (hscr & 0x8000) hscr = word(0x4000 + 0x200 * tm + y);
			const u32 sx = -(hscr & 0x1ff);
			if (mode == 1) {
				const int v = (-vscr) & 0x1ff;
				if (!((-vscr) & 0x200)) tm ^= 1;
				const bool per_line = word(0x5000 + (layer >> 1)) & 0x8000;
				const int t = (y >= v) ? tm ^ 1 : tm;
				span(dst, table, 0, SCREEN_W, t, sx, sy, category, opaque, nullptr);
				(void)per_line;
			} else {
				const bool per_line = word(0x5000 + (layer >> 1)) & 0x8000;
				const int h = per_line ? (hscr & 0x1ff) : (hscr & 0x1ff);
				if (!(hscr & 0x200)) tm ^= 1;
				const int split = h < SCREEN_W ? h : SCREEN_W;
				span(dst, table, 0, split, tm, sx, sy, category, opaque, nullptr);
				span(dst, table, split, SCREEN_W, tm ^ 1, sx, sy, category, opaque, nullptr);
			}
			return;
		}

		u16 mask[4];
		const bool win = tm & 1;
		for (int i = 0; i < 4; i++) {
			mask[i] = word(maskbase + y * 4 + i);
			if (win) mask[i] = ~mask[i];
		}
		if (hscr & 0x8000) hscr = word(0x4000 + 0x200 * tm + y);
		span(dst, table, 0, SCREEN_W, tm, (-hscr) & 0x1ff, (vscr + y) & 0x1ff, category, opaque, mask);
	}

	// Achtergrond (onder de 3D) en voorgrond (erboven) van regel y.
	template<class P>
	void back(P *dst, const P *table, int y) const
	{
		for (int x = 0; x < SCREEN_W; x++) dst[x] = table[0];
		line(dst, table, y, 6, true);
		line(dst, table, y, 4, true);
		line(dst, table, y, 2, false);
		line(dst, table, y, 0, false);
	}
	template<class P>
	void front(P *dst, const P *table, int y) const
	{
		line(dst, table, y, 7, false);
		line(dst, table, y, 5, false);
		line(dst, table, y, 3, false);
		line(dst, table, y, 1, false);
	}
	void back(u32 *dst, int y) const { back(dst, pens, y); }
	void front(u32 *dst, int y) const { front(dst, pens, y); }
};
