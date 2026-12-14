// Zie tgp_jit.h. Elke instructie van de chip wordt een stukje PowerPC met alle velden al ingevuld; de
// toestand blijft in het geheugen (mb86233_device). Vaste registers tijdens het draaien:
//   r31 chip, r30 TGP-geheugen, r29 sprongtabel, r28 aantal uitgevoerd, r27 restbudget,
//   r20/r21 uitkomst van de rekeneenheid, r22 nieuwe vlaggen, r23/r26 getransporteerde waarden, r24/r25 adressen.
// De volgorde binnen een instructie is die van execute_run(): niets aanpassen zonder daar te kijken.
#include "tgp_jit.h"

namespace {

enum { F_ZRD = 0x2, F_SGD = 0x8, ALU_MASK = 0x8aa };   // ZRD|SGD|CPD|OVD|DVZD
enum { EA1 = 24, EA2 = 25, V1 = 23, V2 = 26, R1 = 20, R2 = 21, STSET = 22 };

struct Ea { bool fixed; u32 value; int reg; };

struct Gen {
	const TgpJitLayout &l;
	std::vector<u32> &c;
	std::vector<std::pair<u32, u32>> to_label;   // (plek, programma-adres) voor b
	std::vector<u32> to_exit, to_stall;

	Gen(const TgpJitLayout &l_, std::vector<u32> &c_) : l(l_), c(c_) {}
	u32 here() const { return c.size(); }
	void put(u32 w) { c.push_back(w); }
	void d(u32 op, u32 rd, u32 ra, u32 imm) { put(op << 26 | rd << 21 | ra << 16 | (imm & 0xffff)); }
	void x(u32 xo, u32 a, u32 b, u32 cc) { put(31u << 26 | a << 21 | b << 16 | cc << 11 | xo << 1); }
	void addi(int rd, int ra, s32 imm) { d(14, rd, ra, imm); }
	void li(int rd, s32 imm) { addi(rd, 0, imm); }
	void li32(int rd, u32 v) { d(15, rd, 0, v >> 16); d(24, rd, rd, v); }
	void lwz(int rd, u32 off, int ra = 31) { d(32, rd, ra, off); }
	void stw(int rs, u32 off, int ra = 31) { d(36, rs, ra, off); }
	void lbz(int rd, u32 off) { d(34, rd, 31, off); }
	void stb(int rs, u32 off) { d(38, rs, 31, off); }
	void lhz(int rd, u32 off) { d(40, rd, 31, off); }
	void sth(int rs, u32 off) { d(44, rs, 31, off); }
	void cmpwi(int ra, s32 imm) { d(11, 0, ra, imm); }
	void add(int rd, int ra, int rb) { x(266, rd, ra, rb); }
	void and_(int ra, int rs, int rb) { x(28, rs, ra, rb); }
	void andc(int ra, int rs, int rb) { x(60, rs, ra, rb); }
	void or_(int ra, int rs, int rb) { x(444, rs, ra, rb); }
	void xor_(int ra, int rs, int rb) { x(316, rs, ra, rb); }
	void nor(int ra, int rs, int rb) { x(124, rs, ra, rb); }
	void slw(int ra, int rs, int rb) { x(24, rs, ra, rb); }
	void srw(int ra, int rs, int rb) { x(536, rs, ra, rb); }
	void sraw(int ra, int rs, int rb) { x(792, rs, ra, rb); }
	void mr(int ra, int rs) { or_(ra, rs, rs); }
	void rlwinm(int ra, int rs, u32 sh, u32 mb, u32 me) { put(21u << 26 | rs << 21 | ra << 16 | sh << 11 | mb << 6 | me << 1); }
	void clr16(int ra, int rs) { rlwinm(ra, rs, 0, 16, 31); }
	// voorwaardelijke sprong vooruit; patch() zet het doel op de huidige plek
	u32 beq() { put(16u << 26 | 12u << 21 | 2u << 16); return here() - 1; }
	u32 bne() { put(16u << 26 | 4u << 21 | 2u << 16); return here() - 1; }
	u32 blt() { put(16u << 26 | 12u << 21 | 0u << 16); return here() - 1; }
	u32 bgt() { put(16u << 26 | 12u << 21 | 1u << 16); return here() - 1; }
	void patch(u32 at) { c[at] |= ((here() - at) * 4) & 0xfffc; }
	void b_fwd(std::vector<u32> &list) { list.push_back(here()); put(18u << 26); }
	void b_label(u32 pc) { to_label.push_back({here(), pc}); put(18u << 26); }
	void set_b(u32 at, u32 target) { c[at] |= ((target - at) * 4) & 0x03fffffc; }
	// hulpfunctie aanroepen; argumenten staan al in r4 en r5, r3 is de chip
	void call(u32 fn) { mr(3, 31); li32(12, fn); put(0x7d8903a6); put(0x4e800421); }   // mtctr r12; bctrl

