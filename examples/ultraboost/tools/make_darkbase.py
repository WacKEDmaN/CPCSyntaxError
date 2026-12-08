"""DARK BASE's data: the levels, the sine table, the wall textures' paint lists, and the art.

Writes:
  asm/darkbase_data.inc   the levels (the map, the doors, the things), sin_tab, the wall paint lists
  asm/dbart_stream.bin    the art (asm/dbart.asm sends it to the card: DBART.BIN, CALL &4000): the
                          enemies' frames and the pickups as textures (slots 5-15), the gun as
                          two sprite shapes. 16 colours an image, packed (packbits on 4 bits a dot)
  (and tools/gen/darkbase_art.png, the art at 4x, to look at)

The art is drawn here (PIL), all of it original. The colours are the V9990's BD8 (|GFX):
G3 R3 B2 in a byte. KEY (bright cyan) is see-through.

Usage: python -I make_darkbase.py   (from cpc/tools)
"""
import os
import math
import random
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ASM = os.path.join(HERE, "..", "asm")
DISK = os.path.join(HERE, "..", "disk")

KEY = 0xE3                      # G7 R0 B3: no art uses it

# ---------------------------------------------------------------- colours
def bd8(r, g, b):
    return (g >> 5) << 5 | (r >> 5) << 2 | (b >> 6)


