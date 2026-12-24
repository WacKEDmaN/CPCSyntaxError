"""The card in control of the CPC's bus (|BPUT |BGET |BFILL |BUS), headless, on a 464, a 664 and a 6128.

Each case types a BASIC program, runs it, and checks the RAM it leaves; the emulator's referee
(CPCSE_UB_BUSLOG=1) counts any rule of src/ultraboost/cpcbus.c broken.
Usage: python -I tools/tests/ultraboost_bus.py [cpcse.exe] [out folder]        (about a minute; six at a time)
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
EMU = os.path.normpath(os.path.join(HERE, "..", ".."))
EXE = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(EMU, "build", "cpcse.exe" if os.name == "nt" else "cpcse"))
OUT = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else "ultraboost_bus_out")
os.makedirs(OUT, exist_ok=True)
DSK = os.path.join(EMU, "examples", "ultraboost", "ultraboost.dsk")

COPY = [
    "10 MEMORY &3FFF:R%=9:V%=0",
    "20 FOR I=0 TO 255:POKE &8000+I,(I*7+3) AND 255:NEXT",
    "30 FOR I=0 TO 47:POKE &C7D0+I,I+100:NEXT",
    "40 |BGET,0,&8000,256:|BPUT,0,&9000,256",
    "50 |BGET,2,&C7D0,48:|BPUT,2,&9400,48",
    "60 |BGET,3,&170,64:|BPUT,3,&9500,64",
    "70 T=TIME:|BFILL,&4000,&4000,&3C:T=TIME-T:POKE &9600,T",
    "80 T=TIME:|BGET,5,&4000,&4000:T=TIME-T:POKE &9601,T",
    "90 T=TIME:|BPUT,5,&4000,&4000:T=TIME-T:POKE &9602,T",
    "100 |BUS,@R%:POKE &9603,R%",
    "110 |BFILL,&4000,256,&77,4:POKE &9604,PEEK(&4000)",
    "120 IF R%=2 THEN OUT &7F00,&C4:V%=PEEK(&4000):OUT &7F00,&C0:POKE &9605,V%",
    "130 |BPUT,0,&5000,256,6:|BGET,6,&5000,256,6:|BPUT,6,&9700,256",
    "140 |BPUT,200,&5000,1:|BFILL,&5000,1,1,9:|BFILL,&5000,1:|BPUT,255,&5000,1",
    "150 POKE &9606,170",
]
CANVAS = [
    "10 MEMORY &3FFF:MODE 1:|CANVAS,12:|CCLS",
    "20 |CBOX,20,20,100,60,1:|CLINE,0,0,319,199,2",
    "30 |BPUT,255,&4000,&4000:|CSHOW",
    "40 GOTO 40",
]
TAPE = [
    "10 MEMORY &3FFF:POKE &9000,1:CALL &BC6E:T=TIME",
    "20 |BFILL,&9000,1,2:T=(TIME-T)/300:POKE &9001,PEEK(&9000):POKE &9002,T*10",
    "30 CALL &BC71:|BFILL,&9000,1,3:POKE &9003,170",
]
NONE = [
    "10 MEMORY &3FFF:R%=9:POKE &9000,1:|BUS,@R%:POKE &9001,R%",
    "20 |BFILL,&9000,1,2:|BUS:POKE &9003,170",
]
# 200 fills of 16K queued (nine seconds and more of holds), by machine code, and a file loaded while they go on
DISC = [
    "10 MEMORY &3FFF",
    "20 FOR I=&9000 TO &9035:READ B$:POKE I,VAL(\"&\"+B$):NEXT:CALL &9000",
    "30 LOAD\"SELFTEST.BAS\"",
    "40 DATA 16,C8,21,30,90,01,40,FF,3E,EA,ED,79,0C,1E,06,7E,23,ED,79,1D,20,F9,15,20,E9,C9",
    "50 DATA 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,40,0,40,55,FF",
]


PLAIN = [DISC[0], DISC[1].replace(":CALL &9000", "")] + DISC[2:]


# the same with a file saved and loaded back, after a wait that differs from run to run
SAVE = [DISC[0]] + ["15 FOR I=&8000 TO &8FFF STEP 7:POKE I,I AND 255:NEXT"] + [DISC[1]] + [
    "25 FOR I=1 TO %d:NEXT", "30 SAVE\"T\",B,&8000,&1000:LOAD\"T\",&9100:POKE &9050,170"] + DISC[3:]


def run(name, model, program, frames, extra=(), env=None):
    typed = "\\n".join(program) + "\\nRUN\\n"
    base = os.path.join(OUT, name + "_" + model)
    cmd = [EXE, "--shot", base + ".bmp", "--model", model, "--frames", str(frames), "--ultraboost", "--ultraboost-roms", os.path.join(EMU, "roms", "ultraboost"),
           "--dumpram", base + ".ram", "--type", typed] + list(extra)
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=280, cwd=EMU,
                       env=dict(os.environ, CPCSE_UB_BUSLOG="1", **(env or {})))
    m = re.search(r"\[bus\] (.*)", r.stdout)
    ref = dict((k, int(v)) for k, v in re.findall(r"(\w+)=(-?\d+)", m.group(1))) if m else {}
    return r.returncode, open(base + ".ram", "rb").read(), ref


failures = 0
GAP = 250


def check(label, got, want):
    global failures
    ok = want(got) if callable(want) else got == want
    failures += not ok
    show = got if len(str(got)) < 60 else str(got)[:57] + "..."
    print("  %-44s %-4s %s" % (label, "ok" if ok else "FAIL", show))


def referee(r, holds=True):
    check("the bus was taken", r.get("holds", 0) > 0, holds)
    check("longest hold, us (1000 at most, and a bit)", r.get("longest", -1), lambda v: v <= 1010)
    check("shortest gap, us (%d)" % GAP, r.get("shortest_gap", -1), lambda v: v == -1 or v >= GAP - 5)
    for k in ("lost_ints", "in_disc", "in_tape", "not_put_back", "bad_port", "outside"):
        if r.get(k, 0):
            check(k, r[k], 0)


if __name__ == "__main__":
    models = ("cpc464", "cpc664", "cpc6128")
    jobs = {}
    with ThreadPoolExecutor(6) as ex:
        for m in models:
            jobs["copy", m] = ex.submit(run, "copy", m, COPY, 2600)
            jobs["canvas", m] = ex.submit(run, "canvas", m, CANVAS, 1200)
            jobs["tape", m] = ex.submit(run, "tape", m, TAPE, 1300)
            jobs["none", m] = ex.submit(run, "none", m, NONE, 900, (), {"CPCSE_UB_NOBUS": "1"})
        for m in models[1:]:
            jobs["plain", m] = ex.submit(run, "plain", m, PLAIN, 2600, ("--disk", DSK))
            for k in range(3):
                own = os.path.join(OUT, "save%d_%s.dsk" % (k, m))       # (its own disc: it is written)
                shutil.copy(os.path.join(EMU, "examples", "ultraboost", "speedway.dsk"), own)
                prog = [l % (1 + 37 * k) if "%d" in l else l for l in SAVE]
                jobs["save%d" % k, m] = ex.submit(run, "save%d" % k, m, prog, 2900, ("--disk", own))
            jobs["disc", m] = ex.submit(run, "disc", m, DISC, 2600, ("--disk", DSK))
    pat = bytes((i * 7 + 3) & 255 for i in range(256))
    for (name, m), f in jobs.items():
        code, ram, ref = f.result()
        big = m == "cpc6128"
        print("%s on %s   %s" % (name, m, ref))
        check("exit code", code, 0)
        if name == "copy":
            check("ran to its end", ram[0x9606], 170)
            check("RAM -> card -> RAM", ram[0x9000:0x9100] == pat, True)
            check("the RAM under the BASIC ROM", ram[0x9400:0x9430] == bytes(range(100, 148)), True)
            check("the RAM under the firmware's ROM", ram[0x9500:0x9540] == ram[0x170:0x1B0], True)
            check("16K filled", ram[0x4100:0x5000] + ram[0x5100:0x8000] == b"\x3C" * 0x3E00, True)
            for i, k in enumerate(("fill", "get", "put")):
                check("16K %s, ms" % k, round(ram[0x9600 + i] / 0.3, 1), lambda v: 25 < v < 80)
            check("|BUS says", ram[0x9603], 2 if big else 1)
            check("main RAM after a fill of bank 4", ram[0x4000], 0x3C)
            if big:
                check("bank 4 filled", ram[0x9605], 0x77)
                check("bank 6 there and back", ram[0x9700:0x9800] == pat, True)
        elif name == "canvas":
            check("the canvas and |CSHOW the same", ram[0x4000:0x8000] == ram[0xC000:0x10000], True)
            check("something drawn", sum(b != 0 for b in ram[0x4000:0x8000]), lambda v: v > 300)
        elif name == "tape":
            check("not while the motor runs", ram[0x9001], 1)
            check("gave up after, s", ram[0x9002] / 10, lambda v: 1.9 <= v <= 2.3)
            check("done once it is off", (ram[0x9000], ram[0x9003]), (3, 170))
        elif name == "none":
            check("|BUS says 0, nothing written", (ram[0x9001], ram[0x9000], ram[0x9003]), (0, 1, 170))
        elif name == "disc":
            check("filled", ram[0x4000:0x8000] == b"\x55" * 0x4000, True)
            check("holds with the drive turning", ref["drive_on"], lambda v: v > 200)
            want = jobs["plain", m].result()[1]
            n = 0                                   # the length of the program BASIC has: its lines' links
            while want[0x170 + n] | want[0x171 + n]:
                n += want[0x170 + n] | want[0x171 + n] << 8
            check("the file's length in BASIC, bytes", n, lambda v: v > 2000)
            check("it came in right", ram[0x170:0x170 + n] == want[0x170:0x170 + n], True)
        elif name.startswith("save"):
            check("saved and loaded to the end", ram[0x9050], 170)
            check("the same bytes back", ram[0x8000:0x9000] == ram[0x9100:0xA100] and any(ram[0x9100:0xA100]), True)
            check("holds with the drive turning", ref["drive_on"], lambda v: v > 200)
        referee(ref, name not in ("none", "plain"))
    print("FAILURES", failures)
    raise SystemExit(failures != 0)