	// ---- adressen ----
	Ea ea_pre(int unit, u32 r, int reg) {
		const u32 bo = unit ? l.b1 : l.b0, xo = unit ? l.x1 : l.x0;
		switch (r & 0x180) {
		case 0x000: return {true, r & 0x7f, 0};
		case 0x080: case 0x100:
			lhz(reg, bo); lhz(0, xo); add(reg, reg, 0); addi(reg, reg, r & 0x7f); clr16(reg, reg);
			return {false, 0, reg};
		}
		switch (r & 0x60) {
		case 0x00: lhz(reg, bo); lhz(0, xo); add(reg, reg, 0); break;
		case 0x20: lhz(reg, xo); break;
		case 0x40: lhz(reg, xo); lhz(0, l.vsmr); and_(reg, reg, 0); lhz(0, bo); add(reg, reg, 0); break;
		default:   lhz(reg, xo); lhz(0, l.vsmr); and_(reg, reg, 0); break;
		}
		clr16(reg, reg);
		return {false, 0, reg};
	}
	void ea_post(int unit, u32 r) {
		if (!(r & 0x100)) return;
		const u32 xo = unit ? l.x1 : l.x0;
		lhz(0, xo);
		if (!(r & 0x080)) { lhz(4, unit ? l.i1 : l.i0); add(0, 0, 4); }
		else { const s32 s = (s32)(r << 27) >> 27; mr(4, 0); addi(4, 4, s); mr(0, 4); }
		sth(0, xo);
	}
	// +0x200; 'wrap': het adres is 16 bits (schrijven), anders niet (lezen), zoals in de interpreter
	Ea plus200(Ea e, bool wrap) {
		if (e.fixed) { e.value += 0x200; if (wrap) e.value &= 0xffff; return e; }
		addi(e.reg, e.reg, 0x200);
		if (wrap) clr16(e.reg, e.reg);
		return e;
	}
	void ea_to(int reg, const Ea &e) { if (e.fixed) li32(reg, e.value); else mr(reg, e.reg); }

	// ---- geheugen ----
	void lwzx(int rd, int ra, int rb) { x(23, rd, ra, rb); }
	void stwx(int rs, int ra, int rb) { x(151, rs, ra, rb); }
	// Het gewone geval (TGP-geheugen) meteen; alleen de FIFO-adressen gaan via een aanroep.
	void data_read(const Ea &e, int rd) {
		if (e.fixed && e.value != 0x100) { lwz(rd, (e.value & 0x3ff) * 4, 30); return; }
		u32 done = 0;
		if (!e.fixed) {
			cmpwi(e.reg, 0x100);
			const u32 slow = beq();
			rlwinm(0, e.reg, 2, 20, 29); lwzx(rd, 30, 0);
			done = here(); put(18u << 26);
			patch(slow);
		}
		ea_to(4, e); call(l.dread); mr(rd, 3);
		lbz(0, l.stall); cmpwi(0, 0);
		const u32 ok = beq(); b_fwd(to_stall); patch(ok);
		if (!e.fixed) set_b(done, here());
	}
	void data_write(const Ea &e, int rs) {
		if (e.fixed && e.value != 0x400) { stw(rs, (e.value & 0x3ff) * 4, 30); return; }
		u32 done = 0;
		if (!e.fixed) {
			cmpwi(e.reg, 0x400);
			const u32 slow = beq();
			rlwinm(0, e.reg, 2, 20, 29); stwx(rs, 30, 0);
			done = here(); put(18u << 26);
			patch(slow);
		}
		ea_to(4, e); mr(5, rs); call(l.dwrite);
		if (!e.fixed) set_b(done, here());
	}
	void io_read(const Ea &e, int rd) { ea_to(4, e); call(l.ioread); mr(rd, 3); }
	void io_write(const Ea &e, int rs) { ea_to(4, e); mr(5, rs); call(l.iowrite); }
	void prog_read(const Ea &e, int rd) { ea_to(4, e); call(l.prog); mr(rd, 3); }

