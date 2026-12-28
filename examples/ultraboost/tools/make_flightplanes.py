"""COAST FLYER's aircraft (solid models, each with a texture of its own), its clouds, sine table and chart.

  python make_flightplanes.py     -> asm/flight_planes.inc and disk_flight/CHART.SCR (needs make_flightland.py's land.npz)

make_flightland.py takes the textures from here (textures()) and puts them in LAND.WLD. All the designs are our own.
A model: x forwards, y to the left, z up, in metres here; up to 64 vertices and 64 faces.
"""
import math, os, sys
import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEY = 0x1F
SIZE = 64


def bd8(r, g, b):
    return round(g / 255 * 7) << 5 | round(r / 255 * 7) << 2 | round(b / 255 * 3)


# ---------------------------------------------------------------- the textures: 64 x 64
# rows 0-23 the body's side (the nose at the left), 24-31 its top, 32-39 its underside, 40-63 a wing (root at the left)
def livery(base, trim, trim2, under, glass, text, windows, wing, military=False):
    im = Image.new("RGB", (64, 64), base)
    d = ImageDraw.Draw(im)
    d.rectangle((0, 24, 63, 31), fill=base)
    d.rectangle((0, 32, 63, 39), fill=under)
    d.rectangle((0, 18, 63, 23), fill=under)
    d.rectangle((0, 14, 63, 16), fill=trim)
    d.rectangle((0, 17, 63, 17), fill=trim2)
    d.polygon([(46, 14), (63, 2), (63, 16), (46, 16)], fill=trim)
    for x0, y0, x1, y1 in windows:
        d.rectangle((x0, y0, x1, y1), fill=glass)
    d.rectangle((0, 40, 63, 63), fill=wing)
    d.rectangle((56, 40, 63, 63), fill=trim)
    d.rectangle((54, 40, 55, 63), fill=trim2)
    d.line((8, 58, 52, 58), fill=tuple(int(c * .6) for c in wing))          # the flaps and ailerons
    d.line((30, 58, 30, 63), fill=tuple(int(c * .6) for c in wing))
    if military:
        for cx, cy, r in ((42, 49, 6), (40, 8, 3)):
            d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(20, 40, 150))
            d.ellipse((cx - r + 2, cy - r + 2, cx + r - 2, cy + r - 2), fill=(255, 255, 255))
            d.point((cx, cy), fill=(220, 20, 30))
    else:
        d.text((14, 44), text, fill=trim)
    return im


def clouds():
    """128 x 64 texels, drawn soft: puffs on flat bases, white where the sun is, blue-grey under"""
    r = np.random.default_rng(77)
    H, W = 64, 128
    j, i = np.mgrid[0:H, 0:W]
    light, thick = np.zeros((H, W)), np.zeros((H, W))
    for n, (cx, base, w) in enumerate(((14, 60, 13), (47, 56, 17), (80, 61, 10), (104, 52, 15), (30, 34, 9), (70, 28, 12), (118, 25, 8), (64, 60, 7))):
        for m in range(26):
            t = r.uniform(-1, 1)
            s = (1 - t * t) * w * .42 * r.uniform(.6, 1) + 1.6
            x, y = cx + t * w, base - s * .5 - r.uniform(0, 1) * (1 - t * t) * w * .55
            dx, dy = ((i - x + 64) % 128 - 64) / (1.25 * s), (j - y) / s
            d = 1 - dx * dx - dy * dy
            d[j > base] = -1
            up = np.clip(.62 - .5 * dy - .22 * dx, 0, 1) * np.clip(1.15 - (j - (base - w * .9)) / (w * 2.2), .3, 1)
            take = d > 0
            light[take] = np.maximum(light[take] * .55, up[take])
            thick = np.maximum(thick, np.clip(d * 1.6, 0, 1))
    n = r.uniform(-.5, .5, (H, W))
    v = np.clip(light * 3.1 + n * .5, 0, 2.99).astype(int)
    a = np.array([bd8(182, 182, 255), bd8(219, 219, 255), 0xFF], np.uint8)[v]
    a[thick < .22 + n * .3] = KEY
    out = np.full((128, 128), KEY, np.uint8)
    out[:H] = a
    return out


