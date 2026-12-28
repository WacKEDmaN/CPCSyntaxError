"""Run every program on examples/ultraboost/ultraboost.dsk, SPEEDWAY from speedway.dsk and DARK BASE from
darkbase.dsk, COAST FLYER from its folder on an M4, headless (no window) and save both screens.

Keys go into the CPC's key buffer at once; each "press a key" takes one, so N spaces after
the RUN stop the program at its Nth step. The games run unsteered until they crash.
Usage: python -I tools/tests/ultraboost_disc.py [cpcse.exe]
       -> ultraboost_disc_out/disk_<name>.bmp (CPC) and disk_<name>_gfx.bmp (the card's HDMI)
They run several at once; each prints as it finishes, SELFTEST with its PASS/FAIL count. A program
that draws on the card and leaves its HDMI black fails, and so does a smeared SPEEDWAY map.
"""
import concurrent.futures
import os
import shutil
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
EMU = os.path.normpath(os.path.join(HERE, "..", ".."))   # the repository root
EXE = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(EMU, "build", "cpcse.exe" if os.name == "nt" else "cpcse"))
DSK = os.path.join(EMU, "examples", "ultraboost", "ultraboost.dsk")
SW_DSK = os.path.join(EMU, "examples", "ultraboost", "speedway.dsk")   # SPEEDWAY's own disc
DB_DSK = os.path.join(EMU, "examples", "ultraboost", "darkbase.dsk")   # DARK BASE's
CF_DIR = os.path.join(EMU, "examples", "ultraboost", "disk_flight")    # COAST FLYER's, an M4's memory card
ROMS = os.path.join(EMU, "roms", "ultraboost")   # (given to the program: it looks beside itself)
if not os.path.exists(os.path.join(ROMS, "05_ultraboost.rom")):
    raise SystemExit("no card ROM in " + ROMS)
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
    ("bus", "BUS", "", 2600),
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
    ("raytrace", "RAYTRACE", "34", 1800),
    ("texcube", "TEXCUBE", "", 900),
    ("vectors", "VECTORS", "", 1500),
    ("setup", "SETUP", "", 900),
    ("selftest", "SELFTEST", "", 9000),
    # speedway.dsk: the menu, a track, its title, then a race on autopilot
    ("speedway_indy", "SPEEDWAY", "1", 2600, SW_DSK, "w500;t1;w900;t ;w400;ta;w600"),
    ("speedway_daytona", "SPEEDWAY", "2", 2600, SW_DSK, "w500;t2;w900;t ;w400;ta;w600"),
    ("speedway_bathurst", "SPEEDWAY", "3", 2600, SW_DSK, "w500;t3;w900;t ;w400;ta;w600"),
    # darkbase.dsk: its title, each level (the cheat IDCLEV), the ending (IDEND)
    ("darkbase_e1", "DARKBASE", "", 2600, DB_DSK, "w900;t ;w300;j17,60"),
    ("darkbase_e2", "DARKBASE", "", 2600, DB_DSK, "w900;t ;w200;tidclev2;w300"),
    ("darkbase_e3", "DARKBASE", "", 2600, DB_DSK, "w900;t ;w200;tidclev3;w300"),
    ("darkbase_e4", "DARKBASE", "", 2600, DB_DSK, "w900;t ;w200;tidclev4;w300"),
    # COAST FLYER: its menu over Sydney, a take-off (then from the seat), the jet in the air over Bankstown
    ("coast_menu", "COAST", "", 2600, CF_DIR, "w1200"),
    ("coast_runway", "COAST", "", 2600, CF_DIR, "w900;t ;w500"),
    ("coast_takeoff", "COAST", "", 2600, CF_DIR, "w900;t ;w500;kKeyQ,150;w500;kArrowDown,30;w300;tv;w60;tv;w60"),
    ("coast_jet", "COAST", "", 2600, CF_DIR, "w900;kArrowRight,6;w20;kArrowRight,6;w20;kArrowDown,6;w20;kArrowRight,6;w20;kArrowUp,6;w20;kArrowUp,6;w20;"
     "kArrowRight,6;w20;kArrowRight,6;w20;t ;w900"),
    ("darkbase_end", "DARKBASE", "", 2600, DB_DSK, "w900;t ;w200;tidend;w900"),
]

