// Virtua Racing op de GameCube: kern + geometrie + GX-weergave + controller. Nog geen geluid.
// Zonder invoer draait de attract-modus. Alleen met autotest.txt (en in TEST) speelt hij zichzelf
// (core/autoplay.h) om te meten. Records en instellingen gaan tussen races naar de SD.
// Release: data van /apps/vrbench/data (origineel) of .../pack (extra banen) op SD, plus een log.
// TEST=1 (Dolphin, geen SD): data ingebakken (gc/data.S), met alleen de geraakte modelpagina's.
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <malloc.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
extern "C" void __exception_setreload(int seconds);
#include <new>
#ifndef EMBED_ROMS
#include <fat.h>
#include <sdcard/gcsd.h>
#include <sys/stat.h>
#endif
#include "../core/autoplay.h"
#include "../core/check.h"
#include "../core/logo.h"
#include "../core/romset.h"
#ifndef EMBED_ROMS
extern "C" {
#include "dolfile.h"   // uit gcsh: een .dol van de SD starten
}
#endif
#include "video.h"
#include "audio.h"
#include "menu.h"
#include "../core/sound/board.h"

#define APPDIR "sd:/apps/vrbench"
#ifdef EMBED_ROMS
extern "C" const u8 rom_prog[], rom_boot[], rom_bank[], rom_tgpprog[], rom_tgptab[], rom_tgpdata[], rom_eeprom[], rom_polysub[];
#ifdef PACK
extern "C" const u8 rom_progx[];
#endif
#endif

// Ook uit te lezen via de GDB-stub van Dolphin (tools/dolphin.py).
struct BenchResult { u32 magic, frames, avg_us, max_us, checksum, v60_per_frame, tgp_per_frame, over_budget, shot_addr, shot_w, shot_h, misses; };
extern "C" BenchResult bench_result;
BenchResult bench_result;

static Machine machine;
static Roms roms;   // blijft staan: MAIN MENU start het bord opnieuw op
static Geometry geo;
static Settings settings;
static GeoFrame below, above;
static TileLayer tiles;
static bool have_sd = false;
// ook door tools/dolphin.py uitgelezen (GDB-stub), vandaar extern
extern "C" char logbuf[4096];
char logbuf[4096];
static unsigned loglen = 0;

