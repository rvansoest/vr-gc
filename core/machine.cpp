#include "machine.h"

// ---- coprocessor (uit MAME) ----------------------------------------------
namespace {
struct FifoRef { Machine *m; void push(u32 v) { m->to_tgp.push(v); m->run_tgp(); }
                 u32 pop() { if (m->from_tgp.empty()) m->run_tgp(); return m->from_tgp.pop(); } };
struct Table { const u8 *p; u32 operator[](u32 i) const { return load32(p + i * 4); } };
struct Data  { const u8 *const *blk; u32 size; u32 bytes() const { return size; } u32 as_u32(u32 i) const { return load32(blk[i >> 14] + (i & 0x3fff) * 4); } };
struct Running { bool side_effects_disabled() const { return false; } };
}
#define COMBINE_DATA(p) (*(p) = (*(p) & ~mem_mask) | (data & mem_mask))
#define m_copro_fifo_in  (&fifo_ref)
#define m_copro_fifo_out (&fifo_ref)
#define m_copro_tables   (Table{tgptab})
#define m_copro_data     (&data_ref)
#define machine()        (Running{})
static FifoRef fifo_ref;
static Data data_ref;
#include <algorithm>
#include <iterator>
#include "mame/copro.inc"
#undef machine
#undef m_copro_data
#undef m_copro_fifo_in
#undef m_copro_fifo_out

// ---- TGP-adresruimtes ------------------------------------------------------
u32 TgpIo::read_dword(u32 a)
{
	if (a >= 0x8000) return m->copro_data_r(a - 0x8000);
	if ((a & ~0x18u) == 0) return m->copro_ramadr_r(a);
	if ((a & ~0x18u) == 1) return m->copro_ramdata_r(a & 0x18);
	if (a >= 0x20 && a < 0x24) return m->copro_sincos_r(a - 0x20);
	if (a >= 0x24 && a < 0x28) return m->copro_atan_r();
	if (a >= 0x28 && a < 0x2a) return m->copro_inv_r(a - 0x28);
	if (a >= 0x2a && a < 0x2c) return m->copro_isqrt_r(a - 0x2a);
	return 0;
}
void TgpIo::write_dword(u32 a, u32 v)
{
	if ((a & ~0x18u) == 0) m->copro_ramadr_w(a, v);
	else if ((a & ~0x18u) == 1) m->copro_ramdata_w(a & 0x18, v);
	else if (a >= 0x20 && a < 0x24) m->copro_sincos_w(a - 0x20, v);
	else if (a >= 0x24 && a < 0x28) m->copro_atan_w(a - 0x24, v);
	else if (a >= 0x28 && a < 0x2a) m->copro_inv_w(a - 0x28, v);
	else if (a >= 0x2a && a < 0x2c) m->copro_isqrt_w(a - 0x2a, v);
	else if (a == 0x2e) m->copro_data_w(0, v);
}

// ---- V60-I/O ----------------------------------------------------------------
u16 Bus::io_read16(u32 a)
{
	const unsigned page = a >> 16;
	if (page >= 0xc0 && a < 0xc01000) return m->dpram[(a >> 1) & 0x7ff];
	if ((a & ~1u) == 0xc40000 || (a & ~1u) == 0xc40002) return (a & 2) ? 0x05 : 0x00; // 8251: zender klaar
	if (page == 0x68) return (a & 2) ? m->listctl[1] : (m->listctl[0] | 0x30);
	if (page == 0xd0 || page == 0xd1) return m->v60_copro_ram_adr_r();
	if (page == 0xd2 || page == 0xd3) return m->v60_copro_ram_r((a >> 1) & 1);
	if (page == 0xd8 || page == 0xd9) return m->v60_copro_fifo_r((a >> 1) & 1);
	if (page == 0xdc || page == 0xdd) return 0xffff;
	if (a == 0xe00002) return m->irq_mask;
	if (a == 0xe0000c || a == 0xe0000e) return 0;
	return 0;
}

