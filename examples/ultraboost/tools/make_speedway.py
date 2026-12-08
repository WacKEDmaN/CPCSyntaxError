"""SPEEDWAY's data: each track's (asm/speedway_indy.inc, asm/speedway_daytona.inc: the track and
the models) and the title's logo (asm/swart_stream.bin: sent by asm/swart.asm, SWART.BIN).

Two tracks: the Indianapolis Motor Speedway oval (IndyCars) and Daytona International Speedway's
tri-oval (NASCAR stock cars), each its real centreline (indy_oval.json, daytona_oval.json:
OpenStreetMap, (c) OpenStreetMap contributors, ODbL; Daytona's turned so its long axis runs north
to south, the tri-oval to the west, as Indianapolis's), resampled to 256 points a lap, point 0 on the start/finish
line. World units are eighths of a metre, x east, y north, z up; the cars go round anticlockwise.
Per point: x y (2 each), heading (2: 65536 a turn), the outward normal nx ny (1 each, x127), the
banked outer edge's height (units), the radius (metres / 8, 255 = straight), stands outside (0/1)
and the rivals' speed there (see speedway.asm).

The models (x forward, y left, z up, faces anticlockwise seen from outside, -128..127):
an open-wheel single-seater body in 8 liveries (models 0-7), its four wheels (8, textured),
the Pagoda (9) and the scoring pylon (10).

Usage: python -I make_speedway.py   (from cpc/tools)
"""
import json, math, os

HERE = os.path.dirname(os.path.abspath(__file__))
N = 256
U = 8.0                                   # world units a metre


def bd8(g, r, b):                         # V9990 BD8: G3 R3 B2
    return (g & 7) << 5 | (r & 7) << 2 | (b & 3)


# ---------------------------------------------------------------- the track
TREE_CMDS = []                            # Bathurst's trees as card commands (make_swlogo sends them)

TRACKS = {
    # bank_m: the turns' outer edge over the 16 m road (Indy 9 degrees, Daytona 31); tri: the
    # tri-oval's (18 degrees) as a share of it; car: the models; the Pagoda / tower and the pylon's
    # places (world units)
    "indy": dict(json="indy_oval.json", name="Indianapolis", bank_m=2.9, turn_r=700, tri_r=0, car="indy",
                 pag=(-2180, -2100), pyl=(-2260, -1650)),
    "daytona": dict(json="daytona_oval.json", name="Daytona", bank_m=9.6, turn_r=450, tri_r=1500, car="stock",
                    pag=None, pyl=None),
    # Bathurst: a road course (turns both ways, up and down the mountain: its heights), V8 Supercars
    "bathurst": dict(json="bathurst.json", name="Bathurst", bank_m=0, turn_r=0, tri_r=0, car="supercar",
                     pag=None, pyl=None, road=True, laps5=161, vtop=80.5),
}


def track(cfg):
    d = json.load(open(os.path.join(HERE, cfg["json"])))
    p = [tuple(q) for q in d["points"]]
    for _ in range(3):                    # Chaikin: the corners of the OSM line rounded off
        q = []
        for i in range(len(p)):
            a, b = p[i], p[(i + 1) % len(p)]
            q += [(0.75 * a[0] + 0.25 * b[0], 0.75 * a[1] + 0.25 * b[1]), (0.25 * a[0] + 0.75 * b[0], 0.25 * a[1] + 0.75 * b[1])]
        p = q
    # start at the start/finish line
    sf = d["start_finish"]
    orig = [tuple(q) for q in d["points"]]
    k0 = min(range(len(p)), key=lambda i: math.dist(p[i], sf))
    p = p[k0:] + p[:k0]
    seg = [math.dist(p[i], p[(i + 1) % len(p)]) for i in range(len(p))]
    L = sum(seg)
    if cfg.get("road"):
        # a road course: the points closer together the tighter the bend (a hairpin had 3 or 4 at
        # 24 m apart: a stop sign), and twice as close along the pit straight (its boxes). The
        # game moves a car on by each point's length (trk_step)
        F = 2.0
        fine = []
        acc, j = 0.0, 0
        for k in range(int(L / F)):
            t = k * F
            while acc + seg[j] < t:
                acc += seg[j]; j += 1
            f = (t - acc) / seg[j]
            a, b = p[j], p[(j + 1) % len(p)]
            fine.append((a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f))
        M = len(fine)
        hd = [math.atan2(fine[(i + 3) % M][1] - fine[(i - 3) % M][1], fine[(i + 3) % M][0] - fine[(i - 3) % M][0]) for i in range(M)]
        kap = [abs((hd[(i + 3) % M] - hd[(i - 3) % M] + math.pi) % (2 * math.pi) - math.pi) / (6 * F) for i in range(M)]
        w = [1 + 110 * k for k in kap]
        for _ in range(3):                # (gently: no sudden change of spacing)
            w = [sum(w[(i + j) % M] for j in range(-8, 9)) / 17 for i in range(M)]
        for i in range(M):
            if min(i, M - i) * F < 230:   # the pit straight, either side of the line
                w[i] *= 2.2
        cw = [0.0]
        for x in w:
            cw.append(cw[-1] + x)
        out, j = [], 0
        for k in range(N):
            t = k * cw[-1] / N
            while cw[j + 1] < t:
                j += 1
            f = (t - cw[j]) / (cw[j + 1] - cw[j])
            a, b = fine[j], fine[(j + 1) % M]
            out.append((a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f))
        acc = 0.0
    else:
        out = None
    for k in range(N if out is None else 0):   # N points equally spaced along it
        if k == 0:
            out, acc, j = [], 0.0, 0
        t = k * L / N
        while acc + seg[j] < t:
            acc += seg[j]; j += 1
        f = (t - acc) / seg[j]
        a, b = p[j], p[(j + 1) % len(p)]
        out.append((a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f))
    if "elev_m" in d:                     # the heights: by each point's nearest OSM point's place on the lap
        cum = [0.0]
        for i in range(len(orig)):
            cum.append(cum[-1] + math.dist(orig[i], orig[(i + 1) % len(orig)]))
        el = d["elev_m"]
        z = []
        for q in out:
            j = min(range(len(orig)), key=lambda i: math.dist(orig[i], q))
            t = cum[j] / cum[-1] * len(el)
            a = int(t) % len(el)
            z.append(el[a] + (el[(a + 1) % len(el)] - el[a]) * (t - int(t)))
        for _ in range(2):
            z = [(z[(i - 1) % N] + 2 * z[i] + z[(i + 1) % N]) / 4 for i in range(N)]
        lo = min(z)
        d["z"] = [v - lo for v in z]
    cfg["z"] = d.get("z", [0.0] * N)
    return out, L


