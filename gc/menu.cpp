#include <ogc/pad.h>
#include <stdio.h>
#include <string.h>
#include "menu.h"
#include "video.h"
#include "../core/sound/board.h"

void Settings::load(const char *path)
{
	FILE *f = fopen(path, "r");
	if (!f) {   // opslaan afgebroken: de vorige
		char bak[80];
		snprintf(bak, sizeof bak, "%s.bak", path);
		f = fopen(bak, "r");
	}
	if (!f) return;
	char key[16];
	int v;
	auto clamp = [](int x, int hi) { return x < 0 ? 0 : x > hi ? hi : x; };
	while (fscanf(f, "%15s %d", key, &v) == 2) {
		if (!strcmp(key, "effects")) effects = clamp(v, 10);
		else if (!strcmp(key, "music")) music = clamp(v, 10);
		else if (!strcmp(key, "wide")) wide = clamp(v, 1);
		else if (!strcmp(key, "filter")) filter = clamp(v, 3);
		else if (!strcmp(key, "brightness")) brightness = clamp(v, 2);
		else if (!strcmp(key, "distance")) distance = clamp(v, 1);
		else if (!strcmp(key, "courses")) courses = clamp(v, 2);
	}
	fclose(f);
}

void Settings::save(const char *path) const
{
	char tmp[80], bak[80];
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	snprintf(bak, sizeof bak, "%s.bak", path);
	FILE *f = fopen(tmp, "w");
	if (!f) return;
	const bool ok = fprintf(f, "effects %d\nmusic %d\nwide %d\nfilter %d\nbrightness %d\ndistance %d\ncourses %d\n", effects, music, wide, filter, brightness, distance, courses) > 0;
	if (fclose(f) || !ok) return;
	remove(bak);
	rename(path, bak);
	rename(tmp, path);
}

void Settings::apply() const
{
	// chip 1: motor en effecten; chip 2 en de FM-chip: jingles, aftellen en muziek
	snd::gain_pcm1 = 256 * effects / 10;
	snd::gain_pcm2 = snd::gain_ym = 256 * music / 10;
	video_options(filter, brightness);
}

// ---- het menu zelf -----------------------------------------------------------------------------------
namespace {
int page = 0, row = 0;   // page 0: pauze, 1: instellingen
u16 last = 0xffff;
constexpr int MAIN_ROWS = 5, SET_ROWS = 8;
int courses_loaded = 0;
int courses_sets = 1;   // bit per set die op de kaart staat

// De gele letters van de ranglijst: per letter 2 x 3 tekens (16 x 24 punten). De tabel in de ROM geeft
// per letter zes tekennummers vanaf 0x200; alleen A-Z, dus geen cijfers in de teksten.
const u8 *font_chars = nullptr, *font_table = nullptr;
// kopie van de 256 lettertekens: het testmenu zet er zijn eigen tekens overheen
u8 glyphs[256 * 32];
bool have_glyphs = false;
const u32 *logo = nullptr;
constexpr float PX = 1.5f;                  // beeldpunten per letterpunt (in het beeld van de kast, 496x384)
constexpr float ADVANCE = 15 * PX, SPACE = 9 * PX;

float text_width(const char *s)
{
	float w = 0;
	for (; *s; s++) w += *s == ' ' ? SPACE : ADVANCE;
	return w;
}

void text(float x, float y, const char *s, u32 rgba, float px = PX)
{
	for (; *s; s++) {
		if (*s < 'A' || *s > 'Z') { x += SPACE * px / PX; continue; }
		const u8 *g = font_table + 6 * (*s - 'A');
		for (int t = 0; t < 6; t++) {
			const u8 *tile = have_glyphs ? glyphs + g[t] * 32 : font_chars + (0x200 + g[t]) * 32;
			for (int row_ = 0; row_ < 8; row_++) {
				u8 pen[8];
				for (int i = 0; i < 8; i++) {
					const u8 *w = tile + row_ * 4 + (i / 4) * 2;
					pen[i] = ((w[0] | w[1] << 8) >> (12 - 4 * (i % 4))) & 15;
				}
				// per regel gelijke punten samen: pen 2 is de letter, de rest de donkere rand
				for (int i = 0; i < 8;) {
					int j = i + 1;
					while (j < 8 && pen[j] == pen[i]) j++;
					if (pen[i])
						video_rect(x + ((t % 2) * 8 + i) * px, y + ((t / 2) * 8 + row_) * px, (j - i) * px, px, pen[i] == 2 ? rgba : 0x101010ff);
					i = j;
				}
			}
		}
		x += ADVANCE * px / PX;
	}
}
void centered(float y, const char *s, u32 rgba) { text(248 - text_width(s) / 2, y, s, rgba); }
void bar(float x, float y, int level, u32 rgba)
{
	for (int i = 0; i < 10; i++) video_rect(x + i * 11, y + 6, 8, 24, i < level ? rgba : 0x404040ff);
}
}

