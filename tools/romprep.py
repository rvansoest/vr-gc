#!/usr/bin/env python3
"""Zet de MAME-romset (vr.zip + vformula.zip) om in de platte bestanden voor de kern.

Gebruik: python3 -I tools/romprep.py UITVOERMAP vr.zip [vformula.zip ...]
Bestanden worden op CRC gezocht, dus de namen in de zips maken niet uit.

Banenset van vr-complete/virtua-racing-extended (gepatchte ROMs, CRC's kloppen dan niet):
  python3 -I tools/romprep.py UITVOERMAP --pack SETMAP     (SETMAP/vr.zip met vrx-*.bin)"""
import pathlib, sys, zipfile

out = pathlib.Path(sys.argv[1]); out.mkdir(parents=True, exist_ok=True)
pack = None
if sys.argv[2] == '--pack':
    with zipfile.ZipFile(pathlib.Path(sys.argv[3]) / 'vr.zip') as zf:
        pack = {i.filename.split('/')[-1]: zf.read(i) for i in zf.infolist()}
files = {}
for z in [] if pack else sys.argv[2:]:
    with zipfile.ZipFile(z) as zf:
        for i in zf.infolist():
            files.setdefault(i.CRC, zf.read(i))

NAMES = {
    0x547d75ad: 'epr-14882.14',
    0x6bfad8b1: 'epr-14883.15',
    0x6d69e695: 'epr-14878a.4',
    0xd45af9dd: 'epr-14879a.5',
    0xadc7c208: 'mpr-14880.6',
    0xe5ab89df: 'mpr-14881.7',
    0x6cf9c026: 'mpr-14884.8',
    0xf65c9262: 'mpr-14885.9',
    0x92868734: 'mpr-14886.10',
    0x10c7c636: 'mpr-14887.11',
    0x04bfdc5b: 'mpr-14888.12',
    0xc49f0486: 'mpr-14889.13',
    0x3335a19b: '315-5573.bin',
    0x446a1085: 'opr14742.bin',
    0xe8953554: 'opr14743.bin',
    0x61da2bb6: 'mpr-14898.39',
    0x2cd58bee: 'mpr-14899.40',
    0xaa7c017d: 'mpr-14900.41',
    0x175b7a9a: 'mpr-14901.42',
    0x65aac303: '93c45.bin',
    0xdcbe006b: 'mpr-14890.26',
    0x25832b38: 'mpr-14891.27',
    0x5136f3ba: 'mpr-14892.28',
    0x1c531ada: 'mpr-14893.29',
    0x830a71bc: 'mpr-14894.30',
    0xaf027ac5: 'mpr-14895.31',
    0x382091dc: 'mpr-14896.32',
    0x74873195: 'mpr-14897.33',
    0x919d9b75: 'epr-14870a.7',
    0xb1965190: 'mpr-14873.32',
    0xba6b2327: 'mpr-14876.4',
}

def rom(crc):
    if pack is not None:
        if NAMES[crc] not in pack:
            sys.exit(f'{NAMES[crc]} ontbreekt in de set')
        return pack[NAMES[crc]]
    if crc not in files:
        sys.exit(f'ROM met CRC {crc:08x} ontbreekt')
    return files[crc]

def swap16(b):
    r = bytearray(b)
    r[0::2], r[1::2] = b[1::2], b[0::2]
    return bytes(r)


def interleave(crcs, width):
    """ROM_LOADxx: n bestanden om en om, per 'width' bytes."""
    parts = [rom(c) for c in crcs]
    n = len(parts)
    buf = bytearray(n * len(parts[0]))
    for k, p in enumerate(parts):
        for b in range(width):
            buf[k * width + b::n * width] = p[b::width]
    return bytes(buf)

images = {
    'prog.bin': interleave([0x547d75ad, 0x6bfad8b1], 1),
    'boot.bin': rom(0x6d69e695) + rom(0xd45af9dd),
    'bank.bin': b''.join(interleave(p, 1) for p in ((0xadc7c208, 0xe5ab89df), (0x6cf9c026, 0xf65c9262),
                                                    (0x92868734, 0x10c7c636), (0x04bfdc5b, 0xc49f0486))),
    'tgpprog.bin': rom(0x3335a19b),
    'tgptab.bin': interleave([0x446a1085, 0xe8953554], 2),
    'tgpdata.bin': interleave([0x61da2bb6, 0x2cd58bee, 0xaa7c017d, 0x175b7a9a], 1),
    'eeprom.bin': rom(0x65aac303),
    # geluidsbord: programma van de 68000 (per woord omgedraaid) en de samples van de twee MultiPCM's
    'snd.bin': swap16(rom(0x919d9b75)),
    'pcm1.bin': rom(0xb1965190),
    'pcm2.bin': rom(0xba6b2327),
    'poly.bin': b''.join(interleave(p, 2) for p in ((0xdcbe006b, 0x25832b38), (0x5136f3ba, 0x1c531ada),
                                                    (0x830a71bc, 0xaf027ac5), (0x382091dc, 0x74873195))),
}
if pack is not None:
    # Delen voorbij de maten van het bord (vr-complete src/games/vr/romset.cpp); ontbrekend staartje = 0xFF.
    def ext(name, size):
        data = (pathlib.Path(sys.argv[3]) / name)
        data = data.read_bytes() if data.exists() else pack.get(name, b'')
        return data + b'\xff' * (size - len(data)) if data else b''
    images['progx.bin'] = ext('vrx-program.bin', 0x100000)     # V60 0x300000
    images['bank.bin'] += ext('vrx-data.bin', 0x400000)        # databanken 4-7
    images['tgpdata.bin'] += ext('vrx-tgp.bin', 0x200000)
    images['poly.bin'] += ext('vrx-polygons.bin', 0x1000000)

(out / 'progx.bin').unlink(missing_ok=True)
for name, data in images.items():
    (out / name).write_bytes(data)
    print(f'{name:12} {len(data) // 1024:6} KB')
