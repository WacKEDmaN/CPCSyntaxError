#!/usr/bin/env python3
"""Builds the SymbOS programs: python -I cpc/symbos/make_symbos.py  ->  cpc/symbos/FRACTAL.EXE, CARDWIN.EXE, UBDESK.EXE, RAYSTUDI.EXE,
UBFILM.EXE, UBVIEW.EXE, ASKDESK.EXE, UBDOOM.EXE

SymbOS loads a program anywhere, so the file ends with a table of the words that hold addresses. RASM
assembles the source at two origins; a word whose high byte differs is such an address."""
import re, struct, subprocess, sys
from pathlib import Path
HERE = Path(__file__).resolve().parent
GEN = HERE / "gen"
RASM = HERE.parent / "tools" / "rasm.exe"
A, B = 0x1000, 0x2000

def icon(n):
    """n x n dots, 4 colours (0 light, 1 black, 2 orange, 3 red) in the CPC's mode 1 bytes: a Mandelbrot set"""
    out = bytearray([n // 4, n, n])
    for y in range(n):
        row = []
        for x in range(n):
            c = complex(-2.15 + 2.9 * (x + .5) / n, 2.9 * (y + .5 - n / 2) / n); z = 0; k = 0
            while abs(z) <= 2 and k < 24: z = z * z + c; k += 1
            row.append(1 if k == 24 else 0 if k < 3 else 2 if k < 5 else 3)
        for i in range(0, n, 4):
            b = 0
            for j in range(4): b |= (row[i + j] & 1) << (7 - j) | (row[i + j] >> 1) << (3 - j)
            out.append(b)
    return bytes(out)

def ball_icon(n):
    """a shaded ball on a floor of squares, the same colours"""
    out = bytearray([n // 4, n, n])
    for y in range(n):
        row = []
        for x in range(n):
            u, v = (x + .5) / n * 2 - 1, (y + .5) / n * 2 - 1
            k = (int((u + 3) * 2.2 / (v + 1.4) * 2) + int(4 / (v + 1.02))) & 1 if v > .25 else 0
            if u * u + v * v < .6: k = 0 if (u + .28) ** 2 + (v + .28) ** 2 < .05 else 2 if (u + .2) ** 2 + (v + .2) ** 2 < .38 else 3
            elif u * u + v * v < .8: k = 1
            row.append(k)
        for i in range(0, n, 4):
            b = 0
            for j in range(4): b |= (row[i + j] & 1) << (7 - j) | (row[i + j] >> 1) << (3 - j)
            out.append(b)
    return bytes(out)

def film_icon(n):
    """a strip of film: black, its holes light, two pictures in orange and red"""
    out = bytearray([n // 4, n, n])
    for y in range(n):
        row = []
        for x in range(n):
            u, v = x / n, (y * 2 % n) / n
            k = 1
            if u < .2 or u >= .8: k = 0 if (y * 8 // n) & 1 == 0 and (.04 < u < .16 or u >= .84) else 1
            elif .1 < v < .92: k = 2 if v < .55 else 3
            row.append(k)
        for i in range(0, n, 4):
            b = 0
            for j in range(4): b |= (row[i + j] & 1) << (7 - j) | (row[i + j] >> 1) << (3 - j)
            out.append(b)
    return bytes(out)

def pict_icon(n):
    """a framed picture: a sun over a hill"""
    out = bytearray([n // 4, n, n])
    for y in range(n):
        row = []
        for x in range(n):
            u, v, e = (x + .5) / n, (y + .5) / n, 1 / n if n < 12 else 2 / n
            k = 0
            if u < e or v < e or u > 1 - e or v > 1 - e: k = 1
            elif (u - .68) ** 2 + (v - .32) ** 2 < .022: k = 2
            elif v > .82 - .38 * max(0, 1 - abs(u - .38) * 2.6): k = 3
            row.append(k)
        for i in range(0, n, 4):
            b = 0
            for j in range(4): b |= (row[i + j] & 1) << (7 - j) | (row[i + j] >> 1) << (3 - j)
            out.append(b)
    return bytes(out)

def doom_icon(n):
    """our own: a red cross-hair on black, orange round it"""
    out = bytearray([n // 4, n, n])
    for y in range(n):
        row = []
        for x in range(n):
            u, v = (x + .5) / n * 2 - 1, (y + .5) / n * 2 - 1
            r = (u * u + v * v) ** .5
            k = 1
            if .62 < r < .85: k = 3
            elif r < .98 and (abs(u) < .14 or abs(v) < .14): k = 2 if r > .2 else 0
            row.append(k)
        for i in range(0, n, 4):
            b = 0
            for j in range(4): b |= (row[i + j] & 1) << (7 - j) | (row[i + j] >> 1) << (3 - j)
            out.append(b)
    return bytes(out)

def vol_icon(n):
    """three sliders, at three heights"""
    out = bytearray([n // 4, n, n])
    for y in range(n):
        row = []
        for x in range(n):
            u, v = (x + .5) / n, (y + .5) / n
            k = 0
            for c, h in ((.19, .65), (.5, .3), (.81, .5)):
                if abs(u - c) < .5 / n + .02: k = 1
                if abs(u - c) < .15 and abs(v - h) < .13: k = 3 if c != .5 else 2
            row.append(k)
        for i in range(0, n, 4):
            b = 0
            for j in range(4): b |= (row[i + j] & 1) << (7 - j) | (row[i + j] >> 1) << (3 - j)
            out.append(b)
    return bytes(out)

def check_labels():
    """RASM reads a label like ch or each as a number (#C, #EAC): the code is wrong without a word said"""
    for f in sorted(HERE.glob("*.asm")) + sorted(HERE.glob("*.inc")):
        for n, l in enumerate(f.read_text(encoding="utf-8").splitlines(), 1):
            m = re.match(r"([0-9A-Fa-f]+[hH]):", l)
            if m: sys.exit(f"{f.name}:{n}: the label {m[1]} reads as a hex number")

def assemble(name, origin):
    out = GEN / f"{name}_{origin:04x}"
    wrap = HERE / f"_{name}.asm"
    wrap.write_text(f"ORIGIN equ {origin}\nORIGIN_VALUE equ {A}\n include \"{name}.asm\"\n")
    try:
        r = subprocess.run([str(RASM), wrap.name, "-o", str(out), "-s"], cwd=HERE, capture_output=True, text=True)
    finally:
        wrap.unlink()
    if r.returncode: sys.exit(r.stdout + r.stderr)
    return out.with_suffix(".bin").read_bytes()

def build(name, target):
    a, b = assemble(name, A), assemble(name, B)
    code, data, trans = struct.unpack("<3H", a[:6])
    extra = struct.unpack("<3H", a[56:62])
    assert len(a) == len(b) == code + data + trans, (len(a), len(b), code + data + trans)
    assert data + extra[1] <= 16384, f"data {data} + {extra[1]} is over 16K"
    assert trans + extra[2] <= 16384
    table = []
    for i in range(len(a)):
        if a[i] != b[i]:
            assert (b[i] - a[i]) & 255 == (B - A) >> 8, hex(i)
            table.append(i - 1 + A)
    a = bytearray(a); a[8:10] = struct.pack("<H", len(table))
    (HERE / target).write_bytes(bytes(a) + struct.pack(f"<{len(table)}H", *table))
    print(f"{target}: code {code}, data {data} + {extra[1]}, transfer {trans}, {len(table)} addresses")

GEN.mkdir(exist_ok=True)
(GEN / "icon8.bin").write_bytes(icon(8))
(GEN / "icon24.bin").write_bytes(icon(24))
(GEN / "film8.bin").write_bytes(film_icon(8))
(GEN / "film24.bin").write_bytes(film_icon(24))
(GEN / "pict8.bin").write_bytes(pict_icon(8))
(GEN / "pict24.bin").write_bytes(pict_icon(24))
(GEN / "ray8.bin").write_bytes(ball_icon(8))
(GEN / "ray24.bin").write_bytes(ball_icon(24))
(GEN / "doom8.bin").write_bytes(doom_icon(8))
(GEN / "doom24.bin").write_bytes(doom_icon(24))
(GEN / "vol8.bin").write_bytes(vol_icon(8))
(GEN / "vol24.bin").write_bytes(vol_icon(24))
# the card's colours: 32 hues across, 15 rows from white by the pure hue to black, G5 R5 B5
import colorsys
hue = bytearray()
for y in range(15):
    for x in range(32):
        k = [31 * v for v in colorsys.hsv_to_rgb(x / 32, 1, 1)]
        k = [v + (31 - v) * (7 - y) / 8 for v in k] if y < 7 else [v * (15 - y) / 8 for v in k]
        r, g, b = (round(v) for v in k)
        hue += struct.pack("<H", g << 10 | r << 5 | b)
(GEN / "hues.bin").write_bytes(hue)
check_labels()
build("fractal", "FRACTAL.EXE")
build("cardwin", "CARDWIN.EXE")
build("ubdesk", "UBDESK.EXE")
build("raystudio", "RAYSTUDI.EXE")
build("ubfilm", "UBFILM.EXE")
build("ubview", "UBVIEW.EXE")
build("askdesk", "ASKDESK.EXE")
build("ubdoom", "UBDOOM.EXE")
build("ubvol", "UBVOL.EXE")