# HDMI black at the end of the run, rightly: they draw on the CPC's screen, or are done
CPC_ONLY = set("info bus maths1 maths2 canvas_m0 canvas_m1 canvas_m2 qix qix_mc snake dodge mandel_cpc blobs_cpc "
               "sprites_cpc cube_cpc cube_mc_cpc boing_cpc boing_mc_cpc scroll selftest".split())
MAP_MOST = 3500


def map_dots(bmp):
    """Lit dots of SPEEDWAY's map (mode 2, columns 45-79) on the CPC's screen."""
    b = open(bmp, "rb").read()
    at, w, h, bpp = struct.unpack_from("<I", b, 10)[0], *struct.unpack_from("<ii", b, 18), struct.unpack_from("<H", b, 28)[0] // 8
    step, n = (w * bpp + 3) & ~3, 0
    for y in range(110, 478, 2):
        row = at + (y if h < 0 else h - 1 - y) * step
        n += sum(b[row + x * bpp + 1] > 128 for x in range(64 + 45 * 8, 64 + 640))
    return n


def png(bmp):
    """A PNG beside the BMP when ffmpeg is on the PATH; else the BMP stays as it is."""
    if not shutil.which("ffmpeg") or not os.path.exists(bmp):
        return
    p = bmp[:-4] + ".png"
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", bmp, p], check=True)


def run(item):
    name, prog, keys, frames = item[:4]
    shot = os.path.join(OUT, "disk_%s.bmp" % name)
    gfx = os.path.join(OUT, "disk_%s_gfx.bmp" % name)
    ram = os.path.join(OUT, "disk_%s.ram" % name)
    cmd = [EXE, "--shot", shot, "--hdmi-shot", gfx, "--model", "cpc6128", "--frames", str(frames),
           "--disk", DSK, "--disc-instant", "--ultraboost", "--ultraboost-roms", ROMS, "--dumpram", ram, "--type", 'RUN"%s"\\n%s' % (prog, keys)]
    if len(item) > 4:                     # another disc, keys by the mouse script (after the loads)
        cmd = [EXE, "--shot", shot, "--model", "cpc6128", "--frames", "10", *(("--m4", item[4]) if os.path.isdir(item[4]) else ("--disk", item[4], "--disc-instant")),
               "--ultraboost", "--ultraboost-roms", ROMS, "--mouse", '%stRUN"%s";kEnter;%s;g%s' % ("w100;" if os.path.isdir(item[4]) else "", prog, item[5], gfx.replace(chr(92), "/"))]
    t0 = time.time()
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=900, cwd=EMU)
    png(shot)
    # the card's HDMI picture (its own V9990): "picture" when it has more than one colour
    v9990 = False
    if os.path.exists(gfx):
        data = open(gfx, "rb").read()
        at, bpp = struct.unpack_from("<I", data, 10)[0], struct.unpack_from("<H", data, 28)[0] // 8
        v9990 = len({data[i:i + 3] for i in range(at, len(data) - bpp, bpp * 7)}) > 1
        if prog == "COAST":                # (its world, not the card's start-up picture: that is mostly black)
            dots = [data[i:i + 3] for i in range(at, len(data) - bpp, bpp * 7)]
            v9990 = sum(d != bytes(3) for d in dots) > len(dots) // 3
            # it starts on a runway: a lot of the picture is its dark grey (the scenery's table was lost once)
            if name == "coast_runway" and sum(max(d) - min(d) < 24 and 50 < d[1] < 100 for d in dots) < len(dots) // 8: v9990 = False
        png(gfx)
    extra = ""
    if prog == "SPEEDWAY" and os.path.exists(shot):   # the track's line and eight marks, nothing left behind by them
        dots = map_dots(shot)
        extra = "  map %d dots" % dots
        if not 300 < dots < MAP_MOST:
            extra += " (SMEARED)"
            r.returncode = r.returncode or 1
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
        bad += code != 0 or not (v9990 or name in CPC_ONLY)
        print("%-16s exit %d  HDMI %-9s %5.0f s%s" % (name, code, "picture" if v9990 else "black", secs, extra), flush=True)
print("%d programs in %.0f s, %d failed" % (len(RUNS), time.time() - t_all, bad))
sys.exit(1 if bad else 0)
