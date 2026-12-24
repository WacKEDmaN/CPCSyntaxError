"""|SCOPE (the sound drawn on the V9990 by the card), headless: looks for its colours in the HDMI picture.

Usage: python -I tools/tests/ultraboost_scope.py [cpcse.exe] [out folder]      (under a minute, six at a time; pictures in out/scope)
"""
import os
import shutil
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
EMU = os.path.normpath(os.path.join(HERE, "..", ".."))
EXE = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(EMU, "build", "cpcse.exe" if os.name == "nt" else "cpcse"))
CPC = os.path.join(EMU, "examples", "ultraboost")
OUT = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else "ultraboost_scope_out")
os.makedirs(OUT, exist_ok=True)

SND = "SOUND 1,239,3000,12:SOUND 2,119,3000,9:SOUND 4,0,3000,10,0,0,5"
PC = ":".join("OUT &F9%02X,%d:OUT &F8%02X,%d" % (s, r, s, v) for s in (0x84, 0x88) for r, v in ((0, 200), (1, 1), (7, 62), (8, 12)))
CYAN, ORANGE, YELLOW, PINK, GREEN, BLUE = "cyan", "orange", "yellow", "pink", "green", "blue"


def kind(r, g, b):                              # a dot's colour, roughly (the bars' greens apart from the waves' colours)
    if b > 200 and g > 200 and r < 60: return CYAN
    if r > 200 and 110 < g < 200 and b < 60: return ORANGE
    if r > 200 and g > 200 and b < 60: return YELLOW
    if r > 200 and b > 200 and 80 < g < 180: return PINK
    if g > 150 and r < 170 and b < 60: return GREEN
    if b > 150 and r < 60 and g < 60: return BLUE
    return None


def picture(path):
    b = open(path, "rb").read()
    at, w, h, bpp = struct.unpack_from("<I", b, 10)[0], *struct.unpack_from("<ii", b, 18), struct.unpack_from("<H", b, 28)[0] // 8
    n = {}
    for i in range(at, at + abs(w * h) * bpp, bpp):
        k = kind(b[i + 2], b[i + 1], b[i])
        n[k] = n.get(k, 0) + 1
    return n, b[at:]


# (the 464 has no drive: an M4 board with the disc's files)
def unpack(dsk, folder):                  # a DATA format disc's files into a folder
    d = open(dsk, "rb").read()
    ext, pos, sec, files = d[:8] == b"EXTENDED", 256, {}, {}
    for t in range(d[0x30]):
        size = d[0x34 + t] * 256 if ext else d[0x32] | d[0x33] << 8
        if not size: continue
        p = pos + 256
        for s in range(d[pos + 0x15]):
            i = d[pos + 0x18 + s * 8:pos + 0x20 + s * 8]
            n = i[6] | i[7] << 8 if ext else 128 << i[3]
            sec[d[pos + 0x10], i[2]] = d[p:p + n]; p += n
        pos += size
    flat = b"".join(sec[k] for k in sorted(sec))
    for e in range(0, 2048, 32):
        x = flat[e:e + 32]
        if x[0] == 0: files.setdefault(bytes(c & 127 for c in x[1:12]).decode("latin1"), []).append((x[12] + 32 * x[14], x[15], x[16:32]))
    for n, l in files.items():
        with open(os.path.join(folder, (n[:8].strip() + "." + n[8:].strip()).rstrip(".")), "wb") as f:
            for _, rc, blocks in sorted(l): f.write(b"".join(flat[b * 1024:b * 1024 + 1024] for b in blocks if b)[:rc * 128])


def run(name, model, typed, frames, disc=None, program=None):
    base = os.path.join(OUT, name)
    if program: typed = "\\n".join(program) + "\\nRUN\\n"
    cmd = [EXE, "--shot", base + ".bmp", "--hdmi-shot", base + "_gfx.bmp", "--model", model, "--frames", str(frames),
           "--ultraboost", "--ultraboost-roms", os.path.join(EMU, "roms", "ultraboost"), "--wav", base + ".wav"]
    if disc and model == "cpc464":
        m4 = os.path.join(OUT, "m4_" + name)
        shutil.rmtree(m4, ignore_errors=True)
        os.makedirs(m4)
        unpack(os.path.join(CPC, disc), m4)
        cmd += ["--m4", m4]
    elif disc: cmd += ["--disk", os.path.join(CPC, disc), "--disc-instant"]
    r = subprocess.run(cmd + ["--type", typed], cwd=EMU, capture_output=True, text=True, timeout=280)
    if r.returncode: return {}, b""
    return picture(base + "_gfx.bmp")


