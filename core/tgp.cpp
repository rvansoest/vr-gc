#include "tgp.h"
#include "machine.h"

// Hier en niet in machine.cpp: dan kan de compiler het geheugen van de TGP inlinen.
static u32 tgp_ram[0x400];

inline u32 TgpData::read_dword(u32 a)
{
	if (a == 0x100) {
		if (m->to_tgp.empty()) { m->tgp.stall(); return 0; }
		return m->to_tgp.pop();
	}
	return tgp_ram[a & 0x3ff];
}
inline void TgpData::write_dword(u32 a, u32 v)
{
	if (a == 0x400) m->from_tgp.push(v);
	else tgp_ram[a & 0x3ff] = v;
}
#include "mame/tgp_parts.inc"

void mb86233_device::reset()
{
	memset(tgp_ram, 0, sizeof tgp_ram);
	m_pc = m_ppc = m_sp = 0;
	m_st = F_ZRC|F_ZRD|F_ZX0|F_ZX1|F_ZX2|F_ZC0|F_ZC1;
	m_a = m_b = m_d = m_p = 0;
	m_r = m_rpc = m_c0 = m_c1 = 1;
	m_b0 = m_b1 = m_x0 = m_x1 = m_i0 = m_i1 = 0;
	m_sft = m_vsm = 0;
	m_vsmr = 7;
	m_mask = 0;
	m_m = 1;
	m_alu_stmask = m_alu_stset = m_alu_r1 = m_alu_r2 = 0;
	memset(m_pcs, 0, sizeof(m_pcs));
	m_gpio0 = m_gpio1 = m_gpio2 = m_gpio3 = false;
	m_stall = m_stalled = false;
	jit_prepare();
}

void mb86233_device::run(int n)
{
	m_stalled = false;
	m_icount = n;
	if (jit_code && !on_exec) jit_run();
	else execute_run();
}

// ---- vertaald programma ------------------------------------------------------
// De pc-versie rekent altijd met de interpreter; NOJIT=1 doet dat ook op de GameCube.
#if defined(GEKKO) && !defined(NO_JIT)
#include <ogc/cache.h>
#include <malloc.h>
#include "tgp_jit.h"

u32 mb86233_device::jit_dread(mb86233_device *d, u32 ea) { return d->m_data.read_dword(ea); }
void mb86233_device::jit_dwrite(mb86233_device *d, u32 ea, u32 v) { d->m_data.write_dword(ea, v); }
u32 mb86233_device::jit_ioread(mb86233_device *d, u32 ea) { return d->m_io.read_dword(ea); }
#ifdef JIT_VERIFY
// geheugen van de coprocessor: oude waarde bewaren om de schrijfactie terug te kunnen draaien
static u32 undo_at[512], undo_old[512], undo_new[512], undo_n;
#endif
void mb86233_device::jit_iowrite(mb86233_device *d, u32 ea, u32 v)
{
#ifdef JIT_VERIFY
	Machine *m = d->m_data.m;
	if ((ea & ~0x18u) == 1 && undo_n < 512) {
		undo_at[undo_n] = m->m_copro_ram_adr[(ea & 0x18) >> 3] & 0x1fff;
		undo_old[undo_n] = m->m_copro_ram_data[undo_at[undo_n]];
		undo_n++;
	}
#endif
	d->m_io.write_dword(ea, v);
}
u32 mb86233_device::jit_prog(mb86233_device *d, u32 ea) { return d->m_program.read_dword(ea); }
u32 mb86233_device::jit_conv(mb86233_device *d, u32 alu) { d->alu_pre(alu); return d->m_alu_r1; }
void mb86233_device::jit_wreg(mb86233_device *d, u32 r, u32 v) { d->write_reg(r, v); }
u32 mb86233_device::jit_mant(mb86233_device *, u32 v) { return get_mant(v); }
void mb86233_device::jit_push(mb86233_device *d, u32 ret) { d->m_pc = ret; d->pcs_push(); }
void mb86233_device::jit_pop(mb86233_device *d) { d->pcs_pop(); }
void mb86233_device::jit_done(mb86233_device *d, u32 n) { d->executed += n; }

