// NEC V60, uit MAME (BSD-3, zie mame/LICENSE.md) met een eigen omhulsel.
#pragma once
#include "bus.h"

class v60_device {
public:
	Bus *m_program = nullptr, *m_io = nullptr;
	u8 (*irq_vector_cb)() = nullptr;

	void reset();
	/// Voer hoogstens n instructies uit; stopt eerder als idle() waar wordt.
	u32 run(u32 n, u32 stop_a = ~0u, u32 stop_b = ~0u);   // stopt ook zodra de PC op stop_a/b komt
	void set_irq(int state) { m_irq_line = state; if (state != CLEAR_LINE) v60_try_irq(); }
	u32 pc() const { return m_reg[32]; }
	u32 reg(int i) const { return m_reg[i]; }

#include "mame/v60_class.inc"

private:
	u8 irq_vector() { return irq_vector_cb(); }
};
