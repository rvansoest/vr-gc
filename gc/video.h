// Weergave via GX: 2D-tegellagen en 3D-vlakken allebei door de GPU
// op 640 breed, in de volgorde van de geometrie (geen z-buffer).
#pragma once
#include <gccore.h>
#include "../core/geo.h"
#include "../core/machine.h"
#include "../core/tiles.h"

struct VideoTimes { u32 tiles_us, draw_us, meanwhile_us, wait_us; };

// Neemt het scherm over (na de laadmeldingen op de console).
void video_init(GXRModeObj *mode, void *console_fb);
// Teken een beeld; wacht niet op de vblank. capture: beeld ook als RGB565-texture 640x480 bewaren.
// overlay: iets bovenop tekenen met video_rect (menu)
// meanwhile: rekenwerk dat niets tekent, uitgevoerd terwijl de grafische chip nog bezig is
void video_frame(Machine &m, TileLayer &tiles, const GeoFrame &below, const GeoFrame &above, u16 *capture, VideoTimes *t, void (*overlay)() = nullptr, void (*meanwhile)() = nullptr);
// rechthoek in het beeld van de kast (496x384), alleen vanuit een overlay
void video_rect(float x, float y, float w, float h, u32 rgba);
// vierhoek in hetzelfde beeld, alleen vanuit een overlay
void video_quad(const float *x, const float *y, u32 rgba);
// filter 0..3, brightness 0..2
void video_options(int filter, int brightness);
// Toon het getekende beeld, minstens 'vblanks' vblanks na het vorige.
void video_flip(u32 vblanks);
