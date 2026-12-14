// Sega Model 1 (Virtua Racing): V60 + TGP + geheugen. Geen video- of geluidsuitvoer.
#pragma once
#include <vector>
#include "bus.h"
#include "tgp.h"
#include "v60.h"

/// ROM-bestanden zoals tools/romprep.py ze schrijft.
struct Roms {
	const u8 *prog;     // 1 MB   @ 0x200000
	const u8 *boot;     // 256 KB @ 0xfc0000
	const u8 *bank;     // 4 MB, venster van 1 MB @ 0x100000
	const u8 *tgpprog;  // 8 KB
	const u8 *tgptab;   // 256 KB
	const u8 *tgpdata;  // 2 MB
	const u8 *eeprom;   // 128 B (93c45 van het I/O-board)
	// Grotere banenset (vr-complete): meer dan het bord heeft.
	const u8 *progx = nullptr;          // 1 MB @ 0x300000
	u32 bank_size = 0x400000;           // of 8 MB
	u32 tgpdata_size = 0x200000;        // of 4 MB
	// De grote delen per blok van 64 KB, zodat de GameCube lege blokken kan delen. Zonder tabel
	// gebruikt de kern de platte pointer hierboven.
	const u8 *const *bank_blocks = nullptr, *const *progx_blocks = nullptr, *const *tgpdata_blocks = nullptr;
};

struct Fifo {
	u32 q[4096]; unsigned head = 0, tail = 0;
	bool empty() const { return head == tail; }
	void push(u32 v) { q[tail++ & 4095] = v; if (tail - head > 4096) fatalerror("FIFO vol\n"); }
	u32 pop() { return empty() ? 0 : q[head++ & 4095]; }
};

struct Machine {
	Bus bus;
	v60_device cpu;
	mb86233_device tgp;
	Fifo to_tgp, from_tgp;

	std::vector<u8> open, rom, ram_a, ram_x, ram_b, disp, tiles, chars, pal, xlat;
	u8 dpram[0x800] = {};
	u16 listctl[2] = {};
	u8 irq_status = 0, irq_mask = 0xff, last_irq = 0;
	u32 frame = 0;
	u32 bank_count = 4, tgpdata_size = 0x200000;
	u64 v60_instr = 0, v60_idle_frames = 0;
	bool idle_skip = true;
	// Aangeroepen vlak voor het wisselen van de displaylijsten (dan is de getoonde lijst af).
	void (*on_list)(Machine &) = nullptr;
	// elke byte die de V60 naar het geluidsbord stuurt
	void (*on_sound)(u8) = nullptr;

	// coprocessor-koppeling (namen uit MAME)
	const u8 *tgptab = nullptr;
	std::vector<const u8 *> bank_blk, tgpdata_blk;
	u32 m_copro_ram_data[0x2000] = {}, m_copro_ram_adr[4] = {};
	u32 m_copro_sincos_base = 0, m_copro_inv_base = 0, m_copro_isqrt_base = 0, m_copro_atan_base[4] = {};
	u32 m_copro_data_base = 0, m_v60_copro_fifo_r = 0, m_v60_copro_fifo_w = 0;
	u16 m_v60_copro_ram_adr = 0, m_v60_copro_ram_latch[2] = {};

	void init(const Roms &r);
	void run_frame(u32 budget = 34775);   // 16 MHz / 8 cycli / 57,52 Hz
	void set_bank(unsigned n);
#ifdef GEKKO
	// tijd die de TGP kost, in tikken van de timebase (voor de meting)
	static u32 timebase() { u32 t; __asm__ volatile("mftb %0" : "=r"(t)); return t; }
	u32 tgp_ticks = 0, v60_ticks = 0;   // v60_ticks: alleen de V60, zonder de TGP die tussendoor draait
	void run_tgp() { const u32 t = timebase(); tgp.run(1000000); tgp_ticks += timebase() - t; }
#else
	void run_tgp() { tgp.run(1000000); }
#endif
	void pack_cells();
	u8 char_dirty[0x4000];   // per teken van 32 bytes: veranderd sinds de weergave hem las
	bool chars_changed = true;

	void copro_reset();
	u16 v60_copro_ram_adr_r();
	void v60_copro_ram_adr_w(offs_t offset, u16 data, u16 mem_mask);
	u16 v60_copro_ram_r(offs_t offset);
	void v60_copro_ram_w(offs_t offset, u16 data, u16 mem_mask);
	u16 v60_copro_fifo_r(offs_t offset);
	void v60_copro_fifo_w(offs_t offset, u16 data);
	void copro_ramadr_w(offs_t offset, u32 data, u32 mem_mask = ~0u);
	u32 copro_ramadr_r(offs_t offset);
	void copro_ramdata_w(offs_t offset, u32 data, u32 mem_mask = ~0u);
	u32 copro_ramdata_r(offs_t offset);
	void copro_sincos_w(offs_t offset, u32 data, u32 mem_mask = ~0u);
	u32 copro_sincos_r(offs_t offset);
	void copro_inv_w(offs_t offset, u32 data, u32 mem_mask = ~0u);
	u32 copro_inv_r(offs_t offset);
	void copro_isqrt_w(offs_t offset, u32 data, u32 mem_mask = ~0u);
	u32 copro_isqrt_r(offs_t offset);
	void copro_atan_w(offs_t offset, u32 data, u32 mem_mask = ~0u);
	u32 copro_atan_r();
	void copro_data_w(offs_t offset, u32 data, u32 mem_mask = ~0u);
	u32 copro_data_r(offs_t offset);
};