def build_track(cfg):
    pts, L = track(cfg)
    sl = [math.dist(pts[i], pts[(i + 1) % N]) for i in range(N)]      # each point to the next (m)
    cfg["sl"] = sl
    head = []
    for i in range(N):
        a, b = pts[(i - 1) % N], pts[(i + 1) % N]
        head.append(math.atan2(b[1] - a[1], b[0] - a[0]))
    rad = []
    for i in range(N):
        dh = (head[(i + 1) % N] - head[(i - 1) % N] + math.pi) % (2 * math.pi) - math.pi
        k = dh / (sl[(i - 1) % N] + sl[i])
        rad.append(1 / k if abs(k) > 1e-6 else 1e9)
    # smooth the radius a little, then the turns: banked (the tri-oval: a little)
    turn = [1.0 if 0 < r < cfg["turn_r"] else 0.0 for r in rad]
    tb = [1.0 if 0 < r < cfg["turn_r"] else (0.54 if 0 < r < cfg["tri_r"] else 0.0) for r in rad]
    # eased in and out over 150-250 m (three passes of a 17-point average): a sudden change made
    # hills and valleys at each turn's entry and exit (and the tri-oval's radius flickers about
    # the limits)
    bank = tb
    for _ in range(3):
        bank = [sum(bank[(i + j) % N] for j in range(-8, 9)) / 17 for i in range(N)]
    top = max(bank) or 1
    bank = [b / top for b in bank]        # (the turns' middles still banked all the way)
    # which part of the lap each point is in (for the stands): by heading
    stands = []
    for i in range(N):
        hd = math.degrees(head[i]) % 360
        x, y = pts[i]
        if cfg["car"] == "indy":
            main = x < -250 and turn[i] == 0 and hd > 225 and hd < 315     # the main straight (going south)
            back = x > 250 and turn[i] == 0                                 # the backstretch
            t2 = turn[i] and x > 0 and y < 0                                # turn 2
            stands.append((0 if (back or t2) else 1) | (2 if main else 0))   # b1: the pit lane inside
        elif cfg.get("road"):             # the pit straight (the straight run through the line)
            stands.append(0)
            continue
        else:                             # Daytona: the stands along the tri-oval's front stretch
            main = x < -200                    # (the tri-oval's apex is a turn: the pits go on by)
            stands.append((1 if x < -100 else 0) | (2 if main else 0))
    if cfg.get("road"):
        straight = lambda i: abs(rad[i]) > 250
        a = 0
        while straight((a - 1) % N) and a > -N:
            a -= 1
        b = 0
        while straight((b + 1) % N) and b < N:
            b += 1
        for i in range(a, b + 1):
            stands[i % N] = 3
    return pts, head, rad, bank, stands, L