void Bus::io_write16(u32 a, u16 data, u16 mask)
{
	if (a >= 0x780000 && a < 0x800000) {
		const u32 o = (a - 0x780000) & ~1;
		u16 cur = load16(m->chars.data() + o);
		cur = le16((cur & ~mask) | (data & mask));
		memcpy(m->chars.data() + o, &cur, 2);
		m->char_dirty[o >> 5] = 1;
		m->chars_changed = true;
		return;
	}
	const unsigned page = a >> 16;
	if (page >= 0xc0 && a < 0xc01000) {
		const unsigned i = (a >> 1) & 0x7ff;
		if (mask & 0xff) m->dpram[i] = i == 0x20 ? 0 : data;   // I/O-board (Z80) nagebootst: opdracht meteen klaar
		return;
	}
	if ((a & ~1u) == 0xc40000) { if (!(a & 2) && (mask & 0xff) && m->on_sound) m->on_sound(data); return; }   // 8251: data
	if (page == 0x68) { u16 &r = m->listctl[(a >> 1) & 1]; r = (r & ~mask) | (data & mask); return; }
	if (page == 0xd0 || page == 0xd1) { m->v60_copro_ram_adr_w(0, data, mask); return; }
	if (page == 0xd2 || page == 0xd3) { m->v60_copro_ram_w((a >> 1) & 1, data, mask); return; }
	if (page == 0xd8 || page == 0xd9) { m->v60_copro_fifo_w((a >> 1) & 1, data); return; }
	if (a == 0xe00000) {
		if (!(mask & 0xff)) return;
		if ((data & 0xff) == 0x10) m->irq_status = 0;
		else if ((data & 0xff) == 0x20) m->irq_status &= ~(1 << m->last_irq);
		else return;
		if (!m->irq_status) m->cpu.set_irq(CLEAR_LINE);
		return;
	}
	if (a == 0xe00002) { if (mask & 0xff) m->irq_mask = data; return; }
	if (a == 0xe00004) { if ((mask & 0xff) && (data & 0xf) == 1) m->set_bank((data >> 4) & 7); return; }
}

// ---- machine ------------------------------------------------------------------
static Machine *current;
static u8 irq_vector()
{
	for (int i = 0; i < 8; i++)
		if (BIT(current->irq_status, i)) { current->last_irq = i; break; }
	return current->last_irq;
}

static void map(Bus &b, u32 start, u32 size, const u8 *r, u8 *w)
{
	for (u32 o = 0; o < size; o += 0x10000) {
		b.rd[(start + o) >> 16] = r ? r + o : nullptr;
		b.wr[(start + o) >> 16] = w ? w + o : nullptr;
	}
}

void Machine::set_bank(unsigned n)
{
	const unsigned first = 16 * (n & (bank_count - 1));
	for (unsigned i = 0; i < 16; i++) { bus.rd[0x10 + i] = bank_blk[first + i]; bus.wr[0x10 + i] = nullptr; }
}

// tabel per 64 KB: die van de aanroeper, of blokken in de platte data
static std::vector<const u8 *> block_table(const u8 *const *given, const u8 *flat, u32 size)
{
	std::vector<const u8 *> t(size >> 16);
	for (u32 i = 0; i < t.size(); i++) t[i] = given ? given[i] : flat + (i << 16);
	return t;
}

void Machine::init(const Roms &r)
{
	current = this;
	fifo_ref.m = this;
	tgpdata_blk = block_table(r.tgpdata_blocks, r.tgpdata, r.tgpdata_size);
	data_ref.blk = tgpdata_blk.data();
	tgptab = r.tgptab;
	bank_count = r.bank_size >> 20;
	data_ref.size = tgpdata_size = r.tgpdata_size;
	bank_blk = block_table(r.bank_blocks, r.bank, r.bank_size);
	bus.m = this;

	open.assign(0x10000, 0xff);
	for (int i = 0; i < 0x30; i++) bus.rd[i] = open.data();   // lege ROM-ruimte
	map(bus, 0x200000, 0x100000, r.prog, nullptr);
	if (r.progx || r.progx_blocks) {
		const auto t = block_table(r.progx_blocks, r.progx, 0x100000);
		for (int i = 0; i < 16; i++) bus.rd[0x30 + i] = t[i];
	}
	set_bank(0);

	ram_a.assign(0x10000, 0xff);   // NVRAM: MAME begint met allemaal enen
	ram_b.assign(0x40000, 0);
	disp.assign(0x20000, 0);
	tiles.assign(0x10000, 0);
	chars.assign(0x80000, 0);
	pal.assign(0x10000, 0);
	xlat.assign(0x10000, 0);
	map(bus, 0x400000, 0x10000, ram_a.data(), ram_a.data());
	map(bus, 0x500000, 0x40000, ram_b.data(), ram_b.data());
	if (r.progx || r.progx_blocks) {   // extra werkgeheugen dat de banenset verwacht (vr-complete: 8 KB @ 0x410000)
		ram_x.assign(0x10000, 0);
		map(bus, 0x410000, 0x10000, ram_x.data(), ram_x.data());
	}
	map(bus, 0x600000, 0x20000, disp.data(), disp.data());
	map(bus, 0x700000, 0x10000, tiles.data(), tiles.data());
	map(bus, 0x780000, 0x80000, chars.data(), nullptr);   // schrijven via io_write16: bijhouden wat verandert
	memset(char_dirty, 1, sizeof char_dirty);
	map(bus, 0x900000, 0x10000, pal.data(), pal.data());
	map(bus, 0x910000, 0x10000, xlat.data(), xlat.data());

	for (int i = 0xf8; i < 0xfc; i++) bus.rd[i] = open.data(), bus.wr[i] = nullptr;   // f80000: leeg
	map(bus, 0xfc0000, 0x40000, r.boot, nullptr);

	for (int i = 0; i < 0x800; i++) tgp.m_cache.rom[i] = load32(r.tgpprog + i * 4);
	tgp.m_data.m = this;
	tgp.m_io.m = this;
	copro_reset();
	tgp.reset();
	cpu.m_program = cpu.m_io = &bus;
	cpu.irq_vector_cb = irq_vector;
	cpu.reset();
	// I/O-board in rust, zoals MAME het dual-port RAM na het opstarten laat zien.
	static const u8 idle[0x13] = {0x80,0x01,0x01,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x00,0x00,0xff,0x01};
	memcpy(dpram, idle, sizeof(idle));
	for (int i = 0; i < 0x80; i++) dpram[0x100 + i] = r.eeprom[i ^ 1];
}