	// ---- registers ----
	void read_reg(u32 r, int rd) {
		r &= 0x3f;
		if (r >= 0x20 && r < 0x30) { li(rd, 0); return; }
		switch (r) {
		case 0x00: lhz(rd, l.b0); break;
		case 0x01: lhz(rd, l.b1); break;
		case 0x02: lhz(rd, l.x0); break;
		case 0x03: lhz(rd, l.x1); break;
		case 0x0c: lbz(rd, l.c0); break;
		case 0x0d: lbz(rd, l.c1); break;
		case 0x10: lwz(rd, l.a); break;
		case 0x13: lwz(rd, l.b); break;
		case 0x19: lwz(rd, l.d); break;
		case 0x1c: lwz(rd, l.p); break;
		case 0x11: case 0x14: case 0x1a: case 0x1d:   // exponent
			lwz(rd, r == 0x11 ? l.a : r == 0x14 ? l.b : r == 0x1a ? l.d : l.p); rlwinm(rd, rd, 9, 24, 31); break;
		case 0x12: case 0x15: case 0x1b: case 0x1e:   // mantisse
			lwz(4, r == 0x12 ? l.a : r == 0x15 ? l.b : r == 0x1b ? l.d : l.p); call(l.mant); mr(rd, 3); break;
		case 0x1f: lbz(rd, l.sft); break;
		case 0x34: lbz(rd, l.rpc); break;
		default: li(rd, 0); break;
		}
	}
	// rs mag niet r3/r4/r5/r12 zijn
	void write_reg(u32 r, int rs) {
		r &= 0x3f;
		if ((r >= 0x20 && r < 0x30) || r == 0x0f) return;
		switch (r) {
		case 0x00: sth(rs, l.b0); break;
		case 0x01: sth(rs, l.b1); break;
		case 0x02: sth(rs, l.x0); break;
		case 0x03: sth(rs, l.x1); break;
		case 0x05: sth(rs, l.i0); break;
		case 0x06: sth(rs, l.i1); break;
		case 0x08: sth(rs, l.sp); break;
		case 0x10: stw(rs, l.a); break;
		case 0x13: stw(rs, l.b); break;
		case 0x19: stw(rs, l.d); break;
		case 0x1c: stw(rs, l.p); break;
		case 0x1f: stb(rs, l.sft); break;
		case 0x34: stb(rs, l.rpc); break;
		case 0x3c: sth(rs, l.mask); break;
		default: li(4, r); mr(5, rs); call(l.wreg); break;   // vlaggen, exponent/mantisse, rest
		}
	}

