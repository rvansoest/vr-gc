#include <malloc.h>
#include <ogc/lwp_watchdog.h>
#include <string.h>
#include "video.h"

#define FIFO_SIZE (256 * 1024)

static GXRModeObj *rmode;
static void *xfb[3];   // drie: een iets te late stap hoeft niet op de vblank te wachten
static int buffer = 0;
static u32 shown_at = 0;
static volatile u32 retraces = 0;
static void count_retrace(u32) { retraces = retraces + 1; }
static bool scanlines = false;

static void apply_options(int filter, int brightness)
{
	static u8 soft[7] = {8, 8, 10, 12, 10, 8, 8}, off[7] = {0, 0, 21, 22, 21, 0, 0};
	if (filter == 1) GX_SetCopyFilter(rmode->aa, rmode->sample_pattern, GX_FALSE, off);
	else GX_SetCopyFilter(rmode->aa, rmode->sample_pattern, GX_TRUE, filter == 2 ? soft : rmode->vfilter);
	GX_SetDispCopyGamma(brightness == 2 ? GX_GM_2_2 : brightness == 1 ? GX_GM_1_7 : GX_GM_1_0);
	scanlines = filter == 3;
}
static int opt_filter = 0, opt_brightness = 0;
static bool started = false;

void video_options(int filter, int brightness)
{
	opt_filter = filter;
	opt_brightness = brightness;
	if (started) apply_options(filter, brightness);
}

// Tekens van de kast (8x8, 4 bits) hebben de indeling van een GX CI4-texture, op de bytevolgorde na.
// De hele 512 KB is een texture van 1024x1024: teken n staat op blok (n % 128, n / 128).
static u8 *atlas;
static u8 blank[0x4000];
static GXTexObj atlas_obj;
static u16 lut_opaque[0x1000] ATTRIBUTE_ALIGN(32), lut_keyed[0x1000] ATTRIBUTE_ALIGN(32);   // 256 paletten van 16

void video_init(GXRModeObj *mode, void *console_fb)
{
	rmode = mode;
	for (int i = 0; i < 3; i++) {
		if (i == 0) {
			xfb[0] = console_fb;   // het scherm van de laadmeldingen
		} else {
			void *raw = SYS_AllocateFramebuffer(rmode);
			DCInvalidateRange(raw, VIDEO_GetFrameBufferSize(rmode));
			xfb[i] = MEM_K0_TO_K1(raw);
		}
		VIDEO_ClearFrameBuffer(rmode, xfb[i], COLOR_BLACK);
	}
	void *fifo = memalign(32, FIFO_SIZE);
	memset(fifo, 0, FIFO_SIZE);
	DCFlushRange(fifo, FIFO_SIZE);   // geen vuile cacheregels die later over GX-opdrachten heen schrijven
	GX_Init(fifo, FIFO_SIZE);

	const GXColor black = {0, 0, 0, 0xff};
	GX_SetCopyClear(black, GX_MAX_Z24);
	const f32 yscale = GX_GetYScaleFactor(rmode->efbHeight, rmode->xfbHeight);
	const u32 xfb_lines = GX_SetDispCopyYScale(yscale);
	GX_SetViewport(0, 0, rmode->fbWidth, rmode->efbHeight, 0, 1);
	GX_SetScissor(0, 0, rmode->fbWidth, rmode->efbHeight);
	GX_SetDispCopySrc(0, 0, rmode->fbWidth, rmode->efbHeight);
	GX_SetDispCopyDst(rmode->fbWidth, xfb_lines);
	GX_SetCopyFilter(rmode->aa, rmode->sample_pattern, GX_TRUE, rmode->vfilter);
	GX_SetFieldMode(rmode->field_rendering, ((rmode->viHeight == 2 * rmode->xfbHeight) ? GX_ENABLE : GX_DISABLE));
	GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
	GX_SetDispCopyGamma(GX_GM_1_0);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetColorUpdate(GX_TRUE);

	// Het beeld van de kast (496x384) op het hele scherm.
	Mtx44 proj;
	guOrtho(proj, 0, SCREEN_H, 0, SCREEN_W, 0, 1);
	GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
	Mtx id;
	guMtxIdentity(id);
	GX_LoadPosMtxImm(id, GX_PNMTX0);

	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XY, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT2, GX_VA_POS, GX_POS_XY, GX_S16, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT2, GX_VA_TEX0, GX_TEX_ST, GX_U16, 14);   // in 1/16 texel van de 1024-atlas
	GX_SetNumChans(1);
	GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
	GX_SetNumTevStages(1);

	atlas = (u8 *)memalign(32, 0x80000);
	memset(atlas, 0, 0x80000);
	DCFlushRange(atlas, 0x80000);
	memset(blank, 1, sizeof blank);
	GX_InitTexObjCI(&atlas_obj, atlas, 1024, 1024, GX_TF_CI4, GX_CLAMP, GX_CLAMP, GX_FALSE, GX_TLUT0);
	GX_InitTexObjLOD(&atlas_obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);

	VIDEO_SetPostRetraceCallback(count_retrace);
	VIDEO_Configure(rmode);
	VIDEO_SetNextFramebuffer(xfb[0]);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	shown_at = retraces;
	started = true;
	apply_options(opt_filter, opt_brightness);
}

