// Pauzemenu en instellingen. De teksten op het scherm zijn Engels.
#pragma once
#include <gccore.h>

struct Settings {
	int effects = 10, music = 10;   // volume 0..10; 10 = zoals de kast
	int wide = 0;                   // 0 = 4:3, 1 = 16:9
	int filter = 0;                 // 0 normaal, 1 scherp, 2 zacht, 3 beeldlijnen
	int brightness = 0;             // 0..2
	int distance = 1;               // kijkafstand: 0 zoals de kast, 1 verder
	int courses = 0;                // 0 origineel, 1 extra (32X), 2 Saturn (herstart het programma)
	void load(const char *path);
	void save(const char *path) const;
	void apply() const;             // naar geluid, beeld en (via video_wide) de geometrie
};

enum class MenuAction { NONE, RESUME, MAIN_MENU, GAME_SETTINGS, QUIT, RELOAD };   // RELOAD: andere banenset gekozen

void menu_open();
// de geladen banenset, en of er een tweede op de kaart staat
void menu_courses(int loaded, int sets);
// De letters zijn die van het spel: tekengeheugen en de tabel in de programma-ROM.
void menu_font(const u8 *chars, const u8 *prog);
// data/sega.bin: het 3D-logo uit het demoscherm (core/logo.h), voor het startbeeld.
void menu_logo(const u32 *data);
void splash_draw();
void loading_draw();
// eenmalig voorbereiden: voortgangsbalk
void prep_progress(int percent);
void prep_draw();
// Een keer per vblankpaar aanroepen; redraw: het beeld moet opnieuw. settings_changed: opslaan.
MenuAction menu_update(Settings &s, u16 held, int stick_x, int stick_y, bool &redraw, bool &settings_changed);
void menu_draw(const Settings &s);   // als overlay in video_frame
void service_hint();                 // de bediening, onder het testmenu van de kast
