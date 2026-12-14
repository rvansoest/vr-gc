// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
// Zie geo.h. De rekenvolgorde is die van MAME model1_v.cpp, zodat pc en PowerPC hetzelfde geven.
#include <algorithm>
#include <cmath>
#include "machine.h"
#include "geo.h"

// plek in het kleurengeheugen (0x40000..0xfffff), zonder deling in het gewone geval
static inline u32 wrap_tex(u32 adr)
{
	const u32 i = adr - 0x40000;
	return i < 0x100000 - 0x40000 ? i : i % (0x100000 - 0x40000);
}
static inline int pal5(int v) { return (v << 3) | (v >> 2); }

// 1/wortel: op de Gekko via frsqrte (de libm-wortel is daar traag); de weergave mag iets afwijken.
static inline float inv_sqrt(float x)
{
	if (!(x > 0.0f)) return 0.0f;   // nulvector: geen NaN doorgeven
#ifdef GEKKO
	double e;
	__asm__("frsqrte %0,%1" : "=f"(e) : "f"((double)x));
	float r = (float)e;
	r = r * (1.5f - 0.5f * x * r * r);
	return r * (1.5f - 0.5f * x * r * r);
#else
	return 1.0f / sqrtf(x);
#endif
}

void Geometry::to_host(void *data, u32 bytes)
{
#ifdef GEKKO
	u32 *w = (u32 *)data;
	for (u32 i = 0; i < bytes / 4; i++) w[i] = __builtin_bswap32(w[i]);
#endif
}

static inline u32 page_word(const u8 *p)
{
#ifdef GEKKO
	u32 v;
	__builtin_memcpy(&v, p, 4);
	return v;
#else
	return load32(p);
#endif
}

void Geometry::init(const u8 *p, u32 size)
{
	init_paged(size, nullptr);
	for (u32 i = 0; i < size / PAGE; i++) pages[i] = p + i * PAGE;
}

void Geometry::init_paged(u32 size, const u8 *(*f)(u32))
{
	fetch = f;
	poly_mask = size / 4 - 1;
	for (u32 i = 0; i < PAGES; i++) pages[i] = nullptr;
	tgp_ram.assign(TGP_WORDS, 0);
	poly_ram.clear();   // pas bij het eerste gebruik (Virtua Racing laadt geen eigen modellen)
}

u16 Geometry::tex_word(u32 adr) const
{
	const u32 k = wrap_tex(adr);
	return k < TGP_WORDS ? tgp_ram[k] : 0;
}

float Geometry::readf(u32 a) const { return u2f(readi(a)); }

u32 Geometry::poly_word(bool ram, u32 a)
{
	if (ram) return poly_ram.empty() ? 0 : poly_ram[a & 0x3ffff];
	a &= poly_mask;
	const u32 page = a / (PAGE / 4);
	if (touched) touched[page] = 1;
	const u8 *p = pages[page];
	if (!p) p = fetch(page);
	return page_word(p + (a & (PAGE / 4 - 1)) * 4);
}
float Geometry::poly_float(bool ram, u32 a) { return u2f(poly_word(ram, a)); }

void Geometry::poly_read(bool ram, u32 a, u32 *dst, u32 n)
{
	if (!ram) {
		const u32 first = a & poly_mask, page = first / (PAGE / 4);
		if (first % (PAGE / 4) + n <= PAGE / 4 && first + n - 1 <= poly_mask) {   // binnen een pagina
			if (touched) touched[page] = 1;
			const u8 *p = pages[page];
			if (!p) p = fetch(page);
			p += (first % (PAGE / 4)) * 4;
			for (u32 i = 0; i < n; i++) dst[i] = page_word(p + i * 4);
			return;
		}
	}
	for (u32 i = 0; i < n; i++) dst[i] = poly_word(ram, a + i);
}

void Geometry::frustum()
{
	View &v = view;
	v.a_left   = ( v.x1 - v.xc - v.viewx) / v.zoomx;
	v.a_right  = ( v.x2 - v.xc - v.viewx) / v.zoomx;
	v.a_bottom = (-v.y1 + v.yc - v.viewy) / v.zoomy;
	v.a_top    = (-v.y2 + v.yc - v.viewy) / v.zoomy;
}

