"""SPEEDWAY's title logo: "SPEEDWAY 500" in its own lettering (asm/swart_stream.bin, sent to the
card by asm/swart.asm: SWART.BIN, CALL &4000 once before the game).

The lettering is this game's own: each letter a few strokes on a 4 x 6 grid, drawn thick with
square ends and cut corners, leaned like a racing number. Then a gradient inside (yellow to red;
the 500 white to blue), a black outline, a thin white rim round that, and a drop shadow.

The picture (256 x 96) goes to the card as eight sprite shapes (ids 20-27, 64 x 48 each: four
across, two down), drawn with SPR_PUT."""
import os
from PIL import Image, ImageDraw, ImageFilter, ImageChops

import make_darkbase as mdb

HERE = os.path.dirname(os.path.abspath(__file__))
ASM = os.path.join(HERE, "..", "asm")
S = mdb.S                                   # drawn at 4x
W, H = 256, 96
TW, TH = 64, 48
FIRST_ID = 20

# each glyph: its width (grid units) and its strokes (polylines; y down, 0-6)
GLYPHS = {
    "S": (4, [[(4, 0), (1, 0), (0, 1), (0, 2), (1, 3), (3, 3), (4, 4), (4, 5), (3, 6), (0, 6)]]),
    "P": (4, [[(0, 6), (0, 0), (3, 0), (4, 1), (4, 2), (3, 3), (0, 3)]]),
    "E": (4, [[(4, 0), (0, 0), (0, 6), (4, 6)], [(0, 3), (3, 3)]]),
    "D": (4, [[(0, 0), (0, 6), (3, 6), (4, 5), (4, 1), (3, 0), (0, 0)]]),
    "W": (5, [[(0, 0), (0, 5), (1, 6), (4, 6), (5, 5), (5, 0)], [(2.5, 6), (2.5, 2.4)]]),
    "A": (4, [[(0, 6), (0, 1), (1, 0), (3, 0), (4, 1), (4, 6)], [(0, 3.4), (4, 3.4)]]),
    "Y": (4, [[(0, 0), (0, 2), (1, 3), (4, 3)], [(4, 0), (4, 5), (3, 6), (0, 6)]]),
    "5": (4, [[(4, 0), (0, 0), (0, 2.8), (3, 2.8), (4, 3.8), (4, 5), (3, 6), (0, 6)]]),
    "1": (3, [[(0, 1.2), (1.6, 0), (1.6, 6)], [(0, 6), (3.2, 6)]]),
    "0": (4, [[(4, 3), (4, 5), (3, 6), (1, 6), (0, 5), (0, 1), (1, 0), (3, 0), (4, 1), (4, 3)]]),
}
STROKE = 1.35                               # the strokes' width (grid units)
GAP = 1.7                                   # between letters
LEAN = 0.28                                 # the italic: x moves this much per unit up


def word_mask(text, scale, x0, y0):
    """the word's letters (white on black, 4x), its top-left at (x0, y0) (dots)"""
    im = Image.new("L", (W * S, H * S), 0)
    d = ImageDraw.Draw(im)
    k = scale * S
    half = STROKE / 2

    def poly(ox, pts):                  # grid units -> dots (4x), leaned
        d.polygon([(x0 * S + (ox + px + half + (6 + STROKE - (py + half)) * LEAN) * k, y0 * S + (py + half) * k)
                   for px, py in pts], fill=255)

    def diag(a, b):
        return a[0] != b[0] and a[1] != b[1]

    x = 0.0
    for ch in text:
        gw, strokes = GLYPHS[ch]
        for line in strokes:
            closed = line[0] == line[-1]
            segs = list(zip(line, line[1:]))
            n = len(segs)
            for i, (A, B) in enumerate(segs):
                dx, dy = B[0] - A[0], B[1] - A[1]
                ln = (dx * dx + dy * dy) ** 0.5
                ux, uy = dx / ln, dy / ln
                px, py = -uy * half, ux * half
                prev = segs[i - 1] if (i > 0 or closed) else None
                nxt = segs[(i + 1) % n] if (i < n - 1 or closed) else None
                # the ends: squared past the point at a line's ends and where two straight
                # (across or down) strokes meet; flush where a slanted one joins
                e0 = 0 if (prev and (diag(*prev) or diag(A, B))) else half
                e1 = 0 if (nxt and (diag(*nxt) or diag(A, B))) else half
                a0 = (A[0] - ux * e0, A[1] - uy * e0)
                b1 = (B[0] + ux * e1, B[1] + uy * e1)
                poly(x, [(a0[0] + px, a0[1] + py), (b1[0] + px, b1[1] + py), (b1[0] - px, b1[1] - py), (a0[0] - px, a0[1] - py)])
                if nxt and (diag(*nxt) or diag(A, B)):        # fill the join: the hull of both ends
                    C = nxt[1]
                    ex, ey = C[0] - B[0], C[1] - B[1]
                    el = (ex * ex + ey * ey) ** 0.5
                    qx, qy = -ey / el * half, ex / el * half
                    pts = [(B[0] + px, B[1] + py), (B[0] - px, B[1] - py), (B[0] + qx, B[1] + qy), (B[0] - qx, B[1] - qy), B]
                    cx, cy = B
                    import math
                    pts.sort(key=lambda p: math.atan2(p[1] - cy, p[0] - cx) if p != B else 0)
                    poly(x, [p for p in pts if p != B])
        x += gw + GAP
    return im