// Scherm (alleen tijdens het laden) + logbestand op SD.
static bool console = false;   // Y vasthouden bij het starten: opstartteksten in beeld
static void *console_fb;
static void say(const char *fmt, ...)
{
	char line[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	if (console) fputs(line, stdout);   // na video_init hoort het scherm bij het spel
	const unsigned n = strlen(line);
	// Tijdens het spelen gaat er niets naar de SD: is de buffer vol, dan vervalt de oudste helft. De laatste
	// regels (een vastloper) moeten er altijd in passen.
	while (loglen + n >= sizeof logbuf) {
		const unsigned cut = loglen / 2 + 1;
		memmove(logbuf, logbuf + cut, loglen - cut);
		loglen -= cut;
	}
	memcpy(logbuf + loglen, line, n);
	loglen += n;
	logbuf[loglen] = 0;
}

static void log_flush()
{
	if (!have_sd || !loglen) return;
	if (FILE *f = fopen(APPDIR "/log.txt", "a")) {
		fwrite(logbuf, 1, loglen, f);
		fclose(f);
		loglen = 0;
	}
}

// Elk einde van het programma in het verslag, met de keten van aanroepen (addr2line op vrbench.elf).
static void *spare;   // wat ruimte om nog te kunnen schrijven als het geheugen op is
static void end_log(const char *why)
{
	static bool busy = false;   // abort tijdens het wegschrijven mag niet opnieuw hier beginnen
	if (busy) return;
	busy = true;
	free(spare);
	spare = nullptr;
	const struct mallinfo mi = mallinfo();
	say(" EXIT via %s, free %u + arena %u; call chain:", why, (unsigned)mi.fordblks, (unsigned)SYS_GetArena1Size());
	const u32 *sp;
	__asm__ volatile("mr %0,1" : "=r"(sp));
	for (int i = 0; i < 16 && !((u32)sp & 3) && (u32)sp >= 0x80003000u && (u32)sp < 0x817ffff8u; i++, sp = (const u32 *)sp[0]) say(" %08x", (unsigned)sp[1]);
	say("\n");
	log_flush();
}
extern "C" void __real_abort(void) __attribute__((noreturn));
extern "C" void __real_exit(int) __attribute__((noreturn));
extern "C" void __wrap_abort(void) { end_log("abort"); __real_abort(); }
extern "C" void __wrap_exit(int code) { end_log("exit"); __real_exit(code); }
extern "C" void core_log(const char *fmt, ...)
{
	char line[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	say(" core: %s\n", line);
	log_flush();
}

// De tekstconsole in beeld brengen (die staat normaal uit).
static void show_console()
{
	if (console) return;
	console = true;
	if (console_fb) {
		printf("\x1b[2J");   // na video_init staat er nog een spelbeeld in
		VIDEO_SetNextFramebuffer(console_fb);
		VIDEO_SetBlack(false);
		VIDEO_Flush();
	}
}

// Melding laten staan tot A of START (of 60 s).
static void wait_for_button()
{
	for (int i = 0; i < 60 * 60; i++) {
		VIDEO_WaitVSync();
		PAD_ScanPads();
		u32 down = 0;
		for (int port = 0; port < 4; port++) down |= PAD_ButtonsDown(port);
		if (down & (PAD_BUTTON_A | PAD_BUTTON_START)) break;
	}
}

static void fatal(const char *what)
{
	show_console();
	say(" ERROR: %s\n\n Press A to quit.\n", what);
	log_flush();
	wait_for_button();
	exit(1);
}

// ---- polygoon-modellen: 16 MB in ARAM, een cache van pagina's in MEM1 ---------------------------------
static u32 aram_base, aram_bytes;
static u8 *cache;
static u32 cache_slots, cache_next, cache_misses;
static u64 cache_miss_ticks;
static u16 slot_page[8192];
static u8 zero_page[Geometry::PAGE] __attribute__((aligned(32)));
static u8 ff_page[Geometry::PAGE] __attribute__((aligned(32)));
// waar elke pagina van poly.bin in ARAM staat; lege pagina's (alles 0 of alles FF) nemen geen plek in
enum : u16 { PAGE_ZERO = 0xffff, PAGE_FF = 0xfffe };
static u16 aram_page[Geometry::PAGES];

static void aram_dma(int dir, void *mem, u32 offset, u32 len)
{
	AR_StartDMA(dir, (u32)MEM_VIRTUAL_TO_PHYSICAL(mem), aram_base + offset, len);
	while (AR_GetDMAStatus()) {}
}

static const u8 *fetch_page(u32 page)
{
	const u16 at = aram_page[page];
	if (at == PAGE_ZERO) return geo.pages[page] = zero_page;
	if (at == PAGE_FF) return geo.pages[page] = ff_page;
	const u32 slot = cache_next;
	cache_next = slot + 1 == cache_slots ? 0 : slot + 1;
	if (slot_page[slot] != 0xffff) geo.pages[slot_page[slot]] = nullptr;
	u8 *mem = cache + slot * Geometry::PAGE;
	const u64 t0 = gettime();
	DCInvalidateRange(mem, Geometry::PAGE);
	aram_dma(AR_ARAMTOMRAM, mem, at * Geometry::PAGE, Geometry::PAGE);
	cache_miss_ticks += gettime() - t0;
	slot_page[slot] = page;
	cache_misses++;
	return geo.pages[page] = mem;
}

static void aram_setup()
{
	AR_Init(nullptr, 0);
	aram_base = AR_GetBaseAddress();
	aram_bytes = AR_GetSize() - aram_base;
	memset(aram_page, 0xff, sizeof aram_page);   // PAGE_ZERO
	memset(ff_page, 0xff, sizeof ff_page);
}

// Wat er echt nog te krijgen is, in KB: mallinfo telt teruggegeven geheugen op de Cube niet altijd mee.
static u32 free_kb()
{
	u32 total = 0, n = 0;
	void *got[64];
	for (u32 size = 1 << 20; size >= 16 << 10; size /= 2)
		while (n < 64 && (got[n] = malloc(size))) { total += size; n++; }
	while (n) free(got[--n]);
	return total >> 10;
}

static void cache_setup()
{
	// wat er over is, met een marge voor de rest
	for (u32 kb = 8192; kb >= 1024 && !cache; kb -= 256) {
		cache = (u8 *)memalign(32, kb << 10);
		if (cache) cache_slots = (kb << 10) / Geometry::PAGE;
		if (cache) {
			// 768 KB moet vrij blijven (bestanden opslaan). volatile: anders haalt de compiler het aanvragen en
			// meteen teruggeven weg, neemt "gelukt" aan, en houdt de cache bijna alles (vastloper 14-12-2026).
			void *volatile probe = malloc(768 << 10);
			if (!probe) { free(cache); cache = nullptr; }
			free(probe);
		}
	}
	if (!cache) fatal("Not enough memory for the model cache");
	memset(slot_page, 0xff, sizeof slot_page);
}

static u64 geo_ticks = 0;
static void on_list(Machine &m)
{
	const u64 t = gettime();
	geo.walk(m, below, above);
	geo_ticks += gettime() - t;
}

#ifndef EMBED_ROMS
// fatInitDefault kiest op de Cube een ander apparaat: zelf de SD-adapters langs (zoals gcsh).
static bool mount_sd()
{
	DISC_INTERFACE *ifs[] = {&__io_gcsd2, &__io_gcsdb, &__io_gcsda, &__io_gcode};   // SD2SP2, SD Gecko B en A, GC Loader
	for (unsigned i = 0; i < sizeof ifs / sizeof *ifs; i++) {
		if (!(ifs[i]->startup(ifs[i]) && ifs[i]->isInserted(ifs[i]) && fatMountSimple("sd", ifs[i])))
			continue;
		struct stat st;
		if (stat(APPDIR, &st) == 0) return true;
		fatUnmount("sd");
		ifs[i]->shutdown(ifs[i]);
	}
	return false;
}

static void convert_progress(const char *file, u32 done, u32 total)
{
	static u32 shown = ~0u;
	if ((done >> 9) == shown) return;
	shown = done >> 9;
	printf("\r   %-12s %3u%%   ", file, (unsigned)(done * 100 / total));
}

// Ontbreken de speelbestanden, dan uit de zips van de gebruiker maken (eenmalig).
static void prepare_set(const char *romdir, const char *outdir, bool extended)
{
	if (romset_present(outdir, extended) || !romset_has_zips(romdir)) return;
	show_console();
	say("\n First start: converting the %s ROM set.\n This takes a minute or two. Do not power off.\n\n", extended ? "extended" : "original");
	const u64 t0 = gettime();
	const std::string error = romset_build(romdir, outdir, extended, convert_progress);
	printf("\n");
	if (error.empty()) say(" done in %u s\n", (unsigned)(ticks_to_millisecs(gettime() - t0) / 1000));
	else if (!extended) fatal(error.c_str());
	else {   // zonder de extra banen kan er gewoon gespeeld worden
		say(" ERROR: %s\n\n Press A to continue without the extra courses.\n", error.c_str());
		log_flush();
		wait_for_button();
	}
}

static u32 file_size(const char *path)
{
	struct stat st;
	return stat(path, &st) == 0 ? st.st_size : 0;
}

static const u8 *load(const char *dir, const char *name, u32 size)
{
	char path[128];
	snprintf(path, sizeof path, APPDIR "/%s/%s", dir, name);
	u8 *p = (u8 *)memalign(32, size);
	FILE *f = fopen(path, "rb");
	const u32 got = (p && f) ? fread(p, 1, size, f) : 0;
	if (f) fclose(f);
	if (!size || got != size) fatal(path);
	say(" loaded: %s (%u KB)\n", name, size / 1024);
	return p;
}

// Groot bestand per 64 KB laden; blokken met overal dezelfde byte delen een blok (ROM, wordt niet beschreven).
static u32 shared_blocks = 0;
static const u8 *const *load_blocks(const char *dir, const char *name, u32 size)
{
	static const u8 *blank[256];
	char path[128];
	snprintf(path, sizeof path, APPDIR "/%s/%s", dir, name);
	FILE *f = fopen(path, "rb");
	const u32 count = size >> 16;
	const u8 **table = (const u8 **)malloc(count * sizeof *table);
	u8 *buf = (u8 *)memalign(32, 0x10000);
	if (!f || !count || !table || !buf) fatal(path);
	for (u32 i = 0; i < count; i++) {
		if (fread(buf, 1, 0x10000, f) != 0x10000) fatal(path);
		u32 n = 1;
		while (n < 0x10000 && buf[n] == buf[0]) n++;
		if (n == 0x10000 && blank[buf[0]]) { table[i] = blank[buf[0]]; shared_blocks++; continue; }
		if (n == 0x10000) blank[buf[0]] = buf;
		table[i] = buf;
		buf = (u8 *)memalign(32, 0x10000);
		if (!buf) fatal("Out of memory");
	}
	free(buf);
	fclose(f);
	say(" loaded: %s (%u KB)\n", name, size / 1024);
	return table;
}

static u32 load_polygons(const char *dir)
{
	char path[128];
	snprintf(path, sizeof path, APPDIR "/%s/poly.bin", dir);
	const u32 size = file_size(path);
	FILE *f = fopen(path, "rb");
	if (!f || !size || size > Geometry::PAGES * Geometry::PAGE) fatal("Cannot read poly.bin");
	const u32 chunk = 256 * 1024;
	u8 *buf = (u8 *)memalign(32, chunk);
	if (!buf) fatal("Out of memory");
	u32 page = 0, stored = 0;
	say(" models to ARAM");
	for (;;) {
		const u32 got = fread(buf, 1, chunk, f);
		if (!got) break;
		memset(buf + got, 0, chunk - got);
		// de volle pagina's aaneensluiten en in een keer overzetten
		u32 kept = 0;
		for (u32 off = 0; off < got; off += Geometry::PAGE, page++) {
			const u32 *w = (const u32 *)(buf + off);
			u32 n = 1;
			while (n < Geometry::PAGE / 4 && w[n] == w[0]) n++;
			if (n == Geometry::PAGE / 4 && (w[0] == 0 || w[0] == ~0u)) { aram_page[page] = w[0] ? PAGE_FF : PAGE_ZERO; continue; }
			if ((stored + kept / Geometry::PAGE + 1) * Geometry::PAGE > aram_bytes) fatal("The models do not fit in ARAM");
			aram_page[page] = stored + kept / Geometry::PAGE;
			if (kept != off) memcpy(buf + kept, buf + off, Geometry::PAGE);
			kept += Geometry::PAGE;
		}
		if (kept) {
			Geometry::to_host(buf, kept);
			DCFlushRange(buf, kept);
			aram_dma(AR_MRAMTOARAM, buf, stored * Geometry::PAGE, kept);
			stored += kept / Geometry::PAGE;
		}
		if (console && !(page & 511)) printf(".");
	}
	if (console) printf("\n");
	say(" models: %u KB in ARAM (%u KB blank)\n", (unsigned)(stored * 4), (unsigned)((page - stored) * 4));
	free(buf);
	fclose(f);
	// de geometrie maskeert adressen: de maat moet een macht van twee zijn
	u32 full = Geometry::PAGE;
	while (full < size) full <<= 1;
	return full;
}
#endif

// Een controller op poort 1 t/m 4: de poort waarop het laatst op een knop is gedrukt telt. Niet de stick:
// een versleten stick op poort 1 zou dan een controller op poort 2 steeds wegduwen.
struct Pad { u16 held; int x, gas, brake, y; };
static Pad read_pad()
{
	static int port = 0;
	const u32 connected = PAD_ScanPads();
	for (int i = 0; i < 4; i++)
		if (PAD_ButtonsDown(i) || (!(connected & (1 << port)) && (connected & (1 << i)))) {
			port = i;
			break;
		}
	return {PAD_ButtonsHeld(port), PAD_StickX(port), PAD_TriggerR(port), PAD_TriggerL(port), PAD_StickY(port)};
}

#ifndef EMBED_ROMS
// Meetstand zonder mensen: staat er autotest.txt ("data 5400" of "pack 5400"), dan speelt hij zichzelf tot
// dat videoframe en start daarna gcsh weer, zodat de uitslag over het netwerk op te halen is.
// Het bestand wordt meteen gewist: een volgende start is weer gewoon spelen.
static char auto_set[8];
static u32 auto_until = 0;
// probe.txt (een frameaantal): gewoon spelen zoals altijd, maar elke 60 frames in het log zetten waar hij is
// en daarna terug naar gcsh. Voor crashes die alleen buiten de autotest optreden.
static u32 probe_until = 0;

static void read_probe()
{
	FILE *f = fopen(APPDIR "/probe.txt", "r");
	if (!f) return;
	unsigned until = 0;
	if (fscanf(f, "%u", &until) == 1) probe_until = until;
	fclose(f);
	remove(APPDIR "/probe.txt");
}

static void read_autotest()
{
	FILE *f = fopen(APPDIR "/autotest.txt", "r");
	if (!f) return;
	unsigned until = 0;
	if (fscanf(f, "%7s %u", auto_set, &until) == 2 && (!strcmp(auto_set, "data") || !strcmp(auto_set, "pack") || !strcmp(auto_set, "saturn")))
		auto_until = until;
	fclose(f);
	remove(APPDIR "/autotest.txt");
}

extern "C" void dlog(const char *msg)
{
	say(" %s\n", msg);
	log_flush();
}
extern "C" void dol_before_jump(void)
{
	log_flush();
	fatUnmount("sd");
}
#endif

// Controller -> stuur, pedalen en knoppen van de kast. Geeft false zolang er niets gebruikt wordt.
static void draw_menu() { menu_draw(settings); }

// Monitorstand van het spel zelf (testmenu "MONITOR"): 0 = 4:3, 1 = 16:9. Na het opstarten vasthouden.
static void monitor_setting()
{
	if (machine.frame > 200) machine.ram_a[0xdc8b] = settings.wide;
}

static bool pack_set = false;     // een set met extra banen is geladen (32X of Saturn)
static bool saturn_set = false;   // de Saturn-set: tien banen

static bool pad_input(Machine &m, bool &quit, bool &paused)
{
	static bool used = false;
	const Pad pad = read_pad();
	const u16 held = pad.held;
	int x = pad.x;
	const int gas = pad.gas, brake = pad.brake;
	if (held || x > 30 || x < -30 || gas > 60 || brake > 60) used = true;
	// Z zit vlak boven R (gas): afsluiten pas als Z + START een seconde vastgehouden zijn.
	static int quit_held = 0;
	quit_held = (held & PAD_BUTTON_START) && (held & PAD_TRIGGER_Z) ? quit_held + 1 : 0;
	quit = quit_held >= 30;
	// De kast heeft geen pauze. Tijdens een race (0x503004 niet nul) zet START het spel stil en weer
	// aan; die druk gaat niet naar het spel. Daarbuiten is START gewoon de startknop.
	const bool racing = m.ram_b[0x3004] != 0;
	static bool prev_start = false, swallow = false;
	const bool start_now = held & PAD_BUTTON_START;
	// buiten de race opent L (helemaal in) + START het menu
	if (start_now && !prev_start && (racing || (held & PAD_TRIGGER_L)) && !paused) { paused = true; swallow = true; }
	prev_start = start_now;
	if (!start_now) swallow = false;
	if (!used) return false;

	// GameCube-sticks staan in rust tot zo'n 15 uit het midden.
	x = x > 15 ? x - 15 : x < -15 ? x + 15 : 0;
	int wheel = 0x80 + x * 0x7f / 62;
	wheel = wheel < 0 ? 0 : wheel > 0xff ? 0xff : wheel;
	// Op het keuzescherm kiest het spel op de stand van het stuur, en een stick veert terug: daar
	// verschuift een tik (stick of D-pad) de keuze een plaats en die blijft staan.
	static int choice = 0, last_dir = 0, last_screen = 0;
	const bool selecting = m.ram_b[0x1139] == 16 && m.ram_b[0x1180] == 1;
	const int dir = (pad.x > 40 || (held & PAD_BUTTON_RIGHT)) ? 1 : (pad.x < -40 || (held & PAD_BUTTON_LEFT)) ? -1 : 0;
	// De extra set heeft na de baan nog schermen met twee keuzes (richting: fase 1-2, weer: 3-5 in
	// 0x502295, uitgezocht in vr-complete). Elk scherm begint links.
	const int phase = pack_set && selecting ? m.ram_b[0x2295] : 0;
	const int screen = phase == 1 || phase == 2 ? 1 : phase >= 3 && phase <= 5 ? 2 : 0;
	if (screen != last_screen) choice = 0;
	last_screen = screen;
	if (!selecting) choice = 0;
	else {
		// de set met extra banen schuift een rij van vijf: Big Forest, Bay Bridge, Acropolis, Sand Park, Highland
		// Saturn: tien, de drie van de kast en Alpine, Amazon Falls, Diablo Canyon, Metropolis, Pacific Coast,
		// Surfers Oval, Surfers Road
		static const u8 saturn[10] = {0x30, 0x40, 0x50, 0x60, 0x70, 0x80, 0xa0, 0xb0, 0xc0, 0xd0};
		static const u8 original[3] = {0x80, 0xa8, 0xd0}, extra[5] = {0x30, 0x60, 0x70, 0x90, 0xd0};
		const int last = screen ? 1 : saturn_set ? 9 : pack_set ? 4 : 2;
		if (dir && dir != last_dir) choice = choice + dir < 0 ? 0 : choice + dir > last ? last : choice + dir;
		static const u8 two[2] = {0x40, 0xd0};
		wheel = screen ? two[choice] : saturn_set ? saturn[choice] : pack_set ? extra[choice] : original[choice];
	}
	last_dir = dir;
	auto pedal = [](int analog, bool button) {
		int v = button ? 0xff : (analog - 20) * 0xff / 170;
		return v < 1 ? 1 : v > 0xff ? 0xff : v;
	};
	u8 in0 = 0xff, in1 = 0xff;
	// START werpt ook zelf een munt in en drukt even later nog eens op start: een druk is genoeg.
	static u32 since = 1000;
	static bool was_start = false;
	const bool start = start_now && !swallow && !racing;
	if (start && !was_start && since >= 60) since = 0;
	else if (since < 1000) since++;
	was_start = start;
	if ((held & PAD_TRIGGER_Z) || since < 8) in0 &= ~0x01;      // munt
	if (start || (since >= 40 && since < 48)) in0 &= ~0x10;     // start
	if (held & PAD_BUTTON_X) in0 &= ~0x20;       // camera 1 (rood)
	if (held & PAD_BUTTON_Y) in0 &= ~0x40;       // camera 2 (blauw)
	if ((held & PAD_BUTTON_LEFT) && !selecting) in0 &= ~0x80;    // camera 3 (geel)
	if ((held & PAD_BUTTON_RIGHT) && !selecting) in1 &= ~0x01;   // camera 4 (groen)
	if (held & PAD_BUTTON_DOWN) in1 &= ~0x10;    // terugschakelen
	if (held & PAD_BUTTON_UP) in1 &= ~0x20;      // opschakelen
	m.dpram[0] = wheel;
	m.dpram[1] = pedal(gas, held & PAD_BUTTON_A);
	m.dpram[2] = pedal(brake, held & PAD_BUTTON_B);
	m.dpram[8] = in0;
	m.dpram[9] = in1;
	return true;
}

// GAME SETTINGS: het testmenu van de kast. Testknop kort indrukken, daarna zijn de VR-knoppen de bediening
// (rood = volgende regel, blauw/geel = wijzigen, groen = openen). EXIT start de kast opnieuw op.
static u32 service_frames = 0;   // 0 = niet in het testmenu
static void service_input(Machine &m, bool &quit)
{
	const Pad pad = read_pad();
	static bool release = true;
	u16 held = pad.held;
	if (pad.y > 40) held |= PAD_BUTTON_UP;
	if (pad.y < -40) held |= PAD_BUTTON_DOWN;
	if (pad.x < -40) held |= PAD_BUTTON_LEFT;
	if (pad.x > 40) held |= PAD_BUTTON_RIGHT;
	static int quit_held = 0;   // net als in het spel: een seconde vasthouden
	quit_held = (held & PAD_BUTTON_START) && (held & PAD_TRIGGER_Z) ? quit_held + 1 : 0;
	quit = quit_held >= 30;
	if (service_frames == 1) release = true;   // de A uit het pauzemenu telt niet
	if (release) { release = held != 0; held = 0; }
	u8 in0 = 0xff, in1 = 0xff;
	if (service_frames < 8) in0 &= ~0x04;
	if (held & (PAD_BUTTON_DOWN | PAD_BUTTON_UP | PAD_BUTTON_X)) in0 &= ~0x20;
	if (held & PAD_BUTTON_RIGHT) in0 &= ~0x40;
	if (held & PAD_BUTTON_LEFT) in0 &= ~0x80;
	if (held & PAD_BUTTON_A) in1 &= ~0x01;
	m.dpram[0] = 0x80;
	m.dpram[1] = m.dpram[2] = 0x01;
	m.dpram[8] = in0;
	m.dpram[9] = in1;
}

#ifdef PGO_GEN
// De tellers van alle objectbestanden als een stroom op de SD (gcov-tool merge-stream maakt er .gcda van).
extern "C" {
#include <gcov.h>
}
extern "C" const struct gcov_info *const __start_gcovinfo[], *const __stop_gcovinfo[];
static void pgo_write(const void *d, unsigned n, void *f) { fwrite(d, 1, n, (FILE *)f); }
static void pgo_name(const char *name, void *f) { __gcov_filename_to_gcfn(name, pgo_write, f); }
static void *pgo_alloc(unsigned n, void *) { return malloc(n); }
static void pgo_dump()
{
	FILE *f = fopen(APPDIR "/pgo.bin", "wb");
	if (!f) return;
	for (const struct gcov_info *const *p = __start_gcovinfo; p != __stop_gcovinfo; p++)
		__gcov_info_to_gcda(*p, pgo_name, pgo_write, pgo_alloc, f);
	fclose(f);
}
#endif

#ifndef EMBED_ROMS
static void save_ppm(const u16 *tex, int w, int h, u32 frame)
{
	if (!have_sd) return;
	char path[64];
	snprintf(path, sizeof path, APPDIR "/shot%u.ppm", (unsigned)frame);
	FILE *f = fopen(path, "wb");
	if (!f) return;
	fprintf(f, "P6\n%d %d\n255\n", w, h);
	static u8 row[640 * 3];
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			const u16 v = tex[((y >> 2) * (w >> 2) + (x >> 2)) * 16 + (y & 3) * 4 + (x & 3)];
			row[x * 3] = (v >> 8 & 0xf8) | v >> 13;
			row[x * 3 + 1] = (v >> 3 & 0xfc) | (v >> 9 & 3);
			row[x * 3 + 2] = (v << 3 & 0xf8) | (v >> 2 & 7);
		}
		fwrite(row, 1, w * 3, f);
	}
	fclose(f);
}
#endif