void Geometry::transform_point(Point &p) const
{
	const float *t = view.t;
	const float x = p.x, y = p.y, z = p.z;
	p.x = t[0] * x + t[3] * y + t[6] * z + t[ 9];
	p.y = t[1] * x + t[4] * y + t[7] * z + t[10];
	p.z = t[2] * x + t[5] * y + t[8] * z + t[11];
}

void Geometry::project(Point &p) const
{
	const float iz = 1.0f / p.z;   // een deling in plaats van twee
	const float xx = p.x * iz, yy = p.y * iz;
	p.sx = view.xc + (xx * view.zoomx + view.viewx);
	p.sy = view.yc - (yy * view.zoomy + view.viewy);
}

void Geometry::project_direct(Point &p) const
{
	p.sx = view.xc + p.x;
	p.sy = view.yc - p.y;
}

u32 Geometry::shade(u16 tex, int lumval) const
{
	const int color = load16(pal + (0x1000 | (tex & 0x3ff)) * 2);
	int r = color & 0x1f, g = (color >> 5) & 0x1f, b = (color >> 10) & 0x1f;
	r = (load16(xlat + ((r << 8) | lumval | 0x0000) * 2) >> 3) & 0x1f;
	g = (load16(xlat + ((g << 8) | lumval | 0x2000) * 2) >> 3) & 0x1f;
	b = (load16(xlat + ((b << 8) | lumval | 0x4000) * 2) >> 3) & 0x1f;
	return pal5(r) << 16 | pal5(g) << 8 | pal5(b);
}

void Geometry::reserve(GeoFrame &below, GeoFrame &above)
{
	below.max = 8192;   // gemeten: tot ~3500 van het spel zelf plus de extra baanvakken
	above.max = 2048;
	for (GeoFrame *f : {&below, &above}) {
		f->quads.reserve(f->max);
		f->order.reserve(f->max);
		f->batches.reserve(256);
	}
	keys.reserve(below.max);
	keys2.reserve(below.max);
	idx2.reserve(below.max);
}

void Geometry::emit(const Quad &q)
{
	if (out->quads.size() >= out->max) return;
	GeoQuad g;
	for (int i = 0; i < 4; i++) { g.x[i] = q.p[i]->sx; g.y[i] = q.p[i]->sy; }
	g.z = q.z == q.z ? q.z : 0.0f;   // NaN zou de sortering breken
	g.col = q.col;
	out->quads.push_back(g);
}

// Sorteer en sluit de vierhoeken van de huidige viewport af (ver eerst; gelijk: oudste eerst).
void Geometry::flush()
{
	const u32 end = out->quads.size();
	if (end == batch_start) return;
	// Stabiel op z, ver eerst: radixsorteren op de bits van het getal (sneller dan vergelijken).
	const u32 n = end - batch_start;
	out->order.resize(end);
	if (keys.size() < n) { keys.resize(n); keys2.resize(n); idx2.resize(n); }
	u32 *idx = out->order.data() + batch_start;
	u32 count[4][256] = {};   // alle vier tellingen in een keer
	for (u32 i = 0; i < n; i++) {
		const float z = out->quads[batch_start + i].z + 0.0f;   // -0 wordt +0
		u32 u;
		memcpy(&u, &z, 4);
		keys[i] = ~(u ^ ((u & 0x80000000u) ? 0xffffffffu : 0x80000000u));
		idx[i] = batch_start + i;
		const u32 key = keys[i];
		count[0][key & 255]++; count[1][(key >> 8) & 255]++; count[2][(key >> 16) & 255]++; count[3][key >> 24]++;
	}
	u32 *k = keys.data(), *kn = keys2.data(), *in = idx2.data();
	int rounds = 0;
	for (int pass = 0; pass < 4; pass++) {
		const int shift = 8 * pass;
		u32 *at = count[pass];
		if (at[(k[0] >> shift) & 255] == n) continue;   // overal dezelfde byte: niets te verplaatsen
		for (u32 i = 0, sum = 0; i < 256; i++) { const u32 c = at[i]; at[i] = sum; sum += c; }
		for (u32 i = 0; i < n; i++) {
			const u32 to = at[(k[i] >> shift) & 255]++;
			kn[to] = k[i];
			in[to] = idx[i];
		}
		std::swap(k, kn);
		std::swap(idx, in);
		rounds++;
	}
	if (rounds & 1) memcpy(in, idx, n * 4);   // na een oneven aantal staat het resultaat in de werkruimte
	GeoBatch b;
	b.x1 = std::max(view.x1, 0); b.x2 = std::min(view.x2, 495);
	b.y1 = std::max(view.y1, 0); b.y2 = std::min(view.y2, 383);
	b.first = batch_start; b.count = end - batch_start;
	out->batches.push_back(b);
	batch_start = end;
}

