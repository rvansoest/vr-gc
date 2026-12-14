// license:BSD-3-Clause
// copyright-holders:Miguel Angel Horna
// Uit MAME (sound/gew.cpp, sound/multipcm.cpp); de rekenwijze is gelijk, de omgeving eromheen niet.
#include "multipcm.h"
#include <cmath>

namespace {
constexpr int TL_SHIFT = 12, EG_SHIFT = 16, LFO_SHIFT = 8;
const int VALUE_TO_CHANNEL[32] = {0,1,2,3,4,5,6,-1, 7,8,9,10,11,12,13,-1, 14,15,16,17,18,19,20,-1, 21,22,23,24,25,26,27,-1};
const double BASE_TIMES[64] = {
	0, 0, 0, 0, 6222.95, 4978.37, 4148.66, 3556.01, 3111.47, 2489.21, 2074.33, 1778.00, 1555.74, 1244.63, 1037.19, 889.02,
	777.87, 622.31, 518.59, 444.54, 388.93, 311.16, 259.32, 222.27, 194.47, 155.60, 129.66, 111.16, 97.23, 77.82, 64.85, 55.60,
	48.62, 38.91, 32.43, 27.80, 24.31, 19.46, 16.24, 13.92, 12.15, 9.75, 8.12, 6.98, 6.08, 4.90, 4.08, 3.49,
	3.04, 2.49, 2.13, 1.90, 1.72, 1.41, 1.18, 1.04, 0.91, 0.73, 0.59, 0.50, 0.45, 0.45, 0.45, 0.45};
const float LFO_FREQ[8] = {0.168f, 2.019f, 3.196f, 4.206f, 5.215f, 5.888f, 6.224f, 7.066f};
const float PHASE_LIMIT[8] = {0.0f, 3.378f, 5.065f, 6.750f, 10.114f, 20.170f, 40.180f, 79.307f};
const float AMP_LIMIT[8] = {0.0f, 0.4f, 0.8f, 1.5f, 3.0f, 6.0f, 12.0f, 24.0f};

struct Tables {
	uint32_t attack[64] = {}, decay[64] = {}, freq[0x400];
	int32_t left[0x800], right[0x800], exp_volume[0x400], tl_step[2];
	int32_t pitch[256], amp[256], pitch_scale[8][256], amp_scale[8][256];