def to8(im):
    a = np.asarray(im).astype(int)
    v = (np.round(a[..., 1] / 255 * 7).astype(int) << 5 | np.round(a[..., 0] / 255 * 7).astype(int) << 2 | np.round(a[..., 2] / 255 * 3).astype(int)).astype(np.uint8)
    v[v == KEY] = 0x1E
    return v


def textures():
    quarters = {0: [], 1: [], 2: []}                        # each aircraft's four liveries: yours, then the others'
    for n, (a, b, base) in enumerate((((220, 40, 20), (250, 190, 30), (250, 250, 250)), ((20, 70, 200), (90, 200, 250), (250, 250, 250)), ((20, 120, 50), (250, 250, 250), (250, 215, 60)), ((250, 250, 250), (30, 30, 60), (215, 50, 40)))):
        quarters[0].append(livery(base, a, b, (235, 235, 240), (40, 60, 110), ("VH-UBF", "VH-UBK", "VH-UBQ", "VH-UBZ")[n], [(13, 2, 18, 10), (20, 3, 26, 10), (28, 3, 34, 10), (36, 4, 40, 9)], base))
    for n, (a, b, base) in enumerate((((20, 60, 170), (250, 190, 30), (215, 220, 230)), ((200, 30, 40), (250, 250, 250), (245, 245, 245)), ((10, 130, 130), (250, 150, 40), (240, 240, 230)), ((40, 50, 40), (90, 100, 80), (120, 130, 100)))):
        quarters[1].append(livery(base, a, b, (180, 185, 195) if n < 3 else (100, 110, 90), (30, 40, 70), "VH-COAST" if n < 3 else "", [(3, 3, 7, 7)] + [(x, 6, x + 1, 8) for x in range(12, 50, 5)], (200, 205, 215) if n < 3 else (110, 120, 95)))
    light = livery((250, 250, 250), (220, 40, 20), (250, 190, 30), (235, 235, 240), (40, 60, 110), "VH-UBF",
                   [(13, 2, 18, 10), (20, 3, 26, 10), (28, 3, 34, 10), (36, 4, 40, 9)], (250, 250, 250))
    trans = livery((215, 220, 230), (20, 60, 170), (250, 190, 30), (180, 185, 195), (30, 40, 70), "VH-COAST",
                   [(3, 3, 7, 7)] + [(x, 6, x + 1, 8) for x in range(12, 50, 5)], (200, 205, 215))
    jet = livery((225, 230, 240), (190, 20, 40), (30, 50, 150), (180, 190, 205), (30, 40, 80), "",
                 [], (225, 230, 240), True)
    d = ImageDraw.Draw(jet)
    d.rectangle((12, 24, 28, 31), fill=(30, 40, 90)); d.rectangle((19, 24, 20, 31), fill=(225, 230, 240))
    d.rectangle((12, 0, 28, 3), fill=(30, 40, 90))
    quarters[0][0], quarters[1][0], quarters[2] = light, trans, [jet]
    for a, b, base in (((250, 190, 30), (30, 50, 150), (60, 80, 130)), ((30, 30, 30), (200, 30, 40), (240, 200, 60)), ((70, 80, 70), (40, 50, 40), (130, 140, 130))):
        j = livery(base, a, b, tuple(int(c * .8) for c in base), (30, 40, 80), "", [], base, True)
        d = ImageDraw.Draw(j)
        d.rectangle((12, 24, 28, 31), fill=(30, 40, 90)); d.rectangle((19, 24, 20, 31), fill=base)
        d.rectangle((12, 0, 28, 3), fill=(30, 40, 90))
        quarters[2].append(j)
    out = {3: clouds()}
    for s, q in quarters.items():
        a = np.zeros((128, 128), np.uint8)
        for n, im in enumerate(q):                          # (n: 1 to the right, 2 under)
            a[n // 2 * 64:n // 2 * 64 + 64, n % 2 * 64:n % 2 * 64 + 64] = to8(im)
        out[s] = a
    return out


# ---------------------------------------------------------------- the models
class Model:
    def __init__(self):
        self.V, self.F, self.UV = [], [], []

    def vert(self, p):
        p = tuple(round(c, 3) for c in p)
        if p not in self.V:
            self.V.append(p)
        return self.V.index(p)

    def face(self, P, uv, out=None, colour=0x92):
        """P: 3 or 4 points; out: the way it looks (so the order is put right); None: both sides (two faces)"""
        P, uv = [np.array(p, float) for p in P], list(uv)
        if out is None:
            n = np.cross(P[1] - P[0], P[2] - P[0])
            self.face(P, uv, n, colour)
            self.face(P, uv, -n, colour)
            return
        n = np.cross(P[1] - P[0], P[2] - P[0])
        if len(P) == 4:
            n = n + np.cross(P[2] - P[0], P[3] - P[0])
        if n @ np.array(out, float) < 0:
            P, uv = P[::-1], uv[::-1]
        ix = [self.vert(p) for p in P]
        if len(set(ix)) < 3:
            return
        if len(set(ix)) == 3 and len(ix) == 4:              # (two corners in one: a triangle)
            keep = [k for k in range(4) if ix[k] != ix[k - 1]]
            ix, uv = [ix[k] for k in keep], [uv[k] for k in keep]
        if len(ix) == 3:
            ix.append(255); uv.append((0, 0))
        self.F.append(ix + [colour])
        self.UV.append(uv)

    def loft(self, rings):
        """The body: rings (x, middle's height, half width, half height), the nose first; six-sided"""
        x0, x1 = rings[0][0], rings[-1][0]
        u = lambda x: max(0, min(63, (x - x0) / (x1 - x0) * 63))
        def ring(r):
            x, z, w, h = r
            return [(x, y, z + dz) for y, dz in ((-w, 0), (-w * .62, h), (w * .62, h), (w, 0), (w * .62, -h), (-w * .62, -h))]
        strips = [(12, 1), (24, 31), (1, 12), (12, 23), (32, 39), (23, 12)]           # v at each side's two edges
        for a, b in zip(rings, rings[1:]):
            A, B = ring(a), ring(b)
            for k in range(6):
                m = (k + 1) % 6
                P = [A[k], B[k], B[m], A[m]]
                mid = np.mean(P, axis=0)
                out = mid - np.array([mid[0], 0, (a[1] + b[1]) / 2])
                out[0] = 0
                va, vb = strips[k]
                self.face(P, [(u(a[0]), va), (u(b[0]), va), (u(b[0]), vb), (u(a[0]), vb)], out)
        for r, o in ((rings[0], 1), (rings[-1], -1)):       # the ends closed
            if r[2] > .12:
                R = ring(r)
                c = (2 if o > 0 else 61, 20)
                self.face(R[:4], [c] * 4, (o, 0, 0))
                self.face([R[3], R[4], R[5], R[0]], [c] * 4, (o, 0, 0))

    def wing(self, root, tip, both=True, v=(42, 63)):
        """root, tip: (front x, back x, y, z) of each end; one on each side"""
        for s in ((1, -1) if both else (1,)):
            P = [(root[0], s * root[2], root[3]), (tip[0], s * tip[2], tip[3]), (tip[1], s * tip[2], tip[3]), (root[1], s * root[2], root[3])]
            self.face(P, [(0, v[0]), (63, v[0]), (63, v[1]), (0, v[1])])

    def fin(self, root, tip, y=0.0):
        """an upright one: root, tip (front x, back x, z)"""
        P = [(root[0], y, root[2]), (tip[0], y, tip[2]), (tip[1], y, tip[2]), (root[1], y, root[2])]
        self.face(P, [(48, 16), (60, 8), (63, 8), (63, 16)])

    def bytes(self, unit, name, shade=1, slot=None):
        V = [[max(-127, min(127, round(c / unit))) for c in p] for p in self.V]
        assert len(V) <= 64 and len(self.F) <= 64, (name, len(V), len(self.F))
        L = [name + ": ; %d vertices, %d faces" % (len(V), len(self.F)), " db %d,1" % len(V)]
        body = [c & 255 for p in V for c in p] + [0, 1]
        L += [" db " + ",".join(map(str, body[i:i + 24])) for i in range(0, len(body), 24)]
        L.append(" db %d,%d" % (len(self.F), shade))
        body = [c for f in self.F for c in f[:4] + [f[4], 1]]
        L += [" db " + ",".join(map(str, body[i:i + 24])) for i in range(0, len(body), 24)]
        if slot is None:
            L.append(" db 255")
        else:
            L.append(" db %d,%d" % (slot, len(self.F)))
            body = [max(0, min(63, round(c))) for uv in self.UV for p in uv for c in p]
            L += [" db " + ",".join(map(str, body[i:i + 24])) for i in range(0, len(body), 24)]
        return L


def blades(M, x, y, z, r, turn, n):
    for k in range(n):
        a = turn + 2 * math.pi * k / n
        c, s = math.cos(a), math.sin(a)
        w = .09 * r
        P = [(x, y - w * s * .4, z + w * c * .4), (x, y + r * c - w * s, z + r * s + w * c), (x, y + r * c + w * s, z + r * s - w * c), (x, y + w * s * .4, z - w * c * .4)]
        M.face(P, [(0, 0)] * 4, colour=bd8(60, 60, 60))


def wheel(M, x, y, z0, z1, r):
    M.face([(x - .06, y, z0), (x + .06, y, z0), (x + .06, y, z1), (x - .06, y, z1)], [(0, 0)] * 4, colour=bd8(180, 180, 180))
    M.face([(x - r, y, z1 + r), (x, y, z1 + 2 * r), (x + r, y, z1 + r), (x, y, z1)], [(0, 0)] * 4, colour=bd8(30, 30, 30))


def light():
    M = Model()
    M.loft([(2.15, .02, .32, .30), (1.0, .05, .52, .48), (.55, .35, .55, .80), (-1.0, .36, .55, .78), (-3.9, .28, .12, .22)])
    M.wing((.75, -.75, .3, 1.18), (.55, -.55, 5.5, 1.36))
    M.wing((-3.1, -4.0, .1, .32), (-3.35, -3.95, 1.75, .32), v=(48, 63))
    M.fin((-2.9, -4.0, .45), (-3.7, -4.25, 1.75))
    for s in (1, -1):                                       # the struts
        M.face([(.15, s * .5, -.25), (.15, s * 2.6, 1.22), (-.05, s * 2.6, 1.22), (-.05, s * .5, -.25)], [(8, 20)] * 4)
    P = [Model(), Model()]
    for k, m in enumerate(P):
        blades(m, 2.22, 0, .02, .95, k * math.pi / 2 + .4, 2)
    G = Model()
    for x, y in ((1.35, 0), (-.35, 1.2), (-.35, -1.2)):
        wheel(G, x, y, -.35, -1.2, .2)
    S = Model()
    dark = bd8(36, 50, 40)
    S.face([(2.2, .4, 0), (-4, .15, 0), (-4, -.15, 0), (2.2, -.4, 0)], [(0, 0)] * 4, (0, 0, 1), dark)
    S.face([(.7, 5.5, 0), (-.7, 5.5, 0), (-.7, -5.5, 0), (.7, -5.5, 0)], [(0, 0)] * 4, (0, 0, 1), dark)
    S.face([(-3.2, 1.7, 0), (-4, 1.7, 0), (-4, -1.7, 0), (-3.2, -1.7, 0)], [(0, 0)] * 4, (0, 0, 1), dark)
    return M, P, G, S, 5.6 / 127, 0


def transport():
    M = Model()
    M.loft([(15.0, .0, .6, .6), (12.4, .5, 2.0, 2.0), (9.5, .8, 2.3, 2.5), (-5.5, .8, 2.3, 2.5), (-14.6, 2.3, .5, .9)])
    M.wing((3.0, -1.9, 1.2, 3.1), (1.7, -.9, 20.0, 3.5))
    M.wing((-11.6, -14.8, 0, 2.8), (-12.6, -14.6, 8.0, 2.9), v=(48, 63))
    M.fin((-9.4, -14.4, 3.1), (-13.2, -15.6, 9.2))
    for y in (5.2, 10.4, -5.2, -10.4):                      # the engines: a box each, open at the back
        x0, x1, w, z0, z1 = 5.1, .4, .62, 2.2, 3.5
        t = 3.1 + abs(y) * .02
        A = [(x0, y - w * .7, t - .5), (x0, y + w * .7, t - .5), (x0, y, t + .35)]
        B = [(x1, y, t - .3)] * 3                           # (to a point, in the wing)
        for i in range(3):
            j = (i + 1) % 3
            P = [A[i], B[i], B[j], A[j]]
            M.face(P, [(3, 20), (12, 20), (12, 23), (3, 23)], np.mean(P, axis=0) - np.array([(x0 + x1) / 2, y, t - .25]))
    P = [Model(), Model()]
    for k, m in enumerate(P):
        for y in (5.2, 10.4, -5.2, -10.4):
            blades(m, 5.25, y, 2.95 + abs(y) * .02, 2.05, k * math.pi / 4 + .2, 2)
    G = Model()
    for x, y in ((10.6, 0), (.8, 1.9), (-.9, 1.9), (.8, -1.9), (-.9, -1.9)):
        wheel(G, x, y, -1.5, -3.2, .65)
    S = Model()
    dark = bd8(36, 50, 40)
    S.face([(14.8, 1.6, 0), (-14.6, .6, 0), (-14.6, -.6, 0), (14.8, -1.6, 0)], [(0, 0)] * 4, (0, 0, 1), dark)
    S.face([(2.2, 20, 0), (-1.2, 20, 0), (-1.2, -20, 0), (2.2, -20, 0)], [(0, 0)] * 4, (0, 0, 1), dark)
    S.face([(-12, 8, 0), (-14.6, 8, 0), (-14.6, -8, 0), (-12, -8, 0)], [(0, 0)] * 4, (0, 0, 1), dark)
    return M, P, G, S, 20.2 / 127, 1


def jet():
    M = Model()
    M.loft([(6.2, -.1, .08, .06), (3.9, .1, .52, .52), (2.4, .35, .62, .85), (-.6, .3, .85, .72), (-4.6, .15, .5, .5)])
    M.wing((1.4, -2.3, .7, -.05), (-1.4, -2.7, 4.7, -.1))
    M.wing((-3.3, -4.9, .4, .2), (-4.4, -5.3, 2.2, .0), v=(48, 63))
    M.fin((-2.3, -4.7, .7), (-4.4, -5.6, 2.9))
    for s in (1, -1):                                       # the intakes
        A = [(1.7, s * .75, .45), (1.7, s * 1.15, .1), (1.7, s * .75, -.3)]
        B = [(-1.2, s * .8, .4), (-1.2, s * .9, .1), (-1.2, s * .8, -.25)]
        M.face(A, [(2, 20)] * 3, (1, 0, 0), bd8(20, 20, 30))
        M.face([A[0], B[0], B[1], A[1]], [(18, 5), (34, 5), (34, 12), (18, 12)], (0, s, 1))
        M.face([A[1], B[1], B[2], A[2]], [(18, 12), (34, 12), (34, 20), (18, 20)], (0, s, -1))
    G = Model()
    for x, y in ((3.4, 0), (-.7, 1.5), (-.7, -1.5)):
        wheel(G, x, y, -.2, -1.6, .27)
    S = Model()
    dark = bd8(36, 50, 40)
    S.face([(6.2, .1, 0), (0, .9, 0), (-4.8, .5, 0), (-4.8, -.5, 0)], [(0, 0)] * 4, (0, 0, 1), dark)
    S.face([(6.2, .1, 0), (-4.8, -.5, 0), (0, -.9, 0)], [(0, 0)] * 3, (0, 0, 1), dark)
    S.face([(1.4, 0, 0), (-1.4, 4.7, 0), (-2.7, 4.7, 0), (-2.3, 0, 0)], [(0, 0)] * 4, (0, 0, 1), dark)
    S.face([(1.4, 0, 0), (-1.4, -4.7, 0), (-2.7, -4.7, 0), (-2.3, 0, 0)], [(0, 0)] * 4, (0, 0, 1), dark)
    return M, None, G, S, 6.3 / 127, 2


# ---------------------------------------------------------------- the chart, for the CPC's own screen (mode 1)
TINY = {c: v for c, v in zip("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789", [
    "757 55".replace(" ", ""), "65656", "74447", "65556", "74647", "74644", "74557", "55755", "72227", "11153", "55655", "44447", "57555", "65555", "75557", "75744", "75573", "75655",
    "74717", "72222", "55557", "55552", "55575", "55255", "55222", "71247", "75557", "26227", "71747", "71717", "55711", "74717", "74757", "71122", "75757", "75717"])}
CX, CS = 164, 1700.0                                        # the chart's left dot, metres a dot


def chart(z, k, fields):
    g = np.zeros((200, 320), np.uint8)
    h, w = z.shape
    for y in range(200):
        for x in range(152):
            j, i = int((199.5 - y) * CS / 128), int((x + .5) * CS / 128)
            if j < h and i < w:
                kd = k[min(k.shape[0] - 1, int(j * k.shape[0] / h)), min(k.shape[1] - 1, int(i * k.shape[1] / w))]
                sea = kd in (0, 1, 2)
                high = z[j, i] > 350
                g[y, CX + x] = 0 if sea else (1 if not high or (x + y) & 1 else 0) if kd not in (8, 9) else (2 if (x + y) & 1 else 1)
    g[:, CX - 2] = 2
    def put(x, y, c):
        if 0 <= x < 320 and 0 <= y < 200:
            g[y, x] = c
    P = [(code, CX + int(x / CS), 199 - int(y / CS)) for code, x, y in fields]
    used = [(px - 1, py - 1, 3, 3) for _, px, py in P]            # (the crosses: no name over one)
    for code, px, py in P:
        room = [(px + a, py + b) for a, b in ((3, -2), (-18, -2), (-7, -8), (-7, 4), (3, -7), (3, 3), (-18, -7), (-18, 3), (5, -11), (5, 8))]
        room = [(a, b) for a, b in room if CX <= a <= 304 and 0 <= b <= 195 and not any(a < c + e and c < a + 15 and b < d + f and d < b + 5 for c, d, e, f in used)]
        tx, ty = room[0]
        used.append((tx, ty, 15, 5))
        for y in range(ty - 1, ty + 6):
            for x in range(tx - 1, tx + 16):
                put(x, y, 0)
    for code, px, py in P:
        for d in range(-1, 2):
            put(px + d, py, 3); put(px, py + d, 3)
        tx, ty = used[len(P) + [p[0] for p in P].index(code)][:2]
        for n, ch in enumerate(code):
            for r, bits in enumerate(TINY[ch]):
                for b in range(3):
                    if int(bits) >> (2 - b) & 1:
                        put(tx + 4 * n + b, ty + r, 3)
    out = bytearray(16384)
    for y in range(200):
        for x in range(320):
            c = g[y, x]
            a = (y >> 3) * 80 + (y & 7) * 2048 + (x >> 2)
            out[a] |= ((c & 1) << 4 | c >> 1) << (3 - (x & 3))
    return bytes(out)


def main():
    L = ["; made by tools/make_flightplanes.py", "; a model: vertices (n, 1 edge, then x y z each, the edge), faces (n, shaded, then a b c d colour ink each),",
         "; then its texture's slot, how many, 8 bytes a face (or 255: plain)"]
    for name, f in (("m_light", light), ("m_trans", transport), ("m_jet", jet)):
        M, P, G, S, unit, slot = f()
        L += M.bytes(unit, name, slot=slot)
        for k in range(2):
            if P:
                L += P[k].bytes(unit, name + "_p%d" % k)
        L += G.bytes(unit, name + "_g") + S.bytes(unit, name + "_s", 0)
        L.append("%s_unit equ %d ; 1/8 m x 256 a model unit" % (name, round(unit * 8 * 256)))
    L.append("; sine, 16384 = 1: 256 steps a turn and one more")
    s = [round(16384 * math.sin(2 * math.pi * i / 256)) for i in range(257)]
    L.append("sintab:")
    L += [" dw " + ",".join(map(str, s[i:i + 16])) for i in range(0, 257, 16)]
    L.append("; the dials' needles: 20 x sine")
    L.append(" align 256")
    L.append("needle:")
    s = [round(20 * math.sin(2 * math.pi * i / 256)) & 255 for i in range(256)]
    L += [" db " + ",".join(map(str, s[i:i + 32])) for i in range(0, 256, 32)]
    open(HERE + "/asm/flight_planes.inc", "w").write("\n".join(L) + "\n")
    geo = sys.argv[1] if len(sys.argv) > 1 else "F:/CPCSyntaxError/scratch/geo"
    a = np.load(geo + "/land.npz")
    import re
    fl = []
    t = open(HERE + "/asm/flight_data.inc").read().split("fl_fields:")[1]
    for m in re.finditer(r'dw (\d+),(\d+), (\d+),(\d+).*\n\s*db "(\w+)"', t):
        x0, x1, y0, y1 = map(int, m.groups()[:4])
        fl.append((m.group(5), (x0 | x1 << 16) / 256, (y0 | y1 << 16) / 256))
    from make_dsk import amsdos
    open(HERE + "/disk_flight/CHART.SCR", "wb").write(amsdos("CHART", "SCR", 0xC000, 0, chart(a["z"], a["k"], fl)))
    print("aircraft, chart of", len(fl), "airfields")


if __name__ == "__main__":
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    main()
