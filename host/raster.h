// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
// Softwarerasterizer voor de pc (referentie tegen MAME), uit MAME sega/model1_v.cpp fill_quad.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>
#include <vector>
#include "../core/geo.h"
#include "../core/tiles.h"

struct Raster {
	u32 *fb;   // SCREEN_W x SCREEN_H
	int cx1, cx2, cy1, cy2;
	u32 col;

	void plot(int x, int y)
	{
		if (!(col & GEO_MOIRE) || !((x ^ y) & 1)) fb[y * SCREEN_W + x] = col & 0xffffff;
	}
	void hline(int y, s64 fx1, s64 fx2)
	{
		if (y < cy1 || y > cy2) return;
		const int a = std::max<s64>(fx1 >> 16, cx1), b = std::min<s64>(fx2 >> 16, cx2);
		for (int x = a; x <= b; x++) plot(x, y);
	}
	// Vierhoek als convexe veelhoek per regel vullen (zelfde randen als MAME op afronding na).
	void quad(const GeoQuad &g)
	{
		struct { int x[4], y[4]; } q;
		for (int i = 0; i < 4; i++) { q.x[i] = (int)g.x[i]; q.y[i] = (int)g.y[i]; }
		col = g.col;
		int ndist = 1, bx = q.x[0], by = q.y[0];
		for (int i = 1; i < 4; i++) {
			if (q.x[i] == q.x[0] && q.y[i] == q.y[0]) continue;
			if (ndist == 1) { bx = q.x[i]; by = q.y[i]; ndist = 2; }
			else if (q.x[i] != bx || q.y[i] != by) { ndist = 3; break; }
		}
		if (ndist == 2) { line(q.x[0], q.y[0], bx, by); return; }
		const int top = std::max(*std::min_element(q.y, q.y + 4), cy1);
		const int bot = std::min(*std::max_element(q.y, q.y + 4), cy2);
		for (int y = top; y <= bot; y++) {
			s64 lo = INT64_MAX, hi = INT64_MIN;
			for (int i = 0; i < 4; i++) {
				const int x0 = q.x[i], y0 = q.y[i], x1 = q.x[(i + 1) & 3], y1 = q.y[(i + 1) & 3];
				if (y < std::min(y0, y1) || y > std::max(y0, y1)) continue;
				const s64 a = (s64)x0 << 16;
				if (y0 == y1) {
					lo = std::min({lo, a, (s64)x1 << 16});
					hi = std::max({hi, a, (s64)x1 << 16});
				} else {
					const s64 x = a + (((s64)(x1 - x0) << 16) / (y1 - y0)) * (y - y0);
					lo = std::min(lo, x);
					hi = std::max(hi, x);
				}
			}
			if (lo <= hi) hline(y, lo, hi);
		}
	}
	void line(int x1, int y1, int x2, int y2)
	{
		if (std::abs(x1) > 4096 || std::abs(y1) > 4096 || std::abs(x2) > 4096 || std::abs(y2) > 4096) return;
		const int dx = std::abs(x2 - x1), dy = std::abs(y2 - y1), sx = x1 < x2 ? 1 : -1, sy = y1 < y2 ? 1 : -1;
		for (int err = dx - dy;;) {
			if (x1 >= cx1 && x1 <= cx2 && y1 >= cy1 && y1 <= cy2) plot(x1, y1);
			if (x1 == x2 && y1 == y2) break;
			const int e2 = 2 * err;
			if (e2 > -dy) { err -= dy; x1 += sx; }
			if (e2 < dx) { err += dx; y1 += sy; }
		}
	}
	void draw(const GeoFrame &f)
	{
		for (const GeoBatch &b : f.batches) {
			cx1 = b.x1; cx2 = b.x2; cy1 = b.y1; cy2 = b.y2;
			for (u32 i = 0; i < b.count; i++) quad(f.quads[f.order[b.first + i]]);
		}
	}
};

// Heel beeld: achtergrondtegels, 3D, voorgrondtegels, 3D boven de HUD.
inline void compose(std::vector<u32> &fb, TileLayer &tiles, const u8 *pal, const GeoFrame &below, const GeoFrame &above)
{
	fb.assign(SCREEN_W * SCREEN_H, 0);
	tiles.palette(pal);
	Raster r{fb.data(), 0, 0, 0, 0, 0};
	for (int y = 0; y < SCREEN_H; y++) tiles.back(&fb[y * SCREEN_W], y);
	r.draw(below);
	for (int y = 0; y < SCREEN_H; y++) tiles.front(&fb[y * SCREEN_W], y);
	r.draw(above);   // TODO: MAME laat dit alleen door donkere HUD-pixels
}
