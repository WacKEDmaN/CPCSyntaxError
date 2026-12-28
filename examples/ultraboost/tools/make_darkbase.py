"""DARK BASE's data: four levels as real geometry (rooms with floors, ceilings, stairs and light of
their own), their textures, the creatures, the guns, the status bar's faces, the ending's pictures.

Writes (with ubworld.py, which any game's worlds and data can use):
  asm/dbart1.bin ...      the store, packed: asm/dbart1.asm ... send them to the card (DBART1.BIN ...)
  asm/darkbase_data.inc   where each thing is in the store (pages), sin_tab
  tools/gen/darkbase_art.png, tools/gen/darkbase_maps.png    to look at

Everything is drawn or worked out here, all of it original. The colours are the V9990's BD8
(|GFX): G3 R3 B2 in a byte. KEY (bright cyan) is see-through.

Usage: python -I make_darkbase.py   (then make_disk.py)
"""
import math
import os
import random
import sys
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from ubworld import Cell, Store, World, height_bytes  # noqa: E402

ASM = os.path.join(HERE, "..", "asm")
KEY = 0xE3                      # G7 R0 B3: no art uses it
CELL = 64                       # units a cell (2.5 m)


# ---------------------------------------------------------------- colours
def bd8(r, g, b):
    return (g >> 5) << 5 | (r >> 5) << 2 | (b >> 6)


