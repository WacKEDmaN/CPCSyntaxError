"""Run every program on examples/ultraboost/ultraboost.dsk headless (no window) and save both screens.

Keys go into the CPC's key buffer at once; each "press a key" takes one, so N spaces after
the RUN stop the program at its Nth step. The games run unsteered until they crash.
Usage: python -I tools/tests/ultraboost_disc.py [cpcse.exe]
       -> ultraboost_disc_out/disk_<name>.bmp (CPC) and disk_<name>_gfx.bmp (the card's HDMI)
They run several at once; each prints as it finishes, SELFTEST with its PASS/FAIL count.
"""
import concurrent.futures
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
EMU = os.path.normpath(os.path.join(HERE, "..", ".."))   # the repository root (it finds roms/ there)
EXE = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(EMU, "build", "cpcse.exe" if os.name == "nt" else "cpcse"))
DSK = os.path.join(EMU, "examples", "ultraboost", "ultraboost.dsk")
OUT = os.path.abspath(os.environ.get("UB_DISK_OUT") or "ultraboost_disc_out")   # (UB_DISK_OUT: another folder)
os.makedirs(OUT, exist_ok=True)

RUNS = [  # name, program, keys after the RUN, frames
    ("info", "INFO", "", 900),
    ("gfx_colours", "GFXTEST", " ", 1500),
    ("gfx_circles", "GFXTEST", "     ", 4000),
    ("gfx_all", "GFXTEST", "       ", 5000),
    ("canvas_m0", "CANVAS", " ", 2500),
    ("canvas_m1", "CANVAS", "  ", 3500),
    ("canvas_m2", "CANVAS", "   ", 4500),
    ("maths1", "MATHS", "", 1500),
    ("maths2", "MATHS", " ", 2500),
    ("v9990", "V9990", " ", 6000),
    ("romdemo", "ROMDEMO", " ", 1500),
    ("cube", "CUBE", "", 2500),
    ("discs", "DISCS", "", 2000),
    ("qix", "QIX", "", 2500),
    ("snake", "SNAKE", " ", 2500),
    ("dodge", "DODGE", " ", 6000),
    ("text_v9990", "TEXT", " ", 2500),
    ("text_cpc", "TEXT", "  ", 3500),
    ("sprites_v9990", "SPRITES", " ", 2500),
    ("sprites_cpc", "SPRITES", "  ", 4500),
    ("mandel_v9990", "MANDEL", "1", 2500),
    ("mandel_zoom", "MANDEL", "1 ", 4000),
    ("mandel_cpc", "MANDEL", "2", 3500),
    ("astro", "ASTRO", " ", 9000),
    ("astro_mc", "ASTROMC", " ", 1500),
    ("blobs_v9990", "BLOBS", "1", 1200),
    ("blobs_cpc", "BLOBS", "2", 1200),
    ("cube_cpc", "CCUBE", "", 1500),
    ("cube_mc_v9990", "CUBEMC", "1", 800),
    ("cube_mc_cpc", "CUBEMC", "2", 800),
    ("dual", "DUAL", "", 2500),
    ("dual_mc", "DUALMC", " ", 900),
    ("solid", "SOLID", "", 3000),
    ("solid_mc", "SOLIDMC", " ", 1200),
    ("boing_v9990", "BOING", "1", 2500),
    ("boing_cpc", "BOING", "2", 2500),
    ("boing_mc_v9990", "BOINGMC", "1", 900),
    ("boing_mc_cpc", "BOINGMC", "2", 900),
    ("tiles", "TILES", " ", 4000),
    ("tiles_mc", "TILESMC", " ", 1500),
    ("scroll", "SCROLL", " ", 1800),
    ("console", "CONSOLE", " ", 3000),
    ("qix_mc", "QIXMC", "", 800),
    ("discs_mc", "DISCSMC", "", 800),
    ("snake_mc", "SNAKEMC", " ", 800),
    ("dodge_mc", "DODGEMC", " ", 800),
    ("bricks", "BRICKS", " ", 1500),
    ("bricks_mc", "BRICKSMC", " ", 600),
    ("racer_mc_v9990", "RACERMC", "3", 900),
    ("racer_mc_cpc", "RACERMC", "4", 900),
    ("texcube", "TEXCUBE", "", 900),
    ("vectors", "VECTORS", "", 1500),
    ("selftest", "SELFTEST", "", 9000),
]


def png(bmp):
    """A PNG beside the BMP when ffmpeg is on the PATH; else the BMP stays as it is."""
    if not shutil.which("ffmpeg") or not os.path.exists(bmp):
        return
    p = bmp[:-4] + ".png"
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", bmp, p], check=True)


def run(item):
    name, prog, keys, frames = item
    shot = os.path.join(OUT, "disk_%s.bmp" % name)
    gfx = os.path.join(OUT, "disk_%s_gfx.bmp" % name)
    ram = os.path.join(OUT, "disk_%s.ram" % name)
    cmd = [EXE, "--shot", shot, "--hdmi-shot", gfx, "--model", "cpc6128", "--frames", str(frames),
           "--disk", DSK, "--disc-instant", "--ultraboost", "--dumpram", ram, "--type", 'RUN"%s"\\n%s' % (prog, keys)]
    t0 = time.time()
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=900, cwd=EMU)
    png(shot)
    # the card's HDMI picture (its own V9990): "displaying" when it is not all black
    v9990 = False
    if os.path.exists(gfx):
        data = open(gfx, "rb").read()
        v9990 = any(data[int.from_bytes(data[10:14], "little"):])   # (the pixels start where the header says)
        png(gfx)
    extra = ""
    if prog == "SELFTEST" and os.path.exists(ram):
        b = open(ram, "rb").read()
        extra = "  SELFTEST pass %d fail %d%s" % (b[0x9001], b[0x9000], "" if b[0x9002] == 170 else " (DID NOT FINISH)")
        if b[0x9000] or b[0x9002] != 170:
            r.returncode = r.returncode or 1
    return name, r.returncode, v9990, time.time() - t0, extra


# several at once (the programs are independent): each line as it finishes
t_all = time.time()
bad = 0
with concurrent.futures.ThreadPoolExecutor(max_workers=max(2, (os.cpu_count() or 4) - 2)) as pool:
    for name, code, v9990, secs, extra in (f.result() for f in concurrent.futures.as_completed([pool.submit(run, x) for x in RUNS])):
        bad += code != 0
        print("%-16s exit %d  HDMI %-9s %5.0f s%s" % (name, code, "picture" if v9990 else "black", secs, extra), flush=True)
print("%d programs in %.0f s, %d failed" % (len(RUNS), time.time() - t_all, bad))
sys.exit(1 if bad else 0)
