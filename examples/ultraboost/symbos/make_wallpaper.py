#!/usr/bin/env python3
"""A picture for UBDESK.EXE, 512 x 240 dots in 32768 colours:
  python cpc/symbos/make_wallpaper.py picture.jpg MYPIC.UBW     any picture (cut to the desktop's shape)
  python cpc/symbos/make_wallpaper.py --own UBDESK.UBW          the one that comes with it, made here
Needs Pillow and numpy. SymbOS's 512 x 212 desktop shows the first 212 lines."""
import sys
import numpy as np
from PIL import Image, ImageOps
W, H, SEEN = 512, 240, 212

def own():
    """an evening lake: sky, sun, five ranges of hills, water that mirrors them"""
    rng = np.random.default_rng(7); S = 2; w, h = W * S, SEEN * S
    y, x = np.mgrid[0:h, 0:w].astype(float); u, v = x / w, y / h
    def mix(a, b, t): return np.asarray(a, float) + (np.asarray(b, float) - np.asarray(a, float)) * np.clip(t, 0, 1)[..., None]
    water = .66
    def sky(v):
        t = v / water
        return np.where((t < .55)[..., None], mix((18, 24, 74), (150, 74, 128), t / .55), mix((150, 74, 128), (255, 188, 96), (t - .55) / .45))
    img = sky(v); sx, sy = .66, .47
    d = np.hypot((u - sx) * 1.75, v - sy)
    img = img + np.exp(-d * 7)[..., None] * np.array([120, 78, 20]); img = np.where((d < .045)[..., None], (255, 244, 200), img)
    def noise(n, seed):
        r = np.random.default_rng(seed); out = np.zeros(w)
        for k in range(1, n): out += np.interp(np.arange(w) / w * 2 ** k * 3, np.arange(2 ** k * 3 + 2), r.random(2 ** k * 3 + 2) - .5) / 2 ** (k * .85)
        return out
    for c in range(9):                                      # long thin clouds
        cy = rng.uniform(.05, .42); cx = rng.uniform(0, 1); f = noise(8, 50 + c)
        a = np.exp(-((v - cy - f[None, :] * .03) / rng.uniform(.006, .016)) ** 2) * np.exp(-((u - cx) / rng.uniform(.1, .28)) ** 2) * .6
        img = img * (1 - a[..., None]) + a[..., None] * mix((214, 120, 140), (255, 208, 140), v / .45)
    near, far = np.array([14, 18, 34.]), np.array([196, 118, 124.])
    for i in range(5):
        top = water - .19 + i * .035 + noise(9, 90 + i)[None, :] * (.20 - i * .02)
        c = far + (near - far) * ((i + 1) / 5) ** .75
        haze = np.clip((v - top) / .2, 0, 1)[..., None] * (1 - i / 5) * .45
        k = np.clip((v - top) * h / 1.2, 0, 1)[..., None]
        img = img * (1 - k) + k * (c * (1 - haze) + far * 1.1 * haze)
    r0 = int(water * h); n = h - r0                          # the water
    for j in range(n):
        src = r0 - 1 - int(j * 1.25); q = j / n
        s = (np.sin(j * .9 + 3 * np.sin(j * .13)) * (1 + 7 * q)).astype(int)
        line = np.roll(img[max(src, 0)], s, 0)
        rip = 1 + .13 * np.sin(x[0] * .045 / (.25 + q) + j * 1.7 + 2 * np.sin(j * .31)) * (.3 + q)
        img[r0 + j] = (line * rip[:, None]) * (.80 - .32 * q) + np.array([8, 12, 30]) * q
    im = Image.fromarray(np.clip(img, 0, 255).astype(np.uint8)).resize((W, SEEN), Image.LANCZOS)
    full = Image.new("RGB", (W, H)); full.paste(im.resize((W, H)).crop((0, 0, W, H))); full.paste(im); return full

def load(name):
    im = ImageOps.exif_transpose(Image.open(name)).convert("RGB")
    seen = ImageOps.fit(im, (848, 636), Image.LANCZOS)
    out = Image.new("RGB", (W, H)); out.paste(seen.resize((W, H), Image.LANCZOS)); out.paste(seen.resize((W, SEEN), Image.LANCZOS)); return out

def pack(im):
    bayer = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) / 16 + 1 / 32
    a = np.asarray(im, float) * 31 / 255 + np.tile(bayer, (H // 4, W // 4))[..., None]
    c = np.clip(a, 0, 31).astype(np.uint16); v = c[..., 1] << 10 | c[..., 0] << 5 | c[..., 2]
    out = bytearray(b"UBWALL1\0")
    for y in range(0, H, 8): out += (v[y:y + 8] & 255).astype(np.uint8).tobytes() + (v[y:y + 8] >> 8).astype(np.uint8).tobytes()
    return bytes(out), v

if __name__ == "__main__":
    if len(sys.argv) != 3: sys.exit(__doc__)
    data, v = pack(own() if sys.argv[1] == "--own" else load(sys.argv[1]))
    open(sys.argv[2], "wb").write(data); print(f"{sys.argv[2]}: {len(data)} bytes, {len(np.unique(v[:SEEN]))} colours")