// Clip tegen de vier vlakken van het kijkveld: 0 onder, 1 boven, 2 links, 3 rechts.
void Geometry::clip_push(int level, const Quad &q)
{
	if (level == 4) { emit(q); return; }
	if (level == 0) {
		bool inside = true;
		for (int i = 0; inside && i < 4; i++) {
			const Point &p = *q.p[i];
			inside = !(p.y > p.z * view.a_bottom) && !(p.y < p.z * view.a_top) && !(p.x < p.z * view.a_left) && !(p.x > p.z * view.a_right);
		}
		if (inside) { emit(q); return; }
	}

	const float a = level == 0 ? view.a_bottom : level == 1 ? view.a_top : level == 2 ? view.a_left : view.a_right;
	const auto outside = [&](const Point &p) {
		switch (level) {
		case 0: return p.y > p.z * a;
		case 1: return p.y < p.z * a;
		case 2: return p.x < p.z * a;
		default: return p.x > p.z * a;
		}
	};
	const auto clip = [&](const Point &p1, const Point &p2) {
		const float c1 = level < 2 ? p1.y : p1.x, c2 = level < 2 ? p2.y : p2.x;
		const float t = (p2.z * a - c2) / ((p2.z - p1.z) * a - (c2 - c1));
		Point r;
		r.x = p1.x * t + p2.x * (1 - t);
		r.y = p1.y * t + p2.y * (1 - t);
		r.z = p1.z * t + p2.z * (1 - t);
		project(r);
		return r;
	};
	const auto push = [&](const Point &p0, const Point &p1, const Point &p2, const Point &p3) {
		clip_push(level + 1, Quad{{&p0, &p1, &p2, &p3}, q.z, q.col});
	};

	bool is_out[4];
	for (int i = 0; i < 4; i++) is_out[i] = outside(*q.p[i]);
	if (!is_out[0] && !is_out[1] && !is_out[2] && !is_out[3]) { clip_push(level + 1, q); return; }
	if (is_out[0] && is_out[1] && is_out[2] && is_out[3]) return;

	int i;
	for (i = 0; i < 4; i++)
		if (is_out[i] && !is_out[(i - 1) & 3]) break;

	const Point *pt[4];
	bool o[4];
	for (int j = 0; j < 4; j++) { pt[j] = q.p[(i + j) & 3]; o[j] = is_out[(i + j) & 3]; }

	if (o[1]) {
		if (o[2]) {
			const Point i1 = clip(*pt[2], *pt[3]), i2 = clip(*pt[3], *pt[0]);
			push(i1, *pt[3], i2, i2);
		} else {
			const Point i1 = clip(*pt[1], *pt[2]), i2 = clip(*pt[3], *pt[0]);
			push(i1, *pt[2], *pt[3], i2);
		}
	} else if (o[2]) {
		const Point i1 = clip(*pt[0], *pt[1]), i2 = clip(*pt[1], *pt[2]);
		push(i1, *pt[1], i2, i2);
		const Point i3 = clip(*pt[2], *pt[3]), i4 = clip(*pt[3], *pt[0]);
		push(i3, *pt[3], i4, i4);
	} else {
		const Point i1 = clip(*pt[0], *pt[1]), i2 = clip(*pt[3], *pt[0]);
		push(i1, *pt[1], *pt[2], *pt[3]);
		push(*pt[3], i2, i1, i1);
	}
}

