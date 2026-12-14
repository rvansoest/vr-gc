#include "v60.h"

#define OpRead8(a)  m_program->read_byte(a)
#define OpRead16(a) m_program->read_word_unaligned(a)
#define OpRead32(a) m_program->read_dword_unaligned(a)

#include "mame/v60_parts.inc"

void v60_device::reset()
{
	memset(m_reg, 0, sizeof(m_reg));
	memset(&m_flags, 0, sizeof(m_flags));
	m_irq_line = m_nmi_line = CLEAR_LINE;
	m_stall_io = 0;
	m_reg[45] = 0x00006000;   // PIR
	PSW = 0x10000000;
	PC = 0xfffffff0;
	SYCW = 0x70;
	TKCW = 0xe000;
	PSW2 = 0xf002;
}

u32 v60_device::run(u32 n, u32 stop_a, u32 stop_b)
{
	if (m_irq_line != CLEAR_LINE)
		v60_try_irq();
	u32 done = 0;
	while (done < n && !m_program->yield) {
		m_PPC = PC;
		u32 inc = (this->*s_OpCodeTable[OpRead8(PC)])();
		PC += inc;
		done++;
		if (m_irq_line != CLEAR_LINE)
			v60_try_irq();
		if ((PC & 0xffffff) == stop_a || (PC & 0xffffff) == stop_b) break;
	}
	return done;
}