// Eenmaal vertaald en bewaard: MAIN MENU maakt een nieuw bord aan met hetzelfde programma.
static u32 jit_table[0x800], jit_rom[0x800];
static u32 *jit_mem;
static u32 jit_mem_words;

void mb86233_device::jit_prepare()
{
	jit_code = nullptr;
	if (jit_mem && !memcmp(jit_rom, m_cache.rom, sizeof jit_rom)) {
		jit_code = jit_mem;
		jit_words = jit_mem_words;
		return;
	}
	free(jit_mem);
	jit_mem = nullptr;
	const auto at = [this](const void *field) { return (u32)((const u8 *)field - (const u8 *)this); };
	const auto fn = [](auto f) { return (u32)(uintptr_t)f; };
	const TgpJitLayout l = {
		at(&m_st), at(&m_a), at(&m_b), at(&m_d), at(&m_p), at(&m_pc), at(&m_sp), at(&m_b0), at(&m_b1), at(&m_x0), at(&m_x1),
		at(&m_i0), at(&m_i1), at(&m_vsmr), at(&m_mask), at(&m_m), at(&m_r), at(&m_rpc), at(&m_c0), at(&m_c1), at(&m_sft),
		at(&m_gpio0), at(&m_gpio1), at(&m_gpio2), at(&m_gpio3), at(&m_stall), at(&m_stalled), at(&m_icount),
		(u32)tgp_ram, (u32)jit_table,
		fn(jit_dread), fn(jit_dwrite), fn(jit_ioread), fn(jit_iowrite), fn(jit_prog), fn(jit_conv), fn(jit_wreg), fn(jit_mant),
		fn(jit_push), fn(jit_pop), fn(jit_done),
	};
	if (l.icount > 0x7ff0 || l.st > 0x7ff0) return;
	std::vector<u32> code;
	u32 labels[0x800];
	if (!tgp_jit_compile(m_cache.rom, l, code, labels)) return;
	u32 *mem = (u32 *)memalign(32, code.size() * 4);
	if (!mem) return;
	memcpy(mem, code.data(), code.size() * 4);
	DCFlushRange(mem, code.size() * 4);
	ICInvalidateRange(mem, code.size() * 4);
	for (u32 i = 0; i < 0x800; i++) jit_table[i] = (u32)(mem + labels[i]);
	memcpy(jit_rom, m_cache.rom, sizeof jit_rom);
	jit_words = jit_mem_words = code.size();
	core_log("TGP program translated: %u KB", (unsigned)(code.size() * 4 / 1024));
	jit_code = jit_mem = mem;
}