static void update_chars(const u8 *chars, u8 *dirty)
{
	for (int n = 0; n < 0x4000; n++) {
		if (!dirty[n]) continue;
		dirty[n] = 0;
		const u32 *src = (const u32 *)(chars + n * 32);
		u32 *dst = (u32 *)(atlas + n * 32), any = 0;
		for (int i = 0; i < 8; i++) {
			const u32 v = src[i];
			dst[i] = (v & 0x00ff00ffu) << 8 | (v & 0xff00ff00u) >> 8;   // bytes per 16 bits omwisselen
			any |= v;
		}
		blank[n] = !any;
		DCStoreRangeNoSync(dst, 32);
	}
	__asm__ volatile("sync");
}

// Een rechthoek van het scherm die uit een tilemap komt; bron = (x + sx, y + vofs), beide modulo 512.
struct Segment { u16 x1, x2, y1, y2, sx, vofs; u8 tm; };

struct Tile { s16 x, y; u8 w, h; u16 u, v; };
static constexpr int MAX_TILES = 8192;
static Tile tile_list[MAX_TILES], tile_sorted[MAX_TILES];
static u8 tile_bank[MAX_TILES];
static int tile_count;

static void flush_tiles(bool opaque);

static void collect(const TileLayer &t, const Segment &s, int category, bool opaque)
{
	for (int y = s.y1; y < s.y2;) {
		const int sy = (y + s.vofs) & 511;
		int h = 8 - (sy & 7);
		if (h > s.y2 - y) h = s.y2 - y;
		const u32 map = s.tm * 0x1000 + (sy >> 3) * 64;
		for (int x = s.x1; x < s.x2;) {
			const int px = (x + s.sx) & 511;
			int w = 8 - (px & 7);
			if (w > s.x2 - x) w = s.x2 - x;
			const u16 v = t.word(map + (px >> 3));
			const int n = v & 0x3fff;
			if ((opaque || (v >> 15) == category) && (opaque || !blank[n])) {
				if (tile_count == MAX_TILES) flush_tiles(opaque);
				tile_bank[tile_count] = (v >> 7) & 0xff;
				tile_list[tile_count++] = {(s16)x, (s16)y, (u8)w, (u8)h, (u16)((n & 127) * 8 + (px & 7)), (u16)((n >> 7) * 8 + (sy & 7))};
			}
			x += w;
		}
		y += h;
	}
}

