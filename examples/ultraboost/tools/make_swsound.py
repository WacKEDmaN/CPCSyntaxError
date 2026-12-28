"""SPEEDWAY's sampled sounds, worked out here (nothing recorded): asm/swsnd_data.bin, sent to the
OPL4's sample memory by asm/swsnd.asm (SWSND.BIN). The engines are FM: speedway_sound.inc.

  &000  the headers of waves 384-389 (12 bytes each), then "SWS1" at &060 (SPEEDWAY.BAS looks for it)
  &080  the samples, 8 bits signed: the crash (13 kHz), glass (16 kHz), tyres (14 kHz, a loop),
        noise (a loop; its pitch makes it wind, grass or a scrape), the crowd (13 kHz, a loop)

A loop is a filter run round the same noise until it settles, so its end meets its start.
Usage: python -I make_swsound.py   (writes ../asm/swsnd_data.bin; always the same bytes)
"""
import math
import os
import random

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "asm", "swsnd_data.bin")
RAM = 0x200000                                  # where the OPL4's sample RAM starts
rnd = random.Random(500)


def band(x, f, q, rate, loop=False):
    """x through a band-pass (two poles) at f Hz; loop: round and round x until it settles"""
    w = 2 * math.pi * f / rate
    a = math.sin(w) / (2 * q)
    b0, a1, a2 = a / (1 + a), -2 * math.cos(w) / (1 + a), (1 - a) / (1 + a)
    x1 = x2 = y1 = y2 = 0.0
    for _ in range(4 if loop else 1):
        y = []
        for v in x:
            o = b0 * (v - x2) - a1 * y1 - a2 * y2
            x2, x1, y2, y1 = x1, v, y1, o
            y.append(o)
    return y


def low(x, f, rate, loop=False):
    k, o = 1 - math.exp(-2 * math.pi * f / rate), 0.0
    for _ in range(4 if loop else 1):
        y = []
        for v in x:
            o += k * (v - o)
            y.append(o)
    return y


def white(n):
    return [rnd.uniform(-1, 1) for _ in range(n)]


def level(x, peak=1.0):
    m = max(abs(v) for v in x)
    return [v * peak / m for v in x]


def rms_level(x, r):
    """to an RMS of r, its peaks bent over (a loop has to be even, not just under full scale)"""
    m = math.sqrt(sum(v * v for v in x) / len(x))
    return [math.tanh(v * r / m) for v in x]


def crash(n, rate):
    out = [0.0] * n
    # the hit, a second one, and the car coming down: each a thump, crushed metal and ringing panels
    for at, loud in ((0.0, 1.0), (0.13, 0.55), (0.34, 0.7), (0.55, 0.3)):
        i0, m = int(at * rate), n - int(at * rate)
        ph = 0.0
        body = low(band(white(m), 420, 0.6, rate), 2600, rate)
        tear = band(white(m), 2100, 1.2, rate)
        modes = [(rnd.uniform(180, 900) if k < 6 else rnd.uniform(900, 4600), rnd.uniform(5, 22), rnd.uniform(0.3, 1)) for k in range(16)]
        for i in range(m):
            t = i / rate
            ph += 2 * math.pi * (38 + 95 * math.exp(-t * 28)) / rate
            v = 1.3 * math.sin(ph) * math.exp(-t * 11)
            v += 3.6 * body[i] * math.exp(-t * 7)
            v += 1.8 * tear[i] * math.exp(-t * 10)
            v += 0.22 * sum(a * math.sin(6.2831853 * f * t) * math.exp(-t * d) for f, d, a in modes)
            out[i0 + i] += loud * v * min(1.0, t * 900)
    # bits crunching all through it
    for _ in range(70):
        i0 = int(rnd.random() ** 1.6 * 0.8 * n)
        f, a, d = rnd.uniform(600, 4200), rnd.uniform(0.1, 0.5), rnd.uniform(60, 220)
        for i in range(min(n - i0, int(rate * 0.06))):
            t = i / rate
            out[i0 + i] += a * math.sin(6.2831853 * f * t + 3 * rnd.random()) * math.exp(-t * d) * math.exp(-i0 / n * 1.5)
    top = max(abs(v) for v in out)
    out = level([math.tanh(5.0 * v / top) for v in out])
    fade = n // 6
    return [v * min(1.0, (n - i) / fade) for i, v in enumerate(out)]


