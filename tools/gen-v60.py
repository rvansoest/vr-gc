#!/usr/bin/env python3
"""Maak core/mame/v60_class.inc en v60_parts.inc uit een MAME-checkout (tag mame0289).
De instructiecode (*.hxx) blijft ongewijzigd; alleen het device-framework valt weg."""
import pathlib, re, sys

src = pathlib.Path(sys.argv[1]) / 'src/devices/cpu/v60'
out = pathlib.Path(__file__).resolve().parent.parent / 'core/mame'
head = '// license:BSD-3-Clause\n// copyright-holders:Farfetch\'d, R. Belmont\n// Gegenereerd door tools/gen-v60.py - niet met de hand wijzigen.\n'

h = (src / 'v60.h').read_text()
body = h[h.index('\ttypedef uint32_t (v60_device::*am_func)'):h.index('class v70_device')]
body = body[:body.rindex('};')]
drop = re.compile(r'devcb_|address_space|memory_access|std::function|m_debugger_temp')
(out / 'v60_class.inc').write_text(head + ''.join(l for l in body.splitlines(True) if not drop.search(l)))

c = (src / 'v60.cpp').read_text()
a = c.index('// macros stolen from MAME')
b = c.index('void v60_device::device_start()')
irq = c[c.index('void v60_device::v60_do_irq'):c.index('void v60_device::execute_set_input')]
irq = irq.replace('standard_irq_callback(vector, PC);', '').replace('m_irq_cycle()', 'irq_vector()')
(out / 'v60_parts.inc').write_text(head + c[a:b] + irq)
