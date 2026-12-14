#include "board.h"
#include "multipcm.h"
#include "ymfm/ymfm_opn.h"
#include <cstring>
extern "C" {
#include "m68k/m68k.h"
}

namespace snd {
uint32_t ticks_cpu, ticks_pcm, ticks_ym;
int gain_pcm1 = 256, gain_pcm2 = 256, gain_ym = 256;
namespace {
#ifdef GEKKO
inline uint32_t now() { uint32_t t; __asm__ volatile("mftb %0" : "=r"(t)); return t; }
#else
inline uint32_t now() { return 0; }
#endif

const uint8_t *rom;
uint32_t rom_size;
uint8_t ram[0x10000];
MultiPcm pcm[2];

// ---- 8251 (alleen ontvangen) ---------------------------------------------
uint8_t queue[4096];
unsigned q_head, q_tail;
uint8_t rx_data;
bool rx_ready;
int rx_wait;   // 68000-cycli tot de volgende byte binnen kan zijn
constexpr int BYTE_CYCLES = CPU_CLOCK / 3125;   // 10 bits op 31250 baud
int uart_mode_next = 1;

// ---- YM3438 ---------------------------------------------------------------
constexpr int YM_CLOCK = 8000000;
struct Intf : ymfm::ymfm_interface {
	int32_t timer[2] = {-1, -1};   // in klokken van de chip
	int32_t busy = 0;
	void ymfm_set_timer(uint32_t n, int32_t clocks) override { timer[n] = clocks; }
	void ymfm_set_busy_end(uint32_t clocks) override { busy = clocks; }
	bool ymfm_is_busy() override { return busy > 0; }
	void advance(int32_t clocks)
	{
		if (busy > 0) busy -= clocks;
		for (int i = 0; i < 2; i++) {
			if (timer[i] < 0) continue;
			timer[i] -= clocks;
			if (timer[i] <= 0) { timer[i] = -1; m_engine->engine_timer_expired(i); }
		}
	}
} intf;
// De uitvoer van de FM-chip alleen om het andere monster: klok (omhullenden, fases) blijft op volle
// snelheid, 28 kHz aan uitvoer is genoeg en scheelt op de GameCube rekentijd.
struct Ym : ymfm::ym3438 {
	using ymfm::ym3438::ym3438;
	void skip() { m_fm.clock(fm_engine::ALL_CHANNELS); }
};
Ym ym(intf);
ymfm::ym3438::output_data ym_now;
uint32_t ym_phase;   // 16.16: monsters van de chip per uitvoermonster
uint32_t ym_quiet;   // monsters stilte sinds de laatste schrijfactie
constexpr uint32_t YM_SILENT = 2000;   // in berekende monsters
uint32_t ym_half;
bool idle_loop;      // het programma heeft de bekende wachtlus op $1164

uint8_t read8(uint32_t a)
{
	a &= 0xffffff;
	if (a < 0x40000) return a < rom_size ? rom[a] : 0;
	if (a >= 0x80000 && a < 0xa0000) return a - 0x60000 < rom_size ? rom[a - 0x60000] : 0;
	if (a >= 0xf00000 && a < 0xf10000) return ram[a & 0xffff];
	if (a >= 0xc20000 && a < 0xc20004) {
		if (!(a & 1)) return 0;
		if (a & 2) return 0x01 | 0x04 | (rx_ready ? 0x02 : 0);   // zender leeg en klaar
		rx_ready = false;
		m68k_set_irq(0);
		return rx_data;
	}
	if (a >= 0xd00000 && a < 0xd00008) return (a & 1) ? ym.read((a >> 1) & 3) : 0;
	return 0;   // MultiPCM leest altijd 0
}

// 16 bits in een keer voor het gewone geval (programma en RAM): de 68000 haalt elke opdracht zo op, en via
// read8 zou de adresontleding twee keer per woord draaien.
inline uint16_t be16(const uint8_t *p)
{
	uint16_t v;
	memcpy(&v, p, 2);
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
	v = __builtin_bswap16(v);
#endif
	return v;
}
uint32_t read16(uint32_t a)
{
	a &= 0xffffff;
	if (a < 0x40000 && a + 1 < rom_size) return be16(rom + a);
	if (a >= 0xf00000 && a < 0xf0ffff) return be16(ram + (a & 0xffff));
	return read8(a) << 8 | read8(a + 1);
}

void write8(uint32_t a, uint8_t v)
{
	a &= 0xffffff;
	if (a >= 0xf00000 && a < 0xf10000) { ram[a & 0xffff] = v; return; }
	if (!(a & 1)) return;   // alle chips zitten op de oneven bytes
	if (a >= 0xc20000 && a < 0xc20004) {
		if (a & 2) {   // besturing: na een reset eerst de modus, dan opdrachten
			if (uart_mode_next) uart_mode_next = 0;
			else if (v & 0x40) uart_mode_next = 1;
		}
		return;
	}
	if (a >= 0xc40000 && a < 0xc40008) { pcm[0].write((a >> 1) & 3, v); return; }
	if (a >= 0xc60000 && a < 0xc60008) { pcm[1].write((a >> 1) & 3, v); return; }
	if (a == 0xc50001) { pcm[0].set_bank(v); return; }
	if (a == 0xc70001) { pcm[1].set_bank(v); return; }
	if (a >= 0xd00000 && a < 0xd00008) { ym.write((a >> 1) & 3, v); ym_quiet = 0; }
}

void run_cpu(int cycles)
{
	if (rx_wait > 0) rx_wait -= cycles;
	if (!rx_ready && rx_wait <= 0 && q_head != q_tail) {
		rx_data = queue[q_head++ & 4095];
		rx_ready = true;
		rx_wait = BYTE_CYCLES;
		m68k_set_irq(2);
	}
	// Virtua Racing wacht in $1164-$116F op timer A van de YM3438: niets te doen tot die vlag staat of er
	// een byte klaarligt, dus niet uitvoeren. Scheelt op de GameCube het grootste deel van de 68000.
	if (idle_loop && !rx_ready && !(ym.read_status() & 1)) {
		const unsigned pc = m68k_get_reg(nullptr, M68K_REG_PC);
		if (pc >= 0x1164 && pc < 0x1170) return;
	}
	m68k_execute(cycles);
}

}   // namespace

void init(const uint8_t *r, uint32_t rsize, const uint8_t *p1, uint32_t s1, const uint8_t *p2, uint32_t s2)
{
	rom = r;
	rom_size = rsize;
	memset(ram, 0, sizeof ram);
	pcm[0].init(p1, s1);
	pcm[1].init(p2, s2);
	q_head = q_tail = 0;
	rx_ready = false;
	rx_wait = 0;
	uart_mode_next = 1;
	ym.reset();
	ym_phase = 0;
	ym_quiet = 0;
	static const uint8_t wait[12] = {0x20, 0x7c, 0x00, 0xd0, 0x00, 0x01, 0x10, 0x10, 0xe2, 0x48, 0x64, 0xf4};
	idle_loop = rom_size > 0x1170 && !memcmp(rom + 0x1164, wait, sizeof wait);
	m68k_init();
	m68k_set_cpu_type(M68K_CPU_TYPE_68000);
	m68k_pulse_reset();
}

void command(uint8_t byte)
{
	if (q_tail - q_head < 4096) queue[q_tail++ & 4095] = byte;
}

void render(int16_t *out, int n)
{
	// per stukje van 16 monsters: eerst de 68000, dan het geluid
	constexpr int CHUNK = 16;
	const uint32_t ym_step = (uint32_t)(((uint64_t)ym.sample_rate(YM_CLOCK) << 16) / RATE);
	while (n > 0) {
		const int c = n < CHUNK ? n : CHUNK;
		const uint32_t t0 = now();
		run_cpu(224 * c);
		const uint32_t t1 = now();
		intf.advance(224 * c * (YM_CLOCK / 1000000) / (CPU_CLOCK / 1000000));   // zonder 64-bits deling
		int32_t mix[CHUNK * 2] = {}, second[CHUNK * 2] = {};
		int32_t *const other = gain_pcm1 == gain_pcm2 ? mix : second;   // gelijk volume: in een buffer
		pcm[0].mix(mix, c);
		pcm[1].mix(other, c);
		const uint32_t t2 = now();
		for (int i = 0; i < c; i++) {
			for (ym_phase += ym_step; ym_phase >= 0x10000; ym_phase -= 0x10000) {
				if (ym_quiet >= YM_SILENT || !gain_ym) { ym_now.data[0] = ym_now.data[1] = 0; continue; }   // stil of muziek uit: niet rekenen
				if ((ym_half ^= 1) == 0) { ym.skip(); continue; }
				ym.generate(&ym_now);
				ym_quiet = ym_now.data[0] || ym_now.data[1] ? 0 : ym_quiet + 1;
			}
			for (int ch = 0; ch < 2; ch++) {
				// verhoudingen uit MAME: MultiPCM 0.5, YM3438 0.3
				int32_t pcm_sum = mix[2 * i + ch] * gain_pcm1;
				if (other == second) pcm_sum += second[2 * i + ch] * gain_pcm2;
				int32_t v = pcm_sum / 512 + ym_now.data[ch] * 3 * gain_ym / 2560;
				out[2 * i + ch] = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
			}
		}
		ticks_cpu += t1 - t0; ticks_pcm += t2 - t1; ticks_ym += now() - t2;   // ym: met het mengen erbij
		out += 2 * c;
		n -= c;
	}
}

}   // namespace snd

extern "C" {
unsigned int m68k_read_memory_8(unsigned int a) { return snd::read8(a); }
unsigned int m68k_read_memory_16(unsigned int a) { return snd::read16(a); }
unsigned int m68k_read_memory_32(unsigned int a) { return m68k_read_memory_16(a) << 16 | m68k_read_memory_16(a + 2); }
void m68k_write_memory_8(unsigned int a, unsigned int v) { snd::write8(a, v); }
void m68k_write_memory_16(unsigned int a, unsigned int v) { snd::write8(a, v >> 8); snd::write8(a + 1, v); }
void m68k_write_memory_32(unsigned int a, unsigned int v) { m68k_write_memory_16(a, v >> 16); m68k_write_memory_16(a + 2, v); }
unsigned int m68k_read_disassembler_16(unsigned int a) { return m68k_read_memory_16(a); }
unsigned int m68k_read_disassembler_32(unsigned int a) { return m68k_read_memory_32(a); }
}
