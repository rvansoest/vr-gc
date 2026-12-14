#!/usr/bin/env python3
"""Statistieken uit een MAME-trace (trace ...,noloop): instructies per frame, hete lussen."""
import collections, sys

path, seconds = sys.argv[1], float(sys.argv[2])
frames = seconds * 16e6 / (656 * 424)
pc = collections.Counter(); op = collections.Counter(); text = {}; n = 0
for line in open(path, errors='replace'):
    a, sep, ins = line.partition(': ')
    if not sep:
        continue
    n += 1
    pc[a] += 1
    text[a] = ins.rstrip()
    op[ins.split()[0]] += 1
print(f'{n} instructies, {frames:.0f} frames, {n / frames:.0f} per frame, {n / seconds / 1e6:.2f} MIPS')
print(f'{len(pc)} unieke adressen, {len(op)} verschillende mnemonics')
print('--- heetste adressen')
for a, c in pc.most_common(40):
    print(f'{100 * c / n:5.1f}%  {a}  {text[a]}')
print('--- mnemonics')
print(' '.join(f'{k}:{100 * v / n:.1f}' for k, v in op.most_common()))