void menu_font(const u8 *chars, const u8 *prog)
{
	font_chars = chars;
	font_table = prog + 0xf245c;
}

void menu_logo(const u32 *data) { logo = data; }

void splash_draw()
{
	video_rect(0, 0, 496, 384, 0xffffffff);
	if (!logo || !logo[0]) return;
	const float *f = (const float *)(logo + 1);
	float x1 = 1e9f, x2 = -1e9f, y1 = 1e9f, y2 = -1e9f;
	for (u32 n = 0; n < logo[0]; n++)
		for (int k = 0; k < 4; k++) {
			const float x = f[9 * n + k], y = f[9 * n + 4 + k];
			if (x < x1) x1 = x;
			if (x > x2) x2 = x;
			if (y < y1) y1 = y;
			if (y > y2) y2 = y;
		}
	const float scale = 320.0f / (x2 - x1 > 1 ? x2 - x1 : 1);   // logo 320 van de 496 punten breed
	for (u32 n = 0; n < logo[0]; n++) {
		float x[4], y[4];
		for (int k = 0; k < 4; k++) {
			x[k] = 248 + (f[9 * n + k] - (x1 + x2) / 2) * scale;
			y[k] = 192 + (f[9 * n + 4 + k] - (y1 + y2) / 2) * scale;
		}
		video_quad(x, y, logo[1 + 9 * n + 8] << 8 | 0xff);
	}
}

static int prep_percent;
void prep_progress(int percent) { prep_percent = percent; }
void prep_draw()
{
	video_rect(0, 0, 496, 384, 0x000000ff);
	if (font_table) centered(150, "FIRST START", 0xffd000ff);
	video_rect(98, 200, 300, 16, 0x404040ff);
	video_rect(98, 200, 3.0f * prep_percent, 16, 0xffd000ff);
}

void loading_draw()
{
	video_rect(0, 0, 496, 384, 0x000000ff);
	if (font_table) centered(174, "LOADING", 0xffd000ff);
}

void service_hint()
{
	if (!font_table) return;
	const char *s = "DOWN SELECT  SIDES CHANGE  A ENTER";
	const float px = 0.9f;
	video_rect(0, 352, 496, 32, 0x000000ff);
	text(248 - text_width(s) * px / PX / 2, 357, s, 0xffd000ff, px);
}

void menu_courses(int loaded, int sets)
{
	courses_loaded = loaded;
	courses_sets = sets;
}

void menu_open()
{
	if (font_chars) { memcpy(glyphs, font_chars + 0x200 * 32, sizeof glyphs); have_glyphs = true; }
	page = 0;
	row = 0;
	last = 0xffff;   // wat nu nog ingedrukt is telt niet
}

