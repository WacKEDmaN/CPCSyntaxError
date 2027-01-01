"""Headless tests of the Ultraboost card's HDMI sound (no window opens).

Each case types a BASIC program and records the sound of the run (--wav); the last second is
measured. The expected pitches come from the chips' own formulas, not from the emulator:
  OPL4 FM   f = F-number * 49516 / 2^(20 - block)    (582, block 4: 439.7 Hz)
  PlayCity  f = clock / (16 * period)      (250 at 2 MHz: 500 Hz)
Usage: python -I tools/tests/ultraboost_sound.py [cpcse.exe] [out folder]
"""
import math
import os
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
EXE = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "cpcse.exe" if os.name == "nt" else "cpcse"))
ROMS = os.path.join(ROOT, "roms", "ultraboost")
OUT = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else "ultraboost_sound_out")
os.makedirs(OUT, exist_ok=True)
CARD = ["--ultraboost", "--ultraboost-roms", ROMS]

def fm(rv):
    """BASIC lines that write FM registers (bank 1 from &100)"""
    outs = ["OUT &%X,%d:OUT &%X,%d" % (0xFFC4 + (r >> 8) * 2, r & 255, 0xFFC5 + (r >> 8) * 2, v) for r, v in rv]
    return "".join(":".join(outs[i:i + 4]) + "\\n" for i in range(0, len(outs), 4))


# OPL3 mode; channel 0: its two operators side by side, the first one silent, the second a sine at full level
NOTE = ((0x20, 0x21), (0x23, 0x21), (0x40, 0x3F), (0x43, 0), (0x60, 0xF0), (0x63, 0xF0), (0x80, 0x0F), (0x83, 0x0F), (0xA0, 582 & 255))
OPL = fm(((0x105, 1), (0xC0, 0x31)) + NOTE + ((0xB0, 0x30 | 582 >> 8),))
LEFT = fm(((0x105, 1), (0xC0, 0x11)) + NOTE + ((0xB0, 0x30 | 582 >> 8),))
# PlayCity's first chip: tone A period 250, tone A only in the mixer, full level
PC = "".join("OUT &F984,%d:OUT &F884,%d\\n" % rv for rv in ((0, 250), (1, 0), (7, 62), (8, 15)))


SW = ["--disk", os.path.join(ROOT, "examples", "ultraboost", "speedway.dsk"), "--disc-instant"]
SW_RUN = 'tRUN"SPEEDWAY";kEnter;w500;t1;w900;t ;w1500'


DB = ["--disk", os.path.join(ROOT, "examples", "ultraboost", "darkbase.dsk"), "--disc-instant"]
DB_RUN = 'tRUN"DARKBASE";kEnter;w900;t ;w200;tidinf;w50'


CF = ["--m4", os.path.join(ROOT, "examples", "ultraboost", "disk_flight")]
CF_RUN = 'w100;tRUN"COAST";kEnter;w900;t ;w600'