# ---------------------------------------------------------------- models
class Model:
    def __init__(self):
        self.v, self.f = [], []

    def vert(self, x, y, z):
        q = (int(round(x)), int(round(y)), int(round(z)))
        for c in q:
            assert -128 <= c <= 127, q
        self.v.append(q)
        return len(self.v) - 1

    def face(self, idx, col, centre):
        """a face (3 or 4 vertex numbers), turned to face away from centre (the part's middle)"""
        P = [self.v[i] for i in idx]
        u = [P[1][k] - P[0][k] for k in range(3)]
        w = [P[2][k] - P[0][k] for k in range(3)]
        n = (u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0])
        m = [sum(p[k] for p in P) / len(P) - centre[k] for k in range(3)]
        if n[0] * m[0] + n[1] * m[1] + n[2] * m[2] < 0:
            idx = idx[::-1]
        self.f.append((list(idx), col))

    def box(self, x0, x1, y0, y1, z0, z1, cols, skip=("bottom",)):
        """cols: dict side -> colour (top bottom front back left right); a missing side: none"""
        i = [self.vert(x, y, z) for z in (z0, z1) for y in (y0, y1) for x in (x0, x1)]
        c = ((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2)
        # i: index = z*4 + y*2 + x
        sides = {"bottom": (0, 1, 3, 2), "top": (4, 5, 7, 6), "back": (0, 2, 6, 4), "front": (1, 3, 7, 5),
                 "right": (0, 1, 5, 4), "left": (2, 3, 7, 6)}
        for s, q in sides.items():
            if s in skip or s not in cols:
                continue
            self.face([i[k] for k in q], cols[s], c)
        return i

    def loft(self, secs, cols):
        """secs: cross-sections, each (x, [(y, z) x 4] round the section: bottom-left, top-left,
        top-right, bottom-right seen from behind); cols: per gap (top, left, right) colours and
        the end caps (front, back)"""
        ids = [[self.vert(x, y, z) for (y, z) in ring] for x, ring in secs]
        cx = sum(x for x, _ in secs) / len(secs)
        for k in range(len(secs) - 1):
            a, b = ids[k], ids[k + 1]
            ct, cl, cr = cols["gaps"][k]
            c = ((secs[k][0] + secs[k + 1][0]) / 2, 0, 12)
            self.face([a[1], a[2], b[2], b[1]], ct, c)          # top
            self.face([a[0], a[1], b[1], b[0]], cl, c)          # left (y +)
            self.face([a[2], a[3], b[3], b[2]], cr, c)          # right (y -)
        self.face(ids[0], cols["front"], (secs[0][0] - 50, 0, 12))
        self.face(ids[-1], cols["back"], (secs[-1][0] + 50, 0, 12))
        return ids

    def stream(self, mid, shade=1):
        b = [0xB0, mid, len(self.v), 0]                         # MODEL_DEF id nv ne=0
        for x, y, z in self.v:
            b += [x & 255, y & 255, z & 255]
        assert len(self.v) <= 64 and len(self.f) <= 64, (len(self.v), len(self.f))
        b2 = [0xB2, mid, len(self.f), shade]                    # MODEL_FACES id nf shade
        for idx, col in self.f:
            q = idx + [255] * (4 - len(idx))
            b2 += q + [col, 0]
        return b, b2


def car(liv):
    """an open-wheel single-seater: 1 unit = 2.2 cm (5.2 m long, 1.95 m wide)"""
    body, side, wing, dark = liv
    m = Model()
    # the tub: nose tip, cockpit front, cockpit back (airbox), tail. Rings: (y, z) bottom-left,
    # top-left, top-right, bottom-right (left = +y)
    m.loft([(116, [(5, 6), (4, 14), (-4, 14), (-5, 6)]),
            (40, [(15, 4), (13, 28), (-13, 28), (-15, 4)]),
            (-14, [(15, 4), (9, 50), (-9, 50), (-15, 4)]),
            (-96, [(9, 6), (7, 24), (-7, 24), (-9, 6)])],
           {"gaps": [(body, body, body), (dark, body, body), (body, side, side)], "front": body, "back": side})
    # the aeroscreen: a dark shield round the cockpit's front
    m.box(4, 12, -13, 13, 28, 42, {"front": dark, "top": dark, "left": dark, "right": dark})
    # sidepods, the intakes dark
    for s in (1, -1):
        y0, y1 = sorted((s * 15, s * 40))
        m.box(-52, 14, y0, y1, 4, 24, {"top": side, "front": dark, "back": side, ("left" if s > 0 else "right"): side})
    m.box(98, 124, -44, 44, 1, 6, {"top": wing, "front": wing, "back": wing, "left": wing, "right": wing})   # front wing
    m.box(-122, -104, -38, 38, 34, 46, {"top": wing, "back": body, "front": wing, "left": dark, "right": dark})  # rear wing
    return m


def stockcar(liv):
    """a NASCAR stock car: 1 unit = 2.2 cm (5.1 m long, 1.95 m wide, 1.3 m high)"""
    body, side, roof, dark = liv
    glass = bd8(1, 1, 2)
    m = Model()
    # bumper, the hood's front, the windscreen's foot, the roof (front, back), the rear window's
    # foot, the trunk's end
    m.loft([(116, [(40, 4), (40, 18), (-40, 18), (-40, 4)]),
            (94, [(44, 4), (43, 26), (-43, 26), (-44, 4)]),
            (34, [(44, 4), (42, 31), (-42, 31), (-44, 4)]),
            (4, [(44, 4), (35, 57), (-35, 57), (-44, 4)]),
            (-46, [(44, 4), (35, 57), (-35, 57), (-44, 4)]),
            (-80, [(44, 4), (42, 33), (-42, 33), (-44, 4)]),
            (-114, [(43, 4), (42, 31), (-42, 31), (-43, 4)])],
           {"gaps": [(body, body, body), (body, side, side), (glass, body, body), (roof, glass, glass),
                     (glass, body, body), (body, side, side)], "front": dark, "back": body})
    m.box(-120, -110, -40, 40, 31, 39, {"top": roof, "back": dark, "front": roof, "left": dark, "right": dark})   # spoiler
    return m


def supercar(liv):
    """a V8 Supercar (a four-door sedan, lower than a stock car, a wing on the boot): 1 unit = 2.2 cm
    (4.9 m long, 1.95 m wide, 1.25 m high)"""
    body, side, roof, dark = liv
    glass = bd8(1, 1, 2)
    m = Model()
    m.loft([(110, [(38, 5), (38, 17), (-38, 17), (-38, 5)]),
            (88, [(44, 4), (43, 24), (-43, 24), (-44, 4)]),
            (30, [(44, 4), (42, 29), (-42, 29), (-44, 4)]),
            (0, [(44, 4), (34, 55), (-34, 55), (-44, 4)]),
            (-42, [(44, 4), (34, 55), (-34, 55), (-44, 4)]),
            (-76, [(44, 4), (42, 32), (-42, 32), (-44, 4)]),
            (-108, [(42, 6), (41, 31), (-41, 31), (-42, 6)])],
           {"gaps": [(body, body, body), (body, side, side), (glass, body, body), (roof, glass, glass),
                     (glass, side, side), (body, side, side)], "front": dark, "back": dark})
    for y in (-26, 22):                   # the wing's stands
        m.box(-104, -98, y, y + 4, 31, 42, {"front": dark, "back": dark, "left": dark, "right": dark})
    m.box(-114, -96, -42, 42, 42, 46, {"top": roof, "back": dark, "front": roof, "left": dark, "right": dark})   # the wing
    return m


def tower():
    """Daytona's tower: a tall block of dark glass on a white base, a white roof. 1 unit = 0.4 m"""
    m = Model()
    white, glass, roof = bd8(6, 6, 3), bd8(1, 1, 2), bd8(7, 7, 3)
    m.box(-30, 30, -18, 18, 0, 14, {"top": white, "front": white, "back": white, "left": white, "right": white})
    m.box(-26, 26, -15, 15, 14, 96, {"front": glass, "back": glass, "left": glass, "right": glass})
    m.box(-30, 30, -18, 18, 96, 102, {"top": roof, "front": roof, "back": roof, "left": roof, "right": roof})
    return m


def wheels():
    """the four wheels (textured: the outer side a wheel, the rest tyre)"""
    m = Model()
    uv = []
    for (xc, r, y0, y1) in ((76, 14, 30, 45), (76, 14, -45, -30), (-64, 15, 26, 44), (-64, 15, -44, -26)):
        n0 = len(m.f)
        m.box(xc - r, xc + r, y0, y1, 0, 2 * r, {"top": 0, "front": 0, "back": 0, "left": 0, "right": 0})
        for k in range(n0, len(m.f)):
            idx, col = m.f[k]
            P = [m.v[i] for i in idx]
            ys = [p[1] for p in P]
            outer = max(abs(y) for y in ys) == min(abs(y) for y in ys) and min(abs(y) for y in ys) > 40
            if outer:                     # the outer side: the whole texture
                # corners: map by x and z within the box
                uvq = []
                for p in P:
                    uvq += [0 if p[0] < xc else 31, 31 if p[2] == 0 else 0]
                uv.append(uvq)
            else:
                uv.append([0, 0, 1, 0, 1, 1, 0, 1])          # a dark corner of it
            m.f[k] = (idx, bd8(0, 0, 0))
    return m, uv


def pagoda():
    """the Pagoda: three glass storeys under white roofs. 1 unit = 0.4 m"""
    m = Model()
    white, glass, roof = bd8(6, 6, 3), bd8(2, 2, 2), bd8(7, 7, 3)
    m.box(-26, 26, -26, 26, 0, 36, {"top": white, "front": glass, "back": glass, "left": glass, "right": glass})
    m.box(-32, 32, -32, 32, 36, 41, {"top": roof, "front": roof, "back": roof, "left": roof, "right": roof})
    m.box(-20, 20, -20, 20, 41, 74, {"front": glass, "back": glass, "left": glass, "right": glass})
    m.box(-26, 26, -26, 26, 74, 79, {"top": roof, "front": roof, "back": roof, "left": roof, "right": roof})
    m.box(-14, 14, -14, 14, 79, 104, {"front": glass, "back": glass, "left": glass, "right": glass})
    m.box(-19, 19, -19, 19, 104, 109, {"top": roof, "front": roof, "back": roof, "left": roof, "right": roof})
    return m


def puff(col, r):
    """smoke or a spark: an octahedron of radius r"""
    m = Model()
    ids = [m.vert(r, 0, 0), m.vert(-r, 0, 0), m.vert(0, r, 0), m.vert(0, -r, 0), m.vert(0, 0, r), m.vert(0, 0, -r)]
    X, x, Y, y, Z, z = ids
    for a, b, c in ((X, Y, Z), (Y, x, Z), (x, y, Z), (y, X, Z), (Y, X, z), (x, Y, z), (y, x, z), (X, y, z)):
        m.face([a, b, c], col, (0, 0, 0))
    return m


def pylon():
    """the scoring pylon: a tall dark tower, its rows lit. 1 unit = 0.4 m"""
    m = Model()
    m.box(-8, 8, -16, 16, 0, 118, {"top": bd8(1, 1, 1), "front": bd8(1, 1, 1), "back": bd8(1, 1, 1), "left": bd8(2, 2, 1), "right": bd8(2, 2, 1)})
    m.box(-9, 9, -17, 17, 118, 124, {"top": bd8(6, 6, 3), "front": bd8(6, 6, 3), "back": bd8(6, 6, 3), "left": bd8(6, 6, 3), "right": bd8(6, 6, 3)})
    return m


LIVERIES = [                               # body, sidepods, wings, dark
    (bd8(7, 7, 0), bd8(1, 1, 0), bd8(7, 7, 0), bd8(0, 0, 0)),      # yellow and black (the player)
    (bd8(0, 6, 0), bd8(7, 7, 3), bd8(0, 6, 0), bd8(0, 0, 0)),      # red and white
    (bd8(1, 0, 3), bd8(7, 7, 3), bd8(1, 0, 3), bd8(0, 0, 1)),      # blue and white
    (bd8(6, 0, 0), bd8(1, 1, 1), bd8(6, 0, 0), bd8(0, 0, 0)),      # green and black
    (bd8(3, 7, 0), bd8(3, 7, 0), bd8(1, 1, 1), bd8(0, 0, 0)),      # orange
    (bd8(7, 7, 3), bd8(0, 4, 3), bd8(0, 4, 3), bd8(0, 0, 1)),      # white and purple
    (bd8(1, 1, 1), bd8(0, 7, 0), bd8(0, 7, 0), bd8(0, 0, 0)),      # black and red
    (bd8(5, 0, 3), bd8(7, 7, 3), bd8(5, 0, 3), bd8(0, 0, 1)),      # teal and white
]


def db(lines, label, vals, per=16):
    lines.append(label + ":")
    for i in range(0, len(vals), per):
        lines.append("        db " + ",".join("&%02X" % (v & 255) for v in vals[i:i + per]))


def dw(lines, label, vals, per=8):
    lines.append(label + ":")
    for i in range(0, len(vals), per):
        lines.append("        dw " + ",".join("&%04X" % (v & 0xFFFF) for v in vals[i:i + per]))


def scenery_at(pts, head, k_in, k_back):
    """a place k_in metres inside the line and k_back behind it (world units)"""
    x, y = pts[0]
    h = head[0]
    inx, iny = -math.sin(h), math.cos(h)          # inwards: left of the way
    fx, fy = math.cos(h), math.sin(h)
    return round((x + inx * k_in - fx * k_back) * U), round((y + iny * k_in - fy * k_back) * U)


def make_track(key):
    cfg = TRACKS[key]
    pts, head, rad, bank, stands, L = build_track(cfg)
    lines = [";; speedway_%s.inc - GENERATED by tools/make_speedway.py (do not edit)" % key,
             ";; %s's centreline from OpenStreetMap" % cfg["name"],
             ";; ((c) OpenStreetMap contributors, ODbL): %d points, %.0f m a lap." % (N, L),
             "LAP_M equ %d" % round(L)]
    pag = cfg["pag"] or scenery_at(pts, head, 85, 15)
    pyl = cfg["pyl"] or scenery_at(pts, head, 72, 70)
    # the pit lane: the run of points with b1 that holds point 0 (the line): where it starts, how
    # long, and the first car's box (the others 2 points apart, the player's the last)
    a = 0
    while stands[(a - 1) % N] & 2:
        a -= 1
    ln = 0
    while stands[(a + ln) % N] & 2 and ln < N:
        ln += 1
    assert ln >= 14, ln
    gap = 2 if ln >= 30 else 1            # the boxes 2 points apart, or on a short straight 1
    box0 = max(3, (ln - 8 * gap) // 2)
    if cfg.get("road"):                   # b2: the pit wall (between the road and the lane), from
        for k in range(4, ln - 4):        # 4 points in to 4 before the lane's end (the way in, out)
            stands[(a + k) % N] |= 4
    lines += ["LAPS5 equ %d" % cfg.get("laps5", 200)]
    lines += ["PIT_IN equ %d" % (a % N), "PIT_LEN equ %d" % ln, "PIT_BOX0 equ %d" % box0, "PIT_GAP equ %d" % gap]
    print("%s: the pits from point %d, %d points (%.0f m), boxes from %d" % (key, a % N, ln, sum(cfg["sl"][(a + i) % N] for i in range(ln)), box0))
    # the CPC's map (mode 2, bytes 45-79: 280 dots across, rows 5-195): world units / 8 x MAP_M / 128
    # (at most 1/32), MAP_X and MAP_Y its middle (the graphics' units)
    xs = [x * U for x, _ in pts]
    ys = [y * U for _, y in pts]
    mm = min(32, int(268 * 1024 / (max(xs) - min(xs))), int(356 * 1024 / (max(ys) - min(ys))))
    lines += ["MAP_M equ %d" % mm, "MAP_X equ %d" % round(500 - (max(xs) + min(xs)) / 2 * mm / 1024),
              "MAP_Y equ %d" % round(194 - (max(ys) + min(ys)) / 2 * mm / 1024)]
    lines += ["PAG_Z equ %d" % round(cfg["z"][0] * U)]
    lines += ["PAG_X equ %d" % pag[0], "PAG_Y equ %d" % pag[1], "PYL_X equ %d" % pyl[0], "PYL_Y equ %d" % pyl[1]]
    dw(lines, "trk_x", [round(x * U) for x, _ in pts])
    dw(lines, "trk_y", [round(y * U) for _, y in pts])
    dw(lines, "trk_h", [round(h / (2 * math.pi) * 65536) & 0xFFFF for h in head])
    db(lines, "trk_nx", [round(math.sin(h) * 127) for h in head])        # outward: right of the way
    db(lines, "trk_ny", [round(-math.cos(h) * 127) for h in head])
    bm = cfg["bank_m"]
    db(lines, "trk_bank", [round(b * bm * U) for b in bank])            # the outer edge's height
    road = cfg.get("road")
    sl = cfg["sl"]
    if road:
        rad = [abs(r) for r in rad]       # (turns both ways: how tight, either way)
    db(lines, "trk_rad", [min(255, round(r / 8)) if r > 0 else 255 for r in rad])
    # the banking as an angle (256 a turn, + the right side up): the road rises bank units over its
    # 128 across (W_PATH's roll)
    db(lines, "trk_roll", [round(math.atan2(b * bm * U, 128) / (2 * math.pi) * 256) for b in bank])
    db(lines, "trk_stand", stands)
    # how tight each point is (4096 / the radius in 8 m units; 0 straight) and the racing line
    # (units / 4 from the middle: outside on the straights, inside through the turns)
    if not road:
        kr = [0 if r > 2000 or r <= 0 else 4096 / (r / 8) for r in rad]
        kk = [min(255, round(sum(kr[(i + j) % N] for j in range(-4, 5)) / 9)) for i in range(N)]
        db(lines, "trk_k", kk)
        sm = [sum(bank[(i + j) % N] for j in range(-5, 6)) / 11 for i in range(N)]
        db(lines, "trk_line", [round((36 - 80 * min(1.0, m * 1.4)) / 4) for m in sm])
    else:
        # a road course: tightness 2048 / the radius in metres (the game takes (v / 16)^2 x k / 256
        # against the grip: about 2.56 a m/s/s here); the line inside each turn (either way), from
        # the signed bend a little ahead; the rivals' speed at each point (their grip, then braking
        # for what comes)
        sgn = []
        for i in range(N):
            dh = (head[(i + 1) % N] - head[(i - 1) % N] + math.pi) % (2 * math.pi) - math.pi
            sgn.append(dh / (sl[(i - 1) % N] + sl[i]))  # 1/m, + a left turn
        ka = [sum(abs(sgn[(i + j) % N]) for j in (-1, 0, 1)) / 3 for i in range(N)]
        kk = [min(255, round(2048 * c)) if c > 1 / 1500 else 0 for c in ka]
        db(lines, "trk_k", kk)
        ls = [sum(sgn[(i + j) % N] for j in range(-2, 7)) / 9 for i in range(N)]
        # (at most 6 m from the middle: the car's outer side on the kerb, not the grass)
        db(lines, "trk_line", [max(-12, min(12, round(-c * 2800 / 4))) for c in ls])
        # the kerbs (b0 the left edge, b1 the right): on the inside through each turn (the apex),
        # on the outside from the apex to 35 m past the turn's end (the exit)
        kerb = [0] * N
        for i in range(N):
            if kk[i] >= 12:
                left = sum(sgn[(i + j) % N] for j in (-1, 0, 1)) > 0
                kerb[i] |= 1 if left else 2
                if ka[(i + 1) % N] <= ka[i]:      # past the tightest: the exit
                    j, dist = i, 0.0
                    while dist < 35 + (sl[i] if kk[(j + 1) % N] >= 12 else 0) and dist < 200:
                        kerb[j % N] |= 2 if left else 1
                        if kk[(j + 1) % N] < 12:
                            dist += sl[j % N]
                        j += 1
        db(lines, "trk_kerb", kerb)
        print("%s: kerbs at %d points (inside %d, both %d)" % (key, sum(1 for k in kerb if k), sum(1 for i in range(N) if kerb[i] and kk[i] >= 12), sum(1 for k in kerb if k == 3)))
        # which way each turn goes (1: right): the push outwards is the other way there
        db(lines, "trk_sgn", [1 if sum(sgn[(i + j) % N] for j in (-1, 0, 1)) < 0 else 0 for i in range(N)])
        c = 300 * L / (256 * 65536)       # m/s for a speed unit
        vtop = cfg["vtop"]
        A, D = 15.5, 11.0                 # the rivals' grip, their braking (m/s/s)
        v = [min(vtop, math.sqrt(A / max(k, 1e-6))) for k in ka]
        for _ in range(3):
            for i in range(N - 1, -1, -1):
                v[i] = min(v[i], math.sqrt(v[(i + 1) % N] ** 2 + 2 * D * sl[i]))
        db(lines, "trk_vt", [min(255, round(x / c / 4)) for x in v])
        print("%s: rivals' speeds %s km/h" % (key, " ".join("%d" % round(x * 3.6) for x in v[::8])))
    if road:
        z = cfg["z"]
        dw(lines, "trk_z", [round(h * U) for h in z])
        db(lines, "trk_pitch", [round(math.atan2(z[(i + 1) % N] - z[(i - 1) % N], sl[(i - 1) % N] + sl[i]) / (2 * math.pi) * 256) for i in range(N)])
        print("%s: heights 0-%.0f m, steepest %.1f%%" % (key, max(z), 100 * max(abs(z[(i + 1) % N] - z[i]) / sl[i] for i in range(N))))
        # lap units a metre at each point against the average (32): a short point (a tight turn)
        # is crossed in fewer metres, so a car moves on by its speed x that / 32
        st = [round(32 * (L / N) / x) for x in sl]
        assert max(st) < 256, max(st)
        db(lines, "trk_step", st)
        # a car's length (59 lap units on average: 5.6 m) at each point, in 2s (gaps_at)
        db(lines, "trk_clen", [round(59 * x / 32 / 2) for x in st])
        print("%s: points %.1f-%.1f m apart" % (key, min(sl), max(sl)))
    # what can be seen from each 8 points (32 groups), looking along the track: the groups with a
    # point within 1750 m and within 80 degrees of the way it goes there (or within 160 m any way):
    # 4 bytes a group, a bit a group; the game asks the card to draw only those (W_DRAW by runs)
    vis = []
    for g in range(32):
        m = 0
        for h in range(32):
            ok = h == g
            for i in range(g * 8, g * 8 + 8):
                if ok:
                    break
                x, y = pts[i]
                fx, fy = math.cos(head[i]), math.sin(head[i])
                for k in range(h * 8, h * 8 + 8):
                    dx, dy = pts[k][0] - x, pts[k][1] - y
                    dist = math.hypot(dx, dy)
                    if dist < 160 or (dist < 1750 and (dx * fx + dy * fy) > math.cos(math.radians(80)) * dist):
                        ok = True
                        break
            if ok:
                m |= 1 << h
        vis.append(m)
    db(lines, "trk_vis", [(m >> (8 * b)) & 255 for m in vis for b in range(4)])
    print("%s: groups seen from each: %.1f of 32 on average" % (key, sum(bin(m).count("1") for m in vis) / 32))
    db(lines, "sin_tab", [round(math.sin(i * 2 * math.pi / 256) * 127) for i in range(256)])
    # the models: a stream of card commands, each: length (2), the bytes; 0 0 ends it
    out = []
    body = {"indy": car, "stock": stockcar, "supercar": supercar}[cfg["car"]]
    for i, liv in enumerate(LIVERIES):
        a, b = body(liv).stream(i)
        out += [a, b]
    w, uv = wheels()
    a, b = w.stream(8)
    out += [a, b]
    muv = [0xB3, 8, 5, len(uv)]
    for q in uv:
        muv += q
    out.append(muv)
    for mid, m in ((9, pagoda() if cfg["car"] == "indy" else tower()), (10, pylon()), (11, puff(bd8(6, 6, 3), 40)),
                   (12, puff(bd8(7, 6, 0), 20)), (13, puff(bd8(2, 2, 1), 40))):
        a, b = m.stream(mid)
        out += [a, b]
    stream = []
    for c in out:
        stream += [len(c) & 255, len(c) >> 8] + c
    stream += [0, 0]
    ml = [";; speedway_%s_m.inc - GENERATED by tools/make_speedway.py (do not edit): the models, sent once" % key]
    db(ml, "models_stream", stream)
    if road:                              # the trees: each x y z (2 each) kind, in 8 groups of 32 points
        import random
        rnd = random.Random(1966)
        groups = [[] for _ in range(8)]
        acc = 0.0
        for i in range(N):
            acc += sl[i]
            if acc < 28:
                continue
            acc = 0.0
            x, y = pts[i]
            h = head[i]
            for side in (-1, 1):
                if rnd.random() < 0.12:
                    continue
                if side < 0:              # inside: beyond the fence (by the pits: the lane's)
                    dm = rnd.uniform(30, 55) if not stands[i] & 2 else rnd.uniform(62, 70)
                else:                     # outside: beyond the wall (not by the stands)
                    if stands[i] & 1:
                        continue
                    dm = rnd.uniform(18, 45)
                tx = x + math.sin(h) * dm * side
                ty = y - math.cos(h) * dm * side
                # clear of the whole track (its other parts): 22 m from its middle
                if min(math.dist((tx, ty), q) for q in pts) < 22:
                    continue
                kind = 2 if rnd.random() < 0.25 else rnd.randint(0, 1)
                hh = (64, 48, 44)[kind]
                groups[i >> 5].append((round(tx * U), round(ty * U), i, kind))   # (z: the game's, by point i)
        # recorded on the card by SWART.BIN (the logo's sender): LIST_BEGIN g, a W_SPRITEX a tree
        # (the gum: slot 12; the pine: 13), LIST_END; the game runs the lists (LIST_RUN)
        sizes = ((32, 64), (24, 48), (20, 44))
        cmds = []
        for g, grp in enumerate(groups):
            cmds.append((0xAF, [g]))
            for x, y, i, kind in grp:
                hw, hh = sizes[kind]
                z = round(cfg["z"][i] * U) + hh
                ops = [12 if kind < 2 else 13]
                for v in (x, y, z, hw, hh):
                    ops += [v & 255, (v >> 8) & 255]
                ops += [0, 0, 63, 63, 0xE3, 3]
                cmds.append((0xE2, ops))
            cmds.append((0xBA, []))
        TREE_CMDS[:] = cmds
        print("%s: %d trees (%s a group)" % (key, sum(len(g) for g in groups), " ".join(str(len(g)) for g in groups)))
    open(os.path.join(HERE, "..", "asm", "speedway_%s.inc" % key), "w").write("\n".join(lines) + "\n")
    open(os.path.join(HERE, "..", "asm", "speedway_%s_m.inc" % key), "w").write("\n".join(ml) + "\n")
    cm = body(LIVERIES[0])
    print("%s: lap %.0f m; radius min %.0f m; banked points %d (most %.1f m); stands %d; models %d bytes; car %d/%d"
          % (key, L, min(r for r in rad if r > 0), sum(1 for b in bank if b > 0), max(bank) * bm, sum(1 for t in stands if t & 1),
             len(stream), len(cm.v), len(cm.f)))
    try:
        from PIL import Image, ImageDraw
        im = Image.new("RGB", (400, 800), "white"); dr = ImageDraw.Draw(im)
        for i in range(N):
            x, y = pts[i]; x2, y2 = pts[(i + 1) % N]
            col = (int(200 * bank[i]), 0, 0)
            dr.line([(200 + x / 2.2, 400 - y / 2.2), (200 + x2 / 2.2, 400 - y2 / 2.2)], fill=col, width=3 if stands[i] & 1 else 1)
        dr.ellipse([200 + pts[0][0] / 2.2 - 4, 400 - pts[0][1] / 2.2 - 4, 200 + pts[0][0] / 2.2 + 4, 400 - pts[0][1] / 2.2 + 4], fill=(0, 0, 255))
        for q in (pag, pyl):
            dr.rectangle([200 + q[0] / U / 2.2 - 3, 400 - q[1] / U / 2.2 - 3, 200 + q[0] / U / 2.2 + 3, 400 - q[1] / U / 2.2 + 3], fill=(0, 160, 0))
        os.makedirs(os.path.join(HERE, "..", "..", "scratch", "indy"), exist_ok=True)
        im.save(os.path.join(HERE, "..", "..", "scratch", "indy", "track_%s.png" % key))
    except ImportError:
        pass


def main():
    for key in TRACKS:
        make_track(key)
    import make_swlogo
    make_swlogo.main(TREE_CMDS)


if __name__ == "__main__":
    main()