void Geometry::push_object(u32 tex_adr, u32 poly_adr, u32 size, float &old_z)
{
	if (tex_adr == 0xffffffff || size >= 0x1000000) return;
	const bool ram = poly_adr & 0x800000;
	poly_adr &= 0x7fffff;
	if (!size || size > 0x10000) size = 0x10000;   // MAME: 0 = tot de eindmarkering

	Point old0, old1;
	old0.x = poly_float(ram, poly_adr + 0); old0.y = poly_float(ram, poly_adr + 1); old0.z = poly_float(ram, poly_adr + 2);
	old1.x = poly_float(ram, poly_adr + 3); old1.y = poly_float(ram, poly_adr + 4); old1.z = poly_float(ram, poly_adr + 5);
	transform_point(old0);
	transform_point(old1);
	poly_adr += 6;

	for (u32 i = 0; i < size; i++, poly_adr += 10) {
		const u32 flags = poly_word(ram, poly_adr);
		if (!(flags & 3)) break;
		u32 w[10];
		poly_read(ram, poly_adr + 1, w + 1, 9);
		if (flags & 0x1000) tex_adr++;
		const int lightmode = ((flags >> 17) & 15) | ((flags & 0x00400000) ? 0x80 : 0);
		const int link = (flags >> 8) & 3;

		Point p0, p1;
		p0.x = u2f(w[4]); p0.y = u2f(w[5]); p0.z = u2f(w[6]);
		p1.x = u2f(w[7]); p1.y = u2f(w[8]); p1.z = u2f(w[9]);
		transform_point(p0);
		if ((flags & 3) == 2) p1 = p0;   // driehoek: een keer rekenen
		else transform_point(p1);

		bool visible = link != 0;
		if (visible && !(flags & 0x4000)) {
			const float x1 = old0.x - old1.x, y1 = old0.y - old1.y, z1 = old0.z - old1.z;
			const float x2 = p0.x - old1.x, y2 = p0.y - old1.y, z2 = p0.z - old1.z;
			const float det = old1.x * (y1 * z2 - y2 * z1) + old1.y * (z1 * x2 - z2 * x1) + old1.z * (x1 * y2 - x2 * y1);
			if (det > 0) visible = false;
		}

		float z_of_quad = 0.0f;
		if (visible) {
			Quad q{{&old1, &old0, &p0, &p1}, 0.0f, 0};
			switch ((flags >> 10) & 3) {
			case 0: q.z = old_z; break;
			case 1: q.z = old_z = std::min(std::min(std::min(old1.z, old0.z), p0.z), p1.z); break;
			case 2: q.z = old_z = std::max(std::max(std::max(old1.z, old0.z), p0.z), p1.z); break;
			default: q.z = 0.0f; break;
			}
			z_of_quad = q.z;

			// Alle hoekpunten buiten hetzelfde vlak: niets te belichten of te knippen (old_z is al bijgewerkt).
			const auto all_out = [&](auto test) { return test(old0) && test(old1) && test(p0) && test(p1); };
			if (all_out([&](const Point &p) { return p.y > p.z * view.a_bottom; }) || all_out([&](const Point &p) { return p.y < p.z * view.a_top; }) ||
				all_out([&](const Point &p) { return p.x < p.z * view.a_left; }) || all_out([&](const Point &p) { return p.x > p.z * view.a_right; }))
				visible = false;
		}
		if (visible) {
			Quad q{{&old1, &old0, &p0, &p1}, z_of_quad, 0};

			const u16 tex = tex_word(tex_adr);
			int lumval = 0x3f;   // HUD-achtige vlakken (0x400): onbelicht, dus ook niet uitrekenen
			if (!(tex & 0x400)) {
				// normaal draaien en normaliseren
				const float nx = u2f(w[1]), ny = u2f(w[2]), nz = u2f(w[3]);
				const float *t = view.t;
				Vec n{t[0] * nx + t[3] * ny + t[6] * nz, t[1] * nx + t[4] * ny + t[7] * nz, t[2] * nx + t[5] * ny + t[8] * nz};
				const float inv = inv_sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
				n.x *= inv; n.y *= inv; n.z *= inv;

				const Light &lp = view.lights[lightmode];
				const float dif = n.x * view.light.x + n.y * view.light.y + n.z * view.light.z;
				float spec = 0.0f;
				if (view.spec && lp.p != 0 && lp.s > 0.0f) {
					float s = (2.0f * dif * n.z) - view.light.z;
					if (s > 0.0f) {
						if (lp.p >= 2) s *= s;
						if (lp.p >= 4) s *= s;
						if (lp.p >= 7) s *= s;
						spec = std::min(s * lp.s, 1.0f);
					}
				}
				const float ln = lp.a + lp.d * std::max(0.0f, dif) + spec;
				lumval = (int)(255.0f * std::min(1.0f, ln)) >> 2;
				lumval = lumval > 0x3f ? 0x3f : lumval < 0 ? 0 : lumval;

			}
			q.col = shade(tex, lumval);
			if (((tex >> 10) & 3) == 1 && (frame & 1))   // knipperen: kanalen doordraaien
				q.col = (q.col & 0x0000ff) << 16 | (q.col & 0xff0000) >> 8 | (q.col & 0x00ff00) >> 8;
			if (flags & 0x2000) q.col |= GEO_MOIRE;

			emitted++;
			need(old1); need(old0); need(p0); need(p1);
			clip_push(0, q);
		}

		switch (link) {
		case 0:
		case 2: old0 = p0; old1 = p1; break;
		case 1: old1 = p0; break;
		case 3: old0 = p1; break;
		}
	}
}