MenuAction menu_update(Settings &s, u16 held, int stick_x, int stick_y, bool &redraw, bool &settings_changed)
{
	// de stick telt als richtingknoppen
	if (stick_y > 40) held |= PAD_BUTTON_UP;
	if (stick_y < -40) held |= PAD_BUTTON_DOWN;
	if (stick_x < -40) held |= PAD_BUTTON_LEFT;
	if (stick_x > 40) held |= PAD_BUTTON_RIGHT;
	const u16 down = held & ~last;
	last = held;
	redraw = settings_changed = false;
	if (!down) return MenuAction::NONE;

	const int rows = page ? SET_ROWS : MAIN_ROWS;
	if (down & PAD_BUTTON_UP) { row = (row + rows - 1) % rows; redraw = true; }
	if (down & PAD_BUTTON_DOWN) { row = (row + 1) % rows; redraw = true; }
	if (!page) {
		if (down & (PAD_BUTTON_START | PAD_BUTTON_B)) return MenuAction::RESUME;
		if (down & PAD_BUTTON_A) {
			if (row == 0) return MenuAction::RESUME;
			if (row == 1) return MenuAction::MAIN_MENU;
			if (row == 2) { page = 1; row = 0; redraw = true; return MenuAction::NONE; }
			if (row == 3) return MenuAction::GAME_SETTINGS;
			return MenuAction::QUIT;
		}
		return MenuAction::NONE;
	}

	const int step = (down & PAD_BUTTON_RIGHT) ? 1 : (down & PAD_BUTTON_LEFT) ? -1 : (down & PAD_BUTTON_A) ? 1 : 0;
	const bool wrap = down & PAD_BUTTON_A;
	auto change = [&](int &v, int count) {
		int n = v + step;
		n = wrap ? (n + count) % count : n < 0 ? 0 : n >= count ? count - 1 : n;
		if (n != v) { v = n; redraw = settings_changed = true; }
	};
	if (step) {
		if (row == 0) change(s.effects, 11);
		else if (row == 1) change(s.music, 11);
		else if (row == 2) change(s.wide, 2);
		else if (row == 3) change(s.filter, 4);
		else if (row == 4) change(s.brightness, 3);
		else if (row == 5) change(s.distance, 2);
		else if (row == 6 && courses_sets != 1) {   // de volgende set die er is
			int have[3], n = 0, at = 0;
			for (int i = 0; i < 3; i++)
				if (courses_sets >> i & 1) { if (i == s.courses) at = n; have[n++] = i; }
			change(at, n);
			s.courses = have[at];
		}
	}
	if ((down & PAD_BUTTON_B) || ((down & PAD_BUTTON_A) && row == 7)) {
		page = 0; row = 2; redraw = true;
		if (s.courses != courses_loaded) return MenuAction::RELOAD;
	}
	if (down & PAD_BUTTON_START) return s.courses != courses_loaded ? MenuAction::RELOAD : MenuAction::RESUME;
	if (settings_changed) s.apply();
	return MenuAction::NONE;
}

void menu_draw(const Settings &s)
{
	video_rect(0, 0, 496, 384, 0x00000090);
	const u32 white = 0xffffffff, yellow = 0xffd000ff, red = 0xff4030ff;
	if (!font_table) return;
	if (!page) {
		centered(48, "PAUSED", red);
		const char *item[MAIN_ROWS] = {"RESUME GAME", "MAIN MENU", "SETTINGS", "GAME SETTINGS", "QUIT"};
		for (int i = 0; i < MAIN_ROWS; i++) centered(108 + 46 * i, item[i], i == row ? yellow : white);
		return;
	}
	centered(18, "SETTINGS", red);
	static const char *const filters[] = {"NORMAL", "SHARP", "SOFT", "SCANLINES"};
	static const char *const levels[] = {"NORMAL", "BRIGHT", "BRIGHTER"};
	const char *label[SET_ROWS] = {"EFFECTS", "MUSIC", "SCREEN", "FILTER", "BRIGHTNESS", "DISTANCE", "COURSES", "BACK"};
	for (int i = 0; i < SET_ROWS; i++) {
		const u32 colour = i == row ? yellow : white;
		const float y = 68 + 39 * i;
		if (i == 7) { centered(y + 2, label[i], colour); continue; }
		text(24, y, label[i], colour);
		if (i < 2) { bar(362, y, i ? s.music : s.effects, colour); continue; }
		const char *value = i == 2 ? (s.wide ? "WIDE" : "NORMAL") : i == 3 ? filters[s.filter] : i == 4 ? levels[s.brightness] :
			i == 5 ? (s.distance ? "FAR" : "NORMAL") : s.courses == 2 ? "SATURN" : s.courses ? "EXTRA" : "ORIGINAL";
		text(472 - text_width(value), y, value, colour);
	}
}