// De gepatchte banenset leest de eigenschappen van de auto uit cellen in het extra werkgeheugen;
// vr-complete vult die vanuit zijn eigen programma (src/games/vr/gameplay.cpp). Hier: de arcade-auto.
void Machine::pack_cells()
{
	auto put = [this](u32 a, u32 v) { bus.write_dword_unaligned(a, v); };
	put(0x411ff0, 0xfd3856);                       // wielposities
	static const u32 handling[6] = {0xfd15fb, 0xfd183b, 0xfd37ba, 0xfd37d6, 0xfd37f2, 0xfd380e};
	for (int i = 0; i < 6; i++) put(0x411fd0 + 4 * i, handling[i]);   // versnellingen en motor
	put(0x411fc0, 0x44e38000);                     // remkracht 1820.0
	put(0x411fbc, 0xc4e38000);                     // en dezelfde met minteken
	for (u32 i = 0; i < 12; i++)                   // camerastanden: de tabel van het spel (FF15C6)
		put(0x411e00 + 4 * i, bus.read_dword_unaligned(0xff15c6 + 4 * i));
	static const u32 interior[8] = {0x3ecb4396, 0x3f7851ec, 0x3ecdd2f2, 0x3f75c28f, 0x3ecccccd, 0x3f733333, 0x3ec7ae14, 0x3f666666};
	for (int i = 0; i < 8; i++) put(0x411e30 + 4 * i, interior[i]);   // dashboard, teller en stuur
	for (u32 i = 0; i < 3; i++) put(0x411e50 + 4 * i, 0x2e1270 + 0x10 * i);   // beschadigde cockpit
}

void Machine::run_frame(u32 budget)
{
	if (!ram_x.empty() && !load32(ram_x.data() + 0x1ff0)) pack_cells();   // ook na een geheugentest van het spel
	if (!BIT(irq_mask, 1)) { irq_status |= 2; cpu.set_irq(ASSERT_LINE); }
	run_tgp();
#ifdef GEKKO
	const u32 v_start = timebase(), v_tgp = tgp_ticks;
#endif
	u32 done = 0;
	while (done < budget) {
		if (idle_skip) {
			// Virtua Racing wacht op de vblank-teller op 0x500501 (zie tools/trace-stats.py).
			const u32 pc = cpu.pc() & 0xffffff;
			const bool b = ram_b[0x501] & 1;
			if ((pc == 0xfe13db && !b) || (pc == 0xfe13e7 && b)) { v60_idle_frames++; break; }
			const u32 r = cpu.run(budget - done, 0xfe13db, 0xfe13e7);
			if (!r) break;
			done += r;
		} else {
			done += cpu.run(budget - done);
		}
	}
	v60_instr += done;
#ifdef GEKKO
	v60_ticks += timebase() - v_start - (tgp_ticks - v_tgp);
#endif
	if (frame & 1) {
		// welke lijst getoond wordt (MAME set_current_render_list); het spel kan dit teruglezen
		if (!(listctl[0] & 4)) listctl[0] = (listctl[0] & ~0x40) | (listctl[0] & 8 ? 0x40 : 0);
		if (on_list) on_list(*this);
		if (listctl[0] & 4) listctl[0] ^= 0x40;
	}
	frame++;
}