def rgb(v):
    g, r, b = v >> 5, (v >> 2) & 7, v & 3
    return (r * 255 // 7, g * 255 // 7, b * 255 // 3)


# ---------------------------------------------------------------- the levels
# Rooms are carved out of solid rock: (x0, y0, x1, y1, wall style). Wall styles: '#' stone,
# 'M' metal, 'T' tech. Doors: (x, y, 'D' or 'R' the red, locked one). Things: 'P' the player
# (and the way he looks: 0 east, 64 south, 128 west, 192 north), 'g' a grunt, 'b' a brute,
# 'h' health, 'a' ammo, 'k' the red key, 'E' the exit (a place on the floor).
LEVELS = [
    {
        "name": "E1: THE OUTPOST",
        "rooms": [
            (1, 24, 7, 30, "#"),        # A: the start
            (3, 19, 4, 22, "M"),        # the corridor north
            (1, 8, 12, 17, "#"),        # B: the hall
            (14, 12, 17, 13, "M"),      # the corridor east
            (18, 10, 25, 17, "M"),      # C: the store
            (21, 4, 22, 8, "T"),        # the corridor north
            (14, 1, 30, 3, "T"),        # D: the control room
            (22, 19, 23, 20, "M"),      # the corridor south
            (16, 21, 30, 30, "#"),      # G: the lower hall
            (6, 7, 6, 7, "T"),          # the way to the exit
            (2, 1, 10, 5, "T"),         # F: the exit
        ],
        "pillars": [(4, 11, "M"), (4, 14, "M"), (9, 11, "M"), (9, 14, "M"),
                    (20, 25, "M"), (26, 25, "M"), (23, 27, "T")],
        "doors": [(4, 23, "D"), (4, 18, "D"), (13, 12, "D"), (21, 9, "D"), (22, 18, "D"), (6, 6, "R")],
        "things": [
            ("P", 4, 28, 192),
            ("a", 6, 25), ("h", 1, 30),
            ("g", 2, 9), ("g", 11, 9), ("g", 11, 16), ("b", 6, 12), ("h", 1, 17), ("a", 12, 8),
            ("b", 20, 12), ("b", 24, 16), ("g", 25, 10), ("a", 19, 17), ("h", 25, 13),
            ("g", 16, 2), ("g", 24, 1), ("g", 28, 3), ("b", 19, 2), ("k", 30, 2), ("h", 14, 1),
            ("g", 18, 24), ("g", 28, 28), ("g", 24, 22), ("b", 26, 28), ("a", 16, 29), ("h", 30, 30),
            ("b", 8, 3), ("g", 3, 4), ("a", 10, 1),
            ("E", 2, 1), ("E", 3, 1), ("E", 2, 2), ("E", 3, 2),
        ],
    },
]

WALL = {"#": 1, "M": 2, "T": 3}         # the map's cell codes: 0 floor, 1-3 walls, 4 a door,
DOOR = {"D": 4, "R": 5}                 # 5 the red door, 6 the exit
THING = {"g": 1, "b": 2, "h": 3, "a": 4, "k": 5}


def build_level(lv):
    room = [[None] * 32 for _ in range(32)]
    for x0, y0, x1, y1, st in lv["rooms"]:
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                room[y][x] = st
    for x, y, st in lv["pillars"]:
        room[y][x] = None
    m = [[0] * 32 for _ in range(32)]
    for y in range(32):
        for x in range(32):
            if room[y][x] is None:
                # a wall: the style of a room next to it (stone if none)
                st = "#"
                for p in lv["pillars"]:
                    if (p[0], p[1]) == (x, y):
                        st = p[2]
                        break
                else:
                    for dx, dy in ((0, 1), (0, -1), (1, 0), (-1, 0)):
                        if 0 <= x + dx < 32 and 0 <= y + dy < 32 and room[y + dy][x + dx]:
                            st = room[y + dy][x + dx]
                            break
                m[y][x] = WALL[st]
    doors = []
    for x, y, t in lv["doors"]:
        assert m[y][x] != 0, ("a door in a room", x, y)
        ew = m[y][x - 1] in (1, 2, 3) and m[y][x + 1] in (1, 2, 3)
        ns = m[y - 1][x] in (1, 2, 3) and m[y + 1][x] in (1, 2, 3)
        assert ew != ns, ("a door needs walls on two opposite sides", x, y)
        m[y][x] = DOOR[t]
        doors.append((x, y, 0 if ew else 1))      # 0: the panel along x (walls east and west)
    things = []
    start = None
    for t in lv["things"]:
        c, x, y = t[0], t[1], t[2]
        assert m[y][x] in (0, 6), ("a thing in a wall", t)
        if c == "P":
            start = (x, y, t[3])
        elif c == "E":
            m[y][x] = 6
        else:
            things.append((THING[c], x, y))
    assert start
    return m, doors, things, start


# ---------------------------------------------------------------- wall textures (paint lists)
# Each wall texture (64 x 64) is painted on the Z80 from a list: 1 x y w h c (a box), 2 x y w h
# c0 c1 c2 c3 (a box of noise: each dot one of four at random), 0 the end.
def paint_stone(rnd):
    ops = [(1, 0, 0, 64, 64, bd8(72, 40, 0))]           # the mortar
    for row in range(8):
        y = row * 8
        off = 0 if row % 2 == 0 else 8
        for k in range(-1, 4):
            x = off + k * 16
            x0, x1 = max(0, x + 1), min(64, x + 16)
            if x1 - x0 < 2:
                continue
            base = rnd.choice([(150, 112, 40), (130, 110, 40), (160, 120, 90), (120, 100, 40), (140, 130, 90)])
            cs = [bd8(*[max(0, min(255, c + d)) for c in base]) for d in (-30, -10, 10, 30)]
            ops.append((2, x0, y + 1, x1 - x0, 7, *cs))
            ops.append((1, x0, y + 1, x1 - x0, 1, bd8(*[min(255, c + 40) for c in base])))   # lit top edge
    return ops


def paint_metal(rnd):
    ops = [(2, 0, 0, 64, 64, bd8(96, 104, 112), bd8(104, 112, 120), bd8(88, 96, 104), bd8(112, 120, 128))]
    for py in (0, 32):
        for px in (0, 32):
            ops.append((1, px, py, 32, 1, bd8(176, 184, 192)))      # the panel's lit edges
            ops.append((1, px, py, 1, 32, bd8(176, 184, 192)))
            ops.append((1, px, py + 31, 32, 1, bd8(40, 44, 48)))    # and its shadowed ones
            ops.append((1, px + 31, py, 1, 32, bd8(40, 44, 48)))
            for rx, ry in ((3, 3), (27, 3), (3, 27), (27, 27)):     # rivets
                ops.append((1, px + rx, py + ry, 2, 2, bd8(200, 208, 216)))
                ops.append((1, px + rx + 1, py + ry + 1, 1, 1, bd8(48, 52, 56)))
    ops.append((1, 0, 44, 64, 4, bd8(64, 64, 64)))                  # a band
    for x in range(0, 64, 8):
        ops.append((1, x, 44, 4, 4, bd8(192, 160, 32)))
    return ops


def paint_tech(rnd):
    ops = [(2, 0, 0, 64, 64, bd8(40, 48, 56), bd8(48, 56, 64), bd8(32, 40, 48), bd8(56, 64, 72))]
    ops.append((1, 4, 6, 56, 22, bd8(16, 20, 24)))                 # a screen
    ops.append((2, 6, 8, 52, 18, bd8(0, 96, 64), bd8(0, 128, 64), bd8(0, 64, 32), bd8(0, 160, 96)))
    for k in range(5):                                             # its lines of text
        ops.append((1, 8, 10 + k * 3, rnd.randrange(16, 44), 1, bd8(160, 255, 160)))
    for k in range(6):                                             # lights
        c = rnd.choice([bd8(255, 32, 32), bd8(255, 224, 0), bd8(32, 255, 64), bd8(64, 128, 255)])
        ops.append((1, 6 + k * 9, 33, 5, 3, c))
    for k in range(4):                                             # vents
        ops.append((1, 6, 42 + k * 5, 52, 2, bd8(16, 16, 20)))
        ops.append((1, 6, 44 + k * 5, 52, 1, bd8(96, 104, 112)))
    ops.append((1, 0, 0, 64, 2, bd8(120, 128, 136)))
    ops.append((1, 0, 62, 64, 2, bd8(16, 16, 20)))
    return ops


def paint_door(rnd, red):
    a, b = (bd8(200, 40, 32), bd8(64, 8, 8)) if red else (bd8(216, 176, 0), bd8(24, 24, 24))
    ops = [(2, 0, 0, 64, 64, bd8(80, 84, 92), bd8(88, 92, 100), bd8(72, 76, 84), bd8(96, 100, 108))]
    for y in range(0, 64, 16):                                     # panels
        ops.append((1, 2, y + 1, 60, 1, bd8(152, 160, 168)))
        ops.append((1, 2, y + 14, 60, 1, bd8(32, 36, 40)))
    for x in range(0, 64, 8):                                      # the hazard stripes (diagonal)
        for y in range(8):
            ops.append((1, (x + y) % 64, 28 + y, 4, 1, a))
            ops.append((1, (x + y + 4) % 64, 28 + y, 4, 1, b))
    ops.append((1, 0, 0, 2, 64, bd8(40, 40, 44)))
    ops.append((1, 62, 0, 2, 64, bd8(40, 40, 44)))
    if red:
        ops.append((1, 26, 10, 12, 10, bd8(255, 255, 255)))       # a keyhole plate
        ops.append((1, 30, 12, 4, 6, bd8(200, 0, 0)))
    return ops


def paint_floor(rnd):
    """metal floor plates, 4 of 32 x 32, with grooves and treads"""
    ops = [(2, 0, 0, 64, 64, bd8(72, 72, 64), bd8(80, 80, 72), bd8(64, 64, 56), bd8(88, 88, 80))]
    for py in (0, 32):
        for px in (0, 32):
            ops.append((1, px, py, 32, 1, bd8(24, 24, 24)))
            ops.append((1, px, py, 1, 32, bd8(24, 24, 24)))
            ops.append((1, px + 1, py + 1, 30, 1, bd8(120, 120, 112)))
            for t in range(4, 28, 6):           # treads, crossed in turn
                if (px + py) // 32 % 2:
                    ops.append((1, px + 4, py + t, 24, 2, bd8(104, 104, 96)))
                else:
                    ops.append((1, px + t, py + 4, 2, 24, bd8(104, 104, 96)))
    return ops


def paint_ceil(rnd):
    """ceiling panels, a strip light down the middle"""
    ops = [(2, 0, 0, 64, 64, bd8(40, 44, 48), bd8(48, 52, 56), bd8(36, 40, 44), bd8(52, 56, 60))]
    ops.append((1, 0, 0, 64, 1, bd8(16, 16, 16)))
    ops.append((1, 0, 0, 1, 64, bd8(16, 16, 16)))
    ops.append((1, 24, 4, 16, 56, bd8(140, 150, 150)))
    ops.append((1, 26, 6, 12, 52, bd8(255, 255, 230)))
    return ops


def paint_bytes(ops):
    out = bytearray()
    for op in ops:
        out += bytes(op)
    out.append(0)
    return out


# ---------------------------------------------------------------- the art (drawn at 4x)
S = 4                           # drawn at 4x, then made 64 x 64 (or 32 x 32)


def canvas(w, h):
    return Image.new("RGBA", (w * S, h * S), (0, 0, 0, 0))


def P(pts):
    return [(x * S, y * S) for x, y in pts]


def ell(d, x0, y0, x1, y1, col, outline=None):
    d.ellipse([x0 * S, y0 * S, x1 * S, y1 * S], fill=col, outline=outline, width=S)


def poly(d, pts, col, outline=None):
    d.polygon(P(pts), fill=col, outline=outline)


def limb(d, a, b, w, col, dark):
    """a thick segment from a to b (an arm, a leg), with a darker edge"""
    (x0, y0), (x1, y1) = a, b
    dx, dy = x1 - x0, y1 - y0
    l = math.hypot(dx, dy) or 1
    nx, ny = -dy / l * w / 2, dx / l * w / 2
    poly(d, [(x0 + nx, y0 + ny), (x1 + nx, y1 + ny), (x1 - nx, y1 - ny), (x0 - nx, y0 - ny)], col)
    d.line(P([(x0 + nx, y0 + ny), (x1 + nx, y1 + ny)]), fill=dark, width=S)
    ell(d, x0 - w / 2, y0 - w / 2, x0 + w / 2, y0 + w / 2, col)
    ell(d, x1 - w / 2, y1 - w / 2, x1 + w / 2, y1 + w / 2, col)


def grunt(frame):
    """a cyborg trooper: grey-green armour, a red visor, a plasma gauntlet"""
    im = canvas(64, 64)
    d = ImageDraw.Draw(im)
    arm, armd, skin, dark = (96, 120, 88), (56, 72, 48), (140, 160, 120), (32, 40, 28)
    if frame == 3:                                      # dead: on his back, in a pool
        ell(d, 6, 54, 60, 63, (96, 0, 0, 255))
        limb(d, (12, 56), (34, 55), 9, arm + (255,), dark + (255,))
        limb(d, (34, 56), (52, 58), 7, armd + (255,), dark + (255,))
        ell(d, 4, 50, 16, 60, skin + (255,))
        poly(d, [(6, 53), (13, 52), (13, 55), (6, 56)], (255, 40, 24, 255))
        limb(d, (24, 52), (30, 46), 4, armd + (255,), dark + (255,))
        return im
    lk = {0: (-5, 5), 1: (5, -5), 2: (-3, 3)}[frame]
    # legs
    limb(d, (27, 40), (27 + lk[0], 52), 7, armd + (255,), dark + (255,))
    limb(d, (27 + lk[0], 52), (26 + lk[0], 61), 6, armd + (255,), dark + (255,))
    limb(d, (37, 40), (37 + lk[1], 52), 7, arm + (255,), dark + (255,))
    limb(d, (37 + lk[1], 52), (38 + lk[1], 61), 6, arm + (255,), dark + (255,))
    ell(d, 22 + lk[0], 59, 31 + lk[0], 63, dark + (255,))
    ell(d, 33 + lk[1], 59, 42 + lk[1], 63, dark + (255,))
    # body
    poly(d, [(22, 18), (42, 18), (44, 32), (39, 42), (25, 42), (20, 32)], arm + (255,), dark + (255,))
    poly(d, [(26, 22), (38, 22), (37, 32), (27, 32)], skin + (255,))            # the chest plate
    d.line(P([(32, 22), (32, 32)]), fill=armd + (255,), width=S)
    poly(d, [(24, 40), (40, 40), (39, 43), (25, 43)], (80, 64, 40, 255))        # the belt
    # head
    ell(d, 25, 5, 39, 20, arm + (255,), dark + (255,))
    poly(d, [(26, 10), (38, 10), (37, 14), (27, 14)], (255, 32, 16, 255))       # the visor
    poly(d, [(28, 11), (31, 11), (31, 12), (28, 12)], (255, 200, 160, 255))
    # arms
    if frame == 2:                                      # throwing: the gauntlet up, a ball of plasma
        limb(d, (42, 20), (50, 12), 6, arm + (255,), dark + (255,))
        limb(d, (50, 12), (46, 4), 6, armd + (255,), dark + (255,))
        ell(d, 38, -2, 54, 12, (255, 160, 0, 255))
        ell(d, 42, 1, 50, 9, (255, 255, 160, 255))
        limb(d, (22, 20), (16, 30), 6, armd + (255,), dark + (255,))
        limb(d, (16, 30), (20, 38), 5, armd + (255,), dark + (255,))
    else:
        sw = 2 if frame == 0 else -2
        limb(d, (42, 20), (46, 30 + sw), 6, arm + (255,), dark + (255,))
        limb(d, (46, 30 + sw), (44, 39 + sw), 7, (72, 80, 96, 255), dark + (255,))   # the gauntlet
        ell(d, 41, 37 + sw, 47, 42 + sw, (255, 120, 0, 255))
        limb(d, (22, 20), (18, 30 - sw), 6, armd + (255,), dark + (255,))
        limb(d, (18, 30 - sw), (20, 39 - sw), 5, armd + (255,), dark + (255,))
    ell(d, 19, 16, 28, 24, armd + (255,), dark + (255,))                   # shoulder pads
    ell(d, 36, 16, 45, 24, arm + (255,), dark + (255,))
    return im


def brute(frame):
    """a horned beast: dark red hide, a pale belly, claws and tusks"""
    im = canvas(64, 64)
    d = ImageDraw.Draw(im)
    hide, hided, belly, dark, horn = (150, 40, 32), (96, 24, 20), (200, 140, 110), (40, 8, 8), (232, 224, 200)
    if frame == 3:                                      # dead: a heap
        ell(d, 2, 52, 62, 63, (110, 0, 0, 255))
        ell(d, 8, 44, 50, 61, hide + (255,), dark + (255,))
        ell(d, 16, 48, 40, 58, belly + (255,))
        poly(d, [(46, 46), (56, 40), (52, 50)], horn + (255,))
        ell(d, 40, 44, 58, 58, hided + (255,), dark + (255,))
        poly(d, [(50, 50), (54, 49), (53, 52)], (255, 220, 0, 255))
        return im
    lk = {0: (-4, 4), 1: (4, -4), 2: (-2, 2)}[frame]
    # legs: short and thick
    limb(d, (22, 44), (20 + lk[0], 56), 11, hided + (255,), dark + (255,))
    limb(d, (42, 44), (44 + lk[1], 56), 11, hide + (255,), dark + (255,))
    ell(d, 12 + lk[0], 56, 28 + lk[0], 63, dark + (255,))
    ell(d, 36 + lk[1], 56, 52 + lk[1], 63, dark + (255,))
    # body: huge shoulders
    poly(d, [(10, 18), (54, 18), (56, 30), (48, 48), (16, 48), (8, 30)], hide + (255,), dark + (255,))
    ell(d, 20, 26, 44, 48, belly + (255,))
    for y in (32, 37, 42):
        d.line(P([(24, y), (40, y)]), fill=(150, 96, 72, 255), width=S)
    # head: low between the shoulders, horns, tusks, glowing eyes
    ell(d, 22, 8, 42, 28, hided + (255,), dark + (255,))
    poly(d, [(23, 12), (12, 2), (16, 0), (27, 10)], horn + (255,))
    poly(d, [(41, 12), (52, 2), (48, 0), (37, 10)], horn + (255,))
    ell(d, 25, 14, 30, 18, (255, 230, 0, 255))
    ell(d, 34, 14, 39, 18, (255, 230, 0, 255))
    mouth = 6 if frame == 2 else 2
    poly(d, [(26, 21), (38, 21), (37, 21 + mouth), (27, 21 + mouth)], (40, 0, 0, 255))
    poly(d, [(27, 21), (29, 21), (28, 25 + mouth // 2)], horn + (255,))
    poly(d, [(35, 21), (37, 21), (36, 25 + mouth // 2)], horn + (255,))
    # arms and claws
    if frame == 2:                                      # both arms up, claws out
        limb(d, (12, 22), (4, 10), 9, hide + (255,), dark + (255,))
        limb(d, (52, 22), (60, 10), 9, hide + (255,), dark + (255,))
        for cx, s in ((4, -1), (60, 1)):
            for k in (-3, 0, 3):
                poly(d, [(cx + k - 1, 6), (cx + k + 1, 6), (cx + k + s * 2, 0)], horn + (255,))
    else:
        sw = 3 if frame == 0 else -3
        limb(d, (12, 22), (6, 36 + sw), 9, hide + (255,), dark + (255,))
        limb(d, (52, 22), (58, 36 - sw), 9, hided + (255,), dark + (255,))
        for cx, cy in ((6, 40 + sw), (58, 40 - sw)):
            for k in (-3, 0, 3):
                poly(d, [(cx + k - 1, cy - 1), (cx + k + 1, cy - 1), (cx + k, cy + 4)], horn + (255,))
    return im


def pickup(kind):
    im = canvas(32, 32)
    d = ImageDraw.Draw(im)
    if kind == "h":                                     # a medkit
        poly(d, [(4, 16), (28, 16), (28, 31), (4, 31)], (232, 232, 232, 255), (96, 96, 96, 255))
        poly(d, [(4, 14), (28, 14), (28, 17), (4, 17)], (255, 255, 255, 255))
        poly(d, [(14, 18), (18, 18), (18, 30), (14, 30)], (224, 0, 0, 255))
        poly(d, [(9, 22), (23, 22), (23, 26), (9, 26)], (224, 0, 0, 255))
    elif kind == "a":                                   # a box of energy cells
        poly(d, [(3, 16), (29, 16), (29, 31), (3, 31)], (72, 88, 48, 255), (24, 32, 16, 255))
        poly(d, [(3, 14), (29, 14), (29, 17), (3, 17)], (104, 120, 72, 255))
        for x in (7, 13, 19, 25):
            poly(d, [(x - 2, 19), (x + 2, 19), (x + 2, 28), (x - 2, 28)], (255, 216, 0, 255))
            poly(d, [(x - 1, 20), (x, 20), (x, 27), (x - 1, 27)], (255, 255, 200, 255))
    else:                                               # the red key card
        poly(d, [(8, 12), (24, 12), (24, 31), (8, 31)], (216, 16, 16, 255), (80, 0, 0, 255))
        poly(d, [(8, 18), (24, 18), (24, 21), (8, 21)], (255, 255, 255, 255))
        poly(d, [(11, 24), (21, 24), (21, 28), (11, 28)], (255, 200, 0, 255))
    return im


def gun(firing):
    """the blaster, held low in the middle; 64 x 64"""
    im = canvas(64, 64)
    d = ImageDraw.Draw(im)
    y = 5 if firing else 0                              # (it kicks down)
    if firing:
        ell(d, 14, 0, 50, 28, (255, 140, 0, 255))
        ell(d, 21, 4, 43, 24, (255, 230, 96, 255))
        ell(d, 27, 9, 37, 19, (255, 255, 255, 255))
    metal, light, dark, mid = (96, 104, 120), (184, 192, 208), (24, 28, 36), (64, 72, 88)
    poly(d, [(25, 18 + y), (39, 18 + y), (43, 46 + y), (21, 46 + y)], metal + (255,), dark + (255,))   # the barrel
    poly(d, [(27, 18 + y), (31, 18 + y), (29, 46 + y), (24, 46 + y)], light + (255,))
    poly(d, [(28, 14 + y), (36, 14 + y), (37, 19 + y), (27, 19 + y)], dark + (255,))                    # the muzzle
    poly(d, [(30, 15 + y), (34, 15 + y), (34, 18 + y), (30, 18 + y)], (40, 120, 255, 255) if not firing else (255, 255, 200, 255))
    for k in range(4):                                  # the glowing coils
        poly(d, [(22, 24 + k * 5 + y), (42, 24 + k * 5 + y), (42, 26 + k * 5 + y), (22, 26 + k * 5 + y)],
             (64, 160, 255, 255) if not firing else (200, 240, 255, 255))
    poly(d, [(12, 44 + y), (52, 44 + y), (58, 64), (6, 64)], metal + (255,), dark + (255,))      # the body
    poly(d, [(14, 46 + y), (28, 46 + y), (25, 64), (9, 64)], light + (255,))
    poly(d, [(36, 50 + y), (50, 50 + y), (52, 56 + y), (36, 56 + y)], mid + (255,))
    poly(d, [(39, 52 + y), (41, 52 + y), (41, 54 + y), (39, 54 + y)], (255, 40, 40, 255))
    # the hands: gloves
    glove, gloved = (80, 60, 40), (40, 28, 20)
    ell(d, 0, 46 + y, 20, 70, glove + (255,), gloved + (255,))
    ell(d, 44, 46 + y, 64, 70, glove + (255,), gloved + (255,))
    for k in range(3):
        poly(d, [(3, 52 + k * 4 + y), (17, 52 + k * 4 + y), (17, 53 + k * 4 + y), (3, 53 + k * 4 + y)], gloved + (255,))
        poly(d, [(47, 52 + k * 4 + y), (61, 52 + k * 4 + y), (61, 53 + k * 4 + y), (47, 53 + k * 4 + y)], gloved + (255,))
    return im


def finish(im, w, h):
    """4x -> w x h: the colours averaged over what is drawn, see-through where under half is"""
    big = im
    out = []
    px = big.load()
    for y in range(h):
        for x in range(w):
            r = g = b = a = 0
            for yy in range(y * S, y * S + S):
                for xx in range(x * S, x * S + S):
                    pr, pg, pb, pa = px[xx, yy]
                    if pa:
                        r += pr; g += pg; b += pb; a += 1
            if a * 2 < S * S:
                out.append(None)
            else:
                out.append((r // a, g // a, b // a))
    return out


def quantise(dots):
    """-> (BD8 values, a palette of 16: index 0 the key)"""
    vals = []
    for c in dots:
        if c is None:
            vals.append(KEY)
            continue
        v = bd8(*c)
        if v == KEY:
            v = KEY ^ 0x01
        vals.append(v)
    count = {}
    for v in vals:
        if v != KEY:
            count[v] = count.get(v, 0) + 1
    pal = [KEY] + sorted(count, key=lambda v: -count[v])[:15]
    def near(v):
        best, bd = 1, 1e9
        for i in range(1, len(pal)):
            a, b = rgb(v), rgb(pal[i])
            dd = sum((a[k] - b[k]) ** 2 for k in range(3))
            if dd < bd:
                best, bd = i, dd
        return best
    idx = [0 if v == KEY else (pal.index(v) if v in pal else near(v)) for v in vals]
    pal += [0] * (16 - len(pal))
    return idx, pal


def packbits(data):
    out = bytearray()
    i = 0
    n = len(data)
    while i < n:
        run = 1
        while i + run < n and data[i + run] == data[i] and run < 129:
            run += 1
        if run >= 3:
            out += bytes([run + 126, data[i]])          # 129-255: run - 126 copies (3-129)
            i += run
            continue
        j = i
        while j < n and j - i < 128:
            if j + 2 < n and data[j] == data[j + 1] == data[j + 2]:
                break
            j += 1
        out.append(j - i - 1)                           # 0-127: that many + 1 bytes as they are
        out += data[i:j]
        i = j
    return out


def unpack_check(packed, n):
    out = bytearray()
    i = 0
    while len(out) < n:
        c = packed[i]; i += 1
        if c < 128:
            out += packed[i:i + c + 1]; i += c + 1
        else:
            out += bytes([packed[i]]) * (c - 126); i += 1
    return out


# ---------------------------------------------------------------- the art file (DBART.BIN)
# asm/dbart.asm (a little sender at &4000) takes asm/dbart_stream.bin: records 1 n, then n card
# commands (cmd, operand count, operands); 2 addr(3) palette(16) chunks(1) packed (an image: 1024
# dots a MEM_WRITE); 0 the end.
def art_file(images):
    """images: (dest address, dots (w x h, a multiple of 1024), setup commands)"""
    data = bytearray()
    for addr, dots, setup in images:
        if setup:
            data += bytes([1, len(setup)])
            for cmd, ops in setup:
                data += bytes([cmd, len(ops)]) + bytes(ops)
        idx, pal = quantise(dots)
        nib = bytearray()
        for i in range(0, len(idx), 2):
            nib.append(idx[i] << 4 | idx[i + 1])
        pk = bytearray()
        for k in range(0, len(nib), 512):               # each 1K of dots on its own (a MEM_WRITE)
            part = packbits(nib[k:k + 512])
            assert unpack_check(part, 512) == nib[k:k + 512]
            pk += part
        assert len(dots) % 1024 == 0
        data += bytes([2, addr & 255, (addr >> 8) & 255, addr >> 16]) + bytes(pal) + bytes([len(dots) // 1024]) + pk
    data.append(0)
    return data


def main():
    rnd = random.Random(1990)
    lines = [";; darkbase_data.inc - GENERATED by tools/make_darkbase.py (do not edit)"]

    def db(label, vals, per=16):
        lines.append(label + ":")
        for i in range(0, len(vals), per):
            lines.append("        db " + ", ".join(str(v) for v in vals[i:i + per]))

    for n, lv in enumerate(LEVELS):
        m, doors, things, start = build_level(lv)
        db("lv%d_map" % n, [v for row in m for v in row], 32)
        lines.append("lv%d_start: db %d, %d, %d" % (n, start[0], start[1], start[2]))
        lines.append("lv%d_ndoor equ %d" % (n, len(doors)))
        db("lv%d_doors" % n, [v for dd in doors for v in dd], 3)
        lines.append("lv%d_nthing equ %d" % (n, len(things)))
        db("lv%d_things" % n, [v for t in things for v in t], 3)
        name = lv["name"]
        lines.append('lv%d_name: db %d,"%s"' % (n, len(name), name))
        print("level %d: %d doors, %d things (%d enemies)" % (n, len(doors), len(things),
              sum(1 for t in things if t[0] <= 2)))
        for row in m:
            print("".join(" #MTDRE"[v] for v in row))
    db("sin_tab", [round(math.sin(i * 2 * math.pi / 256) * 127) & 255 for i in range(256)])
    for name, ops in (("paint_stone", paint_stone(rnd)), ("paint_metal", paint_metal(rnd)),
                      ("paint_tech", paint_tech(rnd)), ("paint_door", paint_door(rnd, False)),
                      ("paint_rdoor", paint_door(rnd, True)), ("paint_floor", paint_floor(rnd)),
                      ("paint_ceil", paint_ceil(rnd))):
        db(name, list(paint_bytes(ops)))
    open(os.path.join(ASM, "darkbase_data.inc"), "w").write("\n".join(lines) + "\n")

    # the art: enemies' frames (slots 5-12: grunt walk, walk, throw, dead; brute the same),
    # pickups (13 health, 14 ammo, 15 the key), the gun (sprite shapes 0 and 1)
    imgs = []
    sheet = Image.new("RGB", (8 * 64 * 4, 3 * 64 * 4), (40, 40, 40))
    def show(dots, w, h, col, row):
        for y in range(h):
            for x in range(w):
                c = dots[y * w + x]
                sheet.paste(rgb(bd8(*c)) if c else (0, 180, 180), (col * 256 + x * 4, row * 256 + y * 4, col * 256 + x * 4 + 4, row * 256 + y * 4 + 4))
    slot = 5
    for k, fn in enumerate((grunt, brute)):
        for f in range(4):
            dots = finish(fn(f), 64, 64)
            show(dots, 64, 64, k * 4 + f, 0)
            imgs.append((0x520000 + slot * 0x4000, dots, [(0xB4, [slot, 64, 64])]))   # TEX_DEF
            slot += 1
    # the pickups: one sheet (slot 13, 128 x 32: health, ammo, the key, and a cell spare), drawn
    # with W_SPRITEX from their part of it
    cells = [finish(pickup(kind), 32, 32) for kind in "hak"]
    sheet_dots = []
    for y in range(32):
        for k in range(4):
            sheet_dots += cells[k][y * 32:(y + 1) * 32] if k < 3 else [None] * 32
    for k in range(3):
        show(cells[k], 32, 32, k, 1)
    imgs.append((0x520000 + slot * 0x4000, sheet_dots, [(0xB4, [slot, 128, 32])]))
    slot += 1
    for f in range(2):
        dots = finish(gun(f == 1), 64, 64)
        show(dots, 64, 64, f, 2)
        imgs.append((0x400000 + f * 0x1000, dots, [(0x98, [f, 64, 64, KEY])]))         # SPR_DEF
    sheet.save(os.path.join(HERE, "gen", "darkbase_art.png"))
    art = art_file(imgs)
    open(os.path.join(ASM, "dbart_stream.bin"), "wb").write(art)
    print("dbart_stream.bin: %d bytes" % len(art))


if __name__ == "__main__":
    main()