#ifndef EMBED_ROMS
// Records en instellingen: het geheugen met batterij van de kast (64 KB), per set een bestand.
// Schrijven kost even, dus nooit tijdens een race: 0x503004 is alleen dan niet nul.
struct Nvram {
	char path[64] = "";
	std::vector<u8> saved;

	void load(Machine &m, const char *set)
	{
		snprintf(path, sizeof path, APPDIR "/%s.nvram", set);
		// .tmp en .bak: als het opslaan halverwege is afgebroken (stroom eraf)
		std::vector<u8> in(m.ram_a.size());
		for (const char *ext : {"", ".tmp", ".bak"}) {
			char name[80];
			snprintf(name, sizeof name, "%s%s", path, ext);
			FILE *f = fopen(name, "rb");
			if (!f) continue;
			const bool ok = fread(in.data(), 1, in.size(), f) == in.size();
			fclose(f);
			if (!ok) continue;
			memcpy(m.ram_a.data(), in.data(), in.size());
			say(" records loaded: %s\n", name);
			break;
		}
		saved = m.ram_a;
	}
	void save(const Machine &m)
	{
		if (!path[0] || saved == m.ram_a) return;
		char tmp[80];
		snprintf(tmp, sizeof tmp, "%s.tmp", path);
		FILE *f = fopen(tmp, "wb");
		if (!f) return;
		const bool ok = fwrite(m.ram_a.data(), 1, m.ram_a.size(), f) == m.ram_a.size();
		if (fclose(f) || !ok) return;
		char bak[80];
		snprintf(bak, sizeof bak, "%s.bak", path);
		remove(bak);
		rename(path, bak);   // libfat hernoemt niet over een bestaand bestand heen
		if (!rename(tmp, path)) saved = m.ram_a;
	}
};
#endif