#ifndef JIT_VERIFY
void mb86233_device::jit_run() { ((void (*)(mb86233_device *))jit_code)(this); }
#else
// Controle: elke keer eerst de vertaling, dan dezelfde beginstand door de interpreter, en vergelijken.
#include <cstdio>
#include <ogc/system.h>
namespace {
struct Snap {
	u32 reg[5]; u16 r16[14]; u8 r8[6]; bool stalled; u64 executed;
	unsigned in_head, in_tail, out_head, out_tail;
	u32 ram[0x400], copro_reg[16], out[64];
};
}
void mb86233_device::jit_run()
{
	Machine *m = m_data.m;
	static Snap before, a, b;
	static u8 device[sizeof(mb86233_device)];
	static u32 calls;
	const auto grab = [&](Snap &s, unsigned from) {
		const u32 r[5] = {m_st, m_a, m_b, m_d, m_p};
		const u16 h[14] = {m_pc, m_sp, m_b0, m_b1, m_x0, m_x1, m_i0, m_i1, m_vsmr, m_pcs[0], m_pcs[1], m_pcs[2], m_pcs[3], (u16)(m_mask ^ m_m)};
		const u8 q[6] = {m_r, m_rpc, m_c0, m_c1, m_sft, m_vsm};
		memcpy(s.reg, r, sizeof r); memcpy(s.r16, h, sizeof h); memcpy(s.r8, q, sizeof q);
		s.stalled = m_stalled; s.executed = executed;
		s.in_head = m->to_tgp.head; s.in_tail = m->to_tgp.tail; s.out_head = m->from_tgp.head; s.out_tail = m->from_tgp.tail;
		memcpy(s.ram, tgp_ram, sizeof tgp_ram);
		const u32 c[16] = {m->m_copro_ram_adr[0], m->m_copro_ram_adr[1], m->m_copro_ram_adr[2], m->m_copro_ram_adr[3],
			m->m_copro_sincos_base, m->m_copro_inv_base, m->m_copro_isqrt_base, m->m_copro_atan_base[0], m->m_copro_atan_base[1],
			m->m_copro_atan_base[2], m->m_copro_atan_base[3], m->m_copro_data_base, m->m_v60_copro_fifo_r, 0, 0, 0};
		memcpy(s.copro_reg, c, sizeof c);
		memset(s.out, 0, sizeof s.out);
		for (unsigned i = from, n = 0; i != m->from_tgp.tail && n < 64; i++, n++) s.out[n] = m->from_tgp.q[i & 4095];
	};
	grab(before, m->from_tgp.tail);
	memcpy(device, this, sizeof device);
	undo_n = 0;
	((void (*)(mb86233_device *))jit_code)(this);
	grab(a, before.out_tail);
	for (u32 i = 0; i < undo_n; i++) undo_new[i] = m->m_copro_ram_data[undo_at[i]];
	for (u32 i = undo_n; i--;) m->m_copro_ram_data[undo_at[i]] = undo_old[i];
	// terug naar de beginstand
	memcpy((void *)this, device, sizeof device);
	m->to_tgp.head = before.in_head; m->from_tgp.tail = before.out_tail;
	memcpy(tgp_ram, before.ram, sizeof tgp_ram);
	const u32 *c = before.copro_reg;
	for (int i = 0; i < 4; i++) m->m_copro_ram_adr[i] = c[i], m->m_copro_atan_base[i] = c[7 + i];
	m->m_copro_sincos_base = c[4]; m->m_copro_inv_base = c[5]; m->m_copro_isqrt_base = c[6]; m->m_copro_data_base = c[11]; m->m_v60_copro_fifo_r = c[12];
	execute_run();
	grab(b, before.out_tail);
	calls++;
	bool copro_same = true;
	for (u32 i = 0; i < undo_n; i++) copro_same &= m->m_copro_ram_data[undo_at[i]] == undo_new[i];
	const char *what = memcmp(a.reg, b.reg, sizeof a.reg) ? "st/a/b/d/p" : memcmp(a.r16, b.r16, sizeof a.r16) ? "16-bit" :
		memcmp(a.r8, b.r8, sizeof a.r8) ? "8-bit" : a.stalled != b.stalled ? "stall" : a.executed != b.executed ? "count" :
		a.in_head != b.in_head || a.out_tail != b.out_tail ? "fifo" : memcmp(a.out, b.out, sizeof a.out) ? "output" :
		memcmp(a.ram, b.ram, sizeof a.ram) ? "ram" : !copro_same ? "copro ram" :
		memcmp(a.copro_reg, b.copro_reg, sizeof a.copro_reg) ? "copro reg" : nullptr;
	static int reports;
	if (what && reports < 8) {
		reports++;
		SYS_Report("JIT DIFF %s: call %u start %03x jit pc %03x int pc %03x st %08x/%08x a %08x/%08x b %08x/%08x d %08x/%08x p %08x/%08x n %u/%u\n",
			what, calls, before.r16[0], a.r16[0], b.r16[0], a.reg[0], b.reg[0], a.reg[1], b.reg[1], a.reg[2], b.reg[2], a.reg[3], b.reg[3], a.reg[4], b.reg[4],
			(u32)(a.executed - before.executed), (u32)(b.executed - before.executed));
	}
	if (!(calls % 20000)) SYS_Report("JIT verify: %u calls ok, %d differences\n", calls, reports);
}
#endif
#else
void mb86233_device::jit_prepare() {}
void mb86233_device::jit_run() {}
#endif