u32 Geometry::push_direct(u32 off)
{
	u32 tex_adr = readi(off + 2);
	Point old0, old1;
	old0.x = readf(off + 6); old0.y = readf(off + 8); old0.z = readf(off + 10);
	old1.x = readf(off + 14); old1.y = readf(off + 16); old1.z = readf(off + 18);
	project_direct(old0);
	project_direct(old1);
	off += 18;

	for (int n = 0; n < 0x8000; n++) {
		const u32 flags = readi(off + 2);
		const int type = flags & 3;
		if (!type) break;
		if (flags & 0x1000) tex_adr++;
		const u32 lum = readi(off + 4);

		Point p0, p1;
		float z;
		p0.x = readf(off + 8); p0.y = readf(off + 10); p0.z = readf(off + 12);
		if (type == 2) {
			z = p0.z;
			p1 = p0;
			off += 12;
		} else {
			p1.x = readf(off + 16); p1.y = readf(off + 18); p1.z = readf(off + 20);
			z = readf(off + 14);
			off += 20;
		}
		const int link = (flags >> 8) & 3;
		project_direct(p0);
		project_direct(p1);

		if (link) {
			Quad q{{&old1, &old0, &p0, &p1}, z, 0};
			int lumval = (int)((float)(lum >> 24) * 2.0f) >> 2;
			lumval = lumval > 0x3f ? 0x3f : lumval < 0 ? 0 : lumval;
			const u16 tex = tex_word(tex_adr);
			q.col = shade(tex, lumval);
			bool draw = true;
			if (flags & 0x2000) {
				q.col |= GEO_MOIRE;
				if ((tex & 0x3ff) == 0) {
					const u16 v = load16(pal);
					int r = pal5(v & 0x1f), g = pal5((v >> 5) & 0x1f), b = pal5((v >> 10) & 0x1f);
					if (!(v & 0x8000)) { r >>= 1; g >>= 1; b >>= 1; }
					q.col = GEO_MOIRE | r << 16 | g << 8 | b;
				}
				if (old1.sx == old0.sx && old0.sx == p0.sx && p0.sx == p1.sx &&
					old1.sy == old0.sy && old0.sy == p0.sy && p0.sy == p1.sy) draw = false;
			}
			if (draw) emit(q);   // schermcoordinaten: niet tegen het kijkveld clippen
		}

		switch (link) {
		case 0:
		case 2: old0 = p0; old1 = p1; break;
		case 1: old1 = p0; break;
		case 3: old0 = p1; break;
		}
	}
	return off + 4;
}

u32 Geometry::skip_direct(u32 off) const
{
	off += 18;
	for (int n = 0; n < 0x8000; n++) {
		const int type = readi(off + 2) & 3;
		if (!type) break;
		off += type == 2 ? 12 : 20;
	}
	return off + 4;
}

