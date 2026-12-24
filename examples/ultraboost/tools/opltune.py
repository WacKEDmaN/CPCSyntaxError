"""opltune.py - the music disc's own tune: "Ultraboost Theme", original, for an OPL3 (18 channels), as a VGM file.

  python -I opltune.py OUTDIR      -> OUTDIR/THEME.vgm
"""
import os
import struct
import sys

HZ = 14318180
FN = [round(440 * 2 ** ((n - 9) / 12) * 2 ** (20 - 4) / (HZ / 288)) for n in range(12)]
OPS = [0, 1, 2, 8, 9, 10, 16, 17, 18]
# modulator, carrier: (&20, &40, &60, &80, &E0), then the feedback and connection
LEAD = ((0x21, 0x1A, 0xF3, 0x25, 1), (0x61, 0x02, 0xF2, 0x26, 0), 0x0A)
PAD = ((0x61, 0x1C, 0x63, 0x14, 0), (0x21, 0x0C, 0x62, 0x15, 0), 0x06)
BASS = ((0x20, 0x12, 0xF4, 0x47, 0), (0x21, 0x02, 0xF3, 0x57, 0), 0x0C)
BELL = ((0x07, 0x1E, 0xF4, 0x35, 0), (0x01, 0x0A, 0xF3, 0x35, 0), 0x04)
KICK = ((0x00, 0x05, 0xF8, 0x68, 0), (0x00, 0x00, 0xD7, 0x57, 0), 0x08)
SNARE = ((0x0E, 0x02, 0xF7, 0x58, 0), (0x01, 0x04, 0xF7, 0x58, 0), 0x0E)
HAT = ((0x0C, 0x08, 0xF9, 0x7A, 2), (0x0F, 0x0E, 0xF9, 0x7A, 2), 0x0F)


def main():
    out = bytearray()
    down = {}

    def w(r, v):
        out.extend((0x5F if r & 0x100 else 0x5E, r & 0xFF, v & 0xFF))

    def at(ch):
        return (0x100 if ch > 8 else 0) + ch % 9

    def voice(ch, i, pan=0x30):
        b, o = at(ch) & 0x100, OPS[ch % 9]
        for k in (0, 1):
            for g, v in zip((0x20, 0x40, 0x60, 0x80, 0xE0), i[k]):
                w(b + g + o + 3 * k, v)
        w(at(ch) + 0xC0, pan | i[2])

    def off(ch):
        if ch in down:
            w(at(ch) + 0xB0, down.pop(ch))

    def on(ch, n):
        off(ch)
        o, f = n // 12 - 1, FN[n % 12]
        w(at(ch) + 0xA0, f)
        down[ch] = o << 2 | f >> 8
        w(at(ch) + 0xB0, down[ch] | 0x20)

    w(0x105, 1)
    w(0xBD, 0xC0)
    for c in (0, 9):
        voice(c, LEAD, 0x30)
    for c in range(1, 7):
        voice(c, PAD, 0x10 if c < 4 else 0x20)
    voice(7, BASS); voice(8, KICK); voice(10, SNARE); voice(11, HAT, 0x20); voice(12, BELL, 0x10); voice(13, BELL, 0x20)
    chords = ((45, 0, 3, 7), (41, 0, 4, 7), (48, 0, 4, 7), (43, 0, 4, 7), (50, 0, 3, 7), (45, 0, 3, 7), (41, 0, 4, 7), (40, 0, 4, 7))
    tune = [(0, 76), (3, 74), (6, 72), (8, 69), (14, 72), (16, 77), (19, 76), (22, 72), (24, 69), (32, 79), (35, 76), (38, 74), (40, 72), (46, 74),
            (48, 74), (51, 71), (54, 67), (56, 71), (64, 77), (67, 76), (70, 74), (72, 69), (78, 74), (80, 76), (83, 72), (86, 69), (88, 72),
            (96, 72), (99, 77), (102, 81), (104, 79), (107, 77), (110, 76), (112, 76), (115, 74), (118, 71), (120, 68)]
    rows = 128
    for part in range(4):                       # drums and bass; the tune; the tune with bells; all of it
        notes = dict(tune) if part else {}
        for r in range(rows):
            bar = chords[r // 16]
            if r % 16 == 0:
                for k in range(3):
                    on(1 + k, bar[0] + 12 + bar[1 + k]); on(4 + k, bar[0] + 24 + bar[1 + k])
            if r % 16 in (0, 3, 6, 8, 11, 14):
                on(7, bar[0] - 12 + (12 if r % 16 in (6, 14) else 0))
            if r % 8 == 0 or r % 32 == 27:
                on(8, 33)
            if r % 8 == 4:
                on(10, 55)
            if r % 2 == 0 or part == 3:
                on(11, 96)
            if r in notes:
                on(0, notes[r]); on(9, notes[r] + (12 if part == 3 else 0))
            if part >= 2:
                k = r % 6
                on(12 + r % 2, bar[0] + 36 + bar[1 + k % 3] + (12 if k > 2 else 0))
            out.extend((0x61,) + tuple(struct.pack("<H", 5145)))
    for c in list(down):
        off(c)
    out.append(0x66)
    h = bytearray(0x80)
    total = 4 * rows * 5145
    h[0:4] = b"Vgm "
    struct.pack_into("<I", h, 8, 0x151)
    struct.pack_into("<I", h, 0x18, total)
    struct.pack_into("<I", h, 0x1C, 0x80 - 0x1C)
    struct.pack_into("<I", h, 0x20, total)
    struct.pack_into("<I", h, 0x34, 0x80 - 0x34)
    struct.pack_into("<I", h, 0x5C, HZ)
    text = "\0".join(["Ultraboost Theme", "", "", "", "AdLib (OPL3)", "", "Ultraboost", "", "2026", "", "", ""]).encode("utf-16-le")
    struct.pack_into("<I", h, 0x14, len(h) + len(out) - 0x14)
    d = h + out + b"Gd3 " + struct.pack("<II", 0x100, len(text)) + text
    struct.pack_into("<I", d, 4, len(d) - 4)
    open(os.path.join(sys.argv[1] if len(sys.argv) > 1 else ".", "THEME.vgm"), "wb").write(d)


if __name__ == "__main__":
    main()
