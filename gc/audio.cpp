#include <ogcsys.h>
#include <ogc/cache.h>
#include <string.h>
#include "audio.h"
#include "../core/sound/board.h"

namespace {
constexpr u32 OUT_RATE = 48000;
constexpr u32 BLOCK = 512;             // stereoparen per DMA-blok (10,7 ms)
constexpr u32 RING = 16384;            // stereoparen, macht van twee
s16 ring[RING * 2];
volatile u32 head = 0, tail = 0;       // gelezen door de DMA, geschreven door audio_step
s16 dma[2][BLOCK * 2] ATTRIBUTE_ALIGN(32);
int filling = 0;
volatile u32 underruns = 0;
bool active = false, primed = false;
u32 per_step, step_rest = 0, frac = 0;
s16 chip[4096 * 2];   // ruim twee stappen: zoveel vraagt het bijvullen van een lege buffer
s16 last[2];
struct { const u8 *rom, *pcm1, *pcm2; u32 rom_size, size1, size2; } roms_;

void on_dma()
{
	filling ^= 1;
	s16 *out = dma[filling];
	const u32 have = tail - head;
	if (have >= BLOCK) {
		for (u32 i = 0; i < BLOCK; i++) {
			const u32 p = (head + i) & (RING - 1);
			out[2 * i] = ring[2 * p];
			out[2 * i + 1] = ring[2 * p + 1];
		}
		head += BLOCK;
	} else {
		memset(out, 0, sizeof dma[0]);
		if (primed) underruns++;
	}
	DCFlushRange(out, sizeof dma[0]);
	AUDIO_InitDMA((u32)out, sizeof dma[0]);
}
}

void audio_init(const u8 *rom, u32 rom_size, const u8 *pcm1, u32 size1, const u8 *pcm2, u32 size2, u32 steps_per_second)
{
	roms_ = {rom, pcm1, pcm2, rom_size, size1, size2};
	snd::init(rom, rom_size, pcm1, size1, pcm2, size2);
	per_step = (OUT_RATE << 8) / steps_per_second;   // in 1/256 monsters
	memset(dma, 0, sizeof dma);
	DCFlushRange(dma, sizeof dma);
	AUDIO_Init(NULL);
	AUDIO_SetDSPSampleRate(AI_SAMPLERATE_48KHZ);
	AUDIO_RegisterDMACallback(on_dma);
	AUDIO_InitDMA((u32)dma[0], sizeof dma[0]);
	AUDIO_StartDMA();
	active = true;
}

bool audio_active() { return active; }
void audio_restart()
{
	if (!active) return;
	snd::init(roms_.rom, roms_.rom_size, roms_.pcm1, roms_.size1, roms_.pcm2, roms_.size2);
	primed = false;
}
void audio_stop()
{
	if (!active) return;
	active = false;
	AUDIO_StopDMA();
	AUDIO_RegisterDMACallback(NULL);
}
void audio_command(u8 byte) { if (active) snd::command(byte); }
u32 audio_underruns() { return underruns; }
void audio_pause() { primed = false; }   // stil tijdens pauze of laden telt niet als hapering

void audio_step()
{
	if (!active) return;
	step_rest += per_step;
	u32 want = step_rest >> 8;
	step_rest &= 0xff;
	// tweeeneenhalve stap voorraad houden, zodat een trage stap niet hoorbaar is. Bijvullen met hooguit een
	// kwart per keer: anders maakt een trage stap de volgende ook traag.
	const u32 have = tail - head, stock = want * 5 / 2;
	if (have < stock) { u32 extra = stock - have; if (extra > want / 4) extra = want / 4; want += extra; }
	if (have + want > RING - BLOCK) return;

	// van het tempo van de chips (44642 Hz) naar 48 kHz, lineair; frac is de plek tussen twee monsters
	const u32 inc = (u32)(((u64)snd::RATE << 16) / OUT_RATE);
	const u32 need = (frac + inc * want) >> 16;
	if (need > 4096) return;
	snd::render(chip, need);
	u32 pos = frac, used = 0;
	s16 cur[2] = {last[0], last[1]};
	s16 nxt[2] = {need ? chip[0] : last[0], need ? chip[1] : last[1]};
	for (u32 i = 0; i < want; i++) {
		const u32 p = (tail + i) & (RING - 1);
		// links en rechts staan in het DMA-geheugen omgedraaid
		for (int c = 0; c < 2; c++) ring[2 * p + (c ^ 1)] = cur[c] + (((nxt[c] - cur[c]) * (s32)(pos >> 1)) >> 15);
		pos += inc;
		while (pos >= 0x10000) {
			pos -= 0x10000;
			used++;
			cur[0] = nxt[0]; cur[1] = nxt[1];
			if (used < need) { nxt[0] = chip[2 * used]; nxt[1] = chip[2 * used + 1]; }
		}
	}
	frac = pos;
	last[0] = cur[0]; last[1] = cur[1];
	__asm__ volatile("" ::: "memory");
	tail += want;
	primed = true;
}
