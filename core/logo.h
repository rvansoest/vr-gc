// Het draaiende 3D-logo uit het demoscherm, voor het startbeeld. Komt na LOGO_FRAME videoframes attract-modus
// zonder invoer in beeld. Uitvoer: aantal, dan per vlak x4, y4 (float) en kleur, in de byte-volgorde van de machine.
#pragma once
#include <cstring>
#include <vector>
#include "geo.h"

enum { LOGO_FRAME = 2639 };

static inline std::vector<u32> logo_extract(const GeoFrame &below, const GeoFrame &above)
{
	std::vector<u32> out(1, 0);
	const auto put = [&](float v) { u32 u; memcpy(&u, &v, 4); out.push_back(u); };
	for (const GeoFrame *g : {&below, &above})
		for (const GeoBatch &b : g->batches)
			for (u32 i = 0; i < b.count; i++) {
				const GeoQuad &q = g->quads[g->order[b.first + i]];
				// de blauwe en witte vlakken rechtsonder
				const u32 c = q.col & 0xffffff;
				bool inside = c == 0x0000ff || c == 0xffffff;
				for (int k = 0; k < 4; k++) inside = inside && q.x[k] >= 290 && q.x[k] <= 410 && q.y[k] >= 330 && q.y[k] <= 383;
				if (!inside) continue;
				for (int k = 0; k < 4; k++) put(q.x[k]);
				for (int k = 0; k < 4; k++) put(q.y[k]);
				out.push_back(c);
				out[0]++;
			}
	return out;
}