// Het bord opnieuw opstarten, met dezelfde ROM's (zonder records).
static void reboot_machine(u32 poly_bytes)
{
	void (*const sound)(u8) = machine.on_sound;
	machine.~Machine();
	memset((void *)&machine, 0, sizeof machine);   // zoals bij het starten: ook wat de kern niet zelf zet
	new (&machine) Machine();
	machine.init(roms);
	machine.on_list = on_list;
	machine.on_sound = sound;
	tiles.init(machine.tiles.data(), machine.chars.data());
	menu_font(machine.chars.data(), roms.prog);
	geo.init_paged(poly_bytes, fetch_page);
	memset(slot_page, 0xff, sizeof slot_page);
}

#ifndef EMBED_ROMS
// Het logo voor het startbeeld, eenmalig: de attract-modus doorspoelen tot het in beeld draait (core/logo.h).
static void make_logo(const char *dir, u32 poly_bytes)
{
	say(" first start: preparing the start-up logo\n");
	const u64 t0 = gettime();
	void (*const sound)(u8) = machine.on_sound;
	machine.on_sound = nullptr;
	reboot_machine(poly_bytes);
	while (machine.frame < LOGO_FRAME) {
		if (machine.frame > 200) machine.ram_a[0xdc8b] = 0;   // 4:3
		machine.run_frame();
		if (!(machine.frame % 64)) {
			prep_progress(machine.frame * 100 / LOGO_FRAME);
			video_frame(machine, tiles, below, above, nullptr, nullptr, prep_draw);
			video_flip(2);
		}
	}
	const std::vector<u32> logo = logo_extract(below, above);
	say(" logo: %u quads in %u s\n", (unsigned)logo[0], (unsigned)(ticks_to_millisecs(gettime() - t0) / 1000));
	char path[128];
	snprintf(path, sizeof path, APPDIR "/%s/sega.bin", dir);
	if (logo[0])
		if (FILE *f = fopen(path, "wb")) {
			fwrite(logo.data(), 4, logo.size(), f);
			fclose(f);
		}
	machine.on_sound = sound;
	reboot_machine(poly_bytes);
}
#endif

