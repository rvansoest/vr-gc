// Model 1-geluidsbord (MAME shared/segam1audio.cpp): 68000 op 10 MHz, twee MultiPCM's, een YM3438 en een
// 8251 die MIDI-achtige opdrachten van de V60 ontvangt (31250 baud). Stuurt niets terug naar het spel.
#pragma once
#include <cstdint>

namespace snd {

constexpr int CPU_CLOCK = 10000000;
constexpr int RATE = CPU_CLOCK / 224;   // 44642 Hz, het tempo van de MultiPCM's

// rom: 128 KB programma, big-endian; pcm1/pcm2: 2 MB samples
void init(const uint8_t *rom, uint32_t rom_size, const uint8_t *pcm1, uint32_t pcm1_size, const uint8_t *pcm2, uint32_t pcm2_size);
// een byte van de V60 (de rij loopt op het tempo van de seriële lijn leeg)
void command(uint8_t byte);
// n monsters stereo (links, rechts) op RATE
void render(int16_t *out, int n);
// tikken van de timebase per onderdeel (alleen GameCube, voor de meting)
extern uint32_t ticks_cpu, ticks_pcm, ticks_ym;
// volume per chip, 256 = zoals de kast
extern int gain_pcm1, gain_pcm2, gain_ym;

}