	Tables()
	{
		const float rate = (float)10000000 / 224;
		for (int level = 0; level < 0x80; level++) {
			const float total = powf(10.0f, (float)level * (-24.0f) / 64.0f / 20.0f) / 4.0f;
			for (int pan = 0; pan < 0x10; pan++) {
				float l = 1.0f, r = 1.0f;
				if (pan == 8) l = r = 0.0f;
				else if (pan & 8) { const int inv = 0x10 - pan; r = (inv & 7) == 7 ? 0.0f : powf(10.0f, inv * (-12.0f) / 4.0f / 20.0f); }
				else if (pan) l = (pan & 7) == 7 ? 0.0f : powf(10.0f, pan * (-12.0f) / 4.0f / 20.0f);
				left[(pan << 7) | level] = int32_t((1 << TL_SHIFT) * (l * total));
				right[(pan << 7) | level] = int32_t((1 << TL_SHIFT) * (r * total));
			}
		}
		for (int i = 0; i < 0x400; i++) freq[i] = uint32_t((1 << TL_SHIFT) * (rate * (1024.0f + i) / 1024.0f));
		for (int i = 4; i < 0x40; i++) {
			attack[i] = (float)(0x400 << EG_SHIFT) / (float)(BASE_TIMES[i] * 44100.0 / 1000.0);
			decay[i] = (float)(0x400 << EG_SHIFT) / (float)(BASE_TIMES[i] * 14.32833 * 44100.0 / 1000.0);
		}
		attack[0x3f] = 0x400 << EG_SHIFT;
		tl_step[0] = -(float)(0x80 << TL_SHIFT) / (78.2f * 44100.0f / 1000.0f);
		tl_step[1] = (float)(0x80 << TL_SHIFT) / (78.2f * 2 * 44100.0f / 1000.0f);
		for (int i = 0; i < 0x400; i++)
			exp_volume[i] = int32_t((1 << TL_SHIFT) * powf(10.0f, -(96.0f - 96.0f * i / 1024.0f) / 20.0f));
		for (int i = 0; i < 256; i++) {
			pitch[i] = i < 64 ? i * 2 + 128 : i < 128 ? 383 - i * 2 : i < 192 ? 384 - i * 2 : i * 2 - 383;
			amp[i] = i < 128 ? 255 - i * 2 : i * 2 - 256;
		}
		for (int t = 0; t < 8; t++) {
			for (int i = -128; i < 128; i++)
				pitch_scale[t][i + 128] = int32_t((1 << LFO_SHIFT) * powf(2.0f, PHASE_LIMIT[t] * i / 128.0f / 1200.0f));
			for (int i = 0; i < 256; i++)
				amp_scale[t][i] = int32_t((1 << LFO_SHIFT) * powf(10.0f, -AMP_LIMIT[t] * i / 256.0f / 20.0f));
		}
	}
};
const Tables &tables() { static const Tables t; return t; }

uint32_t rate_of(const uint32_t *steps, int rate, uint32_t val)
{
	if (val == 0) return steps[0];
	if (val == 0xf) return steps[0x3f];
	int r = 4 * (int)val + rate;
	return steps[r < 0 ? 0 : r > 0x3f ? 0x3f : r];
}
}

void MultiPcm::init(const uint8_t *samples, uint32_t size)
{
	rom = samples;
	rom_size = size;
	bank = 0x100000;
	for (Slot &s : slots) s = Slot();
	tables();
}

void MultiPcm::write(unsigned offset, uint8_t data)
{
	if (offset == 0) { if (cur_slot >= 0) write_slot(slots[cur_slot], address, data); }
	else if (offset == 1) cur_slot = VALUE_TO_CHANNEL[data & 0x1f];
	else if (offset == 2) address = data > 7 ? 7 : data;
}

void MultiPcm::write_slot(Slot &s, int reg, uint8_t data)
{
	s.regs[reg] = data;
	switch (reg) {
	case 0: s.pan = data >> 4; break;
	case 1: {   // monster: 12 bytes per stuk in een tabel aan het begin van de ROM
		const uint32_t a = (s.regs[1] | ((s.regs[2] & 1) << 8)) * 12;
		Sample &m = s.s;
		m.start = (read(a) << 16) | (read(a + 1) << 8) | read(a + 2);
		m.format = (m.start >> 20) & 0xfe;
		m.start &= 0x3fffff;
		m.loop = (read(a + 3) << 8) | read(a + 4);
		m.end = 0x10000 - ((read(a + 5) << 8) | read(a + 6));
		m.attack = read(a + 8) >> 4; m.decay1 = read(a + 8) & 0xf;
		m.decay2 = read(a + 9) & 0xf; m.level = read(a + 9) >> 4;
		m.release = read(a + 10) & 0xf; m.krs = read(a + 10) >> 4;
		m.vib = read(a + 7); m.am = read(a + 11) & 0xf;
		write_slot(s, 6, m.vib);
		write_slot(s, 7, m.am);
		if (s.playing) retrigger(s);
		break;
	}
	case 2: case 3:
		s.octave = s.regs[3] >> 4;
		s.pitch = ((s.regs[3] & 0xf) << 6) | (s.regs[2] >> 2);
		update_step(s);
		break;
	case 4:
		if (data & 0x80) { s.playing = true; retrigger(s); }
		else if (s.playing) {
			if (s.s.release != 0xf) s.state = RELEASE;
			else s.playing = false;
		}
		break;
	case 5:
		s.dest_tl = (data >> 1) & 0x7f;
		if (!(data & 1)) s.tl_step = tables().tl_step[(s.tl >> TL_SHIFT) > s.dest_tl ? 0 : 1];
		else s.tl = s.dest_tl << TL_SHIFT;
		break;
	case 6: case 7:
		s.vibrato = s.regs[6] & 7;
		s.tremolo = s.regs[7] & 7;
		if (data) {
			lfo_set(s.pitch_lfo, (s.regs[6] >> 3) & 7, s.vibrato, false);
			lfo_set(s.amp_lfo, (s.regs[6] >> 3) & 7, s.tremolo, true);
		}
		break;
	}
}

