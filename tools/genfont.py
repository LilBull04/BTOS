#!/usr/bin/env python3
"""Rasterise une police TTF/OTF (licence libre) en tableau C anti-aliasé.

Usage : genfont.py <police> <taille_px> <nom_c> > sortie.h
Codepoints 32..255 (ASCII + Latin-1, donc les accents français).
"""
import sys
from PIL import Image, ImageDraw, ImageFont

path, size, name = sys.argv[1], int(sys.argv[2]), sys.argv[3]
font = ImageFont.truetype(path, size)
ascent, descent = font.getmetrics()
height = ascent + descent

glyphs = []
data = []
for cp in range(32, 256):
    ch = chr(cp)
    if 0x7F <= cp < 0xA0:
        ch = "?"
    adv = int(round(font.getlength(ch)))
    bbox = font.getbbox(ch)
    x0 = min(0, bbox[0])
    w = max(1, max(bbox[2], adv) - x0)
    img = Image.new("L", (w, height), 0)
    ImageDraw.Draw(img).text((-x0, 0), ch, font=font, fill=255)
    off = len(data)
    data.extend(img.tobytes())
    glyphs.append((off, w, adv, x0))

out = sys.stdout
out.write(f"/* Généré par tools/genfont.py depuis {path.split('/')[-1]} ({size}px). Ne pas éditer. */\n")
out.write("#pragma once\n#include \"font.h\"\n")
out.write(f"static const unsigned char {name}_data[{len(data)}] = {{\n")
for i in range(0, len(data), 24):
    out.write(",".join(str(b) for b in data[i:i+24]) + ",\n")
out.write("};\n")
out.write(f"static const glyph_t {name}_glyphs[224] = {{\n")
for off, w, adv, x0 in glyphs:
    out.write(f"{{{off},{w},{adv},{x0}}},\n")
out.write("};\n")
out.write(f"static const font_t {name} = {{ {height}, {ascent}, {name}_glyphs, {name}_data }};\n")