	// ---- rekeneenheid ----
	void fop(u32 xo, u32 off_a, u32 off_b, int rd) {   // enkele precisie, via het geheugen
		d(48, 1, 31, off_a); d(48, 2, 31, off_b);       // lfs f1, f2
		if (xo == 25) put(59u << 26 | 1u << 21 | 1u << 16 | 2u << 6 | xo << 1);   // fmuls f1,f1,f2
		else put(59u << 26 | 1u << 21 | 1u << 16 | 2u << 11 | xo << 1);
		d(52, 1, 1, 8);                                  // stfs f1,8(r1)
		lwz(rd, 8, 1);
	}
	void flags_int(int v) {
		cmpwi(v, 0); li(STSET, F_ZRD);
		const u32 z = beq();
		li(STSET, F_SGD);
		const u32 n = blt();
		li(STSET, 0);
		patch(z); patch(n);
	}
	void flags_fp(int v) {
		rlwinm(0, v, 0, 1, 31); cmpwi(0, 0); li(STSET, F_ZRD);
		const u32 z = beq();
		cmpwi(v, 0); li(STSET, F_SGD);
		const u32 n = blt();
		li(STSET, 0);
		patch(z); patch(n);
	}
	void alu_pre(u32 alu) {
		enum { FADD = 21, FSUB = 20, FMUL = 25, FDIV = 18 };
		switch (alu) {
		case 0x01: lwz(3, l.d); lwz(4, l.a); and_(R1, 3, 4); flags_int(R1); break;
		case 0x02: lwz(3, l.d); lwz(4, l.a); or_(R1, 3, 4); flags_int(R1); break;
		case 0x03: lwz(3, l.d); lwz(4, l.a); xor_(R1, 3, 4); flags_int(R1); break;
		case 0x04: lwz(3, l.d); nor(R1, 3, 3); flags_int(R1); break;
		case 0x05: fop(FSUB, l.d, l.a, 6); flags_fp(6); break;
		case 0x06: fop(FADD, l.d, l.a, R1); flags_fp(R1); break;
		case 0x07: fop(FSUB, l.d, l.a, R1); flags_fp(R1); break;
		case 0x08: fop(FMUL, l.a, l.b, R1); break;
		case 0x09: fop(FADD, l.d, l.p, R1); fop(FMUL, l.a, l.b, R2); flags_fp(R1); break;
		case 0x0a: fop(FSUB, l.d, l.p, R1); fop(FMUL, l.a, l.b, R2); flags_fp(R1); break;
		case 0x0b: lwz(3, l.d); rlwinm(R1, 3, 0, 1, 31); flags_fp(R1); break;
		case 0x0c: fop(FADD, l.d, l.p, R1); flags_fp(R1); break;
		case 0x0d: lwz(R1, l.p); fop(FMUL, l.a, l.b, R2); flags_fp(R1); break;
		case 0x0e: case 0x0f: li(4, alu); call(l.conv); mr(R1, 3); flags_int(R1); break;
		case 0x10: fop(FDIV, l.d, l.a, R1); flags_fp(R1); break;
		case 0x11: {   // fned: min, behalve van nul
			lwz(3, l.d); d(27, 3, R1, 0x8000); cmpwi(3, 0);   // xoris
			const u32 nz = bne(); li(R1, 0); patch(nz);
			flags_fp(R1); break;
		}
		case 0x13: fop(FADD, l.b, l.a, R1); flags_fp(R1); break;
		case 0x14: fop(FSUB, l.b, l.a, R1); flags_fp(R1); break;
		case 0x16: lwz(3, l.d); lbz(4, l.sft); srw(R1, 3, 4); flags_int(R1); break;
		case 0x17: lwz(3, l.d); lbz(4, l.sft); slw(R1, 3, 4); flags_int(R1); break;
		case 0x18: lwz(3, l.d); lbz(4, l.sft); sraw(R1, 3, 4); flags_int(R1); break;
		case 0x19: lwz(3, l.d); lbz(4, l.sft); slw(R1, 3, 4); flags_int(R1); break;
		case 0x1a: lwz(3, l.d); lwz(4, l.a); add(R1, 3, 4); flags_int(R1); break;
		case 0x1b: lwz(3, l.d); lwz(4, l.a); x(40, R1, 4, 3); flags_int(R1); break;   // subf: r3 - r4
		}
	}
	void update_st() { lwz(3, l.st); li(4, ALU_MASK); andc(3, 3, 4); or_(3, 3, STSET); stw(3, l.st); }
	void alu_post_1(u32 alu) {
		switch (alu) {
		case 0x01: case 0x02: case 0x03: case 0x04: case 0x0e: case 0x0f: case 0x16: case 0x17:
		case 0x18: case 0x19: case 0x1a: case 0x1b: stw(R1, l.d); update_st(); break;
		}
	}
	void alu_post_2(u32 alu) {
		switch (alu) {
		case 0x05: update_st(); break;
		case 0x06: case 0x07: case 0x0b: case 0x0c: case 0x10: case 0x11: case 0x13: case 0x14: stw(R1, l.d); update_st(); break;
		case 0x08: stw(R1, l.p); break;
		case 0x09: case 0x0a: case 0x0d: stw(R1, l.d); stw(R2, l.p); update_st(); break;
		}
	}

