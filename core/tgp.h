// Fujitsu MB86233 (TGP), uit MAME (BSD-3) met een eigen omhulsel.
#pragma once
#include "shim.h"

namespace util { static inline s32 sext(u32 v, int bits) { return (s32)(v << (32 - bits)) >> (32 - bits); } }

struct Machine;
struct TgpData  { Machine *m; u32 read_dword(u32 a); void write_dword(u32 a, u32 v); };
struct TgpIo    { Machine *m; u32 read_dword(u32 a); void write_dword(u32 a, u32 v); };
struct TgpRf    { u32 read_dword(u32) { return 0; } void write_dword(u32, u32) {} };
struct TgpProg  { u32 rom[0x800] = {}; u32 read_dword(u32 a) { return a < 0x800 ? rom[a] : 0; } };

class mb86233_device {
public:
	TgpProg m_cache, m_program;
	TgpData m_data;
	TgpIo m_io;
	TgpRf m_rf;
	int m_icount = 0;
	bool m_stalled = false;
	u64 executed = 0;
	void (*on_exec)(u16 pc) = nullptr;   // voor de vergelijking met MAME

	void stall() { m_stall = true; }
	void reset();
	/// Draai tot de invoer-FIFO leeg is (of n instructies).
	void run(int n);
	void execute_run();
	// Op de GameCube: het programma uit de ROM vertaald naar PowerPC (core/tgp_jit.cpp).
	void jit_prepare();
	u32 *jit_code = nullptr;
	u32 jit_words = 0;

private:
#include "mame/tgp_class.inc"
	static u32 jit_dread(mb86233_device *d, u32 ea);
	static void jit_dwrite(mb86233_device *d, u32 ea, u32 v);
	static u32 jit_ioread(mb86233_device *d, u32 ea);
	static void jit_iowrite(mb86233_device *d, u32 ea, u32 v);
	static u32 jit_prog(mb86233_device *d, u32 ea);
	static u32 jit_conv(mb86233_device *d, u32 alu);
	static void jit_wreg(mb86233_device *d, u32 r, u32 v);
	static u32 jit_mant(mb86233_device *d, u32 v);
	static void jit_push(mb86233_device *d, u32 ret);
	static void jit_pop(mb86233_device *d);
	static void jit_done(mb86233_device *d, u32 n);
	void jit_run();
};