def word_width(text, scale):
    units = sum(GLYPHS[c][0] for c in text) + GAP * (len(text) - 1) + STROKE + (6 + STROKE) * LEAN
    return units * scale


def gradient(top, mid, bot, y0, y1):
    """a vertical gradient over the whole canvas, top at y0 dots, bot at y1"""
    im = Image.new("RGB", (W * S, H * S))
    d = ImageDraw.Draw(im)
    for y in range(H * S):
        t = min(1.0, max(0.0, (y / S - y0) / max(1, y1 - y0)))
        a, b, u = (top, mid, t * 2) if t < 0.5 else (mid, bot, t * 2 - 1)
        d.line([(0, y), (W * S, y)], fill=tuple(round(a[i] + (b[i] - a[i]) * u) for i in range(3)))
    return im


def grow(mask, dots):
    """the mask made fatter by dots (at 1x)"""
    n = 2 * round(dots * S) + 1
    return mask.filter(ImageFilter.MaxFilter(n if n <= 21 else 21)) if n > 1 else mask


def logo(num="500"):
    out = Image.new("RGBA", (W * S, H * S), (0, 0, 0, 0))
    words = [("SPEEDWAY", 4.6, 4, ((255, 255, 120), (255, 170, 0), (220, 30, 0))),
             (num, 6.0, 46, ((255, 255, 255), (150, 210, 255), (0, 70, 220)))]
    for text, scale, y0, cols in words:
        x0 = (W - word_width(text, scale)) / 2
        m = word_mask(text, scale, x0, y0)
        hgt = (6 + STROKE) * scale
        outline = grow(m, 2.0)
        rim = grow(outline, 1.0)
        shadow = ImageChops.offset(rim, 3 * S, 3 * S)
        # the shadow, the white rim, the black outline, the gradient, a light edge along the top
        out.paste((0, 0, 40, 255), (0, 0), shadow)
        out.paste((255, 255, 255, 255), (0, 0), rim)
        out.paste((0, 0, 0, 255), (0, 0), outline)
        fill = gradient(cols[0], cols[1], cols[2], y0, y0 + hgt).convert("RGBA")
        out.paste(fill, (0, 0), m)
        shine = ImageChops.subtract(m, ImageChops.offset(m, 0, S))       # the letters' top edges
        out.paste((255, 255, 255, 255), (0, 0), shine)
    return out