	// ---- instructies ----
	void lab(u32 op) {
		const u32 r1 = op & 0x1ff, r2 = (op >> 9) & 0x1ff, alu = (op >> 21) & 0x1f, sub = (op >> 18) & 7;
		alu_pre(alu);
		if (sub == 0 || sub == 1 || sub == 3 || sub == 4) {
			Ea e1 = ea_pre(0, r1, EA1);
			if (sub == 4) e1 = plus200(e1, false);
			data_read(e1, V1);
			Ea e2 = ea_pre(1, r2, EA2);
			if (sub == 3) e2 = plus200(e2, false);
			if (sub < 2) io_read(e2, V2); else data_read(e2, V2);
			ea_post(0, r1); ea_post(1, r2);
			stw(V1, l.a); stw(V2, l.b);
		}
		alu_post_1(alu); alu_post_2(alu);
	}
	void write_internal(u32 r, int rs, bool bank) {
		Ea e = ea_pre(1, r, EA2);
		if (bank) e = plus200(e, true);
		data_write(e, rs);
		ea_post(1, r);
	}
	void write_io(u32 r, int rs) { const Ea e = ea_pre(1, r, EA2); io_write(e, rs); ea_post(1, r); }
	void ldmov(u32 op) {
		const u32 r1 = op & 0x1ff, r2 = (op >> 9) & 0x1ff, alu = (op >> 21) & 0x1f, sub = (op >> 18) & 7;
		alu_pre(alu);
		switch (sub) {
		case 0: case 1: { data_read(ea_pre(0, r1, EA1), V1); ea_post(0, r1); alu_post_1(alu); write_io(r2, V1); break; }
		case 2: { io_read(ea_pre(0, r1, EA1), V1); ea_post(0, r1); alu_post_1(alu); write_internal(r2, V1, false); break; }
		case 3: { data_read(ea_pre(0, r1, EA1), V1); ea_post(0, r1); alu_post_1(alu); write_internal(r2, V1, true); break; }
		case 4: { data_read(plus200(ea_pre(0, r1, EA1), false), V1); ea_post(0, r1); alu_post_1(alu); write_internal(r2, V1, false); break; }
		case 5: { prog_read(ea_pre(0, r1, EA1), V1); ea_post(0, r1); alu_post_1(alu); write_internal(r2, V1, false); break; }
		case 7:
			switch (r2 >> 6) {
			case 0: read_reg(r2, V1); alu_post_1(alu); write_internal(r1, V1, false); break;
			case 1: read_reg(r2, V1); alu_post_1(alu); write_io(r1, V1); break;
			case 2: data_read(plus200(ea_pre(1, r1, EA2), false), V1); ea_post(1, r1); alu_post_1(alu); write_reg(r2, V1); break;
			case 3: data_read(ea_pre(1, r1, EA2), V1); ea_post(1, r1); alu_post_1(alu); write_reg(r2, V1); break;
			case 4: io_read(ea_pre(1, r1, EA2), V1); ea_post(1, r1); alu_post_1(alu); write_reg(r2, V1); break;
			case 5: prog_read(ea_pre(0, r1, EA1), V1); ea_post(0, r1); alu_post_1(alu); write_reg(r2, V1); break;
			case 6: read_reg(r1, V1); alu_post_1(alu); write_reg(r2, V1); break;
			default: alu_post_1(alu); break;
			}
			break;
		default: alu_post_1(alu); break;
		}
		alu_post_2(alu);
	}
	// De lus van de chip: c0/c1 aftellen tot 1, dan de vlag.
	void count_down(u32 cond) {
		const u32 off = cond == 0x10 ? l.c0 : l.c1;
		lbz(3, off); cmpwi(3, 1);
		const u32 done = beq();
		addi(3, 3, -1); stb(3, off); rlwinm(3, 3, 0, 24, 31); cmpwi(3, 1);
		const u32 no = bne();
		lwz(3, l.st); d(25, 3, 3, cond == 0x10 ? 0x4000 : 0x8000); stw(3, l.st);   // oris
		patch(done); patch(no);
	}
	void jump_static(u32 target) {
		li32(0, target); sth(0, l.pc);
		addi(27, 27, -1); cmpwi(27, 0);
		const u32 go = bgt(); b_fwd(to_exit); patch(go);
		if (target < 0x800) b_label(target); else b_fwd(to_exit);
	}
	void jump_dynamic() {   // l.pc is al gezet
		addi(27, 27, -1); cmpwi(27, 0);
		const u32 go = bgt(); b_fwd(to_exit); patch(go);
		lhz(3, l.pc); d(10, 0, 3, 0x800);   // cmplwi
		const u32 in = blt(); b_fwd(to_exit); patch(in);
		rlwinm(3, 3, 2, 0, 29); x(23, 12, 29, 3); put(0x7d8903a6); put(0x4e800420);   // lwzx; mtctr; bctr
	}
	void branch(u32 op, u32 pc) {
		const u32 cond = (op >> 20) & 0x1f, sub = (op >> 17) & 7, data = op & 0xffff;
		const bool invert = op & 0x40000000;
		const bool counts = sub < 2 && (cond == 0x10 || cond == 0x11);
		// test: daarna is 'eq' waar als de bits nul zijn
		int fixed = -1;   // 0/1 als de uitkomst vaststaat
		bool when_nonzero = true;
		switch (cond) {
		case 0x00: lwz(3, l.st); d(28, 3, 3, F_ZRD); break;               // andi.
		case 0x01: lwz(3, l.st); d(28, 3, 3, F_SGD); when_nonzero = false; break;
		case 0x02: lwz(3, l.st); d(28, 3, 3, F_ZRD | F_SGD); break;
		case 0x0a: lbz(3, l.gpio0); cmpwi(3, 0); break;
		case 0x0b: lbz(3, l.gpio1); cmpwi(3, 0); break;
		case 0x0c: lbz(3, l.gpio2); cmpwi(3, 0); break;
		case 0x12: lbz(3, l.gpio3); cmpwi(3, 0); break;
		case 0x10: lwz(3, l.st); d(29, 3, 3, 0x4000); when_nonzero = false; break;   // andis.
		case 0x11: lwz(3, l.st); d(29, 3, 3, 0x8000); when_nonzero = false; break;
		case 0x16: fixed = 1; break;
		default: fixed = 0; break;
		}
		if (invert) { when_nonzero = !when_nonzero; if (fixed >= 0) fixed = !fixed; }
		u32 skip = 0;
		bool has_skip = false;
		if (fixed < 0) { skip = when_nonzero ? beq() : bne(); has_skip = true; }
		std::vector<u32> end;
		if (fixed != 0) {
			switch (sub) {
			case 0:
				if (counts) count_down(cond);
				jump_static(data);
				break;
			case 2:
				li32(4, pc + 1); call(l.push);
				jump_static(data);
				break;
			case 1: case 3:
				if (op & 0x4000) read_reg(op, V1);
				else { data_read(ea_pre(0, op & 0x1ff, EA1), V1); ea_post(0, op & 0x1ff); }
				if (sub == 3) { li32(4, pc + 1); call(l.push); }
				sth(V1, l.pc);
				if (counts) count_down(cond);
				jump_dynamic();
				break;
			case 5:
				call(l.pop);
				jump_dynamic();
				break;
			case 6:
				data_read(ea_pre(0, op & 0x1ff, EA1), V1); ea_post(0, op & 0x1ff); write_reg(op >> 9, V1);
				break;
			}
		}
		if (has_skip) {
			const bool jumps = sub == 0 || sub == 1 || sub == 2 || sub == 3 || sub == 5;
			if (!jumps && counts) b_fwd(end);
			patch(skip);
		}
		// niet genomen (of geen sprong): aftellen gebeurt ook dan
		if (counts) count_down(cond);
		for (u32 at : end) set_b(at, here());
	}

