// Geluid op de Cube: het geluidsbord rekent per spelstap mee, de DMA speelt op 48 kHz uit een ringbuffer.
#pragma once
#include <gccore.h>

// steps_per_second: het ritme van de hoofdlus (30 op 60 Hz-beeld, 25 op 50 Hz)
void audio_init(const u8 *rom, u32 rom_size, const u8 *pcm1, u32 size1, const u8 *pcm2, u32 size2, u32 steps_per_second);
bool audio_active();
void audio_command(u8 byte);
void audio_step();         // maak het geluid van een spelstap
void audio_stop();         // voor het starten van een ander programma
void audio_restart();      // geluidsbord opnieuw, na een herstart van het spelbord
u32 audio_underruns();
void audio_pause();
