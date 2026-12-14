// pc-versie van de kern: draait N frames zonder beeld en meldt wat er gebeurt.
// Gebruik: vrhost DATAMAP [frames] [--race] [--no-idle] [--trace N] [--dpram bestand]
//          [--geo] [--shot N voorvoegsel]...   (--geo: 3D-geometrie meerekenen; --shot: beeld na frame N)
#include <chrono>
#include <string>
#include "../core/logo.h"
#include "../core/autoplay.h"
#include "../core/check.h"
#include "raster.h"

static Geometry geo;
static GeoFrame below, above;
static u64 lists = 0, quads = 0, quads_max = 0;
static void walk(Machine &m)
{
	geo.walk(m, below, above);
	const u64 n = below.quads.size() + above.quads.size();
	lists++;
	quads += n;
	if (n > quads_max) quads_max = n;
}

static std::vector<u8> load_all(const std::string &p)   // ontbreekt: leeg
{
	std::vector<u8> v;
	if (FILE *f = fopen(p.c_str(), "rb")) {
		fseek(f, 0, SEEK_END);
		v.resize(ftell(f));
		fseek(f, 0, SEEK_SET);
		if (fread(v.data(), 1, v.size(), f) != v.size()) fatalerror("kan %s niet lezen\n", p.c_str());
		fclose(f);
	}
	return v;
}