	void instr(u32 op, u32 pc, bool after_rep) {
		addi(28, 28, 1);
		switch ((op >> 26) & 0x3f) {
		case 0x00: lab(op); break;
		case 0x07: ldmov(op); break;
		case 0x0d: if (((op >> 17) & 7) == 5) { li(0, op & 0xffff); sth(0, l.m); } break;
		case 0x0e: {
			const u32 v = (u32)((s32)(op << 8) >> 8);
			switch ((op >> 24) & 3) {
			case 0: lwz(3, l.p); rlwinm(3, 3, 0, 0, 7); li32(4, op & 0xffffff); or_(3, 3, 4); stw(3, l.p); break;
			case 1: li32(3, v); stw(3, l.a); break;
			case 2: li32(3, v); stw(3, l.b); break;
			case 3: li32(3, v); stw(3, l.d); break;
			}
			break;
		}
		case 0x0f: {
			const u32 alu = (op >> 20) & 0x1f, sub = (op >> 17) & 7;
			alu_pre(alu);
			if (sub == 0) {
				li(3, 0);
				if (op & 4) stw(3, l.a);
				if (op & 8) stw(3, l.b);
				if (op & 0x10) stw(3, l.d);
			} else if (sub == 2) {
				if (op & 0x8000) read_reg(op, V1); else li32(V1, op);
				stb(V1, l.r);
				return;   // geen herhaling en geen nabewerking
			}
			alu_post_1(alu);
			break;
		}
		case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17:
		case 0x18: case 0x19: case 0x1a: case 0x1b: case 0x1c: case 0x1d: case 0x1e: case 0x1f:
			li32(V1, (u32)((s32)(op << 8) >> 8)); write_reg(op >> 24, V1);
			break;
		case 0x2f: case 0x3f: branch(op, pc); break;
		}
		if (after_rep) {   // rep: deze instructie herhalen tot de teller op 1 staat
			lbz(3, l.r); cmpwi(3, 1);
			const u32 done = beq();
			addi(3, 3, -1); stb(3, l.r);
			b_label(pc);
			patch(done);
		}
	}
};

bool is_rep(u32 op) { return ((op >> 26) & 0x3f) == 0x0f && ((op >> 17) & 7) == 2; }
bool is_branch(u32 op) { const u32 t = (op >> 26) & 0x3f; return t == 0x2f || t == 0x3f; }

}   // namespace

