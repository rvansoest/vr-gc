#!/usr/bin/env python3
"""Leg de V60-adressen van vrhost --trace naast een MAME-trace (vanaf het aanzetten).
Wachtlussen tellen niet: herhalingen van een blok van 1-4 adressen worden ingeklapt."""
import sys

def collapse(seq):
    out = []
    for a in seq:
        out.append(a)
        for n in (1, 2, 3, 4):
            while len(out) >= 2 * n and out[-n:] == out[-2 * n:-n]:
                del out[-n:]
    return out

from itertools import islice
LIMIT = 4_000_000
mame = [int(l.split(":")[0], 16) for l in islice(open(sys.argv[1]), LIMIT) if ":" in l]
mine = [int(l, 16) for l in islice(open(sys.argv[2]), LIMIT + 200_000)]
a, m = collapse(mame), collapse(mine)
head = a[:30]
start = next((i for i in range(len(m) - 30) if m[i] == head[0] and m[i:i + 30] == head), None)
if start is None:
    sys.exit(f'begin van de MAME-trace ({head[0]:06X}) niet gevonden')
b = m[start:]
for i, (x, y) in enumerate(zip(a, b)):
    if x != y:
        print(f'start op {start}; gelijk tot ingeklapte instructie {i} van {len(a)}')
        print('MAME  ', ' '.join(f'{v:06X}' for v in a[max(0, i - 8):i + 8]))
        print('vrhost', ' '.join(f'{v:06X}' for v in b[max(0, i - 8):i + 8]))
        break
else:
    print(f'start op {start}; volledig gelijk over {min(len(a), len(b))} ingeklapte instructies')
