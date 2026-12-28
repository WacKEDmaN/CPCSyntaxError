"""3D worlds and data for the Ultraboost's games, made on the PC: nothing in here knows a game.

  World    faces (quads, triangles) with texture, colour and light, their vertices shared; terrain()
           from a grid of heights (a flight sim's ground); sectors() from a map of rooms with floors,
           ceilings, stairs and ledges of their own (a shooter's level). stream(): the card commands
           that build it (W_VERTS, W_FACES), one a 256-byte page, for asm/ubworld.inc's ub_world
  Store    data for the card's memory (textures, worlds, maps, anything), in 256-byte pages from
           &140000. files(): gzip files, each small enough for a program at &4000 to send
           (asm/ubstore.asm); the card unpacks them itself (its INFLATE)

Units are the game's own (16 bits signed). z up; on a map x to the right, y up (looking along x, y is to the left). A face is anticlockwise
seen from its front: a the left at the bottom, b the right at the bottom, c and d above them.
"""
import gzip
import struct

FLAT = 255                      # a face's slot: a plain colour
SUN, HAZE, BOTH, LIGHT = 1, 2, 4, 8     # a face's flags (W_FACES): LIGHT: the colour byte is its light


class World:
    MAX_V, MAX_F = 8064, 4064   # (the card keeps the rest for its decals)

    def __init__(self, first_vertex=0, lift=0):
        self.first = first_vertex       # (vertices before it: the game's own, e.g. its doors')
        self.lift = lift                # (all of it this much higher: the card's particles bounce at 0)
        self.v, self.at, self.f = [], {}, []

    def vertex(self, p):
        p = tuple(int(round(c)) for c in p)
        if p not in self.at:
            self.at[p] = self.first + len(self.v)
            self.v.append((p[0], p[1], p[2] + self.lift))
        return self.at[p]

    def quad(self, a, b, c, d, slot=FLAT, uv=(0, 64, 64, 0), light=None, colour=0, haze=True, both=False, sun=False):
        """a b c d: (x, y, z), or numbers of vertices; d None: a triangle. uv: u, v at a, then at c"""
        n = [p if isinstance(p, int) else 65535 if p is None else self.vertex(p) for p in (a, b, c, d)]
        fl = (HAZE if haze else 0) | (BOTH if both else 0) | (SUN if sun else 0) | (LIGHT if light is not None and slot != FLAT else 0)
        self.f.append(struct.pack("<4H7B", *n, max(0, min(255, int(light if light is not None and slot != FLAT else colour))), slot, fl,
                                  *(max(0, min(255, int(round(t)))) for t in uv)))

    def terrain(self, z, step, ox=0, oy=0, slot=lambda x, y: FLAT, colour=lambda x, y: 0, light=None, uv=(0, 0, 64, 64)):
        """a ground from z[row][column] heights, step units apart: two triangles a square (light: None, the card's sun)"""
        for y in range(len(z) - 1):
            for x in range(len(z[0]) - 1):
                p = [(ox + (x + i) * step, oy + (y + j) * step, z[y + j][x + i]) for i, j in ((0, 0), (1, 0), (1, 1), (0, 1))]
                kw = dict(slot=slot(x, y), colour=colour(x, y), light=light and light(x, y), sun=light is None)
                if p[0][2] + p[2][2] == p[1][2] + p[3][2]:
                    self.quad(*p, uv=uv, **kw)
                else:
                    self.quad(p[0], p[1], p[2], None, uv=uv, **kw)
                    self.quad(p[2], p[3], p[0], None, uv=(uv[2], uv[3], uv[0], uv[1]), **kw)

    def sectors(self, grid, cell, tex_h=80.0, rock={}):
        """grid[y][x]: None (rock) or a Cell. Floors, ceilings, the walls between cells of other heights.
        rock: {(x, y): slot} the rock whose sides have a texture of their own (pillars)"""
        H, W = len(grid), len(grid[0])
        shade = (0.86, 1.0, 0.78, 0.94)                 # the sides towards +x, +y, -x, -y

        def edge(c, s, k):                              # the floor on side s, a quarter k of the way from its left
            if c.stair is None:
                return c.floor
            d, rise = c.stair
            if s == d:
                return c.floor + rise
            if s == (d + 2) % 4:
                return c.floor
            up = k if s == (d + 1) % 4 else 3 - k     # (from the side after d, the top is to the right)
            return c.floor + rise * (up + 1) / 4

        for y in range(H):
            for x in range(W):
                c = grid[y][x]
                if c is None:
                    continue
                X, Y, L = x * cell, y * cell, c.light
                if c.stair is None:
                    self.quad((X, Y, c.floor), (X + cell, Y, c.floor), (X + cell, Y + cell, c.floor), (X, Y + cell, c.floor),
                              c.ftex, (0, 0, 64, 64), L * 0.92)
                else:
                    self.stairs(X, Y, cell, c.floor, *c.stair, c.ftex, c.wall, L)
                if c.ctex is not None:
                    self.quad((X, Y + cell, c.ceil), (X + cell, Y + cell, c.ceil), (X + cell, Y, c.ceil), (X, Y, c.ceil), c.ctex, (0, 0, 64, 64), L * 0.8)
                ends = (((1, 1), (1, 0)), ((0, 1), (1, 1)), ((0, 0), (0, 1)), ((1, 0), (0, 0)))     # each side's left, right
                for s, (dx, dy) in enumerate(((1, 0), (0, 1), (-1, 0), (0, -1))):
                    nx, ny = x + dx, y + dy
                    n = grid[ny][nx] if 0 <= nx < W and 0 <= ny < H else None
                    (lx, ly), (rx, ry) = ends[s]
                    lx, ly, rx, ry = X + lx * cell, Y + ly * cell, X + rx * cell, Y + ry * cell

                    def wall(z0, z1, tex, k0=0, k1=4):
                        if z1 <= z0:
                            return
                        p = [(lx + (rx - lx) * k / 4, ly + (ry - ly) * k / 4) for k in (k0, k1)]
                        while z1 > z0:                  # (255 texels at most a face: a high wall in pieces)
                            top = min(z1, z0 + 2 * tex_h)
                            v1 = (-top * 64 / tex_h) % 64
                            self.quad((*p[0], z0), (*p[1], z0), (*p[1], top), (*p[0], top), tex,
                                      (k0 * 16, v1 + (top - z0) * 64 / tex_h, k1 * 16, v1), L * shade[s])
                            z0 = top

                    if c.stair is not None and s == c.stair[0] and n is not None:
                        continue                        # (behind the top step)
                    base = c.floor
                    if n is None:
                        wall(base, c.ceil, rock.get((nx, ny), c.wall))
                        continue
                    back = (s + 2) % 4
                    tops = [edge(n, back, 3 - k) for k in range(4)]     # (its quarters run the other way)
                    k = 0
                    while k < 4:
                        e = k
                        while e < 4 and tops[e] == tops[k]:
                            e += 1
                        wall(base, tops[k], n.ledge if n.ledge is not None else c.wall, k, e)
                        k = e
                    if n.ceil < c.ceil and not (c.ctex is None and n.ctex is None):
                        wall(max(n.ceil, base), c.ceil, c.wall)

    def stairs(self, X, Y, cell, z, d, rise, tread, riser, light, steps=4):
        """a flight across one cell, climbing towards side d (0 +x, 1 +y, 2 -x, 3 -y)"""
        ax, ay = ((1, 0), (0, 1), (-1, 0), (0, -1))[d]
        ox, oy = X + (cell if d == 2 else 0), Y + (cell if d == 3 else 0)
        # looking up the flight: its left is (ay, -ax) on a map with y south
        if ax:
            l = lambda t: (ox + ax * t, Y if ax > 0 else Y + cell)
            r = lambda t: (ox + ax * t, Y + cell if ax > 0 else Y)
        else:
            l = lambda t: (X + cell if ay > 0 else X, oy + ay * t)
            r = lambda t: (X if ay > 0 else X + cell, oy + ay * t)
        # (left and right as the world's: turning left raises the angle, x east to y south)
        l, r = r, l
        for k in range(steps):
            t0, t1, z0, z1 = cell * k / steps, cell * (k + 1) / steps, z + rise * k / steps, z + rise * (k + 1) / steps
            self.quad((*l(t0), z0), (*r(t0), z0), (*r(t0), z1), (*l(t0), z1), riser, (0, 8, 64, 0), light * 0.7)
            self.quad((*l(t0), z1), (*r(t0), z1), (*r(t1), z1), (*l(t1), z1), tread, (0, 16 * k + 16, 64, 16 * k), light)

    def stream(self):
        """-> (pages, a list of 256 bytes each: the command, how many bytes after, them), faces"""
        assert self.first + len(self.v) <= self.MAX_V and len(self.f) <= self.MAX_F, (len(self.v), len(self.f))
        pages = []

        def put(cmd, first, items):
            d = struct.pack("<HB", first, len(items)) + b"".join(items)
            pages.append((bytes((cmd, len(d))) + d).ljust(256, b"\0"))
        for i in range(0, len(self.v), 41):
            put(0xD5, self.first + i, [struct.pack("<3h", *p) for p in self.v[i:i + 41]])
        for i in range(0, len(self.f), 16):
            put(0xD6, i, self.f[i:i + 16])
        return pages, len(self.f)