struct Stat {
	u64 sum = 0;
	u32 max = 0, n = 0;
	void add(u32 v) { sum += v; n++; if (v > max) max = v; }
	u32 avg() const { return n ? sum / n : 0; }
	void reset() { sum = 0; max = 0; n = 0; }
};

int main()
{
	{   // al het vrije geheugen en een stuk stapel leeg: elke lader (Swiss, gcsh) laat iets anders achter
		u8 *lo = (u8 *)SYS_GetArena1Lo(), *hi = (u8 *)SYS_GetArena1Hi();
		memset(lo, 0, hi - lo);
		DCFlushRange(lo, hi - lo);
		[]() __attribute__((noinline)) { volatile u8 junk[40 * 1024]; for (u32 i = 0; i < sizeof junk; i++) junk[i] = 0; }();
	}
	spare = malloc(48 * 1024);
	__exception_setreload(600);   // een crashscherm blijft staan om te fotograferen
	VIDEO_Init();
	PAD_Init();
	GXRModeObj *mode = VIDEO_GetPreferredMode(nullptr);
	VIDEO_Configure(mode);
	void *con_raw = SYS_AllocateFramebuffer(mode);
	DCInvalidateRange(con_raw, VIDEO_GetFrameBufferSize(mode));   // geen oude cacheregels die later in beeld belanden
	void *con = MEM_K0_TO_K1(con_raw);
	VIDEO_ClearFrameBuffer(mode, con, COLOR_BLACK);
	console_fb = con;
	console_init(con, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_SetNextFramebuffer(con);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	// Een PAL-stand op 50 Hz maakt het spel 13% trager dan de kast: naar 60 Hz. B vasthouden bij het
	// starten laat de stand zoals hij is, voor een scherm dat 60 Hz niet aankan.
	VIDEO_WaitVSync();
	PAD_ScanPads();
	bool keep_mode = false;
	for (int port = 0; port < 4; port++) {
		keep_mode |= (PAD_ButtonsHeld(port) & PAD_BUTTON_B) != 0;
		console |= (PAD_ButtonsHeld(port) & PAD_BUTTON_Y) != 0;
	}
	if (!keep_mode && (mode->viTVMode >> 2) == VI_PAL) {
		mode = (mode->viTVMode & 3) == VI_PROGRESSIVE ? &TVEurgb60Hz480Prog : &TVEurgb60Hz480IntDf;
		VIDEO_SetBlack(true);
		VIDEO_Configure(mode);
		VIDEO_ClearFrameBuffer(mode, con, COLOR_BLACK);
		console_init(con, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
		VIDEO_SetNextFramebuffer(con);
		VIDEO_SetBlack(false);
		VIDEO_Flush();
		VIDEO_WaitVSync();
		VIDEO_WaitVSync();
	}
	if (console) printf("\n\n");
	say(" vr-gc: Virtua Racing\n");
	aram_setup();

	const char *dir = "data";
	u32 poly_bytes = 0x1000000;
#ifndef EMBED_ROMS
	static Nvram nvram;
#endif
#ifdef EMBED_ROMS
	{
		roms = {rom_prog, rom_boot, rom_bank, rom_tgpprog, rom_tgptab, rom_tgpdata, rom_eeprom};
#ifdef PACK
		roms.progx = rom_progx;
		roms.bank_size = 0x800000;
#endif
		machine.init(roms);
	}
	{   // alleen de geraakte pagina's, elk op zijn plek in ARAM
		const u32 count = rom_polysub[0] << 24 | rom_polysub[1] << 16 | rom_polysub[2] << 8 | rom_polysub[3];
		const u8 *list = rom_polysub + 4, *data = list + count * 2;
		static u8 page[Geometry::PAGE] __attribute__((aligned(32)));
		for (u32 i = 0; i < count; i++) {
			const u32 p = list[i * 2] << 8 | list[i * 2 + 1];
			memcpy(page, data + i * Geometry::PAGE, Geometry::PAGE);
			Geometry::to_host(page, Geometry::PAGE);
			DCFlushRange(page, Geometry::PAGE);
			if ((p + 1) * Geometry::PAGE <= aram_bytes) { aram_dma(AR_MRAMTOARAM, page, p * Geometry::PAGE, Geometry::PAGE); aram_page[p] = p; }
		}
	}
#else
	have_sd = mount_sd();
	if (!have_sd) fatal("No SD card with the folder /apps/vrbench found");
	{   // verslag bewaren over starts heen (tot 200 KB): een herstart na een crash wist het niet
		struct stat st;
		if (!stat(APPDIR "/log.txt", &st) && st.st_size > 200 * 1024) remove(APPDIR "/log.txt");
		say("=== start\n");
	}
	{
		prepare_set(APPDIR "/roms", APPDIR "/data", false);
		prepare_set(APPDIR "/roms/extended", APPDIR "/pack", true);
		prepare_set(APPDIR "/roms/saturn", APPDIR "/saturn", true);
		if (!romset_present(APPDIR "/data", false))
			fatal("No game files.\n Copy vr.zip from MAME (and vformula.zip if your set is split)\n to /apps/vrbench/roms/ on this card.");
		read_autotest();
		read_probe();
		if (!auto_until) settings.load(APPDIR "/settings.txt");   // de meting altijd met de standaard
		const int sets = 1 | (romset_present(APPDIR "/pack", true) ? 2 : 0) | (romset_present(APPDIR "/saturn", true) ? 4 : 0);
		if (!(sets >> settings.courses & 1)) settings.courses = 0;
		if (auto_until) dir = auto_set;
		else if (settings.courses) dir = settings.courses == 2 ? "saturn" : "pack";
		menu_courses(settings.courses, sets);
	}
	say(" set: %s\n", dir);
	saturn_set = !strcmp(dir, "saturn");
	pack_set = saturn_set || !strcmp(dir, "pack");
	say(" memory %08x-%08x\n", (unsigned)SYS_GetArena1Lo(), (unsigned)SYS_GetArena1Hi());
	char path[128];
	roms.prog = load(dir, "prog.bin", 0x100000);
	roms.boot = load(dir, "boot.bin", 0x40000);
	snprintf(path, sizeof path, APPDIR "/%s/bank.bin", dir);
	roms.bank_size = file_size(path);
	roms.bank_blocks = load_blocks(dir, "bank.bin", roms.bank_size);
	roms.tgpprog = load(dir, "tgpprog.bin", 0x2000);
	roms.tgptab = load(dir, "tgptab.bin", 0x40000);
	snprintf(path, sizeof path, APPDIR "/%s/tgpdata.bin", dir);
	roms.tgpdata_size = file_size(path);
	roms.tgpdata_blocks = load_blocks(dir, "tgpdata.bin", roms.tgpdata_size);
	roms.eeprom = load(dir, "eeprom.bin", 128);
	snprintf(path, sizeof path, APPDIR "/%s/progx.bin", dir);
	if (file_size(path)) roms.progx_blocks = load_blocks(dir, "progx.bin", 0x100000);
	say(" %u blank blocks shared (%u KB)\n", shared_blocks, shared_blocks * 64);
	// geluidsbord: ontbreken de bestanden, dan zonder geluid
	snprintf(path, sizeof path, APPDIR "/%s/pcm2.bin", dir);
	const u8 *snd_rom = nullptr, *pcm1 = nullptr, *pcm2 = nullptr;
	if (file_size(path)) {
		snd_rom = load(dir, "snd.bin", 0x20000);
		pcm1 = load(dir, "pcm1.bin", 0x200000);
		pcm2 = load(dir, "pcm2.bin", 0x200000);
	}
	machine.init(roms);
	if (!auto_until) nvram.load(machine, dir);   // de meting begint altijd blanco
	poly_bytes = load_polygons(dir);
#endif

	geo.init_paged(poly_bytes, fetch_page);
	tiles.init(machine.tiles.data(), machine.chars.data());
	menu_font(machine.chars.data(), roms.prog);
	geo.reserve(below, above);   // voor de modelcache, die neemt wat er dan over is
	machine.on_list = on_list;
	u16 *capture = nullptr;   // alleen voor metingen: 600 KB die de modelcache anders krijgt
#ifndef EMBED_ROMS
	if (auto_until)
#endif
	{
		capture = (u16 *)memalign(32, mode->fbWidth * mode->efbHeight * 2);
		if (!capture || mode->fbWidth > 640) fatal("Not enough memory for the screenshot");
	}
#ifndef EMBED_ROMS
	settings.apply();
#endif
	say(" video: %ux%u, %u lines, mode %u\n", mode->fbWidth, mode->efbHeight, mode->xfbHeight, (unsigned)mode->viTVMode);
	video_init(mode, con);   // hierna geen console meer
	console = false;
	console_fb = con;
#ifndef EMBED_ROMS
	if (snd_rom) {
		audio_init(snd_rom, 0x20000, pcm1, 0x200000, pcm2, 0x200000, (mode->viTVMode >> 2) == VI_PAL ? 25 : 30);
		machine.on_sound = audio_command;
	}
#endif
	cache_setup();
#ifndef EMBED_ROMS
	snprintf(path, sizeof path, APPDIR "/%s/sega.bin", dir);
	if (!file_size(path)) {
		make_logo(dir, poly_bytes);
		if (!auto_until) nvram.load(machine, dir);
	}
	if (const u32 size = file_size(path)) menu_logo((const u32 *)load(dir, "sega.bin", size));
#endif
	say(" model cache %u KB, ARAM %u KB, free %u KB\n", cache_slots * 4, aram_bytes / 1024, (unsigned)free_kb());
	log_flush();

	// Tijden per 300 spelstappen (2 videoframes van de kast + 1 beeld).
	Stat emu, geom, tile, draw, total, tgpt, sndt, waitt, v60t;
#ifdef EMBED_ROMS
	bool demo = true;
	bool paused = false;
#else
	bool demo = auto_until != 0;   // zelf rijden alleen om te meten; anders attract-modus, zoals de kast
	bool was_racing = false;
	u32 save_at = 0, late_save_at = 0;
	bool paused = false, pause_shown = false;
#endif
	u32 bench_frames = 0, over = 0, misses0 = 0;
	u64 total_sum = 0;
	constexpr u32 FAR_MAX = 800;
	u32 far_now = FAR_MAX, last_us = 0, far_sum = 0, shot_under = 0;
	u32 total_max = 0, total_n = 0;
	bool settings_dirty = false;
#ifndef EMBED_ROMS
	// MAIN MENU: het bord opnieuw opstarten en zonder beeld doorspoelen (munt, start) tot de baankeuze.
	auto to_course_select = [&] {
		video_frame(machine, tiles, below, above, nullptr, nullptr, loading_draw);
		video_flip(2);
		nvram.save(machine);
		reboot_machine(poly_bytes);
		nvram.load(machine, dir);
		audio_restart();
		while (machine.frame < 1200 && !(machine.ram_b[0x1139] == 16 && machine.ram_b[0x1180] == 1 && machine.frame >= 420)) {
			const u32 f = machine.frame;
			machine.dpram[0] = 0x80;
			machine.dpram[1] = machine.dpram[2] = 0x01;
			machine.dpram[8] = 0xff & ~((f >= 300 && f < 315) ? 0x01 : 0) & ~((f >= 390 && f < 405) ? 0x10 : 0);
			monitor_setting();
			machine.run_frame();
		}
	};
#endif
	for (u32 step = 0;; step++) {
		bool quit = false;
#ifndef EMBED_ROMS
		if (!auto_until)
#endif
		if (service_frames) { service_input(machine, quit); service_frames += 2; }
		else if (pad_input(machine, quit, paused)) demo = false;
		if (quit) break;
#ifndef EMBED_ROMS
		if (paused) {
			// het menu; het spel zelf staat stil en het beeld wordt alleen bij een wijziging opnieuw gemaakt
			if (!pause_shown) { menu_open(); }
			const Pad pad = read_pad();
			bool redraw, changed;
			audio_pause();
			const MenuAction action = menu_update(settings, pad.held, pad.x, pad.y, redraw, changed);
			if (changed) settings_dirty = true;
			if (action == MenuAction::MAIN_MENU) {
				if (settings_dirty) { settings.save(APPDIR "/settings.txt"); settings_dirty = false; }
				to_course_select(); paused = false; pause_shown = false; continue;
			}
			if (action == MenuAction::GAME_SETTINGS) { service_frames = 1; paused = false; demo = false; }
			if (action == MenuAction::QUIT) break;
			if (action == MenuAction::RELOAD) {   // andere banenset: opslaan en het programma opnieuw starten
				video_frame(machine, tiles, below, above, nullptr, nullptr, loading_draw);
				video_flip(2);
				settings.save(APPDIR "/settings.txt");
				nvram.save(machine);
				log_flush();
				audio_stop();
				free(cache);   // anders is er geen plek om het programma in te lezen
				free(capture);
				dolfile_launch(APPDIR "/game.dol");
				fatal("Restart failed");
			}
			if (action == MenuAction::RESUME) paused = false;
			if (!paused && settings_dirty) { settings.save(APPDIR "/settings.txt"); settings_dirty = false; }
			if (paused && (redraw || !pause_shown)) {
				video_frame(machine, tiles, below, above, nullptr, nullptr, draw_menu);
				video_flip(2);
				pause_shown = true;
			} else {
				VIDEO_WaitVSync();
				VIDEO_WaitVSync();
			}
			continue;
		}
		pause_shown = false;
#endif

		// verdere kijkafstand: krimpt zodra een spelstap bijna te lang duurt, en groeit daarna weer
		far_now = !settings.distance ? 0 : last_us > 31500 ? (far_now > 200 ? far_now - 200 : 0) :
			last_us < 30000 && far_now < FAR_MAX ? far_now + 50 : far_now;
		geo.far_budget = far_now;
		const u64 t0 = gettime();
		geo_ticks = 0;
		machine.tgp_ticks = machine.v60_ticks = 0;
		for (int i = 0; i < 2; i++) {
			if (demo && BENCH_RACE) autoplay(machine);
#ifdef BENCH_WHEEL
			if (demo) machine.dpram[0] = BENCH_WHEEL;   // test: andere baan kiezen (WHEEL=0x60)
#endif
			if (!service_frames) monitor_setting();
			machine.run_frame();
		}
		// EXIT in het testmenu start de kast opnieuw op: meteen bewaren
		if (service_frames > 40 && machine.ram_b[0x1139] == 0) {
			service_frames = 0;
			monitor_setting();
#ifndef EMBED_ROMS
			nvram.save(machine);
			say(" game settings saved\n");
#endif
		}
		const u64 t1 = gettime();
#ifndef EMBED_ROMS
		if (!auto_until) {   // records bewaren: 3 s na een race en nog eens na een minuut (naam invoeren)
			const bool racing = machine.ram_b[0x3004] != 0;
			if (racing) save_at = late_save_at = 0;
			else if (was_racing) { save_at = step + 90; late_save_at = step + 1800; }
			was_racing = racing;
			if (step && (step == save_at || step == late_save_at)) {
				const u64 s0 = gettime();
				nvram.save(machine);
				say(" records saved in %u ms\n", (unsigned)ticks_to_millisecs(gettime() - s0));
			}
		}
#endif

		const bool shot = demo && capture && (machine.frame == 1200 || machine.frame == 2400 || machine.frame == BENCH_FRAMES);
		VideoTimes vt{};
#ifdef EMBED_ROMS
		if (shot)   // Dolphins softwarerenderer is traag: alleen de gevraagde beelden tekenen
#endif
		video_frame(machine, tiles, below, above, shot ? capture : nullptr, &vt, service_frames ? service_hint : machine.ram_b[0x1139] == 0 ? splash_draw : nullptr,
			audio_step);   // het geluid rekent terwijl de grafische chip tekent
		const u64 t2 = gettime();

		const u32 g_us = ticks_to_microsecs(geo_ticks), all = ticks_to_microsecs(t2 - t0);
		last_us = all;
		far_sum += geo.far_added;
		emu.add(ticks_to_microsecs(t1 - t0) - g_us);
		geom.add(g_us);
		tile.add(vt.tiles_us);
		draw.add(vt.draw_us);
		sndt.add(vt.meanwhile_us);
		waitt.add(vt.wait_us);
		total.add(all);
		tgpt.add(ticks_to_microsecs(machine.tgp_ticks));
		v60t.add(ticks_to_microsecs(machine.v60_ticks));
		if (machine.frame <= BENCH_FRAMES) {
			total_sum += all;
			total_n++;
			if (all > total_max) total_max = all;
			if (all > 33367) over++;
		}
#ifndef EMBED_ROMS
		if (shot) {
			const u32 before = audio_underruns();
			save_ppm(capture, mode->fbWidth, mode->efbHeight, machine.frame);
			shot_under += audio_underruns() - before;
			audio_pause();
		}
#endif
		if (total.n == 300) {
			say(" frame %5u: emu %u/%u (TGP %u)  geo %u/%u  2D %u/%u  GX %u/%u  total %u/%u us (avg/max), %u quads, %u misses%s\n",
				(unsigned)machine.frame, emu.avg(), emu.max, tgpt.avg(), geom.avg(), geom.max, tile.avg(), tile.max, draw.avg(), draw.max,
				total.avg(), total.max, (unsigned)below.quads.size(), (unsigned)(cache_misses - misses0), demo ? "" : " (player)");
			say("   model fetch %u us per step\n", (unsigned)(ticks_to_microsecs(cache_miss_ticks) / 300));
			cache_miss_ticks = 0;
			misses0 = cache_misses;
#ifndef EMBED_ROMS
			if (auto_until) say("   memory free %u KB\n", (unsigned)free_kb());
#endif
			say("   far view %u quads avg, budget now %u; %u underruns from screenshots\n", far_sum / 300, far_now, shot_under);
			far_sum = 0;
			if (audio_active()) {
				say("   sound %u/%u us (68000 %u, samples %u, fm+mix %u), %u underruns\n", sndt.avg(), sndt.max,
					(unsigned)ticks_to_microsecs(snd::ticks_cpu) / 300, (unsigned)ticks_to_microsecs(snd::ticks_pcm) / 300,
					(unsigned)ticks_to_microsecs(snd::ticks_ym) / 300, (unsigned)audio_underruns());
				snd::ticks_cpu = snd::ticks_pcm = snd::ticks_ym = 0;
			}
			say("   GPU wait %u/%u us, V60 alone %u/%u us\n", waitt.avg(), waitt.max, v60t.avg(), v60t.max);
			emu.reset(); geom.reset(); tile.reset(); draw.reset(); total.reset(); tgpt.reset(); sndt.reset(); waitt.reset(); v60t.reset();
#ifndef EMBED_ROMS
			if (auto_until) log_flush();   // tijdens het spelen niet naar de SD schrijven (hapert)
#endif
		}
		if (bench_frames == 0 && machine.frame >= BENCH_FRAMES) {
			bench_frames = machine.frame;
			const u32 sum = state_checksum(machine);
			bench_result = {0x56524743, bench_frames, (u32)(total_sum / total_n), total_max, sum,
				(u32)(machine.v60_instr / bench_frames), (u32)(machine.tgp.executed / bench_frames), over,
				(u32)capture, mode->fbWidth, mode->efbHeight, cache_misses};
			DCFlushRange(&bench_result, sizeof(bench_result));
			say(" done: %u frames, checksum %08X%s, avg %u us, max %u us, %u steps over 33367 us\n",
				(unsigned)bench_frames, (unsigned)sum, demo ? " (demo)" : " (player)", bench_result.avg_us, total_max, (unsigned)over);
#ifndef EMBED_ROMS
			if (auto_until) log_flush();
#endif
		}
		video_flip(2);
#ifndef EMBED_ROMS
		if (step == 0) { say(" first picture is up\n"); log_flush(); }   // tot hier gaat het starten goed
		static u32 probe_next = 60;
		if (probe_until && machine.frame >= probe_next) {
			say(" frame %u, screen %u/%u, wheel %u, gas %u, %u quads, far %u, %u sound underruns\n", (unsigned)machine.frame,
				machine.ram_b[0x1139], machine.ram_b[0x1180], machine.dpram[0], machine.dpram[1], (unsigned)below.quads.size(), (unsigned)geo.far_added,
				(unsigned)audio_underruns());
			log_flush();
			probe_next = machine.frame + 30;
		}
		if ((auto_until && machine.frame >= auto_until) || (probe_until && machine.frame >= probe_until)) {
			say(" autotest done at frame %u: back to gcsh\n", (unsigned)machine.frame);
			log_flush();
			// de modelcache neemt bijna alles in: eerst vrijgeven, anders is er geen plek om gcsh in te lezen
			free(cache);
			free(capture);
#ifdef PGO_GEN
			pgo_dump();
#endif
			dolfile_launch("sd:/apps/gcsh/default.dol");
			fatal("Could not start gcsh");
		}
#endif
	}
#ifndef EMBED_ROMS
	if (!auto_until) nvram.save(machine);
	if (settings_dirty) settings.save(APPDIR "/settings.txt");
	log_flush();
	audio_stop();
	// Staat gcsh op de kaart, dan daarheen terug (anders de gewone loader).
	struct stat st;
	if (stat("sd:/apps/gcsh/default.dol", &st) == 0) {
		free(cache);   // anders is er geen plek om het in te lezen
		free(capture);
		dolfile_launch("sd:/apps/gcsh/default.dol");
	}
	fatUnmount("sd");
	SYS_ResetSystem(SYS_HOTRESET, 0, FALSE);
#endif
	log_flush();
	return 0;
}