bool tgp_jit_compile(const u32 *rom, const TgpJitLayout &l, std::vector<u32> &code, u32 *labels)
{
	code.clear();
	code.reserve(96 * 1024);
	Gen g(l, code);
	// begin: r3 = chip
	g.d(37, 1, 1, (u32)-80);                 // stwu r1,-80(r1)
	g.put(0x7c0802a6); g.stw(0, 84, 1);      // mflr r0
	g.d(47, 20, 1, 32);                      // stmw r20,32(r1)
	g.mr(31, 3);
	g.li32(30, l.ram);
	g.li32(29, l.table);
	g.li(28, 0);
	g.lwz(27, l.icount);
	g.lhz(3, l.pc); g.d(10, 0, 3, 0x800);
	{ const u32 in = g.blt(); g.b_fwd(g.to_exit); g.patch(in); }
	g.rlwinm(3, 3, 2, 0, 29); g.x(23, 12, 29, 3); g.put(0x7d8903a6); g.put(0x4e800420);

	for (u32 pc = 0; pc < 0x800; pc++) {
		const bool after_rep = pc && is_rep(rom[pc - 1]) && !is_rep(rom[pc]);
		if (after_rep && is_branch(rom[pc])) return false;
		labels[pc] = g.here();
		g.to_stall.clear();
		g.instr(rom[pc], pc, after_rep);
		if (!g.to_stall.empty()) {   // wachten op invoer: hier later opnieuw beginnen
			const u32 skip = g.here(); g.put(18u << 26);
			for (u32 at : g.to_stall) g.set_b(at, g.here());
			g.li32(0, pc); g.sth(0, l.pc);
			g.li(0, 1); g.stb(0, l.stalled);
			g.li(0, 0); g.stb(0, l.stall);
			g.addi(28, 28, -1);
			g.b_fwd(g.to_exit);
			g.set_b(skip, g.here());
		}
		if (g.here() > 250000) return false;
	}
	// voorbij het einde: de interpreter neemt het over
	g.li(0, 0x800); g.sth(0, l.pc);
	const u32 exit = g.here();
	g.li(0, 0); g.stw(0, l.icount);
	g.mr(4, 28); g.call(l.done);
	g.d(46, 20, 1, 32);                      // lmw r20,32(r1)
	g.lwz(0, 84, 1); g.put(0x7c0803a6);      // mtlr r0
	g.addi(1, 1, 80);
	g.put(0x4e800020);                       // blr
	for (u32 at : g.to_exit) g.set_b(at, exit);
	for (auto &t : g.to_label) g.set_b(t.first, labels[t.second]);
	return true;
}