// Per palet in een keer tekenen (de volgorde binnen een laag doet er niet toe: niets overlapt).
static void flush_tiles(bool opaque)
{
	if (!tile_count) return;
	static u32 start[257];
	memset(start, 0, sizeof start);
	for (int i = 0; i < tile_count; i++) start[tile_bank[i] + 1]++;
	for (int i = 0; i < 256; i++) start[i + 1] += start[i];
	static u32 at[256];
	memcpy(at, start, sizeof at);
	for (int i = 0; i < tile_count; i++) tile_sorted[at[tile_bank[i]]++] = tile_list[i];

	if (opaque) GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	else GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
	u16 *lut = opaque ? lut_opaque : lut_keyed;
	for (int bank = 0; bank < 256; bank++) {
		const u32 n = start[bank + 1] - start[bank];
		if (!n) continue;
		GXTlutObj tlut;
		GX_InitTlutObj(&tlut, lut + bank * 16, GX_TL_RGB5A3, 16);
		GX_LoadTlut(&tlut, GX_TLUT0);
		GX_LoadTexObj(&atlas_obj, GX_TEXMAP0);
		GX_Begin(GX_QUADS, GX_VTXFMT2, n * 4);
		for (u32 i = start[bank]; i < start[bank + 1]; i++) {
			const Tile &q = tile_sorted[i];
			// een achtste texel naar binnen: anders pakt de rand soms het buurteken (naden)
			const u16 u0 = q.u * 16 + 2, v0 = q.v * 16 + 2, u1 = (q.u + q.w) * 16 - 2, v1 = (q.v + q.h) * 16 - 2;
			GX_Position2s16(q.x, q.y);             GX_TexCoord2u16(u0, v0);
			GX_Position2s16(q.x + q.w, q.y);       GX_TexCoord2u16(u1, v0);
			GX_Position2s16(q.x + q.w, q.y + q.h); GX_TexCoord2u16(u1, v1);
			GX_Position2s16(q.x, q.y + q.h);       GX_TexCoord2u16(u0, v1);
		}
		GX_End();
	}
	tile_count = 0;
}

// Een van de acht lagen (zie core/tiles.h): per regel de stukken bepalen, gelijke regels samenvoegen.
static void draw_tile_layer(const TileLayer &t, int layer, bool opaque)
{
	u16 hscr0 = t.word(0x5000 + (layer >> 1));
	const u16 vscr = t.word(0x5004 + (layer >> 1));
	const u16 ctrl = t.word(0x5004 + ((layer >> 1) & 2));
	const u32 maskbase = layer & 4 ? 0x6800 : 0x6000;
	const int category = layer & 1, tm = layer >> 1;
	if (vscr & 0x8000) return;
	if ((ctrl & 0x6000) && (tm & 1)) return;

	static constexpr int MAX_RUNS = 34;
	Segment cur[MAX_RUNS], line[MAX_RUNS];
	int ncur = 0;
	auto emit = [&] { for (int i = 0; i < ncur; i++) collect(t, cur[i], category, opaque); };

	for (int y = 0; y < SCREEN_H; y++) {
		int n = 0;
		auto run = [&](int x1, int x2, int map, int sx, int vofs) {
			if (x2 > x1 && n < MAX_RUNS)
				line[n++] = {(u16)x1, (u16)x2, (u16)y, (u16)(y + 1), (u16)(sx & 511), (u16)(vofs & 511), (u8)map};
		};
		if (ctrl & 0x6000) {   // gesplitst beeld / venster
			const int mode = (ctrl & 0x6000) >> 13, vofs = vscr & 0x1ff;
			const u16 hscr = (hscr0 & 0x8000) ? t.word(0x4000 + 0x200 * tm + y) : hscr0;
			const int sx = -(hscr & 0x1ff);
			int map = tm;
			if (mode == 1) {
				const int v = (-vscr) & 0x1ff;
				if (!((-vscr) & 0x200)) map ^= 1;
				run(0, SCREEN_W, y >= v ? map ^ 1 : map, sx, vofs);
			} else {
				if (!(hscr & 0x200)) map ^= 1;
				const int split = (hscr & 0x1ff) < SCREEN_W ? (hscr & 0x1ff) : SCREEN_W;
				run(0, split, map, sx, vofs);
				run(split, SCREEN_W, map ^ 1, sx, vofs);
			}
		} else {
			const u16 hscr = (hscr0 & 0x8000) ? t.word(0x4000 + 0x200 * tm + y) : hscr0;
			const int sx = (-hscr) & 0x1ff, vofs = vscr & 0x1ff;
			u16 mask[4];
			for (int i = 0; i < 4; i++) {
				mask[i] = t.word(maskbase + y * 4 + i);
				if (tm & 1) mask[i] = ~mask[i];
			}
			// vakjes van 8 pixels: aaneengesloten zichtbare stukken
			int from = -1;
			for (int b = 0; b <= (SCREEN_W + 7) / 8; b++) {
				const bool visible = b < (SCREEN_W + 7) / 8 && !(mask[b >> 4] & (0x8000 >> (b & 15)));
				if (visible && from < 0) from = b * 8;
				else if (!visible && from >= 0) {
					run(from, b * 8 < SCREEN_W ? b * 8 : SCREEN_W, tm, sx, vofs);
					from = -1;
				}
			}
		}

		bool same = n == ncur;
		for (int i = 0; same && i < n; i++)
			same = line[i].x1 == cur[i].x1 && line[i].x2 == cur[i].x2 && line[i].sx == cur[i].sx && line[i].vofs == cur[i].vofs && line[i].tm == cur[i].tm;
		if (same) {
			for (int i = 0; i < ncur; i++) cur[i].y2 = y + 1;
		} else {
			emit();
			ncur = n;
			memcpy(cur, line, n * sizeof(Segment));
		}
	}
	emit();
	flush_tiles(opaque);
}