def glass(n, rate):
    out = [0.0] * n
    for _ in range(75):
        i0 = int(rnd.random() ** 1.8 * 0.85 * n)
        f, a, d = rnd.uniform(2400, 7600), rnd.uniform(0.15, 1), rnd.uniform(25, 120)
        for i in range(n - i0):
            t = i / rate
            e = math.exp(-t * d)
            if e < 0.004:
                break
            out[i0 + i] += a * e * (math.sin(6.2831853 * f * t) + 0.5 * math.sin(6.2831853 * f * 1.47 * t))
    hiss = band(white(n), 5200, 0.8, rate)
    out = level([v + 2.0 * h * math.exp(-i / rate * 14) for i, (v, h) in enumerate(zip(out, hiss))])
    return [math.tanh(1.5 * v) * min(1.0, (n - i) / (n / 5)) for i, v in enumerate(out)]


def tyres(n, rate):
    # rubber letting go: three narrow bands and the hiss under them
    w = white(n)
    a, b, c, d = (band(w, f, q, rate, True) for f, q in ((910, 26), (1130, 30), (2050, 18), (1500, 0.7)))
    a, b, c, d = (rms_level(v, 0.3) for v in (a, b, c, d))
    return rms_level([p + 0.8 * q + 0.45 * r + 0.4 * s for p, q, r, s in zip(a, b, c, d)], 0.42)


def noise(n, rate):
    w = white(n)
    a, b = low(w, 1500, rate, True), band(w, 700, 0.5, rate, True)
    m = sum(a) / n
    return rms_level([p - m + 0.7 * q for p, q in zip(a, b)], 0.36)


def crowd(n, rate):
    # many voices: bands where speech is, each swelling in its own time (whole times round the loop)
    out = [0.0] * n
    for f in (280, 430, 610, 850, 1200, 1700):
        k, p = rnd.randint(1, 3), rnd.random()
        v = rms_level(band(white(n), f, 4, rate, True), 0.3)
        for i in range(n):
            out[i] += v[i] * (0.7 + 0.3 * math.sin(6.2831853 * (k * i / n + p))) * (500 / (f + 200))
    return rms_level(out, 0.38)


def byte(x):
    return bytes(max(-127, min(127, round(v * 127))) & 255 for v in x)


def main():
    crash_, glass_, tyres_ = crash(11800, 13000), glass(4600, 16000), tyres(3400, 14000)
    noise_, crowd_ = noise(2600, 13000), crowd(3000, 13000)
    data, at = b"", {}
    for name, x, loop in (("crash", crash_, 0), ("glass", glass_, 0), ("tyres", tyres_, 1), ("noise", noise_, 1), ("crowd", crowd_, 1)):
        b = byte(x) if loop else byte(x) + bytes(32)   # (a one-shot goes round in silence at its end)
        at[name] = (0x80 + len(data), len(b), 0 if loop else len(b) - 16)
        data += b
    # the envelope: at once up (AR 15), held (D1R 0), down at once (RR 15); the pop's falls (D1R 9)
    held, falls = bytes((0, 0xF0, 0x00, 0xFF, 0)), bytes((0, 0xF9, 0xF9, 0xFF, 0))
    head = b""
    for name, env in (("crash", held), ("glass", held), ("tyres", held), ("noise", held), ("noise", falls), ("crowd", held)):
        a, n, loop = at[name]
        a += RAM
        end = 0x10000 - n
        head += bytes((a >> 16, a >> 8 & 255, a & 255, loop >> 8, loop & 255, end >> 8, end & 255)) + env
    blob = head.ljust(0x60, b"\0") + b"SWS1"
    blob = blob.ljust(0x80, b"\0") + data
    open(OUT, "wb").write(blob)
    print("%s: %d bytes" % (os.path.normpath(OUT), len(blob)), {k: v[1] for k, v in at.items()})


if __name__ == "__main__":
    main()
