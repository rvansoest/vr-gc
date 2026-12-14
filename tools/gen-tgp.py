#!/usr/bin/env python3
"""Maak core/mame/tgp_*.inc (MB86233) en copro.inc uit een MAME-checkout (tag mame0289)."""
import pathlib, re, sys

src = pathlib.Path(sys.argv[1]) / 'src'
out = pathlib.Path(__file__).resolve().parent.parent / 'core/mame'
head = '// license:BSD-3-Clause\n// copyright-holders:Olivier Galibert\n// Gegenereerd door tools/gen-tgp.py - niet met de hand wijzigen.\n'

h = (src / 'devices/cpu/mb86233/mb86233.h').read_text()
enums = h[h.index('\tenum regs_ids'):h.index('\tmb86233_device(const')]
a = h.index('\tu32 m_st, m_a'); b = h.index('class mb86234_device')
members = h[a:b]; members = members[:members.rindex('};')]
(out / 'tgp_class.inc').write_text(head + enums + members)

c = (src / 'devices/cpu/mb86233/mb86233.cpp').read_text()
body = c[c.index('u32 mb86233_device::set_exp'):]
old = 'm_stall = false;\n\t\t}'
assert old in body
# MAME blijft bij een lege FIFO rondjes draaien; wij geven direct terug.
body = body.replace(old, 'm_stall = false;\n\t\t\tm_stalled = true;\n\t\t\texecuted--;\n\t\t\tm_icount = 1;\n\t\t}')
body = body.replace('debugger_instruction_hook(m_ppc);', 'executed++; if (on_exec) on_exec(m_ppc);')
(out / 'tgp_parts.inc').write_text(head + body)

m = (src / 'mame/sega/model1_m.cpp').read_text()
m = m[m.index('void model1_state::copro_reset()'):]
# de kaarten (address_map) horen bij MAME
a = m.index('/* Coprocessor TGP memory map */'); b = m.index('void model1_state::copro_ramadr_w')
m = m[:a] + m[b:]
m = m.replace('m_copro_ram_data.get()', 'm_copro_ram_data')
(out / 'copro.inc').write_text(head + m.replace('model1_state::', 'Machine::'))
