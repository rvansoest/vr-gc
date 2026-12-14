#!/usr/bin/env python3
"""opening.bnr (BNR1, 96x32 RGB5A3) so Swiss shows and starts the folder like a game: banner.py out.bnr"""
import struct, sys

W, H = 96, 32
FONT = {'V': '10001100011000110001100010101000100', 'I': '11111001000010000100001000010011111',
        'R': '11110100011000111110101001001010001', 'T': '11111001000010000100001000010000100',
        'U': '10001100011000110001100011000101110', 'A': '01110100011000111111100011000110001',
        'C': '01110100011000010000100001000101110', 'N': '10001110011010110011100011000110001',
        'G': '01110100011000010111100011000101110'}

pixels = [[(20, 30, 80) if y % 8 else (30, 44, 110) for x in range(W)] for y in range(H)]
for text, top in (('VIRTUA', 5), ('RACING', 19)):
    left = (W - (len(text) * 12 - 2)) // 2
    for i, ch in enumerate(text):
        for row in range(7):
            for col in range(5):
                if FONT[ch][row * 5 + col] == '1':
                    for dx, dy, colour in ((1, 1, (0, 0, 0)), (0, 0, (255, 208, 0))):
                        for k in range(2):
                            pixels[top + row + dy][left + i * 12 + col * 2 + k + dx] = colour

image = bytearray()
for ty in range(0, H, 4):                       # 4x4 tiles
    for tx in range(0, W, 4):
        for y in range(ty, ty + 4):
            for x in range(tx, tx + 4):
                r, g, b = pixels[y][x]
                image += struct.pack('>H', 0x8000 | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3)

text = b''.join(s.encode().ljust(n, b'\0') for s, n in (
    ('Virtua Racing', 32), ('vr-gc', 32), ('Virtua Racing', 64), ('Homebrew port', 64),
    ('Model 1 racing on your GameCube.', 128)))
open(sys.argv[1], 'wb').write(b'BNR1' + bytes(28) + image + text)