class Cell:
    """a cell of a sector map: its floor's and ceiling's height, light 0-255, its textures' slots (ctex None: the sky),
    stair: (the side it climbs to, how much), from floor up; ledge: the face of its own floor's edge (None: the neighbour's wall)"""
    def __init__(self, floor=0, ceil=80, light=200, wall=0, ftex=14, ctex=15, stair=None, ledge=None):
        self.floor, self.ceil, self.light, self.wall, self.ftex, self.ctex, self.stair, self.ledge = floor, ceil, light, wall, ftex, ctex, stair, ledge


def height_bytes(grid):
    """the map ub_floor (asm/ubworld.inc) reads: a byte a cell, half the floor + 64 (0-127), or 128 + a kind of stair;
    and the kinds: 16 x (side, floor, rise)"""
    kinds, out = [], bytearray()
    for row in grid:
        for c in row:
            if c is None or c.stair is None:
                z = 0 if c is None else c.floor
                assert -128 <= z <= 126 and z % 2 == 0, z
                out.append(z // 2 + 64)
            else:
                k = (c.stair[0], c.floor & 255, c.stair[1] & 255)
                if k not in kinds:
                    kinds.append(k)
                out.append(128 + kinds.index(k))
    assert len(kinds) <= 16
    return bytes(out), b"".join(bytes(k) for k in kinds).ljust(48, b"\0")


class Store:
    BASE, PACKED, FILE = 0x140000, 0x100000, 24000      # its place on the card, where a packed file waits, a file's most

    def __init__(self):
        self.data = bytearray()

    def add(self, b):
        """-> the page it starts at"""
        self.data += bytes(-len(self.data) % 256)
        page = len(self.data) // 256
        self.data += b
        return page

    def files(self):
        """-> each file for ubstore.asm: its place on the card (3), the packed length (2), gzip"""
        out, i = [], 0
        assert self.BASE + len(self.data) < 0x280000    # (the Z-buffer)
        while i < len(self.data):
            n = min(len(self.data) - i, 0x18000)
            while True:                                 # as much as fits
                z = gzip.compress(bytes(self.data[i:i + n]), 9, mtime=0)
                if len(z) <= self.FILE:
                    break
                n = int(n * self.FILE / len(z) * 0.98) // 256 * 256
            a = self.BASE + i
            out.append(bytes((a & 255, a >> 8 & 255, a >> 16)) + struct.pack("<H", len(z)) + z)
            i += n
        return out
