"""DARK BASE's sampled sounds, worked out here (nothing recorded): asm/dbsnd_data.bin, unpacked into the
OPL4's sample memory by asm/dbsnd.asm (DBSND.BIN). The game plays them: asm/darkbase_sound.inc.

  &000  256 bytes: what each 4-bit code adds at each of 16 step sizes (step x 16 + code), signed
  &100  256 bytes: the step (x 16) that comes after it
  &200  the headers of waves 384-393 (12 bytes each), then "DBS1" at +&7C (DARKBASE.BAS looks for it)
  &280  the samples, two to a byte (the high four bits first): ADPCM, 8 bits when unpacked

Usage: python -I make_dbsound.py   (writes ../asm/dbsnd_data.bin; always the same bytes)
"""
import math
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_swsound as sw  # noqa: E402

OUT = os.path.join(HERE, "..", "asm", "dbsnd_data.bin")
rnd = sw.rnd = random.Random(1993)
band, low, white, rms_level = sw.band, sw.low, sw.white, sw.rms_level
TAU = 2 * math.pi


def squash(x, drive, fade=0.15):
    """to full scale with its peaks bent over, and a fade over its last part"""
    top, n = max(abs(v) for v in x), len(x)
    return [math.tanh(drive * v / top) * min(1.0, (n - i) / (n * fade)) for i, v in enumerate(x)]


def shot(n, r):
    out, ph = [], 0.0
    hiss = band(white(n), 3200, 0.7, r)
    for i in range(n):
        t = i / r
        ph += TAU * (150 + 2900 * math.exp(-t * 24)) / r      # the bolt: a fall from 3 kHz
        out.append(math.sin(ph + 1.6 * math.sin(ph * 0.5)) * math.exp(-t * 9) + 2.4 * hiss[i] * math.exp(-t * 45)
                   + 0.9 * math.sin(TAU * 70 * t) * math.exp(-t * 14))
    return squash(out, 3.0, 0.3)


def boom(n, r):
    out, ph = [], 0.0
    a, b = low(white(n), 700, r), band(white(n), 1900, 0.8, r)
    for i in range(n):
        t = i / r
        ph += TAU * (36 + 110 * math.exp(-t * 16)) / r
        out.append(1.1 * math.sin(ph) * math.exp(-t * 8) + 4.5 * a[i] * math.exp(-t * 7) + 2.2 * b[i] * math.exp(-t * 22))
    return squash(out, 3.2, 0.3)


def throat(n, r, pitch, formants, rough, breath, drive):
    """a voice: a buzz of pitch(0-1) Hz, uneven, through the throat's formants (Hz, sharpness, level)"""
    buzz, ph, wob = [], 0.0, 0.0
    for i in range(n):
        t = i / n
        wob += 0.02 * (rnd.uniform(-1, 1) - wob)
        ph += pitch(t) * (1 + rough * 6 * wob) / r
        saw = 1 - 2 * (ph % 1.0)
        buzz.append(saw * (1 - 0.55 * rough * (int(ph) & 1)) + breath * rnd.uniform(-1, 1))
    out = [0.0] * n
    for f, q, a in formants:
        for i, v in enumerate(band(buzz, f, q, r)):
            out[i] += a * v
    env = [min(1.0, i / (0.06 * n)) * (1 - 0.55 * i / n) for i in range(n)]
    return squash([v * e for v, e in zip(out, env)], drive, 0.3)


def voice(n, r):                                # a grunt: "hargh"
    return throat(n, r, lambda t: 165 - 70 * t + 30 * math.sin(3 * t), ((680, 4, 1.0), (1150, 5, 0.9), (2500, 5, 0.5)), 0.5, 0.35, 2.6)


def roar(n, r):                                 # a brute
    return throat(n, r, lambda t: 62 + 34 * math.sin(math.pi * t) - 12 * t, ((310, 2.5, 1.0), (720, 3, 1.0), (1500, 4, 0.7), (2700, 4, 0.3)), 1.0, 0.8, 3.4)


def door(n, r):
    out, ph = [], 0.0
    hiss = band(white(n), 2300, 0.6, r)
    for i in range(n):
        t, k = i / r, i / n
        ph += (85 + 80 * k) / r                 # the motor
        v = 0.55 * (1 - 2 * (ph % 1.0)) + 0.35 * (1 - 2 * (ph * 3.02 % 1.0))
        out.append((v + 2.2 * hiss[i] * (0.35 + math.exp(-k * 9))) * min(1.0, i / 60) * (1.0 if k < 0.8 else 0.0))
    out = low(out, 2200, r)
    k0 = int(n * 0.8)                           # home: a clunk
    for i in range(k0, n):
        t = (i - k0) / r
        out[i] += 1.5 * math.sin(TAU * 74 * t) * math.exp(-t * 34) + 0.8 * rnd.uniform(-1, 1) * math.exp(-t * 130)
    return squash(out, 2.2, 0.08)