// een woord uit de adresruimte van de V60, alleen geheugen (ROM of RAM)
static u32 peek(const Machine &m, u32 a)
{
	const u8 *p = m.bus.rd[(a >> 16) & 0xff];
	return p && (a & 0xffff) <= 0xfffc ? load32(p + (a & 0xffff)) : 0;
}

// De vakken die het spel nu tekent staan op 0x501cc0 (aantal, dan vaknummers), de tabel met per vak een
// lijst op 0x501948. Een object: model, kleuren, aantal vlakken; een model 0 sluit de lijst.
void Geometry::far_prepare()
{
	far_pending = false;
	near_count = 0;
	const u8 *ram = machine->ram_b.data();
	const int count = ram[0x1cc0];
	const u32 table = load32(ram + 0x1948);
	if (!far_budget || count < 1 || count > 25 || !table) return;
	for (int i = 0; i < count; i++) {
		u32 record = peek(*machine, table + ram[0x1cc1 + i] * 4);
		if (!record || record == 0xffffffff) continue;
		for (; near_count < MAX_NEAR; record += 12) {
			const u32 polygon = peek(*machine, record);
			if (!polygon) break;
			near_poly[near_count++] = polygon;
		}
	}
	far_pending = near_count > 0;
}

// De vakken rond die van het spel erbij, eerst de eerste ring, tot het budget op is.
void Geometry::far_draw()
{
	far_pending = false;
	const u8 *ram = machine->ram_b.data();
	const int count = ram[0x1cc0];
	const u32 table = load32(ram + 0x1948);
	u8 done[256] = {};
	for (int i = 0; i < count; i++) done[ram[0x1cc1 + i]] = 1;
	const u32 start = emitted;
	u32 cost = 0;      // volgens de tabel, ook van wat buiten beeld valt: begrenst de rekentijd
	float old_z = 0;   // eigen volgorde-geheugen, dat van het spel blijft zoals het was
	const u32 cost_max = far_budget * 3;
	const auto more = [&] { return emitted - start < far_budget && cost < cost_max; };
	for (int ring = 1; ring <= 6 && more(); ring++) {
		u8 next[256];
		int n = 0;
		for (int cell = 0; cell < 256; cell++) {
			if (done[cell]) continue;
			const int x = cell & 15, y = cell >> 4;
			bool touches = false;
			for (int dy = -1; dy <= 1 && !touches; dy++)
				for (int dx = -1; dx <= 1; dx++)
					if (x + dx >= 0 && x + dx < 16 && y + dy >= 0 && y + dy < 16 && done[(y + dy) * 16 + x + dx]) touches = true;
			if (touches) next[n++] = cell;
		}
		for (int i = 0; i < n; i++) done[next[i]] = 1;
		for (int i = 0; i < n && more(); i++) {
			u32 record = peek(*machine, table + next[i] * 4);
			if (!record || record == 0xffffffff) continue;
			for (int guard = 0; guard < 256 && more(); guard++, record += 12) {
				const u32 polygon = peek(*machine, record);
				if (!polygon) break;
				// ver achter de camera: niet eens uitrekenen
				const bool ram = polygon & 0x800000;
				const u32 at = polygon & 0x7fffff;
				u32 w[3];
				poly_read(ram, at, w, 3);
				Point first;
				first.x = u2f(w[0]); first.y = u2f(w[1]); first.z = u2f(w[2]);
				transform_point(first);
				if (first.z < -300.0f) continue;
				const u32 size = peek(*machine, record + 8);
				cost += size < 4096 ? size : 4096;
				push_object(peek(*machine, record + 4), polygon, 0, old_z);
			}
		}
	}
	far_added = emitted - start;
}

