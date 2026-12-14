#!/usr/bin/env python3
"""Maak een grijsbeeld van de 2D-tegellaag (HUD) uit `vrhost --tiles BESTAND`.
Alleen om te zien wat het spel doet; kleuren en scroll zijn weggelaten."""
import pathlib, struct, sys, zlib

d = pathlib.Path(sys.argv[1]).read_bytes()
tiles, chars = d[:0x10000], d[0x10000:]
W, H = 496, 384
img = bytearray(W * H)
for layer in (3, 2, 1, 0):
    for ty in range(H // 8):
        for tx in range(W // 8):
            v = struct.unpack_from('<H', tiles, (layer * 0x1000 + ty * 64 + tx) * 2)[0]
            base = (v & 0x3fff) * 32
            for y in range(8):
                for x in range(8):
                    w = struct.unpack_from('<H', chars, base + y * 4 + (x // 4) * 2)[0]
                    p = (w >> (12 - 4 * (x % 4))) & 15
                    if p:
                        img[(ty * 8 + y) * W + tx * 8 + x] = 80 + p * 11
chunk = lambda t, b: struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b))
rows = b''.join(b'\0' + img[y * W:(y + 1) * W] for y in range(H))
pathlib.Path(sys.argv[2]).write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 0, 0, 0, 0))
                                      + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))
