// license:BSD-3-Clause
// copyright-holders:Miguel Angel Horna
// Sega 315-5560 "MultiPCM" (28 stemmen), uit MAME (sound/gew.cpp, sound/multipcm.cpp) zonder de MAME-omgeving.
#pragma once
#include <cstdint>

struct MultiPcm {
	static constexpr int VOICES = 28;
	static constexpr int RATE = 10000000 / 224;   // 44642 Hz

	// samples: 1 MB vast op 0, 1 MB uit een van de vier banken op 0x100000
	const uint8_t *rom = nullptr;
	uint32_t rom_size = 0, bank = 0x100000;

	void init(const uint8_t *samples, uint32_t size);
	void set_bank(unsigned n) { bank = 0x100000 * (n & 3); }
	void write(unsigned offset, uint8_t data);   // 0 = waarde, 1 = stem, 2 = register
	// tel n monsters stereo op bij out (links, rechts, links, ...)
	void mix(int32_t *out, int n);

private:
	struct Sample {
		uint32_t start = 0, loop = 0, end = 0;
		uint8_t attack = 0, decay1 = 0, decay2 = 0, level = 0, release = 0, krs = 0, vib = 0, am = 0, format = 0;
	};
	enum State : uint8_t { ATTACK, DECAY1, DECAY2, RELEASE };
	struct Lfo { uint16_t phase = 0; uint32_t step = 0; const int32_t *table = nullptr, *scale = nullptr; };
	struct Slot {
		uint8_t regs[8] = {};
		bool playing = false;
		Sample s;
		uint32_t offset = 0, step = 0, pan = 0, tl = 0, dest_tl = 0;
		uint8_t octave = 0, vibrato = 0, tremolo = 0;
		uint16_t pitch = 0;
		int32_t tl_step = 0, prev = 0;
		State state = ATTACK;
		int32_t volume = 0, attack_rate = 0, decay1_rate = 0, decay2_rate = 0, release_rate = 0, decay_level = 0;
		Lfo pitch_lfo, amp_lfo;
	};

	Slot slots[VOICES];
	int cur_slot = 0, address = 0;

	uint8_t read(uint32_t a) const
	{
		a &= 0x1fffff;
		if (a >= 0x100000) a = bank + (a - 0x100000);
		return a < rom_size ? rom[a] : 0;
	}
	void write_slot(Slot &s, int reg, uint8_t data);
	void retrigger(Slot &s);
	void update_step(Slot &s);
	void envelope_calc(Slot &s);
	int32_t envelope(Slot &s);
	template <bool Plain> void mix_slot(Slot &s, int32_t *out, int n);
	void lfo_set(Lfo &l, uint32_t freq, uint32_t depth, bool amplitude);
};