def record(job):
    name, typed, extra, frames = job
    wav = os.path.join(OUT, name + ".wav")
    r = subprocess.run([EXE, "--shot", os.path.join(OUT, name + ".bmp"), "--model", "cpc6128", "--frames", str(frames),
                        "--type", typed, "--wav", wav] + extra, capture_output=True, text=True, timeout=300, cwd=ROOT)
    if r.returncode != 0:
        raise SystemExit("%s: cpcse exit %d\n%s%s" % (name, r.returncode, r.stdout, r.stderr))
    b = open(wav, "rb").read()
    channels, rate = struct.unpack_from("<HI", b, b.index(b"fmt ") + 10)
    at = b.index(b"data") + 8
    s = struct.unpack("<%dh" % ((len(b) - at) // 2), b[at:at + (len(b) - at) // 2 * 2])
    last = s[-rate * channels:]
    sides = [last[c::channels] for c in (0, channels - 1)]
    means = [sum(x) / len(x) for x in sides]
    return name, rate, [[v - m for v in x] for x, m in zip(sides, means)]


def rms(x):
    return math.sqrt(sum(v * v for v in x) / len(x))


def tone(x, rate, f):
    """the amplitude of the sine at f in x (Goertzel over whole-second samples)"""
    c = s = 0.0
    for i, v in enumerate(x):
        a = 2 * math.pi * f * i / rate
        c += v * math.cos(a)
        s += v * math.sin(a)
    return 2 * math.hypot(c, s) / len(x)


def pitch(x, rate, around):
    """the strongest whole frequency within 6% of `around`"""
    span = range(int(around * 0.94), int(around * 1.06) + 1, 2)
    return max(span, key=lambda f: tone(x[:rate // 2], rate, f))


JOBS = [("opl", OPL, CARD, 500), ("opl_nocard", OPL, [], 500), ("opl_off", OPL + "|CFG,6,0\\n", CARD, 500),
        ("opl_left", LEFT, CARD, 500), ("opl_other", OPL, ["--opl4"], 500),
        ("pc_card", PC, CARD, 300), ("pc_both", PC, CARD + ["--playcity"], 300), ("pc_only", PC, ["--playcity"], 300),
        ("music", 'RUN"MUSIC\\n1\\n', CARD + ["--disk", os.path.join(ROOT, "examples", "ultraboost", "music.dsk")], 1800),
        # SPEEDWAY at Indianapolis, the player's car left on the line: its engine alone, and the same on the AY (S)
        ("speedway", "", CARD + SW + ["--mouse", SW_RUN], 10), ("speedway_ay", "", CARD + SW + ["--mouse", SW_RUN + ";ts;w100"], 10),
        # DARK BASE: standing still, then firing without a stop (the cheat IDINF); its ending's tune
        ("dark_still", "", CARD + DB + ["--mouse", DB_RUN + ";w100"], 10), ("dark_fire", "", CARD + DB + ["--mouse", DB_RUN + ";j16,100"], 10),
        ("dark_end", "", CARD + DB + ["--mouse", DB_RUN + ";tidend;w900"], 10),
        # COAST FLYER on the runway: the engine idling, at full power, idling on the AY
        ("coast_idle", "", CARD + CF + ["--mouse", CF_RUN + ";w100"], 10), ("coast_power", "", CARD + CF + ["--mouse", CF_RUN + ";kKeyQ,170"], 10),
        ("coast_ay", "", CARD + CF + ["--mouse", CF_RUN + ";ts;w100"], 10)]
failures = 0


def check(ok, text):
    global failures
    failures += 0 if ok else 1
    print("  %-5s %s" % ("ok" if ok else "FAIL", text))


with ThreadPoolExecutor(4) as pool:
    got = {n: (rate, sides) for n, rate, sides in pool.map(record, JOBS)}
level = {n: [rms(x) for x in sides] for n, (rate, sides) in got.items()}
rate, sides = got["opl"]
p = pitch(sides[0], rate, 440)
check(abs(p - 440) <= 2 and min(level["opl"]) > 100, "OPL4 FM, F-number 582 in block 4: %d Hz (440), level %d left, %d right" % (p, *level["opl"]))
check(abs(level["opl"][0] - level["opl"][1]) < 0.05 * level["opl"][0], "both sides on: it is in the middle")
check(level["opl_left"][0] > 100 and level["opl_left"][1] < 5, "left only: %d left, %d right" % tuple(level["opl_left"]))
rate, sides = got["opl_other"]
q = pitch(sides[0], rate, 440)
check(abs(q - p) <= 2, "the emulator's own OPL4 card (other code) plays the same note: %d Hz" % q)
check(abs(level["opl"][0] / level["opl_other"][0] - 1) < 0.1, "and as loud (%d; that card %d)" % (level["opl"][0], level["opl_other"][0]))
check(max(level["opl_nocard"]) < 5, "no card: the same OUTs are silent (%d)" % max(level["opl_nocard"]))
check(max(level["opl_off"]) < 5, "|CFG,6,0 turns the HDMI sound off (%d)" % max(level["opl_off"]))
rate, sides = got["pc_card"]
p = pitch(sides[1], rate, 500)
check(abs(p - 500) <= 2, "PlayCity through the card alone, period 250 at 2 MHz: %d Hz (500), level %d left, %d right" % (p, *level["pc_card"]))
both, only = max(level["pc_both"]), max(level["pc_only"])
check(only > 100 and abs(both - only) < 0.05 * only, "with a PlayCity fitted too, it is heard once, not twice (%d; PlayCity alone %d)" % (both, only))
check(max(level["music"]) > 100, 'RUN"MUSIC", song 1 plays (level %d left, %d right)' % tuple(level["music"]))
rate, sides = got["speedway"]
p, l, r = pitch(sides[0], rate, 91), *level["speedway"]   # (F-number 960 in block 1: 90.7 Hz); the other cars are heard a little to one side,
# and their phase against it is from the moment of the start: 540 to 730, the sides up to 11 % apart
check(abs(p - 91) <= 2 and l > 100 and abs(l - r) < 0.15 * l, "SPEEDWAY's engine idles on the OPL4: %d Hz (91), level %d left, %d right" % (p, l, r))
rate, sides = got["speedway_ay"]
p, l, r = pitch(sides[0], rate, 108), *level["speedway_ay"]   # (period 580 at 1 MHz: 107.8 Hz, on the left)
check(abs(p - 108) <= 2 and l > 2 * r, "and with S on the AY: %d Hz (108), level %d left, %d right" % (p, l, r))
check(min(level["dark_fire"]) > 4 * max(*level["dark_still"], 20), "DARK BASE's gun: level %d, standing still %d" % (level["dark_fire"][0], level["dark_still"][0]))
check(min(level["dark_end"]) > 100, "and its ending's tune plays (level %d left, %d right)" % tuple(level["dark_end"]))
check(min(level["coast_idle"]) > 50 and min(level["coast_power"]) > 1.2 * min(level["coast_idle"]),
      "COAST FLYER's engine: level %d idling, %d at full power" % (level["coast_idle"][0], level["coast_power"][0]))
check(max(level["coast_ay"]) > 50 and abs(level["coast_ay"][0] - level["coast_ay"][1]) > 20, "and with S on the AY (level %d left, %d right)" % tuple(level["coast_ay"]))
print("%d FAILED" % failures if failures else "all passed")
sys.exit(1 if failures else 0)