void MultiPcm::retrigger(Slot &s)
{
	s.offset = 0;
	s.prev = 0;
	s.tl = s.dest_tl << TL_SHIFT;
	envelope_calc(s);
	s.state = ATTACK;
	s.volume = 0;
}

void MultiPcm::update_step(Slot &s)
{
	const unsigned oct = (s.octave - 1) & 0xf;
	uint32_t p = tables().freq[s.pitch];
	if (oct & 8) p >>= (16 - oct);
	else p <<= oct;
	s.step = p / ((float)10000000 / 224);
}

void MultiPcm::envelope_calc(Slot &s)
{
	const Tables &t = tables();
	int octave = s.octave;
	if (octave & 8) octave -= 16;
	const int rate = s.s.krs != 0xf ? (octave + s.s.krs) * 2 + ((s.pitch >> 9) & 1) : 0;
	s.attack_rate = rate_of(t.attack, rate, s.s.attack);
	s.decay1_rate = rate_of(t.decay, rate, s.s.decay1);
	s.decay2_rate = rate_of(t.decay, rate, s.s.decay2);
	s.release_rate = rate_of(t.decay, rate, s.s.release);
	s.decay_level = 0xf - s.s.level;
}

int32_t MultiPcm::envelope(Slot &s)
{
	switch (s.state) {
	case ATTACK:
		s.volume += s.attack_rate;
		if (s.volume >= (0x3ff << EG_SHIFT)) {
			s.state = s.decay1_rate >= (0x400 << EG_SHIFT) ? DECAY2 : DECAY1;
			s.volume = 0x3ff << EG_SHIFT;
		}
		break;
	case DECAY1:
		s.volume -= s.decay1_rate;
		if (s.volume <= 0) s.volume = 0;
		if (s.volume >> (EG_SHIFT + 6) <= s.decay_level) s.state = DECAY2;
		break;
	case DECAY2:
		s.volume -= s.decay2_rate;
		if (s.volume <= 0) s.volume = 0;
		break;
	case RELEASE:
		s.volume -= s.release_rate;
		if (s.volume <= 0) { s.volume = 0; s.playing = false; }
		break;
	}
	return tables().exp_volume[s.volume >> EG_SHIFT];
}

void MultiPcm::lfo_set(Lfo &l, uint32_t freq, uint32_t depth, bool amplitude)
{
	const Tables &t = tables();
	const float step = LFO_FREQ[freq] * 256.0f / ((float)10000000 / 224);
	l.step = uint32_t((1 << LFO_SHIFT) * step);
	l.table = amplitude ? t.amp : t.pitch;
	l.scale = amplitude ? t.amp_scale[depth] : t.pitch_scale[depth];
}

