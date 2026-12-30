#!/usr/bin/env python3
"""Draws the letters and icons of the touch buttons into src/pad_atlas.h."""
import os, sys, zlib, math
from PIL import Image, ImageDraw, ImageFont
here = os.path.dirname(os.path.abspath(__file__)) + "/.."
W, H = 1024, 640
atlas = Image.new("L", (W, H), 0)
d = ImageDraw.Draw(atlas)
font = ImageFont.truetype(here + "/art/Oswald.ttf", 58)
font.set_variation_by_axes([500])
asc, desc = font.getmetrics()
line = asc + desc
x = y = 2
glyphs = []
for c in range(32, 127):
    ch = chr(c)
    adv = font.getlength(ch)
    w = int(math.ceil(adv)) + 4
    if x + w + 2 > W:
        x, y = 2, y + line + 3
    d.text((x + 2, y), ch, font=font, fill=255)
    glyphs.append((x, y, w, line, adv))
    x += w + 3
y += line + 6
x = 2
S = 96; K = 4
icons = []
def icon(name, f):
    global x, y
    im = Image.new("L", (S * K, S * K), 0)
    q = ImageDraw.Draw(im)
    f(q, S * K / 100.0)
    im = im.resize((S, S), Image.LANCZOS)
    if x + S + 2 > W:
        x, y = 2, y + S + 4
    atlas.paste(im, (x, y))
    icons.append((name, x, y))
    x += S + 4
def L(q, k, pts, w): 
    q.line([(a * k, b * k) for a, b in pts], fill=255, width=int(w * k), joint="curve")
    for a, b in (pts[0], pts[-1]):
        r = w / 2; q.ellipse([(a - r) * k, (b - r) * k, (a + r) * k, (b + r) * k], fill=255)
def P(q, k, pts, fill=255): q.polygon([(a * k, b * k) for a, b in pts], fill=fill)
def C(q, k, cx, cy, r, w=0):
    b = [(cx - r) * k, (cy - r) * k, (cx + r) * k, (cy + r) * k]
    q.ellipse(b, outline=255, width=int(w * k)) if w else q.ellipse(b, fill=255)
def attack(q, k):
    C(q, k, 50, 50, 32, 7)
    for a, b in (((50, 6), (50, 32)), ((50, 68), (50, 94)), ((6, 50), (32, 50)), ((68, 50), (94, 50))): L(q, k, [a, b], 7)
    C(q, k, 50, 50, 5)
def aim(q, k):
    C(q, k, 50, 50, 40, 6); C(q, k, 50, 50, 24, 6); C(q, k, 50, 50, 9)
def show(q, k):
    L(q, k, [(8, 50), (25, 31), (50, 23), (75, 31), (92, 50), (75, 69), (50, 77), (25, 69), (8, 50)], 7); C(q, k, 50, 50, 14)
def skills(q, k):
    P(q, k, [(50 + (44 if i % 2 == 0 else 19) * math.sin(i * math.pi / 5), 52 - (44 if i % 2 == 0 else 19) * math.cos(i * math.pi / 5)) for i in range(10)])
def menu(q, k):
    for v in (26, 50, 74): L(q, k, [(18, v), (82, v)], 10)
def save(q, k):
    P(q, k, [(14, 14), (72, 14), (86, 28), (86, 86), (14, 86)]); q.rectangle([30 * k, 14 * k, 64 * k, 36 * k], fill=0); q.rectangle([28 * k, 52 * k, 72 * k, 86 * k], fill=0)
    L(q, k, [(37, 63), (63, 63)], 5); L(q, k, [(37, 75), (63, 75)], 5)
def end(q, k):
    P(q, k, [(14, 16), (52, 50), (14, 84)]); P(q, k, [(46, 16), (80, 50), (46, 84)]); q.rectangle([78 * k, 16 * k, 88 * k, 84 * k], fill=255)
def swap(q, k):
    L(q, k, [(16, 34), (76, 34)], 8); P(q, k, [(68, 16), (92, 34), (68, 52)]); L(q, k, [(24, 68), (84, 68)], 8); P(q, k, [(32, 50), (8, 68), (32, 86)])
def peace(q, k):
    L(q, k, [(24, 10), (24, 92)], 8); P(q, k, [(28, 14), (84, 14), (70, 33), (84, 52), (28, 52)])
def back(q, k):
    L(q, k, [(22, 22), (78, 78)], 12); L(q, k, [(78, 22), (22, 78)], 12)
def bag(q, k):
    q.rounded_rectangle([16 * k, 34 * k, 84 * k, 88 * k], radius=10 * k, fill=255); q.arc([32 * k, 10 * k, 68 * k, 58 * k], 180, 360, fill=255, width=int(8 * k)); q.rectangle([16 * k, 54 * k, 84 * k, 60 * k], fill=0); q.rectangle([42 * k, 50 * k, 58 * k, 68 * k], fill=0); q.rectangle([46 * k, 54 * k, 54 * k, 64 * k], fill=255)
def center(q, k):
    C(q, k, 50, 22, 13); P(q, k, [(30, 42), (70, 42), (64, 70), (60, 92), (40, 92), (36, 70)])
for n, f in (("Attack", attack), ("Aim", aim), ("Show", show), ("Skills", skills), ("Menu", menu), ("Save", save), ("End", end), ("Swap", swap), ("Peace", peace), ("Back", back), ("Bag", bag), ("Center", center)): icon(n, f)
# soft round corner for buttons, 64x64 quarter-able disc, filled and ring
def disc(q, k): C(q, k, 50, 50, 49)
def ring(q, k): C(q, k, 50, 50, 49, 5)
icon("Disc", disc); icon("Ring", ring)
q = ImageDraw.Draw(atlas); q.rectangle([W - 8, H - 8, W - 1, H - 1], fill=255)
H2 = H
data = zlib.compress(atlas.tobytes(), 9)
with open(here + "/src/pad_atlas.h", "w") as f:
    f.write("// Made by tools/gen_atlas.py. Letters: Oswald, SIL Open Font License.\n#pragma once\nnamespace fallout {\n")
    f.write("enum PadIcon { kIconNone = -1, %s };\n" % ", ".join("kIcon" + n for n, _, _ in icons))
    f.write("static const int kAtlasW = %d, kAtlasH = %d, kIconSize = %d, kGlyphH = %d;\n" % (W, H, S, line))
    f.write("static const short kIconPos[][2] = { %s };\n" % ", ".join("{%d,%d}" % (a, b) for _, a, b in icons))
    f.write("static const struct { short x, y, w; float adv; } kGlyphs[95] = { %s };\n" % ", ".join("{%d,%d,%d,%.2ff}" % (a, b, c, e) for a, b, c, _, e in glyphs))
    f.write("static const unsigned char kAtlasZ[] = {\n")
    for i in range(0, len(data), 24): f.write(",".join(map(str, data[i:i + 24])) + ",\n")
    f.write("};\n}\n")
atlas.save("/tmp/atlas.png"); print(y, len(data))