tex = open(os.path.join(CPC, "disk", "TEXCUBE.BAS")).read().replace("\r", "").split("\n")
tex = [l for l in tex if l.strip() and not l.startswith(("10 ", "20 ", "30 ", "1000", "1040")) and "\x1a" not in l]
tex = [l.replace("150 IF INKEY$=\"\" THEN 120", "150 IF A<>100 THEN 120").replace("160 |MTEX", "160 GOTO 160'") for l in tex]
tex = [l for l in tex if not l.startswith("140 ")]   # (no frame rate: the two pictures must be the same)
tex.insert(4, "105 |GMODEL,0,0,0,0,128,110,110,0:|GCLS,0")    # (what the scope drew before the first texture stopped it: cleared)
on = tex + ["102 |SCOPE,3:FOR I=1 TO 500:NEXT"]
JOBS = {
    "psg": ("cpc6128", None, 700, None, ["10 |GFX:|SCOPE,1", "20 " + SND, "30 GOTO 30"]),
    "playcity": ("cpc6128", None, 800, None, ["10 |GFX:|SCOPE,3", "20 " + PC, "25 " + SND, "30 GOTO 30"]),
    "bits16": ("cpc6128", None, 700, None, ["10 |GFX,16:|SCOPE,3", "20 " + SND, "30 GOTO 30"]),
    "box": ("cpc6128", None, 700, None, ["10 |GFX:|GCLS,3:|SCOPE,3,40,30,160,120", "20 " + SND, "30 GOTO 30"]),
    "pages": ("cpc6128", None, 700, None, ["10 |GFX:|GBUF,1:|SCOPE,2", "20 " + SND, "30 |GFLIP:GOTO 30"]),
    "off": ("cpc6128", None, 800, None, ["10 |GFX:|SCOPE,3", "20 " + SND, "30 FOR I=1 TO 2000:NEXT:|SCOPE,0:|GCLS,3", "40 GOTO 40"]),
    "gfx": ("cpc6128", None, 800, None, ["10 |GFX:|SCOPE,3", "20 " + SND, "30 FOR I=1 TO 2000:NEXT:|GFX:|GCLS,3", "40 GOTO 40"]),
    "tex_off": ("cpc6128", None, 3500, None, tex),
    "tex_on": ("cpc6128", None, 3500, None, on),
    "song_464": ("cpc464", 'RUN"MUSIC"\\n1\\n', 1800, "music.dsk", None),
    "song_664": ("cpc664", 'RUN"MUSIC"\\n1\\n', 1500, "music.dsk", None),
    "song_6128": ("cpc6128", 'RUN"MUSIC"\\n1\\n', 1500, "music.dsk", None),
    "song_none": ("cpc6128", 'RUN"MUSIC"\\n1\\n0', 1500, "music.dsk", None),
}
failures = 0


def check(label, got, want):
    global failures
    failures += not want
    print("  %-46s %-4s %s" % (label, "ok" if want else "FAIL", got))


with ThreadPoolExecutor(6) as ex:
    jobs = {n: ex.submit(run, n, j[0], j[1], j[2], j[3], j[4]) for n, j in JOBS.items()}
pic = {n: j.result() for n, j in jobs.items()}
n = {k: {c: v for c, v in p[0].items() if c} for k, p in pic.items()}
check("the CPC's own three channels", n["psg"], n["psg"].get(YELLOW, 0) > 1000)
check("PlayCity's, and the spectrum", n["playcity"], n["playcity"].get(PINK, 0) > 500 and n["playcity"].get(YELLOW, 0) > 500 and n["playcity"].get(GREEN, 0) > 1000)
check("16 bits a dot", n["bits16"], n["bits16"].get(YELLOW, 0) > 500 and n["bits16"].get(GREEN, 0) > 1000)
check("in a box, the rest left alone", n["box"], n["box"].get(BLUE, 0) > 50000 and n["box"].get(YELLOW, 0) > 300)
check("double buffered", n["pages"], n["pages"].get(GREEN, 0) > 2000)
for k in ("off", "gfx"):
    check("stopped by " + {"off": "|SCOPE,0", "gfx": "|GFX"}[k], n[k], set(n[k]) == {BLUE})
check("textured drawing stops it, and is right", len(pic["tex_on"][1]), pic["tex_on"][1] == pic["tex_off"][1] and len(n["tex_on"]) > 1)
for m in ("464", "664", "6128"):
    check("the player on a " + m, n["song_" + m], n["song_" + m].get(CYAN, 0) > 2000 and n["song_" + m].get(GREEN, 0) > 2000)
check("the player, key 0: nothing drawn", n["song_none"], not n["song_none"])
print("FAILURES: %d" % failures)
sys.exit(1 if failures else 0)