static void tile_state()
{
	GX_SetScissor(0, 0, rmode->fbWidth, rmode->efbHeight);
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
	GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
}

static void poly_state()
{
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetNumTexGens(0);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
	GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
	GX_SetLineWidth(8, GX_TO_ZERO);   // in 1/6 pixel: ruim een arcadepixel
}

static inline void vertex(float x, float y, u32 rgba)
{
	GX_Position2f32(x, y);
	GX_Color1u32(rgba);
}

// moire (dambordpatroon op de kast): half doorzichtig
static inline u32 color_of(const GeoQuad &q) { return q.col << 8 | ((q.col & GEO_MOIRE) ? 0x80 : 0xff); }

// 0 = vierhoek, 1 = lijn (maar twee verschillende hoekpunten; 'other' is het tweede), 2 = een punt
static inline int shape(const GeoQuad &q, int &other)
{
	other = 0;
	for (int k = 1; k < 4; k++) {
		if (q.x[k] == q.x[0] && q.y[k] == q.y[0]) continue;
		if (!other) other = k;
		else if (q.x[k] != q.x[other] || q.y[k] != q.y[other]) return 0;
	}
	return other ? 1 : 2;
}

static void draw_polys(const GeoFrame &f)
{
	if (f.batches.empty()) return;
	poly_state();
	const float sx = (float)rmode->fbWidth / SCREEN_W, sy = (float)rmode->efbHeight / SCREEN_H;
	for (const GeoBatch &b : f.batches) {
		const int x1 = (int)(b.x1 * sx), y1 = (int)(b.y1 * sy);
		const int w = (int)((b.x2 + 1) * sx + 0.99f) - x1, h = (int)((b.y2 + 1) * sy + 0.99f) - y1;
		if (w <= 0 || h <= 0) continue;
		GX_SetScissor(x1, y1, w, h);
		u32 i = 0;
		while (i < b.count) {
			// eerst tellen hoeveel gewone vierhoeken er op rij komen
			u32 run = 0;
			int other = 0, kind = 0;
			while (i + run < b.count && run < 4000) {
				kind = shape(f.quads[f.order[b.first + i + run]], other);
				if (kind != 0) break;
				run++;
			}
			if (run) {
				GX_Begin(GX_QUADS, GX_VTXFMT0, run * 4);
				for (u32 n = 0; n < run; n++) {
					const GeoQuad &q = f.quads[f.order[b.first + i + n]];
					const u32 rgba = color_of(q);
					for (int k = 0; k < 4; k++) vertex(q.x[k], q.y[k], rgba);
				}
				GX_End();
				i += run;
				continue;
			}
			const GeoQuad &q = f.quads[f.order[b.first + i]];
			if (kind == 1) {   // draadmodel: een lijn
				GX_Begin(GX_LINES, GX_VTXFMT0, 2);
				vertex(q.x[0], q.y[0], color_of(q));
				vertex(q.x[other], q.y[other], color_of(q));
				GX_End();
			}
			i++;   // kind 2: alles op een punt, niets te zien
		}
	}
}

static void palettes(TileLayer &tiles, const u8 *pal)
{
	tiles.palette(pal);
	for (int i = 0; i < 0x1000; i++) {
		const u32 c = tiles.pens[i];
		const u16 v = 0x8000 | ((c >> 9) & 0x7c00) | ((c >> 6) & 0x03e0) | ((c >> 3) & 0x001f);
		lut_opaque[i] = v;
		lut_keyed[i] = (i & 15) ? v : 0;   // pen 0 is doorzichtig
	}
	DCFlushRange(lut_opaque, sizeof lut_opaque);
	DCFlushRange(lut_keyed, sizeof lut_keyed);
}

void video_rect(float x, float y, float w, float h, u32 rgba)
{
	GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
	vertex(x, y, rgba); vertex(x + w, y, rgba); vertex(x + w, y + h, rgba); vertex(x, y + h, rgba);
	GX_End();
}