def rgb(v):
    g, r, b = v >> 5, (v >> 2) & 7, v & 3
    return (r * 255 // 7, g * 255 // 7, b * 255 // 3)


# ---------------------------------------------------------------- the levels
# A room: x0, y0, x1, y1, then what differs from the usual: w its walls' texture slot (0-2), f its floor's
# height, c its ceiling's, l its light, t its floor's texture, code (8: the floor burns), sky.
# A stair: x0, y0, x1, y1, the side it climbs to (0 +x, 1 +y, 2 -x, 3 -y), from, to (over all its cells).
# Doors: x, y, 'D' or 'R' the red, locked one. Boxes: x, y, how high (a crate: 0-40).
# Things: 'P' the player (and the way he looks: 0 +x, 64 +y, 128 -x, 192 -y), 'g' a grunt, 'b' a brute,
# 'W' the Warden, 'h' health, 'a' bullets, 's' shells, 'c' cells, 'k' the red key, 'v' armour (health to 200),
# 'S' the shotgun, 'M' the machine gun, 'B' the blaster, 'O' a barrel, 'l' a lamp, 'x' bones, 'E' the exit.
R = dict
LEVELS = [
    dict(name="E1: THE OUTPOST", theme=("stone", "metal", "tech", "door", "rdoor", "floor", "ceil"), haze=0,
         rooms=[
             R(at=(1, 24, 7, 30), c=96, l=190),                    # the start
             R(at=(3, 19, 4, 22), w=1, l=130),                     # the way north
             R(at=(1, 8, 12, 17), c=160, l=230),                   # the hall
             R(at=(5, 11, 8, 15), c=160, l=200, f=-32, w=1),       # its pit
             R(at=(14, 12, 17, 13), w=1, c=128, l=150),            # the way east
             R(at=(18, 10, 25, 17), w=1, f=48, c=144, l=170),      # the store
             R(at=(21, 4, 21, 8), w=2, f=48, c=128, l=140),
             R(at=(14, 1, 30, 3), w=2, f=48, c=160, l=240),        # the control room
             R(at=(22, 19, 23, 20), w=1, c=128, l=120),            # the way down south
             R(at=(16, 21, 30, 30), c=160, l=150),                 # the lower hall
             R(at=(6, 7, 6, 7), w=2, l=200),
             R(at=(2, 1, 10, 5), w=2, c=96, l=220),                # the way out
         ],
         stairs=[(6, 11, 7, 11, 3, -32, 0), (16, 12, 17, 13, 0, 0, 48), (22, 19, 23, 20, 3, 0, 48)],
         pillars=[(4, 10, 1), (4, 16, 1), (9, 10, 1), (9, 16, 1), (20, 25, 1), (26, 25, 1), (23, 27, 2)],
         boxes=[(24, 10, 24), (25, 10, 36), (25, 11, 24), (16, 21, 30), (17, 21, 20), (30, 26, 30)],
         doors=[(4, 23, "D"), (4, 18, "D"), (13, 12, "D"), (21, 9, "D"), (22, 18, "D"), (6, 6, "R")],
         things=[("P", 4, 28, 192), ("a", 6, 25), ("h", 1, 30), ("l", 1, 24), ("l", 7, 24), ("x", 6, 30),
                 ("g", 2, 9), ("g", 11, 9), ("g", 11, 16), ("b", 6, 14), ("h", 1, 17), ("a", 12, 8), ("S", 7, 15), ("s", 1, 8),
                 ("l", 12, 17), ("O", 10, 13), ("O", 2, 12),
                 ("b", 20, 12), ("b", 24, 16), ("g", 23, 11), ("a", 19, 17), ("h", 25, 13), ("O", 18, 17), ("O", 21, 15), ("s", 18, 10),
                 ("g", 16, 2), ("g", 24, 1), ("g", 28, 3), ("b", 19, 2), ("k", 30, 2), ("h", 14, 1), ("l", 14, 3), ("l", 30, 1),
                 ("g", 18, 24), ("g", 28, 28), ("g", 24, 22), ("b", 26, 28), ("s", 16, 29), ("h", 30, 30), ("v", 30, 21), ("a", 20, 30), ("O", 27, 22), ("O", 18, 28),
                 ("b", 8, 3), ("g", 3, 4), ("a", 10, 1),
                 ("E", 2, 1), ("E", 3, 1), ("E", 2, 2), ("E", 3, 2)]),
    dict(name="E2: THE REACTOR", theme=("pipes", "plate", "slime", "door", "rdoor", "grate", "dark"), haze=0x20, scroll=True,
         rooms=[
             R(at=(1, 13, 5, 18), c=96, l=180),                    # the start
             R(at=(7, 15, 9, 15), w=1, l=120),
             R(at=(11, 8, 22, 23), c=224, l=210),                  # the reactor's hall
             R(at=(13, 12, 20, 19), c=224, l=230, f=-32, w=1, t=2, code=8),       # its moat
             R(at=(16, 5, 16, 6), w=1, c=120, l=120),
             R(at=(10, 1, 24, 4), f=40, c=136, l=230, w=1),        # the laboratory
             R(at=(3, 1, 8, 4), f=40, c=120, l=200, w=1),          # the way out
             R(at=(16, 25, 16, 26), w=1, l=110),
             R(at=(8, 27, 24, 30), f=-40, c=64, l=110),            # the cellar
             R(at=(24, 15, 24, 15), w=1, l=120),
             R(at=(25, 9, 30, 21), c=128, l=160, w=1),             # the east store
             R(at=(27, 12, 28, 18), c=128, l=190, f=-32, t=2, code=8),
         ],
         stairs=[(16, 5, 16, 6, 3, 0, 40), (16, 26, 16, 26, 3, -40, 0), (13, 15, 13, 16, 2, -32, 0), (20, 15, 20, 16, 0, -32, 0), (27, 15, 28, 15, 1, -32, -32)],
         pillars=[(x, y, 1) for x in range(15, 19) for y in range(14, 18)] + [(12, 9, 0), (21, 9, 0), (12, 22, 0), (21, 22, 0), (14, 3, 1), (20, 3, 1)],
         boxes=[(29, 9, 24), (30, 9, 36), (30, 10, 24), (8, 27, 30), (9, 27, 20), (24, 27, 30), (25, 21, 30)],
         doors=[(6, 15, "D"), (10, 15, "D"), (16, 7, "D"), (16, 24, "D"), (23, 15, "D"), (9, 2, "R")],
         things=[("P", 2, 15, 0), ("a", 5, 13), ("s", 5, 18), ("l", 1, 13), ("l", 1, 18), ("h", 2, 18),
                 ("g", 12, 12), ("g", 21, 12), ("g", 21, 19), ("b", 16, 10), ("b", 12, 20), ("O", 11, 8), ("O", 22, 8), ("O", 11, 23), ("O", 22, 23), ("h", 22, 21), ("a", 11, 21),
                 ("c", 14, 19), ("v", 19, 12),
                 ("g", 11, 2), ("g", 23, 3), ("b", 17, 2), ("B", 24, 1), ("c", 10, 4), ("h", 10, 1), ("O", 15, 1), ("O", 22, 1), ("l", 19, 1),
                 ("b", 10, 29), ("b", 21, 29), ("g", 14, 30), ("g", 18, 28), ("k", 8, 30), ("s", 24, 30), ("h", 12, 27), ("x", 9, 30), ("x", 20, 30), ("O", 17, 30),
                 ("g", 29, 13), ("g", 26, 19), ("b", 29, 19), ("M", 30, 21), ("a", 30, 20), ("a", 25, 9), ("h", 26, 9), ("l", 25, 12),
                 ("g", 7, 3), ("b", 5, 2), ("s", 8, 1),
                 ("E", 3, 1), ("E", 3, 2), ("E", 3, 3), ("E", 3, 4)]),
    dict(name="E3: THE HIVE", theme=("flesh", "ribs", "blood", "door", "rdoor", "skin", "gore"), haze=0x04, scroll=True,
         rooms=[
             R(at=(14, 27, 18, 30), c=96, l=170),                  # the start
             R(at=(16, 22, 16, 25), w=1, c=96, l=120),
             R(at=(10, 15, 22, 21), f=-48, c=128, l=200),          # the nest
             R(at=(7, 18, 8, 18), f=-48, c=40, w=1, l=110),
             R(at=(1, 12, 6, 24), f=-48, c=64, l=140, w=1),        # the den, a pool in it
             R(at=(2, 15, 4, 20), f=-64, c=64, l=190, w=1, t=2, code=8),
             R(at=(24, 18, 25, 18), w=1, c=80, l=110),
             R(at=(26, 11, 30, 25), c=144, l=170),                 # the gallery
             R(at=(22, 3, 30, 9), c=112, l=210, w=1),              # the brood
             R(at=(24, 5, 27, 7), c=112, l=230, f=24),
             R(at=(1, 3, 8, 10), f=-48, c=80, l=160),              # the maw
             R(at=(10, 5, 11, 5), w=1, c=80, l=110),
             R(at=(12, 1, 19, 8), c=128, l=190, w=1),              # the throat
             R(at=(21, 6, 21, 6), l=110),
             R(at=(14, 10, 18, 13), c=96, l=230),                  # the way out
         ],
         stairs=[(16, 22, 16, 23, 1, -48, 0), (24, 18, 25, 18, 0, -48, 0), (10, 5, 11, 5, 0, -48, 0), (25, 7, 26, 7, 3, 0, 24)],
         pillars=[(13, 17, 1), (19, 17, 1), (13, 19, 1), (19, 19, 1), (28, 14, 1), (28, 21, 1), (4, 6, 1), (5, 6, 1), (15, 4, 0), (16, 4, 0)],
         boxes=[(22, 21, 20), (30, 11, 26)],
         doors=[(16, 26, "D"), (9, 18, "D"), (23, 18, "D"), (28, 10, "D"), (3, 11, "D"), (9, 5, "D"), (20, 6, "D"), (16, 9, "R")],
         things=[("P", 16, 29, 192), ("a", 14, 27), ("s", 18, 27), ("c", 18, 30), ("l", 14, 30), ("x", 17, 30),
                 ("b", 11, 16), ("b", 21, 16), ("g", 16, 17), ("g", 12, 21), ("O", 10, 21), ("O", 22, 15), ("O", 16, 15), ("h", 10, 15), ("s", 22, 19), ("x", 14, 18),
                 ("b", 5, 14), ("b", 2, 22), ("g", 6, 23), ("h", 1, 24), ("c", 3, 17), ("a", 1, 12), ("x", 6, 12), ("x", 1, 22),
                 ("g", 27, 13), ("g", 30, 16), ("g", 27, 23), ("b", 29, 19), ("h", 30, 25), ("s", 26, 11), ("a", 30, 22), ("O", 26, 25), ("O", 26, 16),
                 ("b", 25, 6), ("b", 29, 4), ("g", 23, 8), ("k", 26, 5), ("c", 30, 3), ("h", 22, 3), ("O", 30, 9),
                 ("b", 3, 5), ("g", 7, 9), ("v", 1, 3), ("c", 8, 3), ("h", 1, 10), ("x", 2, 8),
                 ("g", 13, 2), ("b", 18, 2), ("a", 12, 8), ("h", 19, 1), ("l", 12, 1), ("l", 19, 8),
                 ("E", 14, 13), ("E", 15, 13), ("E", 16, 13), ("E", 17, 13), ("E", 18, 13)]),
    dict(name="E4: THE SURFACE", theme=("rock", "ruin", "planet", "door", "rdoor", "dust", "stars"), haze=0, sky=True, boss=True,
         rooms=[
             R(at=(14, 29, 17, 30), f=-32, c=64, w=1, l=150, t=14, roof=1),        # the lock
             R(at=(15, 27, 15, 27), c=160, w=0, l=170, sky=True),
             R(at=(4, 5, 27, 26), c=160, l=230, sky=True),         # the open
             R(at=(13, 12, 18, 17), c=160, l=255, f=32, w=1, sky=True),
         ],
         stairs=[(15, 27, 15, 27, 3, -32, 0), (13, 14, 13, 15, 0, 0, 32), (18, 14, 18, 15, 2, 0, 32)],
         pillars=[(8, 10, 1), (23, 10, 1), (8, 21, 1), (23, 21, 1), (15, 13, 1), (16, 13, 1), (11, 7, 0), (20, 7, 0), (6, 16, 0), (25, 16, 0)],
         boxes=[(4, 5, 36), (27, 5, 36), (4, 26, 24), (27, 26, 24), (10, 23, 20), (21, 23, 20)],
         doors=[(15, 28, "D")],
         things=[("P", 15, 30, 192), ("c", 14, 29), ("s", 17, 29), ("a", 17, 30), ("h", 14, 30),
                 ("W", 15, 7), ("g", 9, 13), ("g", 22, 13),
                 ("h", 4, 15), ("h", 27, 15), ("h", 4, 8), ("h", 27, 8), ("v", 16, 16), ("c", 5, 23), ("c", 26, 23), ("c", 12, 5), ("c", 19, 5),
                 ("s", 7, 26), ("s", 24, 26), ("a", 4, 19), ("a", 27, 19), ("c", 14, 16), ("O", 7, 19), ("O", 24, 19), ("O", 9, 8), ("O", 22, 8), ("O", 12, 20), ("O", 19, 20),
                 ("x", 6, 6), ("x", 25, 25), ("x", 14, 9), ("x", 18, 23)]),
]

THING = {"g": 1, "b": 2, "h": 3, "a": 4, "k": 5, "s": 6, "c": 7, "S": 8, "M": 9, "B": 10, "O": 11, "l": 12, "v": 13, "x": 14, "W": 15}
DOOR = {"D": 4, "R": 5}


def build_level(lv, n):
    """-> the map's codes (0 floor, 1 wall, 4 a door, 5 the red one, 6 the exit, 8 burning floor, 9 a box, 10 something
    stands there), the cells, the doors, the things, the start"""
    g = [[None] * 32 for _ in range(32)]
    m = [[1] * 32 for _ in range(32)]
    for r in lv["rooms"]:
        x0, y0, x1, y1 = r["at"]
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                g[y][x] = Cell(r.get("f", 0), r.get("c", 80), r.get("l", 200), r.get("w", 0), r.get("t", 14), None if r.get("sky") else r.get("roof", 15))
                m[y][x] = r.get("code", 0)
    for x0, y0, x1, y1, d, z0, z1 in lv["stairs"]:
        k = (x1 - x0 if d in (0, 2) else y1 - y0) + 1
        assert (z1 - z0) % k == 0
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                at = {0: x - x0, 1: y - y0, 2: x1 - x, 3: y1 - y}[d]
                c = g[y][x]
                c.floor, c.ftex = z0 + (z1 - z0) // k * at, 14
                c.stair = (d, (z1 - z0) // k) if z1 != z0 else None
                m[y][x] = 0
    for x, y, h in lv["boxes"]:
        c = g[y][x]
        g[y][x] = Cell(c.floor + h, c.ceil, c.light, c.wall, 1, c.ctex, None, 1)
        m[y][x] = 9
    for x, y, w in lv["pillars"]:
        assert 0 <= w <= 2
        g[y][x], m[y][x] = None, 1
    doors = []
    for x, y, t in lv["doors"]:
        assert g[y][x] is None, ("a door in a room", n, x, y)
        ew, ns = g[y][x - 1] is None and g[y][x + 1] is None, g[y - 1][x] is None and g[y + 1][x] is None
        assert ew != ns, ("a door needs walls on two opposite sides", n, x, y)
        a, b = (g[y - 1][x], g[y + 1][x]) if ew else (g[y][x - 1], g[y][x + 1])

        def side(c, back):                                      # the floor's height on the door's side
            return c.floor + (c.stair[1] if c.stair and c.stair[0] == back else 0)
        z = {side(a, 1 if ew else 0), side(b, 3 if ew else 2)}
        assert len(z) == 1, ("a door between two heights", n, x, y, z)
        z = z.pop()
        g[y][x] = Cell(z, z + 80, 150, 1, 14, 1)
        m[y][x] = DOOR[t]
        doors.append((x, y, 0 if ew else 1, z & 255))
    things, start = [], None
    for t in lv["things"]:
        c, x, y = t[0], t[1], t[2]
        assert m[y][x] in (0, 6, 8), ("a thing in a wall", n, t, m[y][x])
        if c == "P":
            start = (x, y, t[3])
        elif c == "E":
            m[y][x] = 6
            g[y][x].ftex, g[y][x].light = 1, 255
        else:
            things.append((THING[c], x, y))
            if c in "Ol":
                m[y][x] = 10
    assert start and sum(t[0] <= 2 or t[0] == 15 for t in things) <= 22 and sum(2 < t[0] < 15 for t in things) <= 44, (n, len(things))
    # can it be finished? every place reached on foot (no step up over 14), the key before the red door
    def walk(red):
        seen, todo = {start[:2]}, [start[:2]]
        while todo:
            x, y = todo.pop()
            for s, (dx, dy) in enumerate(((1, 0), (0, 1), (-1, 0), (0, -1))):
                p = (x + dx, y + dy)
                a, b = g[y][x], g[p[1]][p[0]]
                if p in seen or b is None or m[p[1]][p[0]] in (9, 10) or (m[p[1]][p[0]] == 5 and not red):
                    continue
                up = lambda c, s: c.floor + (0 if c.stair is None else c.stair[1] if s == c.stair[0] else 0 if s == (c.stair[0] + 2) % 4 else c.stair[1] // 2)
                if up(b, (s + 2) % 4) - up(a, s) <= 14:
                    seen.add(p); todo.append(p)
        return seen
    before, after = walk(False), walk(True)
    lost = [t for t in things if t[0] not in (11, 12) and (t[1], t[2]) not in after]
    assert not lost, ("out of reach", n, lost)
    if any(t[0] == 5 for t in things):
        k = next(t for t in things if t[0] == 5)
        assert (k[1], k[2]) in before
        assert not any(m[y][x] == 6 for x, y in before) and any(m[y][x] == 6 for x, y in after), n
    return m, g, doors, things, start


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
    elif kind == "a":                                   # a box of bullets
        poly(d, [(5, 18), (27, 18), (27, 31), (5, 31)], (152, 104, 48, 255), (56, 32, 16, 255))
        for x in range(7, 27, 4):
            poly(d, [(x - 1, 12), (x, 10), (x + 1, 12), (x + 1, 20), (x - 1, 20)], (255, 216, 96, 255), (128, 80, 16, 255))
        poly(d, [(5, 20), (27, 20), (27, 31), (5, 31)], (176, 128, 64, 255), (56, 32, 16, 255))
        poly(d, [(9, 23), (23, 23), (23, 28), (9, 28)], (240, 232, 200, 255))
    elif kind == "s":                                   # shells
        poly(d, [(4, 21), (28, 21), (28, 31), (4, 31)], (120, 24, 24, 255), (48, 8, 8, 255))
        for x in (8, 14, 20, 26):
            poly(d, [(x - 3, 13), (x + 1, 13), (x + 1, 24), (x - 3, 24)], (232, 40, 32, 255), (80, 0, 0, 255))
            poly(d, [(x - 3, 22), (x + 1, 22), (x + 1, 26), (x - 3, 26)], (255, 208, 64, 255))
        poly(d, [(4, 25), (28, 25), (28, 31), (4, 31)], (152, 32, 32, 255), (48, 8, 8, 255))
    elif kind in "SMB":                                 # a gun, on its side
        steel, edge, dark, wood = (120, 128, 144, 255), (208, 216, 232, 255), (24, 28, 36, 255), (152, 88, 40, 255)
        if kind == "S":
            poly(d, [(1, 20), (20, 20), (20, 24), (1, 24)], steel, dark)
            poly(d, [(1, 20), (20, 20), (20, 21), (1, 21)], edge)
            poly(d, [(5, 24), (13, 24), (13, 27), (5, 27)], wood, dark)
            poly(d, [(19, 19), (25, 19), (31, 25), (31, 30), (24, 26), (19, 26)], wood, dark)
        elif kind == "M":
            for y in (17, 20, 23):
                poly(d, [(0, y), (17, y), (17, y + 2), (0, y + 2)], steel, dark)
            poly(d, [(4, 15), (7, 15), (7, 26), (4, 26)], edge, dark)
            poly(d, [(15, 14), (29, 14), (29, 26), (15, 26)], steel, dark)
            poly(d, [(16, 15), (28, 15), (28, 17), (16, 17)], edge)
            poly(d, [(18, 26), (25, 26), (25, 31), (18, 31)], (104, 112, 56, 255), dark)
            poly(d, [(29, 17), (32, 17), (32, 24), (29, 24)], dark)
        else:
            poly(d, [(3, 18), (18, 18), (18, 24), (3, 24)], steel, dark)
            for x in (5, 9, 13):
                poly(d, [(x, 17), (x + 2, 17), (x + 2, 25), (x, 25)], (64, 176, 255, 255))
            poly(d, [(0, 19), (4, 19), (4, 23), (0, 23)], dark)
            poly(d, [(17, 15), (30, 15), (31, 26), (17, 26)], steel, dark)
            poly(d, [(18, 16), (29, 16), (29, 18), (18, 18)], edge)
            poly(d, [(24, 26), (29, 26), (30, 31), (25, 31)], dark)
    elif kind == "O":                                   # a barrel of fuel
        ell(d, 6, 24, 26, 32, (48, 72, 32, 255), (16, 24, 8, 255))
        poly(d, [(6, 5), (26, 5), (26, 28), (6, 28)], (88, 128, 48, 255), (16, 24, 8, 255))
        poly(d, [(8, 5), (12, 5), (12, 29), (8, 29)], (152, 192, 96, 255))
        poly(d, [(21, 5), (26, 5), (26, 28), (21, 28)], (48, 72, 32, 255))
        for y in (10, 22):
            poly(d, [(6, y), (26, y), (26, y + 2), (6, y + 2)], (32, 48, 24, 255))
        poly(d, [(16, 12), (21, 20), (11, 20)], (255, 208, 0, 255), (64, 32, 0, 255))
        poly(d, [(15, 15), (17, 15), (17, 18), (15, 18)], (32, 16, 0, 255))
        ell(d, 6, 1, 26, 9, (136, 176, 80, 255), (16, 24, 8, 255))
        ell(d, 9, 3, 23, 8, (96, 255, 64, 255))
    elif kind == "l":                                   # a lamp on a stand
        poly(d, [(14, 10), (18, 10), (18, 29), (14, 29)], (96, 104, 120, 255), (24, 28, 36, 255))
        poly(d, [(8, 28), (24, 28), (26, 32), (6, 32)], (64, 72, 88, 255), (24, 28, 36, 255))
        ell(d, 9, 0, 23, 13, (255, 224, 128, 255), (176, 96, 0, 255))
        ell(d, 12, 2, 20, 10, (255, 255, 240, 255))
    elif kind == "V":                                   # armour: a vest
        poly(d, [(6, 9), (12, 7), (16, 11), (20, 7), (26, 9), (29, 17), (25, 19), (25, 31), (7, 31), (7, 19), (3, 17)], (40, 136, 56, 255), (8, 40, 16, 255))
        poly(d, [(10, 13), (15, 14), (15, 28), (10, 28)], (112, 216, 112, 255))
        poly(d, [(17, 14), (22, 13), (22, 28), (17, 28)], (72, 176, 80, 255))
    elif kind == "X":                                   # bones
        ell(d, 9, 15, 22, 27, (224, 216, 184, 255), (72, 56, 40, 255))
        poly(d, [(12, 25), (20, 25), (19, 30), (13, 30)], (200, 192, 160, 255), (72, 56, 40, 255))
        ell(d, 11, 19, 15, 23, (32, 16, 16, 255))
        ell(d, 17, 19, 21, 23, (32, 16, 16, 255))
        limb(d, (2, 30), (10, 28), 2, (224, 216, 184, 255), (72, 56, 40, 255))
        limb(d, (21, 28), (30, 31), 2, (224, 216, 184, 255), (72, 56, 40, 255))
    elif kind == "c":                                   # a box of energy cells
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


def hand(d, x0, y0, x1, y1):
    glove, gloved = (80, 60, 40, 255), (40, 28, 20, 255)
    ell(d, x0, y0, x1, y1, glove, gloved)
    for k in range(3):
        y = y0 + (y1 - y0) * (0.3 + 0.17 * k)
        poly(d, [(x0 + 3, y), (x1 - 3, y), (x1 - 3, y + 1), (x0 + 3, y + 1)], gloved)


def flash(d, cx, cy, r):
    """a gun's fire: a ragged star, yellow, white inside"""
    for k, col in ((1.0, (255, 128, 0, 255)), (0.72, (255, 224, 64, 255)), (0.4, (255, 255, 255, 255))):
        poly(d, [(cx + r * k * (1.0 if i % 2 == 0 else 0.55) * math.cos(i * math.pi / 8 + 0.2),
                  cy + r * k * (0.95 if i % 2 == 0 else 0.5) * math.sin(i * math.pi / 8 + 0.2)) for i in range(16)], col)


STEEL, STEELL, STEELD, STEELM = (88, 92, 104, 255), (176, 184, 200, 255), (20, 22, 28, 255), (56, 60, 72, 255)


def pistol(firing):
    """a plain pistol, in both hands"""
    im = canvas(64, 64)
    d = ImageDraw.Draw(im)
    y = 6 if firing else 0                              # (it kicks: the slide back)
    if firing:
        flash(d, 32, 15, 15)
    poly(d, [(26, 22 + y), (38, 22 + y), (40, 47 + y), (24, 47 + y)], STEEL, STEELD)               # the slide, from behind
    poly(d, [(27, 23 + y), (30, 23 + y), (29, 46 + y), (25, 46 + y)], STEELL)
    poly(d, [(34, 23 + y), (37, 23 + y), (39, 46 + y), (35, 46 + y)], STEELM)
    poly(d, [(31, 18 + y), (33, 18 + y), (33, 23 + y), (31, 23 + y)], STEELD)                       # the sights
    for x in (26, 35):
        poly(d, [(x, 41 + y), (x + 3, 41 + y), (x + 3, 46 + y), (x, 46 + y)], STEELD)
    for k in range(4):
        d.line(P([(25, 34 + 2 * k + y), (28, 34 + 2 * k + y)]), fill=STEELD, width=S)
    poly(d, [(25, 47 + y), (39, 47 + y), (41, 66), (23, 66)], STEELM, STEELD)                       # the grip
    hand(d, 9, 47 + y, 30, 72)
    hand(d, 33, 45 + y, 54, 72)
    return im


def shotgun(firing):
    """two barrels side by side, a wooden pump"""
    im = canvas(64, 64)
    d = ImageDraw.Draw(im)
    y = 9 if firing else 0
    if firing:
        flash(d, 32, 13, 21)
    for x in (24, 32):                                  # the barrels
        poly(d, [(x + 1, 11 + y), (x + 7, 11 + y), (x + 8, 50 + y), (x, 50 + y)], STEEL, STEELD)
        poly(d, [(x + 2, 12 + y), (x + 4, 12 + y), (x + 3, 49 + y), (x + 1, 49 + y)], STEELL)
        ell(d, x + 1, 9 + y, x + 7, 13 + y, STEELD, STEELM)
    poly(d, [(21, 31 + y), (43, 31 + y), (45, 47 + y), (19, 47 + y)], (152, 88, 40, 255), (56, 28, 12, 255))   # the pump
    for k in range(5):
        poly(d, [(21, 33 + 3 * k + y), (43, 33 + 3 * k + y), (43, 34 + 3 * k + y), (21, 34 + 3 * k + y)], (96, 52, 24, 255))
    poly(d, [(22, 49 + y), (42, 49 + y), (47, 66), (17, 66)], STEELM, STEELD)                       # the breech
    poly(d, [(24, 51 + y), (29, 51 + y), (26, 66), (20, 66)], STEEL)
    hand(d, 4, 34 + y, 25, 53 + y)
    hand(d, 38, 50 + y, 62, 74)
    return im


def machinegun(firing):
    """six barrels that turn, a drum, a belt of bullets"""
    im = canvas(64, 64)
    d = ImageDraw.Draw(im)
    y = 3 if firing else 0
    if firing:
        flash(d, 32, 12, 17)
    turn = 0.5 if firing else 0.0
    for k in range(4):                                  # the barrels (the ones on top)
        x = 32 - 9 * math.cos((k + 0.5 + turn / 2) * math.pi / 4)
        poly(d, [(x - 2, 14 + y), (x + 2, 14 + y), (x + 2.5, 44 + y), (x - 2.5, 44 + y)], STEEL, STEELD)
        poly(d, [(x - 1, 15 + y), (x, 15 + y), (x, 43 + y), (x - 1.5, 43 + y)], STEELL)
    for yy in (18, 32):                                 # the bands round them
        poly(d, [(20, yy + y), (44, yy + y), (45, yy + 4 + y), (19, yy + 4 + y)], STEELM, STEELD)
        poly(d, [(22, yy + 1 + y), (30, yy + 1 + y), (30, yy + 2 + y), (22, yy + 2 + y)], STEELL)
    poly(d, [(16, 42 + y), (48, 42 + y), (54, 66), (10, 66)], (88, 96, 56, 255), STEELD)            # the body: green
    poly(d, [(18, 43 + y), (30, 43 + y), (27, 66), (13, 66)], (128, 136, 88, 255))
    poly(d, [(28, 47 + y), (37, 47 + y), (38, 57 + y), (27, 57 + y)], STEELD)
    for k in range(5):                                  # the belt
        x = 43 + 4.5 * k
        poly(d, [(x, 46 + k * 1.5 + y), (x + 3, 47 + k * 1.5 + y), (x + 3, 55 + k * 1.5 + y), (x, 54 + k * 1.5 + y)], (255, 208, 72, 255), (112, 72, 8, 255))
    hand(d, 0, 48 + y, 21, 72)
    return im


def blaster(firing):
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


def run_paint(ops):
    """a paint list -> 4096 dots (BD8)"""
    t = [0] * 4096
    for op in ops:
        k, x, y, w, h = op[:5]
        for yy in range(y, min(64, y + h)):
            for xx in range(x, min(64, x + w)):
                t[yy * 64 + xx] = op[5] if k == 1 else rnd.choice(op[5:9])
    return bytes(t)


def dots(fn):
    """fn(x, y) -> r, g, b: 64 x 64 dots, a little ordered noise between the V9990's few levels"""
    bay = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))
    out = bytearray()
    for y in range(64):
        for x in range(64):
            r, g, b = fn(x, y)
            n = bay[y & 3][x & 3] / 16 - 0.5
            q = [max(0, min(255, int(v + n * s))) for v, s in ((r, 30), (g, 30), (b, 60))]
            v = bd8(*q)
            out.append(v ^ 1 if v == KEY else v)
    return bytes(out)


def lumps(count, size, seed, wrap=64):
    """a field 0-1 of soft lumps that repeats"""
    q = random.Random(seed)
    p = [(q.uniform(0, wrap), q.uniform(0, wrap), q.uniform(0.5, 1.0) * size) for _ in range(count)]

    def f(x, y):
        v = 0.0
        for px, py, s in p:
            dx, dy = abs(x - px), abs(y - py)
            dx, dy = min(dx, wrap - dx), min(dy, wrap - dy)
            v = max(v, 1 - (dx * dx + dy * dy) / (s * s))
        return max(0.0, v)
    return f


def cells(count, seed):
    """how far each place is from the edge between two of count points (a repeating crazy paving), and whose it is"""
    q = random.Random(seed)
    p = [(q.uniform(0, 64), q.uniform(0, 64), q.uniform(0.7, 1.15)) for _ in range(count)]

    def f(x, y):
        d = sorted((math.hypot(min(abs(x - a), 64 - abs(x - a)), min(abs(y - b), 64 - abs(y - b))), c) for a, b, c in p)
        return d[1][0] - d[0][0], d[0][1]
    return f


def textures():
    T = {n: run_paint(f) for n, f in (("stone", paint_stone(rnd)), ("metal", paint_metal(rnd)), ("tech", paint_tech(rnd)), ("door", paint_door(rnd, False)),
                                      ("rdoor", paint_door(rnd, True)), ("floor", paint_floor(rnd)), ("ceil", paint_ceil(rnd)))}

    def pipes(x, y):                                            # pipes, rings, a glowing gauge
        u = x % 16
        if 24 <= y < 40 and 20 <= x < 44:
            if y in (24, 39) or x in (20, 43):
                return 40, 44, 40
            return (90, 255, 60) if (x - 22) // 3 % 2 == 0 and 28 <= y < 36 and x < 38 else (16, 40, 16)
        if y % 32 in (6, 7, 8, 9) and u < 14:
            return (168, 176, 152) if y % 32 == 7 else (84, 92, 76)
        if u >= 14:
            return 16, 20, 16
        s = math.sin((u + 1) / 15 * math.pi)
        return 24 + 90 * s, 36 + 120 * s, 28 + 72 * s
    T["pipes"] = dots(pipes)

    def plate(x, y):                                            # steel plates, bolts, a hazard band
        if 26 <= y < 34:
            return (232, 184, 0) if (x + y) % 16 < 8 else (24, 24, 20)
        px, py = x % 32, (y if y < 26 else y - 34) % 32
        if px == 0 or y in (0, 34):
            return 176, 184, 176
        if px == 31 or y in (25, 63):
            return 28, 32, 32
        if px in (3, 4, 27, 28) and (y in (3, 4, 21, 22, 38, 39, 58, 59)):
            return 200, 208, 200
        k = 14 * math.sin(x * 0.7) * math.sin(y * 0.31)
        rust = 60 if (x * 7 + y * 3) % 61 < 6 and y > 40 else 0
        return 92 + k + rust, 100 + k, 100 + k - rust / 2
    T["plate"] = dots(plate)
    a, b = lumps(14, 13, 5), lumps(22, 7, 6)
    T["slime"] = dots(lambda x, y: (30 + 90 * b(x, y), 110 + 90 * a(x, y) + 60 * b(x, y), 10 + 40 * b(x, y)))
    T["blood"] = dots(lambda x, y: (90 + 110 * a(x, y) + 50 * b(x, y), 10 + 70 * max(0, b(x, y) - 0.4), 8 + 30 * max(0, b(x, y) - 0.6)))

    def grate(x, y):
        u, v = x % 32, y % 32
        if u in (0, 31) or v in (0, 31):
            return 128, 136, 120
        if u in (1, 30) or v in (1, 30):
            return 44, 48, 40
        return (104, 112, 96) if (u + v) % 8 < 2 or (u - v) % 8 < 2 else (16, 20, 16)
    T["grate"] = dots(grate)

    def dark(x, y):
        u, v = x % 32, y % 32
        if u == 0 or v == 0:
            return 20, 24, 20
        if 12 <= u < 20 and 4 <= v < 28:
            return (200, 255, 160) if 14 <= u < 18 else (90, 130, 70)
        return 52, 60, 52
    T["dark"] = dots(dark)
    c1, c2, c3 = cells(15, 7), cells(26, 8), cells(12, 9)

    def flesh(x, y):
        d, t = c1(x, y)
        k = min(1.0, d / 6)
        vein = abs(math.sin(x * 0.2 + 2 * math.sin(y * 0.15))) < 0.09
        return (60 + 130 * k * t, 12 + 50 * k * t, 16 + 44 * k * t) if not vein else (90, 16, 80)
    T["flesh"] = dots(flesh)

    def ribs(x, y):
        v = (y + 5 * math.sin(x * math.pi / 32)) % 16
        if v < 7:
            s = math.sin((v + 0.5) / 7 * math.pi)
            return 90 + 140 * s, 76 + 124 * s, 50 + 96 * s
        return 56 + 20 * math.sin(x * 0.6), 10, 16
    T["ribs"] = dots(ribs)

    def skin(x, y):
        d, t = c2(x, y)
        k = min(1.0, d / 4)
        return 56 + 84 * k * t, 20 + 44 * k * t, 18 + 34 * k * t
    T["skin"] = dots(skin)
    T["gore"] = dots(lambda x, y: (36 + 60 * a(x, y), 8 + 16 * a(x, y), 14 + 22 * a(x, y)))

    def rock(x, y):
        d, t = c3(x, y)
        k = min(1.0, d / 5)
        g = (50 + 110 * k * t) * (1.1 - 0.4 * y / 64) + 10 * math.sin(x * 1.9 + y)
        return g, g * 0.98, g * 1.04 + 8
    T["rock"] = dots(rock)

    def ruin(x, y):
        by, off = y // 16, (y // 16) % 2 * 16
        u, v = (x + off) % 32, y % 16
        if u == 0 or v == 0:
            return 190, 190, 200
        if u == 31 or v == 15:
            return 30, 30, 40
        glyph = by == 1 and 6 <= u < 26 and 4 <= v < 12 and ((u * v + u // 3) % 5 < 2)
        k = 16 * math.sin(x * 0.4 + by * 2) + 8 * math.sin(y * 1.1)
        return (80, 220, 255) if glyph else (104 + k, 104 + k, 120 + k)
    T["ruin"] = dots(ruin)
    cr = lumps(9, 9, 12)

    def dust(x, y):
        v = cr(x, y)
        g = 116 + 14 * math.sin(x * 0.8 + 3 * math.sin(y * 0.2)) + (30 if 0 < v < 0.18 else -44 * v)
        return g, g, g * 1.02 + 6
    T["dust"] = dots(dust)
    q, st = random.Random(31), {}
    for _ in range(46):
        st[(q.randrange(64), q.randrange(64))] = q.choice(((255, 255, 255), (170, 170, 200), (110, 110, 130), (255, 220, 160), (150, 190, 255)))
    T["stars"] = bytes(bd8(*st[(i % 64, i // 64)]) if (i % 64, i // 64) in st else 0 for i in range(4096))
    land = lumps(9, 17, 44)

    def globe(paint):
        out = bytearray()
        for y in range(64):
            for x in range(64):
                X, Y = (x - 31.5) / 31, (y - 31.5) / 31
                rr = X * X + Y * Y
                if rr > 1:
                    out.append(KEY)
                    continue
                Z = math.sqrt(1 - rr)
                l = max(0.05, -0.62 * X - 0.45 * Y + 0.64 * Z)
                r, g, b = paint(32 + 30 * math.asin(X) , 32 + 30 * math.asin(Y), Z)
                n = ((x * 5 + y * 3) % 8) * 4 - 14
                v = bd8(*[max(0, min(255, int(c * l + n))) for c in (r, g, b)])
                out.append(v ^ 1 if v == KEY else v)
        return bytes(out)
    T["planet"] = globe(lambda u, v, z: (240, 250, 255) if lumps(12, 9, 3)(u, v * 1.7 % 64) > 0.45 else (70, 170, 60) if land(u % 64, v % 64) > 0.35 else (30, 90, 230))
    cr2 = lumps(14, 8, 21)
    T["moon"] = globe(lambda u, v, z: [c * (1.15 if 0 < cr2(u, v) < 0.2 else 1 - 0.45 * cr2(u, v)) for c in (200, 196, 190)])
    return T


def warden(frame):
    """the last of them: a horned hulk in armour, a gun for an arm, one eye that burns"""
    im = canvas(64, 64)
    d = ImageDraw.Draw(im)
    hide, hided, steel, steeld, dark, horn = (112, 72, 120, 255), (64, 36, 76, 255), (128, 136, 152, 255), (64, 70, 84, 255), (16, 10, 20, 255), (240, 224, 184, 255)
    if frame == 3:                                      # dead: a smoking heap
        ell(d, 0, 52, 64, 64, (88, 0, 40, 255))
        ell(d, 6, 40, 46, 62, hide, dark)
        poly(d, [(14, 44), (38, 42), (42, 56), (12, 58)], steel, dark)
        ell(d, 40, 44, 60, 60, hided, dark)
        poly(d, [(56, 46), (64, 34), (60, 50)], horn, dark)
        ell(d, 47, 49, 54, 55, (120, 40, 0, 255), dark)
        limb(d, (12, 50), (2, 40), 6, steeld, dark)
        return im
    a, b = {0: (-3, 3), 1: (3, -3), 2: (0, 0)}[frame]
    for x, k, col in ((21, a, hided), (43, b, hide)):     # legs: thick, steel shins, hooves
        limb(d, (x, 42), (x + k * 0.6, 51), 11, col, dark)
        poly(d, [(x + k - 6, 50), (x + k + 6, 50), (x + k + 7, 60), (x + k - 7, 60)], steel, dark)
        poly(d, [(x + k - 7, 59), (x + k + 7, 59), (x + k + 8, 63.5), (x + k - 8, 63.5)], dark)
    poly(d, [(9, 16), (55, 16), (57, 30), (46, 46), (18, 46), (7, 30)], hide, dark)       # the trunk
    poly(d, [(17, 19), (47, 19), (45, 36), (38, 44), (26, 44), (19, 36)], steel, dark)    # its armour
    poly(d, [(19, 21), (31, 21), (31, 41), (27, 41), (21, 34)], (176, 184, 200, 255))
    for y in (30, 35, 40):
        d.line(P([(23, y), (41, y)]), fill=steeld, width=S)
    ell(d, 27, 23, 37, 33, (255, 72, 0, 255), dark)                                        # the core
    ell(d, 29.5, 25.5, 34.5, 30.5, (255, 240, 120, 255))
    ell(d, 5, 11, 20, 26, steeld, dark)                                                     # shoulders, spikes
    ell(d, 44, 11, 59, 26, steeld, dark)
    for x in (8, 13, 51, 56):
        poly(d, [(x - 2, 14), (x + 2, 14), (x, 7)], horn, dark)
    ell(d, 23, 3, 41, 21, hided, dark)                                                      # the head
    poly(d, [(25, 7), (15, 5), (10, -2), (19, 1), (28, 3)], horn, dark)
    poly(d, [(39, 7), (49, 5), (54, -2), (45, 1), (36, 3)], horn, dark)
    ell(d, 27, 7, 37, 14, (255, 40, 0, 255), dark)
    ell(d, 30, 8, 34, 13, (255, 255, 160, 255))
    mh = 5 if frame == 2 else 2.5
    poly(d, [(26, 15), (38, 15), (37, 15 + mh), (27, 15 + mh)], (48, 0, 0, 255))
    for x in (27, 30, 33, 36):
        poly(d, [(x - 0.8, 15), (x + 1.2, 15), (x + 0.2, 18)], horn)
    if frame == 2:                                      # firing: the gun arm level at you
        limb(d, (12, 22), (12, 32), 9, hide, dark)
        ell(d, 4, 26, 24, 46, steel, dark)
        ell(d, 7, 29, 21, 43, steeld, dark)
        ell(d, 6, 28, 22, 44, (255, 144, 0, 255))
        ell(d, 9, 31, 19, 41, (255, 255, 176, 255))
        limb(d, (54, 22), (60, 10), 8, hided, dark)
        for k in (-3, 0, 3):
            poly(d, [(60 + k - 1, 7), (60 + k + 1, 7), (60 + k, 0)], horn, dark)
    else:
        sw = 2 if frame == 0 else -2
        limb(d, (11, 22), (8, 32 + sw), 9, hide, dark)
        poly(d, [(3, 30 + sw), (14, 30 + sw), (13, 47 + sw), (4, 47 + sw)], steel, dark)
        poly(d, [(5, 47 + sw), (12, 47 + sw), (12, 50 + sw), (5, 50 + sw)], (255, 96, 0, 255), dark)
        limb(d, (54, 22), (57, 36 - sw), 9, hided, dark)
        for k in (-3, 0, 3):
            poly(d, [(57 + k - 1, 39 - sw), (57 + k + 1, 39 - sw), (57 + k, 46 - sw)], horn, dark)
    return im


def ship():
    """the way home, seen from behind and above"""
    im = canvas(64, 64)
    d = ImageDraw.Draw(im)
    hull, light, dark = (120, 128, 148, 255), (208, 216, 232, 255), (24, 28, 40, 255)
    poly(d, [(32, 14), (40, 30), (62, 44), (60, 49), (42, 46), (22, 46), (4, 49), (2, 44), (24, 30)], hull, dark)
    poly(d, [(32, 14), (32, 46), (22, 46), (4, 49), (2, 44), (24, 30)], light, dark)
    poly(d, [(28, 20), (36, 20), (38, 32), (26, 32)], (48, 120, 200, 255), dark)
    poly(d, [(29, 21), (32, 21), (32, 31), (27, 31)], (160, 220, 255, 255))
    poly(d, [(31, 34), (33, 34), (34, 47), (30, 47)], (200, 40, 32, 255), dark)
    for x in (22, 32, 42):
        ell(d, x - 5, 42, x + 5, 52, dark, hull)
        ell(d, x - 3.5, 43.5, x + 3.5, 50.5, (80, 180, 255, 255))
        ell(d, x - 1.8, 45, x + 1.8, 49, (255, 255, 255, 255))
    return im


def face(kind):
    """the status bar's face, 32 x 32: 0-2 looking ahead, left, right; 3 hit; 4 badly hurt; 5 dead; 6 nothing can hurt him"""
    im = canvas(32, 32)
    d = ImageDraw.Draw(im)
    skin, skind, hair, dark = (224, 160, 112, 255), (176, 112, 72, 255), (88, 48, 24, 255), (40, 20, 12, 255)
    if kind == 5:
        skin, skind = (152, 144, 128, 255), (112, 104, 96, 255)
    ell(d, 5, 3, 27, 31, skin, dark)
    poly(d, [(5, 13), (7, 25), (12, 31), (10, 18)], skind)
    ell(d, 3, 14, 7, 21, skind, dark)
    ell(d, 25, 14, 29, 21, skin, dark)
    poly(d, [(5, 12), (6, 5), (12, 1), (21, 1), (27, 5), (27, 12), (24, 8), (18, 9), (12, 7), (8, 9)], hair, dark)     # a crew cut
    poly(d, [(6, 9), (26, 9), (26, 11), (6, 11)], (200, 32, 24, 255))                       # a red band
    if kind == 5:
        for x in (12, 20):
            for q in (-2, 2):
                d.line(P([(x - 2, 16 - q), (x + 2, 16 + q)]), fill=dark, width=S)
        poly(d, [(12, 25), (20, 25), (20, 26), (12, 26)], dark)
    else:
        k = {1: -1.5, 2: 1.5}.get(kind, 0)
        eye = (255, 224, 0, 255) if kind == 6 else (255, 255, 255, 255)
        for x in (11.5, 20.5):
            if kind == 3:
                poly(d, [(x - 3, 16), (x + 3, 14.5 if x < 16 else 17.5), (x + 3, 17), (x - 3, 17.5)], dark)
            else:
                ell(d, x - 3, 14, x + 3, 19, eye, dark)
                if kind != 6:
                    ell(d, x - 1.3 + k, 15, x + 1.3 + k, 18, (24, 64, 120, 255))
        poly(d, [(8, 12.5), (14, 13.5), (14, 14.5), (8, 13.8)], hair)
        poly(d, [(24, 12.5), (18, 13.5), (18, 14.5), (24, 13.8)], hair)
        if kind == 3:
            ell(d, 12, 22, 20, 29, (80, 8, 8, 255), dark)
            poly(d, [(13, 23), (19, 23), (19, 24.5), (13, 24.5)], (255, 255, 255, 255))
        elif kind == 6:
            poly(d, [(10, 23), (22, 23), (20, 28), (12, 28)], (255, 255, 255, 255), dark)
        else:
            poly(d, [(12, 25), (20, 24), (20, 25.5), (12, 26.5)], (120, 40, 32, 255))
    poly(d, [(15, 17), (17, 17), (18, 22), (14, 22)], skind)
    if kind in (3, 4, 5):                               # blood
        poly(d, [(8, 11), (11, 11), (10, 21), (9, 21)], (184, 0, 0, 255))
        poly(d, [(16, 22), (18, 22), (19, 31), (16, 30)], (184, 0, 0, 255))
        if kind != 3:
            poly(d, [(21, 11), (25, 11), (24, 26), (22, 28)], (152, 0, 0, 255))
    return im


def flat(dots_):
    return bytes(KEY if c is None else (bd8(*c) ^ 1 if bd8(*c) == KEY else bd8(*c)) for c in dots_)


def tune():
    """the end's tune, its notes as darkbase_sound.inc's seq has them: a pitch (the OPL4's octave and fraction), frames"""
    def pitch(n):                                               # n: half tones from the sample's C
        o, k = divmod(n, 12)
        f = round((2 ** (k / 12) - 1) * 1024)
        return [(f & 127) << 1 | 1, ((o - 1) & 15) << 4 | f >> 7]
    out = []
    bars = ((9, "m"), (5, ""), (0, ""), (7, ""), (9, "m"), (5, ""), (7, ""), (4, ""), (5, ""), (7, ""), (4, "m"), (9, "m"), (2, "m"), (7, ""), (0, ""), (0, ""))
    top = (12, 7, 9, 11, 12, 16, 14, 11, 12, 14, 16, 12, 17, 14, 16, 12)
    for (root, k), t in zip(bars, top):
        third = 3 if k else 4
        out += [pitch(root - 12) + [1]]
        for i, n in enumerate((t, root, root + 7, root + third + 12 - 12, root + 12, root + 7, t, root + 7)):
            out.append(pitch(n) + [4 if i == 0 else 5])
    return [v for n in out for v in n[:-1] + n[-1:]][:-1] + [0]


def main():
    global rnd
    rnd = random.Random(1990)
    st, lines = Store(), [";; darkbase_data.inc - GENERATED by tools/make_darkbase.py (do not edit): pages of the card's store"]

    def db(label, vals, per=16):
        lines.append(label + ":")
        for i in range(0, len(vals), per):
            lines.append("        db " + ", ".join(str(v) for v in vals[i:i + per]))

    sheet = Image.new("RGB", (12 * 130, 6 * 130), (40, 40, 40))
    shown = [0]

    def show(d, w, h):
        im = Image.new("RGB", (w, h))
        im.putdata([(0, 160, 160) if v == KEY else rgb(v) for v in d])
        sheet.paste(im.resize((128, 128 * h // w), 0), (shown[0] % 12 * 130, shown[0] // 12 * 130))
        shown[0] += 1
    page = {}

    def keep(name, d, w=64, h=64):
        assert len(d) == w * h
        show(d, w, h)
        page[name] = st.add(d)
    for k, fn in (("grunt", grunt), ("brute", brute), ("warden", warden)):
        for f in range(4):
            keep("%s%d" % (k, f), flat(finish(fn(f), 64, 64)))
    for n, t in textures().items():
        keep(n, t)
    keep("ship", flat(finish(ship(), 64, 64)))
    kinds = "haks" "cSMB" "OlVX"
    cl = [flat(finish(pickup(k), 32, 32)) for k in kinds] + [bytes([KEY]) * 1024] * 4
    keep("things", b"".join(cl[y // 32 * 4 + k][y % 32 * 32:y % 32 * 32 + 32] for y in range(128) for k in range(4)), 128, 128)
    for f in range(8):
        keep("gun%d" % f, flat(finish((pistol, shotgun, machinegun, blaster)[f // 2](f % 2 == 1), 64, 64)))
    for f in range(7):
        keep("face%d" % f, flat(finish(face(f), 32, 32)), 32, 32)
    sheet.save(os.path.join(HERE, "gen", "darkbase_art.png"))

    maps = Image.new("RGB", (4 * 270, 270))
    level_pages = []
    for n, lv in enumerate(LEVELS):
        m, g, doors, things, start = build_level(lv, n)
        w = World(first_vertex=48, lift=128)                      # (0-47: the doors, four each, the game's)
        w.sectors(g, CELL, rock={(x, y): t for x, y, t in lv["pillars"]})
        for i, (x, y, ax, z) in enumerate(doors):
            w.quad(4 * i, 4 * i + 1, 4 * i + 2, 4 * i + 3, m[y][x] - 1, light=230, both=True)
        pages, nf = w.stream()
        hmap, kinds_ = height_bytes(g)
        info = bytearray(512)
        info[0:3] = bytes(start)
        info[3] = len(doors)
        for i, dd in enumerate(doors):
            info[4 + 4 * i:8 + 4 * i] = bytes(dd)
        info[52:54] = nf.to_bytes(2, "little")
        info[54:56] = len(pages).to_bytes(2, "little")
        info[56:104] = kinds_
        th = lv["theme"]
        foe = "warden" if lv.get("boss") else "brute"
        tex = list(th[:5]) + [foe + str(f) for f in range(4)] + list(th[5:])      # slots 0-4, 9-12, 14, 15
        for i, t in enumerate(tex):
            info[104 + 2 * i:106 + 2 * i] = page[t].to_bytes(2, "little")
        info[126] = lv["haze"]
        info[127] = (1 if lv.get("sky") else 0) | (2 if lv.get("boss") else 0) | (4 if lv.get("scroll") else 0)
        name = lv["name"].encode()
        info[128:129 + len(name)] = bytes([len(name)]) + name
        info[160] = len(things)
        for i, t in enumerate(things):
            info[161 + 3 * i:164 + 3 * i] = bytes(t)
        assert 161 + 3 * len(things) <= 512
        level_pages.append(st.add(bytes(info) + bytes(v for r in m for v in r) + hmap + b"".join(pages)))
        print("%s: %d faces, %d vertices, %d enemies, %d things" % (lv["name"], nf, len(w.v), sum(t[0] in (1, 2, 15) for t in things), len(things)))
        im = Image.new("RGB", (32, 32))
        im.putdata([(0, 0, 0) if c is None else (min(255, c.floor * 2 + 128), c.light, 128 if k == 0 else 255) for r, q in zip(g, m) for c, k in zip(r, q)])
        maps.paste(im.resize((256, 256), 0), (n * 270, 0))
    maps.save(os.path.join(HERE, "gen", "darkbase_maps.png"))

    lines.append("lv_pages: dw " + ", ".join(map(str, level_pages)))
    for n in ("grunt0", "brute0", "warden0", "things", "gun0", "planet", "moon", "ship", "stars"):
        lines.append("PG_%s equ %d" % (n.upper(), page[n]))
    lines.append("face_pages: dw " + ", ".join(str(page["face%d" % f]) for f in range(7)))
    db("seq_end", tune(), 24)
    db("sin_tab", [round(math.sin(i * 2 * math.pi / 256) * 127) & 255 for i in range(256)])
    open(os.path.join(ASM, "darkbase_data.inc"), "w", newline="\n").write("\n".join(lines) + "\n")
    files = st.files()
    for i, f in enumerate(files, 1):
        open(os.path.join(ASM, "dbart%d.bin" % i), "wb").write(f)
        open(os.path.join(ASM, "dbart%d.asm" % i), "w", newline="\n").write(
            ";; dbart%d.asm - DARK BASE's art and levels, part %d of %d (tools/make_darkbase.py), sent to the card's store\n\n"
            '        include "ubstore.asm"\n        incbin "dbart%d.bin"\n' % (i, i, len(files), i))
    print("the store: %d bytes in %d files:" % (len(st.data), len(files)), [len(f) for f in files])


if __name__ == "__main__":
    main()
