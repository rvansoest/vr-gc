// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
// Model 1-geometrie (transformatie, belichting, clipping, z-sortering), overgezet uit MAME
// sega/model1_v.cpp naar losse code. Uitvoer: platte vierhoeken in schermcoordinaten, in
// tekenvolgorde; het rasteriseren doet de aanroeper (pc: host/raster.h, GameCube: GX).
#pragma once
#include <vector>
#include "bus.h"

struct Machine;

struct GeoQuad {
	float x[4], y[4];   // schermcoordinaten (496x384); MAME kapt ze af op gehele pixels
	float z;
	u32 col;   // 0x00RRGGBB, eventueel | GEO_MOIRE
};
constexpr u32 GEO_MOIRE = 0x01000000;   // half doorzichtig via dambordpatroon

struct GeoBatch {          // vierhoeken van een viewport, al gesorteerd
	int x1, y1, x2, y2;    // inclusief
	u32 first, count;
};

struct GeoFrame {
	std::vector<GeoQuad> quads;   // in de volgorde waarin ze ontstonden
	std::vector<u32> order;       // tekenvolgorde: quads[order[batch.first + i]]
	std::vector<GeoBatch> batches;
	u32 max = 8192;   // meer vlakken vallen weg: tijdens het spelen mag er niets meer bij gealloceerd worden
	void clear() { quads.clear(); order.clear(); batches.clear(); }
};

class Geometry {
public:
	// Polygoon-ROM (little-endian woorden, zie tools/romprep.py, poly.bin), 16 of 32 MB, in pagina's van 4 KB.
	static constexpr u32 PAGE = 4096, PAGES = 8192;
	const u8 *pages[PAGES] = {};                 // nullptr: ophalen met fetch
	const u8 *(*fetch)(u32 page) = nullptr;      // moet ook pages[page] vullen (GameCube: uit ARAM)
	void init(const u8 *poly, u32 size = 0x1000000);   // alles in het geheugen
	void init_paged(u32 size, const u8 *(*fetch)(u32));
	// Op de GameCube staan de pagina's al in eigen bytevolgorde (to_host bij het laden): direct als float te lezen.
	static void to_host(void *data, u32 bytes);
	// Loop de huidige displaylijst af. below: onder de HUD-tegels, above: erboven (commando 0x41).
	void walk(const Machine &m, GeoFrame &below, GeoFrame &above);

	u8 *touched = nullptr;   // meting: PAGES vlaggen, een per pagina
	// Grotere kijkafstand: zoveel extra zichtbare vlakken uit verdere baanvakken tekenen; 0 = uit.
	u32 far_budget = 0;
	u32 far_added = 0;       // wat er de laatste keer bij kwam (meting)
	// Alle lijsten die per beeld vollopen vooraf op hun grootste maat: op de Cube is er daarna geen geheugen
	// meer over om te groeien (vastloper op Acropolis, 14-12-2026).
	void reserve(GeoFrame &below, GeoFrame &above);

private:
	struct Point { float x = 0, y = 0, z = 0, sx = 0, sy = 0; bool projected = false; };
	struct Quad { const Point *p[4]; float z; u32 col; };
	struct Light { float a = 0, d = 0, s = 0; int p = 0; };
	struct Vec { float x, y, z; };

	struct View {
		int xc = 0, yc = 0, x1 = 0, y1 = 0, x2 = 0, y2 = 0;
		float zoomx = 0, zoomy = 0, viewx = 0, viewy = 0;
		float a_bottom = 0, a_top = 0, a_left = 0, a_right = 0;
		float t[12] = {};
		Vec light = {0, 0, 0};
		Light lights[256];
		bool spec = false;
	} view;

	u32 poly_mask = 0x3fffff;    // in woorden
	// 0x40000..0xfffff: kleuren per polygoon. Het spel vult 0x40000..0xbffff; de rest blijft nul.
	static constexpr u32 TGP_WORDS = 0x80000;
	std::vector<u16> tgp_ram;
	u16 tex_word(u32 adr) const;
	std::vector<u32> poly_ram;   // door het spel geladen modellen
	const u8 *list = nullptr, *pal = nullptr, *xlat = nullptr;
	u32 frame = 0;
	GeoFrame *out = nullptr;
	u32 batch_start = 0;

	u16 readw(u32 a) const { return load16(list + (a & 0x7fff) * 2); }
	u32 readi(u32 a) const { return readw(a) | (u32)readw(a + 1) << 16; }
	s16 readi16(u32 a) const { return (s16)readw(a); }
	float readf(u32 a) const;

	u32 poly_word(bool ram, u32 a);
	void poly_read(bool ram, u32 a, u32 *dst, u32 n);   // n opeenvolgende woorden
	std::vector<u32> keys, keys2, idx2;   // werkruimte voor het sorteren
	float poly_float(bool ram, u32 a);

	void frustum();
	void transform_point(Point &p) const;
	void project(Point &p) const;
	// pas projecteren als een vlak echt getekend wordt: de helft valt eerder al weg
	void need(Point &p) const { if (!p.projected) { if (p.z > 0) project(p); p.projected = true; } }
	void project_direct(Point &p) const;
	u32 shade(u16 tex, int lumval) const;
	void clip_push(int level, const Quad &q);
	void emit(const Quad &q);
	void flush();
	void push_object(u32 tex_adr, u32 poly_adr, u32 size, float &old_z);
	// baanvakken: 16 x 16, per vak een lijst objecten in de programma-ROM (uitgezocht in vr-complete)
	static constexpr int MAX_NEAR = 160;
	const Machine *machine = nullptr;
	u32 near_poly[MAX_NEAR];   // modellen van de vakken die het spel zelf tekent
	int near_count = 0;
	u32 emitted = 0;           // zichtbare vlakken tot nu toe
	bool far_pending = false;
	void far_prepare();
	void far_draw();
	u32 push_direct(u32 off);
	u32 skip_direct(u32 off) const;
};