void video_quad(const float *x, const float *y, u32 rgba)
{
	GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
	for (int k = 0; k < 4; k++) vertex(x[k], y[k], rgba);
	GX_End();
}

void video_frame(Machine &m, TileLayer &tiles, const GeoFrame &below, const GeoFrame &above, u16 *capture, VideoTimes *t, void (*overlay)(), void (*meanwhile)())
{
	const u64 t0 = gettime();
	// het vorige beeld moet klaar zijn voor de texture en de paletten veranderen
	palettes(tiles, m.pal.data());
	if (m.chars_changed) {
		m.chars_changed = false;
		update_chars(m.chars.data(), m.char_dirty);
		GX_InvalidateTexAll();
	}

	// achtergrond: eerst de basiskleur, dan de lagen 6, 4 (dekkend), 2 en 0
	poly_state();
	const u32 backdrop = tiles.pens[0] << 8 | 0xff;
	GX_SetScissor(0, 0, rmode->fbWidth, rmode->efbHeight);
	GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
	vertex(0, 0, backdrop); vertex(SCREEN_W, 0, backdrop); vertex(SCREEN_W, SCREEN_H, backdrop); vertex(0, SCREEN_H, backdrop);
	GX_End();
	tile_state();
	draw_tile_layer(tiles, 6, true);
	draw_tile_layer(tiles, 4, true);
	draw_tile_layer(tiles, 2, false);
	draw_tile_layer(tiles, 0, false);
	const u64 t1 = gettime();

	draw_polys(below);
	tile_state();
	draw_tile_layer(tiles, 7, false);
	draw_tile_layer(tiles, 5, false);
	draw_tile_layer(tiles, 3, false);
	draw_tile_layer(tiles, 1, false);
	draw_polys(above);
	GX_SetScissor(0, 0, rmode->fbWidth, rmode->efbHeight);
	if (scanlines) {   // elke tweede beeldlijn half donker
		poly_state();
		const float line = (float)SCREEN_H / rmode->efbHeight;
		GX_Begin(GX_QUADS, GX_VTXFMT0, (rmode->efbHeight / 2) * 4);
		for (u32 n = 0; n < rmode->efbHeight / 2u; n++) {
			const float y = (2 * n + 1) * line;
			vertex(0, y, 0x00000060); vertex(SCREEN_W, y, 0x00000060); vertex(SCREEN_W, y + line, 0x00000060); vertex(0, y + line, 0x00000060);
		}
		GX_End();
	}
	if (overlay) {
		poly_state();
		overlay();
	}
	if (capture) {
		GX_SetTexCopySrc(0, 0, rmode->fbWidth, rmode->efbHeight);
		GX_SetTexCopyDst(rmode->fbWidth, rmode->efbHeight, GX_TF_RGB565, GX_FALSE);
		DCInvalidateRange(capture, rmode->fbWidth * rmode->efbHeight * 2);
		GX_CopyTex(capture, GX_FALSE);
		GX_PixModeSync();
	}
	buffer = (buffer + 1) % 3;
	GX_CopyDisp(xfb[buffer], GX_TRUE);
	GX_SetDrawDone();
	const u64 t2 = gettime();
	if (meanwhile) meanwhile();
	const u64 t3 = gettime();
	GX_WaitDrawDone();
	if (t) {
		const u64 t4 = gettime();
		t->tiles_us = ticks_to_microsecs(t1 - t0);
		t->draw_us = ticks_to_microsecs(t2 - t1 + (t4 - t3));
		t->meanwhile_us = ticks_to_microsecs(t3 - t2);
		t->wait_us = ticks_to_microsecs(t4 - t3);
	}
}

void video_flip(u32 vblanks)
{
	while ((s32)(retraces - shown_at - (vblanks - 1)) < 0) VIDEO_WaitVSync();   // niet een vblank te vroeg tonen
	VIDEO_SetNextFramebuffer(xfb[buffer]);
	VIDEO_Flush();
	// Vast ritme van 'vblanks'; loopt een stap iets uit, dan niet nog een hele vblank wachten.
	while ((s32)(retraces - shown_at - vblanks) < 0) VIDEO_WaitVSync();
	shown_at += vblanks;
	if ((s32)(retraces - shown_at) > (s32)vblanks) shown_at = retraces;
}
