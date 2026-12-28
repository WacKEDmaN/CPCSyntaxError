"""COAST FLYER's world: Port Macquarie to Sydney and Richmond, from open data, for the card's WT_ / WS_
commands (firmware copro_terrain.inc). -> LAND.WLD (streamed from the M4's card) and flight_data.inc

  python make_flightland.py <data folder>     (geo_fetch.txt says what is in it and where it is from)

Heights: SRTM and others by the Mapzen / Tilezen terrain tiles. Land: ESA WorldCover 2021 (CC BY 4.0).
Runways, roads, buildings, places: (c) OpenStreetMap contributors (ODbL).
"""
import gzip, json, math, os, struct, sys, zlib
import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage as ndi
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ubworld import World, FLAT
from make_flightplanes import textures as flightplanes

GEO = sys.argv[1] if len(sys.argv) > 1 else "F:/CPCSyntaxError/scratch/geo"
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = HERE + "/disk_flight"
LAT0, LON0, MY, MX = -34.25, 150.35, 110900.0, 111320.0 * math.cos(math.radians(32.7))
CELL, TX, TY, LEVELS = 128, 63, 83, 6
NX, NY = TX * 32, TY * 32                       # cells of the finest level
HS = 3                                          # heights in 1/8 m
rng = np.random.default_rng(6128)
xy = lambda lat, lon: ((lon - LON0) * MX, (lat - LAT0) * MY)
load = lambda n: json.load(open(GEO + "/" + n, encoding="utf-8"))["elements"]
geom = lambda e: [xy(p["lat"], p["lon"]) for p in e["geometry"]]


def bd8(r, g, b):
    return round(g / 255 * 7) << 5 | round(r / 255 * 7) << 2 | round(b / 255 * 3)


# ---------------------------------------------------------------- heights
def heights():
    dem = np.zeros((4 * 3600 + 1, 4 * 3600 + 1), np.float32)            # row 0: lat -35, col 0: lon 150
    for la in range(35, 31, -1):
        for lo in range(150, 154):
            f = GEO + "/hgt/S%dE%d.hgt.gz" % (la, lo)
            if os.path.exists(f):
                a = np.frombuffer(gzip.open(f).read(), ">i2").reshape(3601, 3601)[::-1].astype(np.float32)
                a = np.where((a < -50) | (a > 3000), 0, a)
                y, x = (35 - la) * 3600, (lo - 150) * 3600
                dem[y:y + 3601, x:x + 3601] = a
    dem = ndi.gaussian_filter(dem, 1.2)
    j, i = np.mgrid[0:NY + 1, 0:NX + 1]
    lat, lon = LAT0 + j * CELL / MY, LON0 + i * CELL / MX
    return ndi.map_coordinates(dem, [(lat + 35) * 3600, (lon - 150) * 3600], order=1, mode="nearest"), dem


# ---------------------------------------------------------------- kinds of land, 32 m a texel
DEEP, SEA, LAKE, FOREST, BUSH, GRASS, DRY, CROP, SUBURB, CITY, SAND, ROCK, MARSH, ROAD, SCRUB, FIELD = range(16)