static void write_ppm(const std::string &p, const std::vector<u32> &fb)
{
	FILE *o = fopen(p.c_str(), "wb");
	if (!o) fatalerror("kan %s niet schrijven\n", p.c_str());
	fprintf(o, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
	for (u32 c : fb) { const u8 rgb[3] = {(u8)(c >> 16), (u8)(c >> 8), (u8)c}; fwrite(rgb, 1, 3, o); }
	fclose(o);
}

static std::vector<u8> load(const std::string &p, size_t size)
{
	std::vector<u8> v(size);
	FILE *f = fopen(p.c_str(), "rb");
	if (!f || fread(v.data(), 1, size, f) != size) fatalerror("kan %s niet lezen\n", p.c_str());
	fclose(f);
	return v;
}

int main(int argc, char **argv)
{
	if (argc < 2) fatalerror("gebruik: %s DATAMAP [frames] [--no-idle] [--trace N] [--dpram bestand]\n", argv[0]);
	const std::string d = std::string(argv[1]) + "/";
	int frames = 600; long trace = 0; bool tgptrace = false, race = false; bool idle = true; const char *dpram = nullptr, *tiledump = nullptr, *pagefile = nullptr, *soundfile = nullptr;
	bool use_geo = false, wide = false;
	const char *nvram = nullptr;   // records/instellingen van de Cube (data.nvram)
	int logo_at = 0; const char *logo_file = nullptr;   // SEGA-logo uit het demoscherm, voor het startbeeld op de Cube
	unsigned gas_from = 720;
	std::vector<std::pair<unsigned, int>> wheel;   // vanaf frame, stuurstand
	std::vector<std::pair<unsigned, unsigned>> taps;   // gas kort intrappen op [van, tot)
	std::vector<std::pair<int, std::string>> shots;
	struct Press { unsigned at, in0, in1; };
	std::vector<Press> presses;   // knoppen van de kast (testmenu), 8 frames ingedrukt
	for (int i = 2; i < argc; i++) {
		const std::string a = argv[i];
		if (a == "--no-idle") idle = false;
		else if (a == "--race") race = true;
		else if (a == "--geo") use_geo = true;
		else if (a == "--far" && i + 1 < argc) geo.far_budget = atoi(argv[++i]);
		else if (a == "--logo" && i + 2 < argc) { use_geo = true; logo_at = atoi(argv[i + 1]); logo_file = argv[i + 2]; i += 2; }
		else if (a == "--wide") wide = true;   // de breedbeeldstand van het spel zelf
		else if (a == "--pages" && i + 1 < argc) { use_geo = true; pagefile = argv[++i]; }
		else if (a == "--gas" && i + 1 < argc) gas_from = atoi(argv[++i]);
		else if (a == "--wheel" && i + 2 < argc) { wheel.push_back({(unsigned)atoi(argv[i + 1]), (int)strtol(argv[i + 2], nullptr, 0)}); i += 2; }
		else if (a == "--press" && i + 3 < argc) { presses.push_back({(unsigned)atoi(argv[i + 1]), (unsigned)strtoul(argv[i + 2], nullptr, 0), (unsigned)strtoul(argv[i + 3], nullptr, 0)}); i += 3; }
		else if (a == "--nvram" && i + 1 < argc) nvram = argv[++i];
		else if (a == "--tap" && i + 1 < argc) { const unsigned t = atoi(argv[++i]); taps.push_back({t, t + 20}); }
		else if (a == "--shot" && i + 2 < argc) { use_geo = true; shots.push_back({atoi(argv[i + 1]), argv[i + 2]}); i += 2; }
		else if (a == "--tgptrace") tgptrace = true;
		else if (a == "--sound" && i + 1 < argc) soundfile = argv[++i];
		else if (a == "--trace" && i + 1 < argc) trace = atol(argv[++i]);
		else if (a == "--tiles" && i + 1 < argc) tiledump = argv[++i];
		else if (a == "--dpram" && i + 1 < argc) dpram = argv[++i];
		else frames = atoi(argv[i]);
	}
	static auto prog = load(d + "prog.bin", 0x100000), boot = load(d + "boot.bin", 0x40000),
		bank = load_all(d + "bank.bin"), tp = load(d + "tgpprog.bin", 0x2000),
		tt = load(d + "tgptab.bin", 0x40000), td = load_all(d + "tgpdata.bin"),
		px = load_all(d + "progx.bin"),
		ee = load(d + "eeprom.bin", 0x80);
	static Machine m;
	Roms roms{prog.data(), boot.data(), bank.data(), tp.data(), tt.data(), td.data(), ee.data()};
	if (!px.empty()) roms.progx = px.data();
	roms.bank_size = bank.size();
	roms.tgpdata_size = td.size();
	m.init(roms);
	m.idle_skip = idle;
	static FILE *sound_out;
	static Machine *mp;
	if (soundfile) { sound_out = fopen(soundfile, "w"); mp = &m; m.on_sound = [](u8 b) { fprintf(sound_out, "%u %02x\n", mp->frame, b); }; }
	if (dpram) { auto v = load(dpram, 0x800); memcpy(m.dpram, v.data(), 0x800); }

	if (trace) {   // alleen de V60-adressen, om naast een MAME-trace te leggen
		for (long n = 0; n < trace; ) {
			if (!BIT(m.irq_mask, 1) && n % 34775 == 0) { m.irq_status |= 2; m.cpu.set_irq(ASSERT_LINE); }
			printf("%06X\n", m.cpu.pc() & 0xffffff);
			n += m.cpu.run(1);
		}
		return 0;
	}

	if (tgptrace) m.tgp.on_exec = [](u16 pc) { printf("%04X\n", pc); };
	static std::vector<u8> poly, touched(Geometry::PAGES, 0);
	static TileLayer tiles;
	std::vector<u32> fb;
	if (use_geo) {
		poly = load_all(d + "poly.bin");
		geo.init(poly.data(), poly.size());
		geo.touched = touched.data();
		tiles.init(m.tiles.data(), m.chars.data());
		geo.reserve(below, above);
		m.on_list = walk;
	}
	if (nvram)
		if (FILE *f = fopen(nvram, "rb")) { if (fread(m.ram_a.data(), 1, m.ram_a.size(), f) != m.ram_a.size()) fprintf(stderr, "nvram te kort\n"); fclose(f); }
	const auto t0 = std::chrono::steady_clock::now();
	u64 v0 = 0, g0 = 0;
	for (int f = 0; f < frames; f++) {
		if (race) autoplay(m, gas_from);
		if (m.frame > 200) m.ram_a[0xdc8b] = wide;   // monitorstand van het spel: 0 = 4:3, 1 = 16:9
		for (const auto &w : wheel)
			if (m.frame >= w.first) m.dpram[0] = w.second;
		if (!taps.empty() && !race) m.dpram[1] = 0x01;   // na een tik ook weer loslaten
		for (const auto &t : taps)
			if (m.frame >= t.first && m.frame < t.second) m.dpram[1] = 0xf0;
		if (!presses.empty()) {
			unsigned in0 = 0xff, in1 = 0xff;
			for (const Press &q : presses)
				if (m.frame >= q.at && m.frame < q.at + 8) { in0 &= ~q.in0; in1 &= ~q.in1; }
			m.dpram[8] = in0; m.dpram[9] = in1;
		}
		m.run_frame();
		if (logo_file && logo_at == f + 1) {
			// big-endian wegschrijven, voor de GameCube
			std::vector<u32> out = logo_extract(below, above);
			printf("logo: %u vlakken\n", out[0]);
			for (u32 &w : out) w = __builtin_bswap32(w);
			if (FILE *o = fopen(logo_file, "wb")) { fwrite(out.data(), 4, out.size(), o); fclose(o); }
		}
		for (const auto &s : shots)
			if (s.first == f + 1) {
				compose(fb, tiles, m.pal.data(), below, above);
				write_ppm(s.second + std::to_string(f + 1) + ".ppm", fb);
				printf("beeld %d: %zu vierhoeken, %zu viewports, extra baan %u\n", f + 1, below.quads.size(), below.batches.size(), geo.far_added);
			}
		if (f % 120 == 119) {
			printf("frame %5d  pc %06X  V60 %6llu/frame  TGP %6llu/frame  irqmask %02x\n", f + 1, m.cpu.pc() & 0xffffff,
				(unsigned long long)((m.v60_instr - v0) / 120), (unsigned long long)((m.tgp.executed - g0) / 120), m.irq_mask);
			v0 = m.v60_instr; g0 = m.tgp.executed;
		}
	}
	if (tiledump) {   // tegel- en tekenraam, voor tools/tiles.py
		FILE *o = fopen(tiledump, "wb");
		fwrite(m.tiles.data(), 1, m.tiles.size(), o);
		fwrite(m.chars.data(), 1, m.chars.size(), o);
		fclose(o);
	}
	if (use_geo) {
		int pages = 0;
		for (u8 t : touched) pages += t;
		printf("geometrie: %llu lijsten, gemiddeld %llu vierhoeken, max %llu; polygoon-ROM geraakt: %d KB van %zu\n",
			(unsigned long long)lists, (unsigned long long)(lists ? quads / lists : 0), (unsigned long long)quads_max, pages * 4, poly.size() / 1024);
		if (pagefile) {   // deelverzameling voor de Dolphin-test: aantal, paginanummers, pagina's
			FILE *o = fopen(pagefile, "wb");
			std::vector<u16> list;
			for (u32 i = 0; i < Geometry::PAGES; i++) if (touched[i]) list.push_back(i);
			const u32 n = list.size();
			const u8 be[4] = {u8(n >> 24), u8(n >> 16), u8(n >> 8), u8(n)};
			fwrite(be, 1, 4, o);
			for (u16 i : list) { const u8 b[2] = {u8(i >> 8), u8(i)}; fwrite(b, 1, 2, o); }
			for (u16 i : list) fwrite(poly.data() + i * Geometry::PAGE, 1, Geometry::PAGE, o);
			fclose(o);
		}
	}
	printf("controlesom na %d frames: %08X\n", frames, state_checksum(m));
	const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	printf("%d frames in %.3f s = %.0f fps (arcade: 57.5)\n", frames, s, frames / s);
}