void Geometry::walk(const Machine &m, GeoFrame &below, GeoFrame &above)
{
	machine = &m;
	far_added = 0;
	below.clear();
	above.clear();
	if ((m.listctl[1] & 0x1f) != 0x1f) return;
	list = m.disp.data() + (m.listctl[0] & 0x40 ? 0x10000 : 0);
	pal = m.pal.data();
	xlat = m.xlat.data();
	frame = m.frame;
	far_prepare();

	// Twee rondes: eerst alles onder de HUD (0x01 en 0x02), dan alleen 0x41 als die voorkomt.
	bool have_above = false;
	for (int pass = 0; pass < 2; pass++) {
		if (pass && !have_above) break;
		out = pass ? &above : &below;
		batch_start = 0;
		for (int i = 0; i < 12; i++) view.t[i] = (i == 0 || i == 4 || i == 8) ? 1.0f : 0.0f;
		float old_z = 0;
		u32 off = 0;
		bool done = false;
		while (!done && off < 0x8000) {
			switch ((s32)readi(off)) {
			case 0: off += 2; break;
			case 1:
				if (pass == 0) {
					const u32 poly = readi(off + 4);
					push_object(readi(off + 2), poly, readi(off + 6), old_z);
					// het eerste stuk baan: camera en licht staan goed, teken de vakken eromheen erbij
					if (far_pending)
						for (int i = 0; i < near_count; i++)
							if (near_poly[i] == poly) { far_draw(); break; }
				}
				off += 8;
				break;
			case 0x41:
				have_above = true;
				if (pass == 1) push_object(readi(off + 2), readi(off + 4), readi(off + 6), old_z);
				off += 8;
				break;
			case 2: off = pass == 0 ? push_direct(off) : skip_direct(off); break;
			case 3:
				flush();
				view.xc = readi16(off + 4);
				view.yc = 383 - (readi16(off + 6) - 39);
				view.x1 = readi16(off + 8);
				view.y2 = 383 - (readi16(off + 10) - 39);
				view.x2 = readi16(off + 12);
				view.y1 = 383 - (readi16(off + 14) - 39);
				frustum();
				off += 16;
				break;
			case 4: {
				const u32 adr = readi(off + 2), len = readi(off + 4) + 1;
				if (len > 0x8000) { done = true; break; }
				for (u32 i = 0; i < len && i < 0x4000; i++)
				{
					const u32 k = wrap_tex(adr + i);
					if (k < TGP_WORDS) tgp_ram[k] = readw(off + 6 + 2 * i);
				}
				off += 6 + len * 2;
				break;
			}
			case 5: {
				const u32 adr = readi(off + 2), len = readi(off + 4);
				if (len > 0x8000) { done = true; break; }
				for (u32 i = 0; i < len && i < 0x4000; i++)
				{
					if (poly_ram.empty()) poly_ram.assign(0x40000, 0);
					poly_ram[(adr - 0x800000 + i) & 0x3ffff] = readi(off + 2 * i + 6);
				}
				off += 6 + len * 2;
				break;
			}
			case 6: {
				const u32 adr = readi(off + 2), len = readi(off + 4);
				if (len > 0x8000) { done = true; break; }
				for (u32 i = 0; i < len && i < 0x4000; i++) {
					const u32 v = readi(off + 6 + i * 2);
					Light &l = view.lights[(adr + i) & 0xff];
					l.d = float(v & 0xff) / 255.0f;
					l.a = float((v >> 8) & 0xff) / 255.0f;
					l.s = float((v >> 16) & 0xff) / 255.0f;
					l.p = (v >> 24) & 0xff;
				}
				off += 6 + len * 2;
				break;
			}
			case 7: view.spec = readi(off + 2) & 1; off += 4; break;
			case 8: off += 4; break;
			case 9:
				view.zoomx = readf(off + 2) * 4;
				view.zoomy = readf(off + 4) * 4;
				frustum();
				off += 6;
				break;
			case 0xa: {
				const float x = readf(off + 2), y = readf(off + 4), z = readf(off + 6);
				const float inv = inv_sqrt(x * x + y * y + z * z);
				view.light = {x * inv, y * inv, z * inv};
				off += 8;
				break;
			}
			case 0xb:
				for (int i = 0; i < 12; i++) view.t[i] = readf(off + 2 + 2 * i);
				off += 26;
				break;
			case 0xc:
				view.viewx = readf(off + 2);
				view.viewy = readf(off + 4);
				frustum();
				off += 6;
				break;
			default: done = true; break;   // 0xf = einde
			}
		}
		flush();
	}
}