def smooth_noise(shape, s, seed):
    r = np.random.default_rng(seed)
    a = r.random((shape[0] // s + 3, shape[1] // s + 3), np.float32)
    a = ndi.zoom(a, s, order=1)[:shape[0], :shape[1]]
    return a


def cover(z):
    n = 4
    W, H = NX * n, NY * n
    m = CELL / n
    lat = LAT0 + (np.arange(H) + .5) * m / MY
    lon = LON0 + (np.arange(W) + .5) * m / MX
    src = {k: np.load(GEO + "/cover_%s.npy" % k) for k in ("S36E150", "S33E150", "S33E153")}
    c = np.zeros((H, W), np.uint8)
    for (name, a), (la, lo) in zip(src.items(), ((-36, 150), (-33, 150), (-33, 153))):
        yy = np.where((lat >= la) & (lat < la + 3))[0]
        xx = np.where((lon >= lo) & (lon < lo + 3))[0]
        c[np.ix_(yy, xx)] = a[np.ix_(np.clip(((la + 3 - lat[yy]) * 3000).astype(int), 0, 8999), np.clip(((lon[xx] - lo) * 3000).astype(int), 0, 8999))]
    zt = np.repeat(np.repeat(z[:-1, :-1], n, 0), n, 1)
    water = (c == 0) | (c == 80)
    small = water[::4, ::4]
    lab, k = ndi.label(small)
    sea = np.repeat(np.repeat(lab == lab[NY // 3, NX - 1], n, 0), n, 1) & water        # (joined to the ocean)
    far = np.repeat(np.repeat(ndi.distance_transform_edt(small) > 9, n, 0), n, 1)
    b1, b2 = smooth_noise(c.shape, 48, 1), smooth_noise(c.shape, 160, 2)
    k = np.full(c.shape, GRASS, np.uint8)
    k[c == 10] = FOREST
    k[(c == 10) & (b1 * .6 + b2 * .4 > .56)] = BUSH
    k[c == 30] = GRASS
    k[(c == 30) & (b1 * .4 + b2 * .6 > .5)] = DRY
    k[c == 20] = SCRUB
    k[c == 40] = CROP
    k[c == 60] = ROCK
    k[(c == 60) & (zt < 25)] = SAND
    k[(c == 90) | (c == 95)] = MARSH
    built = c == 50
    k[built] = SUBURB
    k[water] = LAKE
    k[sea] = SEA
    k[sea & far] = DEEP
    del b1, b2, zt
    return k, sea


def lines(k, els, width, kind):
    im = Image.fromarray(k)
    d = ImageDraw.Draw(im)
    for e in els:
        if "geometry" not in e or e["tags"].get("tunnel") == "yes":
            continue
        p = [(x / 32, y / 32) for x, y in geom(e)]
        d.line(p, fill=kind, width=width)
    return np.array(im)


# ---------------------------------------------------------------- the airfields
class Field:
    pass


def fields(z):
    els = load("aero.json")
    rw = []
    for e in els:
        t = e["tags"]
        if t.get("aeroway") == "runway" and "Gliding" not in t.get("ref", ""):
            g = geom(e)
            a, b = np.array(g[0]), np.array(g[-1])
            if np.hypot(*(b - a)) > 550:
                rw.append((a, b, t))
    groups = []
    for r in rw:
        mid = (r[0] + r[1]) / 2
        for g in groups:
            if min(np.hypot(*(mid - (q[0] + q[1]) / 2)) for q in g) < 2600:
                g.append(r)
                break
        else:
            groups.append([r])
    names = [(e["tags"], np.array(xy(e.get("lat") or (e["bounds"]["minlat"] + e["bounds"]["maxlat"]) / 2,
                                     e.get("lon") or (e["bounds"]["minlon"] + e["bounds"]["maxlon"]) / 2)))
             for e in els if e["tags"].get("aeroway") == "aerodrome" and e["tags"].get("name")]
    out = []
    Y, X = np.mgrid[0:NY + 1, 0:NX + 1]
    for g in groups:
        f = Field()
        f.mid = sum((r[0] + r[1]) / 2 for r in g) / len(g)
        near = sorted(((np.hypot(*(p - f.mid)), i) for i, (t, p) in enumerate(names)))
        near = [(d, names[i][0]) for d, i in near if d < 3000]
        near.sort(key=lambda q: (not q[1].get("icao"), q[0]))
        f.name = near[0][1]["name"] if near else ""
        f.icao = near[0][1].get("icao", "") if near else ""
        f.runways = g
        # one plane for all of it, through the ground under the runways
        P = np.concatenate([r[0] + (r[1] - r[0]) * np.linspace(0, 1, 12)[:, None] for r in g])
        h = ndi.map_coordinates(z, [P[:, 1] / CELL, P[:, 0] / CELL], order=1)
        A = np.c_[P - f.mid, np.ones(len(P))]
        s = np.linalg.lstsq(A.T @ A + np.diag([2e6, 2e6, 0]), A.T @ h, rcond=None)[0]
        n = np.hypot(s[0], s[1])
        if n > .012:
            s[:2] *= .012 / n
        if s[2] < 2.5:
            s[:2] = 0
            s[2] = max(s[2], 2.5)
        f.plane = s
        f.z = lambda p, f=f: f.plane[0] * (p[0] - f.mid[0]) + f.plane[1] * (p[1] - f.mid[1]) + f.plane[2]
        x0, x1 = int(min(P[:, 0]) / CELL) - 14, int(max(P[:, 0]) / CELL) + 15
        y0, y1 = int(min(P[:, 1]) / CELL) - 14, int(max(P[:, 1]) / CELL) + 15
        x0, y0, x1, y1 = max(x0, 0), max(y0, 0), min(x1, NX), min(y1, NY)
        xs, ys = X[y0:y1, x0:x1] * CELL, Y[y0:y1, x0:x1] * CELL
        d = np.full(xs.shape, 1e9)
        for a, b, _ in g:
            u = b - a
            t = np.clip(((xs - a[0]) * u[0] + (ys - a[1]) * u[1]) / (u @ u), 0, 1)
            d = np.minimum(d, np.hypot(xs - a[0] - t * u[0], ys - a[1] - t * u[1]))
        t = np.clip((d - 330) / 1000, 0, 1)
        t = t * t * (3 - 2 * t)
        pl = s[0] * (xs - f.mid[0]) + s[1] * (ys - f.mid[1]) + s[2]
        z[y0:y1, x0:x1] = pl * (1 - t) + z[y0:y1, x0:x1] * t
        f.box = (x0, y0, x1, y1, d < 330 + CELL)
        out.append(f)
    return out


def field_land(k, fs):
    im = Image.fromarray(k)
    d = ImageDraw.Draw(im)
    for f in fs:
        for a, b, t in f.runways:
            d.line([tuple(a / 32), tuple(b / 32)], fill=FIELD, width=9 if np.hypot(*(b - a)) > 1000 else 5)
            for p in (a, b):
                r = 4 if np.hypot(*(b - a)) > 1000 else 2
                d.ellipse([p[0] / 32 - r, p[1] / 32 - r, p[0] / 32 + r, p[1] / 32 + r], fill=FIELD)
    return np.array(im)


# ---------------------------------------------------------------- textures (slots 8 on)
RUN, MARK, GLASS, FLATS, SHED, STEEL = 8, 9, 10, 11, 12, 13
KEY = 0x1F                                      # a see-through texel (pure red and blue: not used)
FONT = {"0": "01110 10001 10011 10101 11001 10001 01110", "1": "00100 01100 00100 00100 00100 00100 01110", "2": "01110 10001 00001 00110 01000 10000 11111",
        "3": "01110 10001 00001 00110 00001 10001 01110", "4": "00010 00110 01010 10010 11111 00010 00010", "5": "11111 10000 11110 00001 00001 10001 01110",
        "6": "01110 10000 10000 11110 10001 10001 01110", "7": "11111 00001 00010 00100 00100 00100 00100", "8": "01110 10001 10001 01110 10001 10001 01110",
        "9": "01110 10001 10001 01111 00001 00001 01110", "L": "10000 10000 10000 10000 10000 10000 11111", "R": "11110 10001 10001 11110 10100 10010 10001",
        "C": "01110 10001 10000 10000 10000 10001 01110"}
GLYPHS = "0123456789LRC"


# the buildings' faces: one picture is a whole wall, 8 or so windows across and 10 up, so they are still seen
# a long way off. wall, window (two shades of it), frame, columns, floors, how much of each is window, and
# its kind: 0 windows, 1 bands of glass, 2 upright strips
FACADES = {
    4: ((168, 84, 62), (60, 66, 90), (110, 120, 150), 6, 9, .5, 0),         # brick
    5: ((238, 232, 216), (84, 96, 120), (150, 170, 200), 8, 10, .55, 0),    # white, dark windows
    6: ((196, 180, 150), (66, 60, 60), (120, 110, 100), 8, 10, .6, 1),      # sandstone and bands
    7: ((104, 72, 46), (222, 168, 84), (180, 124, 60), 8, 11, .62, 0),      # bronze, gold glass
    GLASS: ((206, 214, 240), (70, 120, 190), (120, 180, 235), 9, 12, .75, 0),   # blue glass, pale frames
    FLATS: ((176, 178, 180), (74, 82, 96), (124, 138, 156), 7, 10, .5, 1),  # concrete, bands
    14: ((214, 230, 214), (40, 104, 92), (90, 160, 140), 8, 12, .7, 2),     # green glass
    15: ((70, 74, 86), (150, 170, 200), (226, 214, 150), 8, 12, .55, 0),    # dark, its lights on
}
TOWERS, MIDDLE, LOW = (GLASS, 7, 14, 15, 5, 6, GLASS, FLATS), (5, FLATS, 6, 4, 14, 7), (4, 5, 6, FLATS, 4)


def facade(wall, g1, g2, nx, ny, part, kind):
    a = np.zeros((64, 64), np.uint8)
    W, W2 = bd8(*wall), bd8(*(c * .86 for c in wall))
    sx, sy = 64 / nx, 60 / ny
    lit = rng.random((ny, nx))
    for y in range(64):
        for x in range(64):
            i, j = int(x / sx), min(ny - 1, int((y - 3) / sy)) if y >= 3 else -1
            fx, fy = x / sx - i, (y - 3) / sy - j
            m = (1 - part) / 2
            win = j >= 0 and (m <= fx < 1 - m or kind == 1) and (m <= fy < 1 - m or kind == 2)
            a[y, x] = (bd8(*g1) if lit[j, i] < .62 else bd8(*g2)) if win else (W2 if (j + (kind == 2) * i) % 4 == 3 else W)
    a[60:] = bd8(*(c * .5 for c in wall))
    return a


def textures():
    tar = [bd8(58, 58, 64), bd8(76, 76, 82), bd8(76, 70, 82), bd8(90, 90, 90)]
    asphalt = lambda h, w: rng.choice(tar, (h, w), p=(.35, .3, .2, .15)).astype(np.uint8)
    W = 0xFF
    t = {}
    a = asphalt(64, 64)
    a[:, 2:4] = W
    a[:, 60:62] = W
    for v in (0, 32):
        a[v:v + 19, 31:33] = W
    t[RUN] = a
    a = asphalt(128, 128)
    for i in range(12):                         # the threshold's keys: 0-63 x 0-31
        if i != 5 and i != 6:
            a[2:30, 4 + i * 5 - (i > 5) * 3:4 + i * 5 - (i > 5) * 3 + 3] = W
    a[4:28, 64 + 12:64 + 20] = W                # the aiming point: 64-127 x 0-31
    a[4:28, 64 + 44:64 + 52] = W
    a[:32, 66:68] = W
    a[:32, 124:126] = W
    for i, c in enumerate(GLYPHS):              # 16 x 32 each, 8 a row, from line 32
        x, y = i % 8 * 16, 32 + i // 8 * 32
        for r, row in enumerate(FONT[c].split()):
            for q, b in enumerate(row):
                if b == "1":
                    a[y + 2 + r * 4:y + 6 + r * 4, x + 3 + q * 2:x + 5 + q * 2] = W
    t[MARK] = a
    for slot, f in FACADES.items():
        t[slot] = facade(*f)
    a = np.zeros((64, 64), np.uint8)
    for x in range(64):
        a[:, x] = bd8(200, 204, 208) if x % 4 < 2 else bd8(164, 170, 178)
    a[60:, :] = bd8(110, 110, 110)
    a[24:, 20:44] = bd8(90, 100, 120)
    t[SHED] = a
    a = np.full((64, 64), KEY, np.uint8)        # steel braces, see-through between
    g = bd8(110, 120, 124)
    for i in range(64):
        for w in range(9):
            a[i, (i // 1 + w) % 64] = g
            a[i, (63 - i + w) % 64] = g
    a[:7, :] = g
    a[57:, :] = g
    a[:, :5] = g
    a[:, 59:] = g
    t[STEEL] = a
    return t


def palette():
    """16 kinds x 8 lights x 4 shades: a triangle is one colour, so near shades of the card's 256 make the pattern"""
    C = {DEEP: (20, 62, 150), SEA: (32, 104, 176), LAKE: (40, 96, 150), FOREST: (40, 84, 34), BUSH: (72, 110, 48), GRASS: (110, 156, 66), DRY: (166, 162, 90),
         CROP: (150, 170, 70), SUBURB: (172, 146, 126), CITY: (152, 154, 160), SAND: (240, 222, 170), ROCK: (150, 130, 110), MARSH: (92, 118, 76), ROAD: (124, 124, 126),
         SCRUB: (124, 128, 66), FIELD: (124, 170, 76)}
    own = {SUBURB: ((196, 110, 84), (172, 168, 164), (108, 140, 76), (206, 190, 170)), CITY: ((170, 170, 176), (130, 134, 142), (196, 196, 196), (112, 130, 104))}
    out = bytearray()
    for k in range(16):
        for s in range(8):
            f = .5 + .125 * s if k > LAKE else 1.0
            for n in range(4):
                r, g, b = own[k][n] if k in own else C[k]
                e = 0 if k <= LAKE else (-.04, 0, 0, .05)[n] if k not in own else 0
                q = lambda v, m: max(0, min(m, round((v / 255 * f + e) * m)))
                G, R, B = q(g, 7), q(r, 7), q(b, 3)
                if k in (FOREST, BUSH, GRASS, DRY, CROP, MARSH, SCRUB, FIELD):
                    B = 1 if R >= 3 else 0          # (four blues only: a rounded one would turn a green to teal)
                out.append(G << 5 | R << 2 | B)
    # then what the blended ground (32768 colours) uses: 16 kinds x r g b and how much grain it has (+128: built on). Near one
    # another, as from the air: they are mixed where they meet
    S = {DEEP: (22, 62, 116, 3), SEA: (34, 88, 134, 4), LAKE: (44, 86, 110, 3), FOREST: (50, 74, 40, 22), BUSH: (72, 92, 48, 22), GRASS: (108, 130, 66, 12), DRY: (142, 140, 86, 14),
         CROP: (130, 144, 72, 12), SUBURB: (122, 124, 100, 18 + 128), CITY: (142, 142, 142, 24 + 128), SAND: (222, 206, 160, 8), ROCK: (132, 120, 98, 24), MARSH: (86, 106, 70, 16), ROAD: (120, 120, 114, 8),
         SCRUB: (110, 114, 66, 20), FIELD: (112, 142, 68, 8)}
    for k in range(16):
        out += bytes(S[k])
    return bytes(out)


# ---------------------------------------------------------------- scenery blocks
class Blocks:
    def __init__(self, ground):
        self.table, self.data, self.ground = [], [], ground

    def add(self, w, at, z, rng_m, form):
        """w: a World in units of 1/2^form from at, z; its range in metres"""
        assert len(w.v) <= 256 and len(w.f) <= 128, (len(w.v), len(w.f))
        r = max(math.sqrt(x * x + y * y + q * q) for x, y, q in w.v) / (1 << (form & 15)) + 1
        assert max(max(map(abs, v)) for v in w.v) < 32767, max(w.v)
        self.table.append(struct.pack("<iihHHH", int(at[0]), int(at[1]), int(z), int(r), int(rng_m / 4), form))
        self.data.append(struct.pack("<HH", len(w.v), len(w.f)) + b"".join(struct.pack("<3h", *v) for v in w.v) + b"".join(w.f))


class Local:
    """a World whose points are given in metres"""
    def __init__(self, at, z, form):
        self.at, self.z, self.form, self.k, self.w = (int(at[0]), int(at[1])), int(z), form, 1 << (form & 15), World()

    def p(self, q):
        return tuple((c - o) * self.k for c, o in zip(q, (*self.at, self.z)))

    def quad(self, a, b, c, d, **kw):
        if "light" not in kw and "sun" not in kw:              # it never turns: its light worked out here, 0.7 to 1
            u, v = np.subtract(b, a), np.subtract(c, a)
            m = np.cross(u, v)
            t = float(m @ (-.4506, .3505, .8211)) / (np.linalg.norm(m) or 1)
            t = .72 + .28 * max(0, abs(t) if kw.get("both") else t)
            if kw.get("slot", FLAT) != FLAT:
                kw["light"] = 255 * (.6 + .4 * t)                # (a deep shade would lose the four blues)
            else:
                k = kw.get("colour", 0)
                kw["colour"] = int((k >> 5) * t + .5) << 5 | int((k >> 2 & 7) * t + .5) << 2 | int((k & 3) * t + .5)
        self.w.quad(self.p(a), self.p(b), self.p(c), None if d is None else self.p(d), **kw)

    def box(self, P, z0, z1, roof, side=None, slot=FLAT, u=8, v=8, storey=3.4, top=True):
        """walls on the anticlockwise outline P, z0 to z1; slot: its texture, u texels each 4 m, v a storey;
        a facade: one picture a wall, two or three on a long one (halves of it on a small one)"""
        n = len(P)
        for i in range(n):
            a, b = P[i], P[(i + 1) % n]
            L = math.hypot(b[0] - a[0], b[1] - a[1])
            tu, tv = max(4, L / 4 * u), (z1 - z0) / storey * v
            if slot in FACADES:
                H = z1 - z0
                tu = 64 * max(1, min(3, round(L / 34))) if L > 14 else 32
                tv = 64 * (2 if H > 130 else 1) if H > 24 else 32
                tu, tv = tu - .5, tv - .5
            while tv > 250:
                tv /= 2
            while tu > 250:
                tu /= 2
            self.quad((*a, z0), (*b, z0), (*b, z1), (*a, z1), slot=slot, colour=side or 0, uv=(0, tv, tu, 0))
        if top:
            if n == 4:
                self.quad(*((*q, z1) for q in P), colour=roof)
            else:
                for i in range(1, n - 1):
                    self.quad((*P[0], z1), (*P[i], z1), (*P[i + 1], z1), None, colour=roof)


def ring(at, r, n=8, turn=0.0):
    return [(at[0] + r * math.cos(turn + i * 2 * math.pi / n), at[1] + r * math.sin(turn + i * 2 * math.pi / n)) for i in range(n)]


def rect(g):
    """the smallest rectangle round an outline, anticlockwise"""
    P = np.array(g)
    best = None
    for i in range(len(P) - 1):
        d = P[i + 1] - P[i]
        l = np.hypot(*d)
        if l < 1:
            continue
        u = d / l
        n = np.array((-u[1], u[0]))
        a, b = P @ u, P @ n
        s = (a.max() - a.min()) * (b.max() - b.min())
        if best is None or s < best[0]:
            best = (s, [u * x + n * y for x, y in ((a.min(), b.min()), (a.max(), b.min()), (a.max(), b.max()), (a.min(), b.max()))])
    return best


def tall(t):
    for k, m in (("height", 1.0), ("building:levels", 3.3)):
        try:
            return float(t[k].split()[0].rstrip("m").replace(",", ".")) * m
        except (KeyError, ValueError, IndexError):
            pass
    return 0.0


def buildings(B):
    skip = [xy(-33.8571, 151.2152), xy(-33.8704, 151.2089)]             # (the Opera House and the Tower are made by hand)
    all_ = []
    for e in load("tall.json"):
        h = tall(e["tags"])
        g = e.get("geometry") or next((m["geometry"] for m in e.get("members", ()) if m.get("role") == "outer" and "geometry" in m), None)
        if h < 18 or h > 280 or not g or len(g) < 4 or e["tags"].get("man_made") in ("chimney", "cooling_tower"):
            continue
        r = rect([xy(p["lat"], p["lon"]) for p in g])
        if not r or r[0] < 60:
            continue
        c = sum(r[1]) / 4
        if any(np.hypot(*(c - s)) < 45 for s in skip) or not (0 < c[0] < NX * CELL and 0 < c[1] < NY * CELL):
            continue
        all_.append((h, c, r[1]))
    cls = ((70, 999, 13000), (38, 70, 5500), (18, 38, 2600))
    roofs = [bd8(180, 180, 180), bd8(190, 120, 96), bd8(215, 208, 190), bd8(140, 146, 140)]

    def split(L):
        if len(L) <= 25 and max(np.ptp([q[1][0] for q in L]), np.ptp([q[1][1] for q in L])) < 5000:
            yield L
            return
        ax = 0 if np.ptp([q[1][0] for q in L]) > np.ptp([q[1][1] for q in L]) else 1
        L = sorted(L, key=lambda q: q[1][ax])
        m = len(L) // 2
        yield from split(L[:m])
        yield from split(L[m:])
    n = 0
    for lo, hi, far in cls:
        S = [q for q in all_ if lo <= q[0] < hi]
        for L in split(S):
            at = sum(q[1] for q in L) / len(L)
            z = B.ground(at)
            w = Local(at, z, 2)
            for h, c, P in L:
                g = min(B.ground(p) for p in P)
                kinds = TOWERS if h > 60 else MIDDLE if h > 32 else LOW
                w.box([tuple(p) for p in P], g - 2, g + h, roofs[int(c[1]) % 4], slot=kinds[(int(c[0]) * 7 + int(c[1]) * 13 + int(h)) % len(kinds)])
                n += 1
            B.add(w.w, w.at, w.z, far, 2)
    return n


def runway_name(a, b, ref):
    """the number painted at end a, for a landing towards b"""
    h = (90 - math.degrees(math.atan2(b[1] - a[1], b[0] - a[0])) - 12.3) % 360      # (magnetic, about)
    refs = [q.strip() for q in (ref or "").replace("-", "/").replace(";", "/").split("/") if q.strip()[:2].isdigit()]
    best = min(refs, key=lambda q: abs((int(q[:2]) * 10 - h + 180) % 360 - 180), default=None)
    if best is None or abs((int(best[:2]) * 10 - h + 180) % 360 - 180) > 40:
        best = "%02d" % (round(h / 10) % 36 or 36)
    return best.rstrip("NVS")


def wide(r):
    """a runway's width, m: as it is known, else by its length"""
    a, b, t = r
    L = np.hypot(*(b - a))
    try:
        w = float(t.get("width", "0").split()[0])
    except ValueError:
        w = 0
    return w if 8 <= w <= 60 else 45 if L > 1900 else 30 if L > 1300 else 18


def airfields(B, fs):
    els = load("aero.json")
    taxi = [(e, geom(e)) for e in els if e["tags"].get("aeroway") in ("taxiway", "apron") and "geometry" in e]
    try:
        blds = json.load(open(GEO + "/afbuild.json", encoding="utf-8"))
    except OSError:
        blds = {}
    tar, pave = bd8(82, 82, 88), bd8(112, 112, 116)
    for f in fs:
        sealed = 0
        for a, b, t in f.runways:
            L = np.hypot(*(b - a))
            hard = t.get("surface", "") not in ("grass", "unpaved", "clay", "gravel", "ground", "dirt")
            sealed += hard
            width = wide((a, b, t))
            u = (b - a) / L
            n = np.array((-u[1], u[0])) * width / 2
            mid = (a + b) / 2
            w = Local(mid, f.z(mid), 3)
            pt = lambda d, s: (*(a + u * d + n * s), f.z(a + u * d + n * s))
            strip = lambda d0, d1, s0, s1, **kw: w.quad(pt(d0, -s0), pt(d0, -s1), pt(d1, -s1), pt(d1, -s0), light=255, **kw)
            if hard:
                names = [runway_name(a, b, t.get("ref")), runway_name(b, a, t.get("ref"))]
                k = width / 45
                ends = [0, 30 * k, 30 * k + 24 * k]             # keys, number
                aim = 300 if L > 1500 else 0

                def end(at, sg, name):                          # (sg -1: the far end, seen from the other way)
                    S = lambda d0, d1, s0, s1, uv, slot: strip(at + sg * d0, at + sg * d1, s0 * sg, s1 * sg, slot=slot, uv=uv) if sg > 0 else \
                        w.quad(pt(at - d0, s0), pt(at - d0, s1), pt(at - d1, s1), pt(at - d1, s0), light=255, slot=slot, uv=uv)
                    S(0, ends[1], -1, 1, (0, 31, 63, 0), MARK)
                    m = len(name)
                    x = -.17 * m
                    S(ends[1], ends[2], -1, x, (0, 32, 20, 40), RUN)
                    for c in name:
                        i = GLYPHS.index(c)
                        S(ends[1], ends[2], x, x + .34, (i % 8 * 16, 63 + i // 8 * 32, i % 8 * 16 + 15, 32 + i // 8 * 32), MARK)
                        x += .34
                    S(ends[1], ends[2], x, 1, (44, 32, 63, 40), RUN)
                end(0, 1, names[0])
                end(L, -1, names[1])
                cuts = [ends[2]]
                if aim:
                    cuts += [aim, aim + 45 * k, L - aim - 45 * k, L - aim]
                cuts.append(L - ends[2])
                for i in range(len(cuts) - 1):
                    if aim and i in (1, 3):
                        strip(cuts[i], cuts[i + 1], -1, 1, slot=MARK, uv=(64, 31, 127, 0))
                        continue
                    d = cuts[i]
                    while d < cuts[i + 1] - .1:
                        e = min(cuts[i + 1], d + 350)
                        strip(d, e, -1, 1, slot=RUN, uv=(0, 0, 63, (e - d) / 50 * 32))
                        d = e
            else:
                for d in range(0, int(L), 300):
                    strip(d, min(L, d + 300), -1, 1, colour=bd8(140, 160, 92) if d // 300 % 2 else bd8(130, 154, 84))
            B.add(w.w, w.at, w.z, 14000 if L > 1300 else 8000, 3)
        # taxiways and aprons: a little under the runways (form b4)
        reach = max(np.hypot(*(q - f.mid)) for r in f.runways for q in r[:2]) + 900
        w = Local(f.mid, f.z(f.mid), 3 | 16)

        def flush(w):
            if w.w.f:
                B.add(w.w, w.at, w.z, 6000, 3 | 16)
            return Local(f.mid, f.z(f.mid), 3 | 16)
        budget = 420
        rects = [(p, q, wide((p, q, t))) for p, q, t in f.runways]

        def pave_it(w, P):                                      # (cut at the runways' edges)
            nonlocal budget
            for Q in off_runways(P, rects):
                Q = [(*q, f.z(q)) for q in Q]
                for i in range(1, len(Q) - 1, 2):
                    w.quad(Q[0], Q[i], Q[i + 1], Q[i + 2] if i + 2 < len(Q) else None, colour=pave, light=255, sun=False)
                    budget -= 1
        for e, g in taxi:
            if np.hypot(*(np.array(g[0]) - f.mid)) > reach or not sealed:
                continue
            if e["tags"]["aeroway"] == "apron":
                P = simplify(g, 8)
                T = ears(P)
                for a, b, c in T:
                    if len(w.w.f) > 108 or len(w.w.v) > 200:
                        w = flush(w)
                    pave_it(w, (a, b, c))
                continue
            P = [np.array(q) for q in simplify(g, 5)]
            wd = 11 if reach > 2200 else 7
            for a, b in zip(P, P[1:]):
                L = np.hypot(*(b - a))
                if L < 4 or budget < 0:
                    continue
                if len(w.w.f) > 108 or len(w.w.v) > 200:
                    w = flush(w)
                u = (b - a) / L
                n = np.array((-u[1], u[0])) * wd
                a, b = a - u * wd * .5, b + u * wd * .5
                pave_it(w, (a + n, a - n, b - n, b + n))
        flush(w)
        # the airfield's own buildings: the largest first
        L = []
        for e in blds.get(f.icao, ()):
            r = rect(geom(e))
            if not r or r[0] < 110:
                continue
            c = sum(r[1]) / 4
            if min(abs(cross2((q - p) / np.hypot(*(q - p)), c - p)) + max(0, -((c - p) @ (q - p))) for p, q, _ in f.runways) < 40:
                continue
            L.append((min(tall(e["tags"]) or (14 if r[0] > 4000 else 9 if r[0] > 900 else 6), 17), r[0], c, r[1]))
        L = [q for q in sorted(L, key=lambda q: -q[1])][:75]
        L.sort(key=lambda q: q[2][0])
        for i in range(0, len(L), 25):
            at = sum(q[2] for q in L[i:i + 25]) / len(L[i:i + 25])
            w = Local(at, f.z(at), 2)
            for h, s, c, P in L[i:i + 25]:
                g = min(B.ground(p) for p in P)
                w.box([tuple(p) for p in P], g - 1, g + h, bd8(190, 194, 200) if s > 500 else bd8(160, 90, 74), slot=SHED, u=4, v=32, storey=h + 1)
            B.add(w.w, w.at, w.z, 4500, 2)
        if reach > 1500 and sealed:                             # a control tower
            r = max(f.runways, key=lambda r: np.hypot(*(r[1] - r[0])))
            u = (r[1] - r[0]) / np.hypot(*(r[1] - r[0]))
            c = (r[0] + r[1]) / 2 + np.array((-u[1], u[0])) * 260
            z, w = f.z(c), Local(c, f.z(c), 3)
            w.box(ring(c, 4, 6), z - 1, z + 24, 0, bd8(220, 220, 216), top=False)
            w.box(ring(c, 7, 6), z + 24, z + 30, bd8(200, 60, 50), bd8(60, 110, 140))
            B.add(w.w, w.at, w.z, 6000, 3)


def cross2(a, b):
    return a[0] * b[1] - a[1] * b[0]


def halfplane(P, u, c):
    """the part of the convex outline P where u . p >= c"""
    out = []
    for i, p in enumerate(P):
        q = P[i - 1]
        a, b = q @ u - c, p @ u - c
        if (a >= 0) != (b >= 0):
            out.append(q + (p - q) * a / (a - b))
        if b >= 0:
            out.append(p)
    return out


def off_runways(P, runways):
    """a convex outline without what the runways cover: outlines"""
    L = [[np.array(p, float) for p in P]]
    for p, q, t in runways:
        u = (q - p) / np.hypot(*(q - p))
        n, h = np.array((-u[1], u[0])), t / 2
        new = []
        for P in L:
            mid = halfplane(halfplane(P, n, n @ p - h), -n, -(n @ p) - h)
            if len(mid) < 3 or not halfplane(halfplane(mid, u, u @ p), -u, -(u @ q)):
                new.append(P)
                continue
            new += [halfplane(P, n, n @ p + h), halfplane(P, -n, -(n @ p) + h), halfplane(mid, -u, -(u @ p)), halfplane(mid, u, u @ q)]
        L = [P for P in new if len(P) > 2 and abs(sum(cross2(P[i - 1] - P[0], P[i] - P[0]) for i in range(len(P)))) > 8]
    return L


def simplify(P, tol):
    P = [np.array(p) for p in P]
    if len(P) < 3:
        return P
    a, b = P[0], P[-1]
    L = np.hypot(*(b - a))
    d = [np.hypot(*(p - a)) if L < 1 else abs(cross2((b - a) / L, p - a)) for p in P]
    i = int(np.argmax(d))
    if d[i] < tol:
        return [a, b]
    return simplify(P[:i + 1], tol)[:-1] + simplify(P[i:], tol)


def ears(P):
    """an outline into triangles, anticlockwise"""
    P = [tuple(p) for p in P]
    if P[0] == P[-1]:
        P = P[:-1]
    area = sum(P[i - 1][0] * P[i][1] - P[i][0] * P[i - 1][1] for i in range(len(P)))
    if area < 0:
        P.reverse()
    cr = lambda a, b, c: (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
    out = []
    while len(P) > 2:
        for i in range(len(P)):
            a, b, c = P[i - 1], P[i], P[(i + 1) % len(P)]
            if cr(a, b, c) > 0 and not any(cr(a, b, q) >= 0 and cr(b, c, q) >= 0 and cr(c, a, q) >= 0 for q in P if q not in (a, b, c)):
                out.append((a, b, c))
                del P[i]
                break
        else:
            break
    return out


def landmarks(B):
    grey, stone = bd8(96, 106, 110), bd8(200, 186, 156)
    # the Harbour Bridge: a 503 m arch 134 m high, its deck 59 m up, four stone pylons
    c = np.array(xy(-33.8523, 151.2106))
    u = np.array((.349, .937))
    n = np.array((-u[1], u[0]))
    w = Local(c, 0, 3)
    P = lambda s, o, z: (*(c + u * s + n * o), z)
    arch = lambda s, a, b: a + (b - a) * (1 - (s / 251.5) ** 2)
    K = 12
    for side in (-15, 15):
        for i in range(K):
            s0, s1 = -251.5 + 503 * i / K, -251.5 + 503 * (i + 1) / K
            lo0, lo1, hi0, hi1 = arch(s0, 8, 116), arch(s1, 8, 116), arch(s0, 65, 134), arch(s1, 65, 134)
            w.w.quad(w.p(P(s0, side, lo0)), w.p(P(s1, side, lo1)), w.p(P(s1, side, hi1)), w.p(P(s0, side, hi0)), slot=STEEL, uv=(0, 63, 63, 0), colour=KEY, both=True)
            f = bytearray(w.w.f[-1])
            f[8], f[10] = KEY, 2 | 4 | 16                       # (see-through: W_FACES b4)
            w.w.f[-1] = bytes(f)
    for i in range(0, 8):                                       # the deck, and its edges
        s0, s1 = -580 + 145 * i, -435 + 145 * i
        w.quad(P(s0, 24, 59), P(s0, -24, 59), P(s1, -24, 59), P(s1, 24, 59), colour=bd8(80, 80, 84))
        for o, d in ((-24, 1), (24, -1)):
            a, b = (s0, s1) if d > 0 else (s1, s0)
            w.quad(P(a, o, 52), P(b, o, 52), P(b, o, 60), P(a, o, 60), colour=grey, both=True)
        w.quad(P(s0, -24, 52), P(s0, 24, 52), P(s1, 24, 52), P(s1, -24, 52), colour=bd8(50, 54, 60))
    for s in (-268, 268):
        for o in (-31, 31):
            w.box([P(s + x, o + y, 0)[:2] for x, y in ((-9, 7), (-9, -7), (9, -7), (9, 7))], -2, 89, stone, stone)
    for i in range(1, K):                                       # the hangers
        s = -251.5 + 503 * i / K
        lo = arch(s, 8, 116)
        if lo > 62:
            for o in (-15, 15):
                w.quad(P(s - 1, o, 59), P(s + 1, o, 59), P(s + 1, o, lo), P(s - 1, o, lo), colour=grey, both=True)
    B.add(w.w, w.at, w.z, 24000, 3)
    # the Opera House: a podium and three rows of shells
    c = np.array(xy(-33.8571, 151.2152))
    u = np.array((.17, .985))
    n = np.array((-u[1], u[0]))
    w = Local(c, 0, 3)
    w.box([P(s, o, 0)[:2] for s, o in ((-90, 58), (-90, -58), (92, -48), (92, 48))], -2, 13, bd8(176, 150, 124), bd8(190, 160, 130))
    white, cream, dark = 0xFF, bd8(236, 232, 214), bd8(70, 96, 120)
    for o, k, rows in ((-24, 1.0, ((-52, 34, 1), (-18, 46, 1), (18, 58, 1), (52, 40, 1), (-66, 26, -1))), (24, .86, ((-52, 32, 1), (-20, 44, 1), (14, 54, 1), (46, 38, 1), (-66, 24, -1))),
                       (-52, .35, ((-66, 26, 1), (-78, 22, -1)))):
        for s, h, d in rows:
            H = h * (1 if k > .5 else .6)
            W, L = 22 * k + 2, (h * .95) * (1 if k > .5 else .6)
            tip, back = P(s + d * L * .55, o, 13 + H), P(s - d * L * .55, o, 13)
            l, r = P(s + d * L * .25, o + W, 13), P(s + d * L * .25, o - W, 13)
            ml, mr = P(s - d * L * .05, o + W * .62, 13 + H * .62), P(s - d * L * .05, o - W * .62, 13 + H * .62)
            for a, b, e, col in ((back, l, ml, cream), (l, tip, ml, white), (ml, tip, back, white), (r, back, mr, cream), (tip, r, mr, white), (back, tip, mr, white), (l, r, tip, dark)):
                w.quad(a, b, e, None, colour=col, both=True)
    B.add(w.w, w.at, w.z, 12000, 3)
    # Sydney Tower
    c = xy(-33.8704, 151.2089)
    g = B.ground(c)
    w = Local(c, g, 3)
    gold = bd8(210, 170, 70)
    w.box(ring(c, 25, 4, .4), g - 1, g + 60, bd8(150, 150, 150), slot=GLASS)
    w.box(ring(c, 4.5, 6), g + 60, g + 250, 0, bd8(190, 186, 176), top=False)
    for z0, z1, r0, r1, col in ((235, 252, 6, 16, gold), (252, 268, 16, 16, gold), (268, 276, 16, 9, bd8(230, 200, 110))):
        A, C = ring(c, r0, 10), ring(c, r1, 10)
        for i in range(10):
            j = (i + 1) % 10
            w.quad((*A[i], g + z0), (*A[j], g + z0), (*C[j], g + z1), (*C[i], g + z1), colour=col)
    w.box(ring(c, 1.4, 4), g + 276, g + 309, 255, bd8(230, 230, 230))
    B.add(w.w, w.at, w.z, 22000, 3)
    # Anzac Bridge: two A-frames, stays, a deck
    c = np.array(xy(-33.8690, 151.1857))
    u = np.array((.965, -.262))
    n = np.array((-u[1], u[0]))
    w = Local(c, 0, 3)
    for i in range(6):
        s0, s1 = -400 + i * 133.4, -400 + (i + 1) * 133.4
        w.quad(P(s0, 16, 30), P(s0, -16, 30), P(s1, -16, 30), P(s1, 16, 30), colour=bd8(90, 90, 94))
        w.quad(P(s0, -16, 26), P(s1, -16, 26), P(s1, -16, 31), P(s0, -16, 31), colour=stone, both=True)
        w.quad(P(s0, 16, 26), P(s1, 16, 26), P(s1, 16, 31), P(s0, 16, 31), colour=stone, both=True)
    for s in (-172, 172):
        for o in (-1, 1):
            w.quad(P(s, o * 19, 0), P(s, o * 13, 0), P(s, o * 1, 120), P(s, o * 3, 120), colour=stone, both=True)
            w.quad(P(s - 4, o * 18, 0), P(s + 4, o * 18, 0), P(s + 3, o * 2, 120), P(s - 3, o * 2, 120), colour=stone, both=True)
        for k in range(1, 6):
            for d in (-1, 1):
                w.quad(P(s + d * k * 30, 0, 30), P(s + d * (k * 30 + 1.6), 0, 30), P(s, 0, 70 + k * 9.6), None, colour=bd8(210, 210, 206), both=True)
    B.add(w.w, w.at, w.z, 14000, 3)
    # chimneys, cooling towers, lighthouses
    n = 0
    for e in load("marks.json"):
        t = e["tags"]
        k = t.get("man_made")
        if k not in ("chimney", "cooling_tower", "lighthouse"):
            continue
        b = e.get("bounds")
        la, lo = (e["lat"], e["lon"]) if "lat" in e else ((b["minlat"] + b["maxlat"]) / 2, (b["minlon"] + b["maxlon"]) / 2)
        c = xy(la, lo)
        if not (0 < c[0] < NX * CELL and 0 < c[1] < NY * CELL):
            continue
        g, h = B.ground(c), tall(t)
        if k == "chimney" and abs(la + 33.0625) < .004 and abs(lo - 151.5215) < .004:
            h = 200                                             # (Eraring's two)
        if k == "chimney" and h < 60:
            continue
        w = Local(c, g, 2)
        if k == "chimney":
            r = h / 26
            A, C = ring(c, r, 8), ring(c, r * .62, 8)
            for z0, z1, col in ((0, .8, bd8(190, 186, 180)), (.8, 1, bd8(200, 70, 50))):
                for i in range(8):
                    j = (i + 1) % 8
                    m = lambda q, f: tuple(A[q][x] + (C[q][x] - A[q][x]) * f for x in (0, 1))
                    w.quad((*m(i, z0), g + h * z0 - 1), (*m(j, z0), g + h * z0 - 1), (*m(j, z1), g + h * z1), (*m(i, z1), g + h * z1), colour=col)
            far = 26000
        elif k == "cooling_tower":
            R, col = 48, bd8(196, 194, 188)
            rs = ((0, 1), (.35, .78), (.75, .62), (1, .68))
            for (z0, r0), (z1, r1) in zip(rs, rs[1:]):
                A, C = ring(c, R * r0, 12), ring(c, R * r1, 12)
                for i in range(12):
                    j = (i + 1) % 12
                    w.quad((*A[i], g + 132 * z0), (*A[j], g + 132 * z0), (*C[j], g + 132 * z1), (*C[i], g + 132 * z1), colour=col, both=z1 == 1)
            far = 26000
        else:
            h = 19
            w.box(ring(c, 3, 6), g - 2, g + h, 255, 255)
            w.box(ring(c, 2, 6), g + h, g + h + 4, bd8(200, 60, 50), bd8(60, 80, 100))
            far = 6000
        B.add(w.w, w.at, w.z, far, 2)
        n += 1
    return n


# ---------------------------------------------------------------- the file
def pack(b):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    return c.compress(bytes(b)) + c.flush()


def tiles(z, k):
    """-> for each level: (w, h, [packed tile or b''])"""
    zi = np.rint(z * 8).astype(np.int32)
    out = []
    H, K = zi, k
    for l in range(LEVELS):
        w, h = (TX + (1 << l) - 1) >> l, (TY + (1 << l) - 1) >> l
        A = np.zeros((h * 32, w * 32), np.int16)
        a = H[:h * 32, :w * 32]
        A[:a.shape[0], :a.shape[1]] = a
        C = np.zeros((h * 128, w * 128), np.uint8)
        c = K[:h * 128, :w * 128]
        C[:c.shape[0], :c.shape[1]] = c
        N = (C[:, 0::2] | C[:, 1::2] << 4).astype(np.uint8)
        L = []
        for ty in range(h):
            for tx in range(w):
                hb, kb = A[ty * 32:ty * 32 + 32, tx * 32:tx * 32 + 32], N[ty * 128:ty * 128 + 128, tx * 64:tx * 64 + 64]
                L.append(b"" if not hb.any() and not kb.any() else pack(hb.astype("<i2").tobytes() + kb.tobytes()))
        out.append((w, h, L))
        print("level", l, w, "x", h, sum(1 for q in L if q), "tiles", sum(map(len, L)), "bytes, longest", max(map(len, L)), flush=True)
        H = H[::2, ::2]
        # each coarser texel is one of the four, by chance (a mix stays a mix)
        E = K[:K.shape[0] // 2 * 2, :K.shape[1] // 2 * 2]
        r = rng.integers(0, 4, (E.shape[0] // 2, E.shape[1] // 2))
        K = np.choose(r, (E[::2, ::2], E[1::2, ::2], E[::2, 1::2], E[1::2, 1::2])).astype(np.uint8)
    return out


def write(dirs):
    """dirs: lists of packed chunks. The file: 'UBWORLD1', then each list's place (4) and row length (2, 0), 8 bytes
    each; then the lists: place (4) length (2) 0 0 a chunk; then the chunks"""
    at = 256
    heads = []
    for w, L in dirs:
        heads.append((at, w))
        at += 8 * len(L)
    idx, body, seen = b"", bytearray(), {}
    for w, L in dirs:
        for c in L:
            if c and c not in seen:
                seen[c] = at + len(body)
                body += c
            assert len(c) < 65536
            idx += struct.pack("<IHH", seen[c] if c else 0, len(c), 0)
    head = b"UBWORLD1" + b"".join(struct.pack("<IHH", a, w, 0) for a, w in heads)
    return head.ljust(256, b"\0") + idx + bytes(body)


def main():
    os.makedirs(OUT, exist_ok=True)
    z, _ = heights()
    print("heights", z.shape, z.max(), flush=True)
    k, sea = cover(z)
    s = sea[::4, ::4]                                           # the sea is level, the coast not under it
    zz = z[:-1, :-1]
    zz[s] = 0
    np.maximum(z, 0, out=z)
    dry = ndi.binary_erosion(~s, border_value=1)
    zz[dry] = np.maximum(zz[dry], .5)
    fs = fields(z)
    x = [f for f in fs if f.icao]
    print(len(fs), "airfields", len(x), "with codes")
    # the city centres: where the tall buildings are
    im = np.zeros((NY, NX), np.float32)
    for e in load("tall.json"):
        h = tall(e["tags"])
        b = e.get("bounds")
        if h >= 20 and b:
            p = xy(b["minlat"], b["minlon"])
            i, j = int(p[0] / CELL), int(p[1] / CELL)
            if 0 <= i < NX and 0 <= j < NY:
                im[j, i] += h
    city = ndi.gaussian_filter(im, 2.5) > 1.6
    k[np.repeat(np.repeat(city, 4, 0), 4, 1) & (k == SUBURB)] = CITY
    for n, w in (("roads.json", 1), ("rail.json", 1)):
        if os.path.exists(GEO + "/" + n) and n != "rail.json":
            k = lines(k, load(n), w, ROAD)
            print("roads in")
    k = field_land(k, fs)
    np.savez_compressed(GEO + "/land.npz", z=z.astype(np.float32), k=k)

    def ground(p):                                              # as the card has it: two triangles a cell
        a, b = max(0, min(NX - 1.001, p[0] / CELL)), max(0, min(NY - 1.001, p[1] / CELL))
        i, j = int(a), int(b)
        fx, fy = a - i, b - j
        A, D = z[j, i], z[j + 1, i + 1]
        if fx >= fy:
            return A + (z[j, i + 1] - A) * fx + (D - z[j, i + 1]) * fy
        return A + (z[j + 1, i] - A) * fy + (D - z[j + 1, i]) * fx
    B = Blocks(ground)
    print(buildings(B), "buildings,", len(B.table), "blocks")
    airfields(B, fs)
    print("airfields:", len(B.table), "blocks")
    print(landmarks(B), "marks:", len(B.table), "blocks,", sum(map(len, B.data)), "bytes")
    T = tiles(z, k)
    tex = {**textures(), **flightplanes()}
    boot = [pack(palette()), pack(b"".join(B.table))] + [pack(tex[s].tobytes()) for s in sorted(tex)]
    d = write([(w, L) for w, h, L in T] + [(0, [])] * (7 - LEVELS) + [(0, [pack(b) for b in B.data]), (0, boot)])
    open(OUT + "/LAND.WLD", "wb").write(d)
    print("LAND.WLD", len(d))
    # what the program knows: the airfields to start from (their longest runway, each end)
    want = ["YPMQ", "YTRE", "YFST", "YSCO", "YSGT", "YWLM", "YMND", "YCNK", "YLMQ", "YWVA", "YSRI", "YSBK", "YSSY", "YSWS", "YSCN", "YCMH"]
    short = {"YPMQ": "PORT MACQUARIE", "YTRE": "TAREE", "YFST": "FORSTER", "YSCO": "SCONE", "YSGT": "SINGLETON", "YWLM": "WILLIAMTOWN RAAF", "YMND": "MAITLAND", "YCNK": "CESSNOCK",
             "YLMQ": "LAKE MACQUARIE", "YWVA": "WARNERVALE", "YSRI": "RICHMOND RAAF", "YSBK": "BANKSTOWN", "YSSY": "SYDNEY", "YSWS": "WESTERN SYDNEY", "YSCN": "CAMDEN", "YCMH": "CAMDEN HAVEN"}
    A = []
    by = {f.icao: f for f in fs}
    L = ["; made by tools/make_flightland.py", "FL_LEVELS equ %d" % LEVELS, "FL_CELL equ %d" % CELL, "FL_TX equ %d" % TX, "FL_TY equ %d" % TY, "FL_BLOCKS equ %d" % len(B.table), "FL_NFIELDS equ %d" % len(want)]
    L.append("; an airfield: x y of the threshold (4 each, m x 256), height (2, m x 16), heading (2, 65536 a turn, 0 east,")
    L.append(";   anticlockwise), length (2, m), its middle x y (2 each, units of 16 m), code (4), name (16, 0 at its end)")
    L.append("fl_fields:")
    for i, c in enumerate(want):
        f = by[c]
        a, b, t = max(f.runways, key=lambda r: np.hypot(*(r[1] - r[0])) + (3000 if r[2].get("surface", "") not in ("grass", "unpaved") else 0))
        u = (b - a) / np.hypot(*(b - a))
        p = a + u * 60
        h = round(math.atan2(u[1], u[0]) / (2 * math.pi) * 65536) & 65535
        mid = (a + b) / 2
        lo = lambda v: "%d,%d" % (int(v) & 65535, int(v) >> 16)
        L.append('  dw %s, %s, %d, %d, %d, %d, %d\n  db "%s", "%s"' % (lo(p[0] * 256), lo(p[1] * 256), round(f.z(p) * 16), h, np.hypot(*(b - a)), mid[0] / 16, mid[1] / 16, c, short[c]) + ", 0" * (17 - len(short[c])))
        A.append((c, p, u, runway_name(a, b, t.get("ref")), f.z(p)))
        print(c, short[c], runway_name(a, b, t.get("ref")), "%.0f m, %.1f m high" % (np.hypot(*(b - a)), f.z(p)))
    open(HERE + "/asm/flight_data.inc", "w").write("\n".join(L) + "\n")


if __name__ == "__main__":
    main()