def step(n, r):
    grit = band(white(n), 1300, 0.7, r)
    return squash([math.sin(TAU * (68 + 60 * math.exp(-i / r * 60)) * i / r) * math.exp(-i / r * 42)
                   + 1.6 * grit[i] * math.exp(-i / r * 75) for i in range(n)], 2.0, 0.3)


def ping(n, r):                                 # 21 samples a turn (525 Hz: a C), looped, its envelope the chip's
    return [0.85 * (0.62 * math.sin(TAU * i / 21) + 0.27 * math.sin(TAU * 2 * i / 21) + 0.11 * math.sin(TAU * 4 * i / 21)) for i in range(n)]


def claw(n, r):
    out, x1, x2 = [], 0.0, 0.0
    for i in range(n):                          # a swing (a band that rises and falls), then flesh
        k = i / n
        f = 500 + 2400 * math.sin(math.pi * min(1.0, k * 1.6)) if k < 0.62 else 500
        g = TAU * f / r
        x1 += min(1.0, g) * (rnd.uniform(-1, 1) - x1 - 0.5 * x2)
        x2 += min(1.0, g) * x1 * 0.5
        out.append(x1 * math.sin(math.pi * min(1.0, k / 0.62)) if k < 0.62 else 0.0)
    k0 = int(n * 0.5)
    slap = low(white(n - k0), 1100, r)
    for i in range(k0, n):
        t = (i - k0) / r
        out[i] += 3.2 * slap[i - k0] * math.exp(-t * 40) + 0.8 * math.sin(TAU * 95 * t) * math.exp(-t * 36)
    return squash(out, 2.2, 0.15)


def vent(n, r):                                 # the air in the base (a loop)
    w = white(n)
    a, b = low(w, 420, r, True), band(w, 240, 3, r, True)
    m = sum(a) / n
    return rms_level([p - m + 0.8 * q for p, q in zip(a, b)], 0.36)


# the packing: 16 step sizes, each code's sign and three bits of size
STEP = [round(0.9 * 1.33 ** s, 2) for s in range(16)]
ADD = [[max(-127, min(127, round((1 if c < 8 else -1) * STEP[s] * ((c & 7) + 0.5)))) for c in range(16)] for s in range(16)]
NEXT = [[max(0, min(15, s + (-1, -1, -1, 0, 1, 2, 3, 4)[c & 7])) for c in range(16)] for s in range(16)]


def pack(x):
    """signed 8-bit samples -> codes; it never picks one that would leave 8 bits. Two steps looked ahead."""
    p, s, out, err = 0, 0, [], 0
    n = len(x)
    for i, v in enumerate(x):
        best = None
        w = x[i + 1] if i + 1 < n else v
        for c in range(16):
            q = p + ADD[s][c]
            if not -128 <= q <= 127:
                continue
            t = NEXT[s][c]
            e = (q - v) ** 2 + 0.7 * min((q + ADD[t][d] - w) ** 2 for d in range(16) if -128 <= q + ADD[t][d] <= 127)
            if best is None or e < best[0]:
                best = (e, c, q, t)
        _, c, p, s = best
        err += (p - v) ** 2
        out.append(c)
    return out, 10 * math.log10(sum(v * v for v in x) / max(1, err))


def main():
    sounds = (("shot", shot(3400, 14000)), ("boom", boom(3900, 10000)), ("voice", voice(2900, 9000)), ("roar", roar(4300, 9000)),
              ("door", door(3000, 8000)), ("step", step(800, 9000)), ("ping", ping(420, 11025)), ("claw", claw(1700, 10000)), ("vent", vent(1900, 8000)))
    loops = {"ping": 336, "vent": 0}
    data, at = [], {}
    for name, x in sounds:
        b = [max(-127, min(127, round(v * 125))) for v in x]
        if name not in loops:
            b += [0] * 24                       # (a one-shot goes round in silence at its end)
        at[name] = (0x80 + len(data), len(b), loops.get(name, len(b) - 12))
        data += b + [0, 0]                      # (the packing looks one sample ahead: not into the next sound)
    data += [0] * (len(data) & 1)
    codes, snr = pack(data)
    held, rings = bytes((0, 0xF0, 0x00, 0xFF, 0)), bytes((0, 0xF6, 0xF6, 0xFF, 0))   # (rings: it dies away)
    head = b""
    for name, _ in sounds:
        a, n, loop = at[name]
        a, end = a + sw.RAM, 0x10000 - n
        head += bytes((a >> 16, a >> 8 & 255, a & 255, loop >> 8, loop & 255, end >> 8, end & 255)) + (rings if name == "ping" else held)
    assert len(head) <= 0x7C
    blob = bytes(v & 255 for r in ADD for v in r) + bytes(t * 16 for r in NEXT for t in r)
    blob += head.ljust(0x7C, b"\0") + b"DBS1"
    blob += bytes(codes[i] << 4 | codes[i + 1] for i in range(0, len(codes), 2))
    open(OUT, "wb").write(blob)
    print("%s: %d bytes for %d samples, packed %.0f dB over the noise" % (os.path.normpath(OUT), len(blob), len(data), snr), {k: v[1] for k, v in at.items()})


if __name__ == "__main__":
    main()