// Een stem, n monsters. De gewone gevallen (8 bits, geen vibrato of tremolo) staan vooraf vast, zodat
// de binnenste lus er niet op hoeft te testen; de uitkomst is dezelfde als monster voor monster.
template <bool Plain>
void MultiPcm::mix_slot(Slot &s, int32_t *out, int n)
{
	const Tables &t = tables();
	auto lfo = [](Lfo &l) { l.phase += l.step; return l.scale[l.table[(l.phase >> LFO_SHIFT) & 0xff]] << (TL_SHIFT - LFO_SHIFT); };
	// ligt het hele monster in een stuk ROM, dan rechtstreeks lezen (+1: de laatste stap kan net voorbij het eind)
	const uint8_t *data = nullptr;
	if (Plain) {
		const uint32_t first = s.s.start & 0x1fffff, last = first + s.s.end + 1;
		if (last < 0x100000 && last < rom_size) data = rom + first;
		else if (first >= 0x100000 && last < 0x200000 && bank + (last - 0x100000) < rom_size) data = rom + bank + (first - 0x100000);
	}
	const uint32_t end = s.s.end << TL_SHIFT, back = (s.s.end - s.s.loop) << TL_SHIFT;
	const uint32_t pan = s.pan << 7;
	uint32_t offset = s.offset, tl = s.tl;
	int32_t prev = s.prev;
	int32_t lv = t.left[(tl >> TL_SHIFT) | pan], rv = t.right[(tl >> TL_SHIFT) | pan];
	// in DECAY2 zonder verval verandert de omhullende niet meer
	const bool held = s.state == DECAY2 && !s.decay2_rate;
	const int32_t held_env = t.exp_volume[s.volume >> EG_SHIFT];
	for (int i = 0; i < n; i++) {
		const uint32_t spos = offset >> TL_SHIFT;
		uint32_t step = s.step;
		const int32_t frac = offset & ((1 << TL_SHIFT) - 1);
		int32_t cur;
		if (Plain && data) {
			cur = (int16_t)(data[spos] << 8);
		} else if (s.s.format & 4) {   // 12 bits, twee monsters in drie bytes
			const uint32_t a = s.s.start + (spos >> 1) * 3;
			cur = !(spos & 1) ? (int16_t)(read(a) << 8 | ((read(a + 1) & 0xf) << 4)) : (int16_t)((read(a + 2) << 8) | (read(a + 1) & 0xf0));
		} else {
			cur = (int16_t)(read(s.s.start + spos) << 8);
		}
		int32_t v = prev + (((cur - prev) * frac) >> TL_SHIFT);   // een vermenigvuldiging, zelfde uitkomst
		if (!Plain && s.vibrato) step = (step * lfo(s.pitch_lfo)) >> TL_SHIFT;
		offset += step;
		if (spos ^ (offset >> TL_SHIFT)) prev = cur;
		if (offset >= end) offset -= back;
		if ((tl >> TL_SHIFT) != s.dest_tl) {
			tl += s.tl_step;
			// het volume van dit monster is dat van voor de stap
			const int32_t l = lv, r = rv;
			lv = t.left[(tl >> TL_SHIFT) | pan]; rv = t.right[(tl >> TL_SHIFT) | pan];
			if (!Plain && s.tremolo) v = (v * lfo(s.amp_lfo)) >> TL_SHIFT;
			v = (v * (held ? held_env : envelope(s))) >> 10;
			out[2 * i] += (l * v) >> TL_SHIFT;
			out[2 * i + 1] += (r * v) >> TL_SHIFT;
		} else {
			if (!Plain && s.tremolo) v = (v * lfo(s.amp_lfo)) >> TL_SHIFT;
			v = (v * (held ? held_env : envelope(s))) >> 10;
			out[2 * i] += (lv * v) >> TL_SHIFT;
			out[2 * i + 1] += (rv * v) >> TL_SHIFT;
		}
		if (!s.playing) break;
	}
	s.offset = offset;
	s.tl = tl;
	s.prev = prev;
}

void MultiPcm::mix(int32_t *out, int n)
{
	for (Slot &s : slots) {
		if (!s.playing) continue;
		if (!(s.s.format & 4) && !s.vibrato && !s.tremolo && s.s.end) mix_slot<true>(s, out, n);
		else mix_slot<false>(s, out, n);
	}
}