def gum_tree(seed):
    """a eucalypt (64 x 64): a pale trunk forking, clumps of olive-green leaves, light from above"""
    import random
    rnd = random.Random(seed)
    im = mdb.canvas(64, 64)
    d = ImageDraw.Draw(im)
    bark = (215, 205, 185, 255)
    mdb.poly(d, [(29, 63), (35, 63), (34, 40), (33, 30), (31, 30), (30, 40)], bark)       # the trunk
    for a, b in (((32, 42), (20, 24)), ((32, 38), (44, 20)), ((32, 34), (31, 14))):    # its limbs
        mdb.limb(d, a, b, 2, bark, (170, 160, 140, 255))
    for k in range(26):                   # the leaves: dark below, light on top
        x, y = rnd.uniform(8, 56), rnd.uniform(4, 34)
        r = rnd.uniform(5, 9)
        shade = 0.6 + 0.4 * (1 - y / 40)
        col = (int(70 * shade), int(110 * shade), int(55 * shade), 255)
        mdb.ell(d, x - r, y - r * 0.8, x + r, y + r * 0.8, col)
    for k in range(18):
        x, y = rnd.uniform(10, 54), rnd.uniform(3, 26)
        r = rnd.uniform(2, 4)
        mdb.ell(d, x - r, y - r, x + r, y + r, (120, 150, 80, 255))
    return mdb.finish(im, 64, 64)


def pine_tree():
    """a dark pine (64 x 64): a cone of layered boughs on a brown trunk"""
    im = mdb.canvas(64, 64)
    d = ImageDraw.Draw(im)
    mdb.poly(d, [(30, 63), (34, 63), (34, 50), (30, 50)], (100, 70, 40, 255))
    for k, (y, w) in enumerate(((52, 20), (42, 16), (32, 12), (22, 9), (13, 6))):
        mdb.poly(d, [(32 - w, y), (32 + w, y), (32, y - 16)], (20 + 6 * k, 70 + 10 * k, 30 + 4 * k, 255))
    return mdb.finish(im, 64, 64)


def main(tree_cmds=()):
    imgs = []
    # the trees (Bathurst's): texture slots 12 (a gum) and 13 (a pine), sent with the logo
    for slot, dots in ((12, gum_tree(7)), (13, pine_tree())):
        imgs.append((0x520000 + slot * 0x4000, dots, [(0xB4, [slot, 64, 64])]))     # TEX_DEF
        prev = Image.new("RGB", (64 * 4, 64 * 4), (60, 120, 200))
        for y in range(64):
            for x in range(64):
                c = dots[y * 64 + x]
                if c:
                    prev.paste(mdb.rgb(mdb.bd8(*c)), (x * 4, y * 4, x * 4 + 4, y * 4 + 4))
        prev.save(os.path.join(HERE, "gen", "speedway_tree%d.png" % slot))
    for num, ids in (("500", range(FIRST_ID, FIRST_ID + 8)),):
        im = logo(num)
        dots = mdb.finish(im, W, H)
        prev = Image.new("RGB", (W * 3, H * 3), (60, 90, 60))       # a preview, 3x on grey
        for y in range(H):
            for x in range(W):
                c = dots[y * W + x]
                if c:
                    prev.paste(mdb.rgb(mdb.bd8(*c)), (x * 3, y * 3, x * 3 + 3, y * 3 + 3))
        os.makedirs(os.path.join(HERE, "gen"), exist_ok=True)
        prev.save(os.path.join(HERE, "gen", "speedway_logo_%s.png" % num))
        tiles = [(tx, ty) for ty in range(H // TH) for tx in range(W // TW)]
        if num == "1000":
            tiles = tiles[4:]             # (the upper row: the same as 500's)
        for sid, (tx, ty) in zip(ids, tiles):
            tile = [dots[(ty * TH + y) * W + tx * TW + x] for y in range(TH) for x in range(TW)]
            imgs.append((0x400000 + sid * 0x1000, tile, [(0x98, [sid, TW, TH, mdb.KEY])]))   # SPR_DEF
    art = mdb.art_file(imgs)
    # then Bathurst's trees: raw command records (1 n, then n: command, operand count, operands)
    if tree_cmds:
        art = art[:-1]
        cmds = list(tree_cmds)
        for k in range(0, len(cmds), 200):
            part = cmds[k:k + 200]
            art += bytes([1, len(part)])
            for c, ops in part:
                art += bytes([c, len(ops)]) + bytes(ops)
        art += bytes([0])
    open(os.path.join(ASM, "swart_stream.bin"), "wb").write(art)
    print("swart_stream.bin: %d bytes (logo %d x %d: shapes %d-%d)" % (len(art), W, H, FIRST_ID, FIRST_ID + 7))


if __name__ == "__main__":
    import make_speedway                  # (it makes the trees too, then calls main with them)
    make_speedway.main()
