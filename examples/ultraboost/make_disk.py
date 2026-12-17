"""Build ultraboost.dsk (the test programs, demos and games in disk/) and speedway.dsk (SPEEDWAY 500
on its own disc: disk_speedway/SPEEDWAY.BAS, the track menu, and its machine code).

  *.BAS  ASCII BASIC (AMSDOS loads an ASCII file as if it were typed); CR LF, &1A at the end
  *.ROM  binary with an AMSDOS header, load address &4000
  *.BIN  machine code, assembled here from asm/<name>.asm (RASM), load and run address &8000;
         each has a BASIC loader <NAME>.BAS that the menu runs

Usage: python -I make_disk.py   (writes ultraboost.dsk and speedway.dsk beside this script)
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "tools"))
from make_dsk import amsdos, build_dsk  # noqa: E402

ORDER = ["DISC", "SELFTEST", "SELFTST2", "SETUP", "INFO", "GFXTEST", "CANVAS", "MATHS", "V9990", "ROMDEMO",
         "TEXT", "MANDEL", "CUBE", "CCUBE", "CUBEMC", "DUAL", "DUALMC", "SOLID", "SOLIDMC", "TEXCUBE", "VECTORS", "BOING", "BOINGMC", "QIX", "QIXMC", "DISCS", "DISCSMC",
         "TILES", "TILESMC", "SCROLL", "CONSOLE",
         "SPRITES", "BLOBS", "ASTRO", "ASTROMC", "SNAKE", "SNAKEMC", "DODGE", "DODGEMC",
         "BRICKS", "BRICKSMC", "DARKBASE", "RAYTRACE"]
MC = {"ASTROMC": "astro.asm", "BLOBS": "blobs.asm", "CUBEMC": "cube.asm", "DUALMC": "dual.asm", "SOLIDMC": "solid.asm", "BOINGMC": "boing.asm", "TILESMC": "tiles.asm", "QIXMC": "qix.asm",
      "DISCSMC": "discs.asm", "DODGEMC": "dodge.asm", "SNAKEMC": "snake.asm",
      "BRICKSMC": "bricks.asm",
      "DARKBASE": "darkbase.asm", "DBART": "dbart.asm"}   # machine code: name -> source in asm/
MC_ORG = 0x8000
MC_ORGS = {"DARKBASE": 0x4000, "DBART": 0x4000, "SWART": 0x4000, "SWINDY": 0x4000, "SWDAYT": 0x4000, "SWBATH": 0x4000}   # the ones that load lower (after MEMORY &3FFF)
DATA = {}   # name.DAT -> its load address (binary data a BASIC program loads)
# speedway.dsk: the menu, the logo's sender, the two tracks (asm/swindy.asm and swdayt.asm each
# include speedway.asm, TRACK 0 or 1)
SW_ORDER = ["SPEEDWAY"]
SW_MC = {"SWART": "swart.asm", "SWINDY": "swindy.asm", "SWDAYT": "swdayt.asm", "SWBATH": "swbath.asm"}


def assemble(src, out):
    rasm = os.path.join(HERE, "tools", "rasm.exe")
    r = subprocess.run([rasm, src, "-amper", "-ob", out], cwd=os.path.join(HERE, "asm"),
                       capture_output=True, text=True)
    if r.returncode or not os.path.exists(out):
        raise SystemExit("rasm %s: %s%s" % (src, r.stdout, r.stderr))


def basic_file(path):
    text = open(path, encoding="ascii").read().replace("\r\n", "\n").rstrip("\n")
    for n, line in enumerate(text.split("\n"), 1):
        if len(line) > 255:
            raise SystemExit("%s line %d: over 255 characters" % (path, n))
    return text.replace("\n", "\r\n").encode("ascii") + b"\r\n\x1a"


def build(order, mc, folder, dsk, label, extra=()):
    files = []
    disk = os.path.join(HERE, folder)
    for name in order:
        files.append((name, "BAS", basic_file(os.path.join(disk, name + ".BAS"))))
    for name, src in mc.items():
        out = os.path.join(disk, name + ".BIN")
        assemble(src, out)
        code = open(out, "rb").read()
        org = MC_ORGS.get(name, MC_ORG)
        files.append((name, "BIN", amsdos(name, "BIN", org, org, code)))
    files += list(extra)
    out = os.path.join(HERE, dsk)
    open(out, "wb").write(build_dsk(files, label=label))
    total = sum(len(d) for _, _, d in files)
    print("%s: %d files, %d bytes" % (out, len(files), total))
    for n, e, d in files:
        print("  %-8s.%s %6d" % (n, e, len(d)))


def main():
    disk = os.path.join(HERE, "disk")
    extra = []
    for name, org in DATA.items():                # binary data a program loads
        data = open(os.path.join(disk, name + ".DAT"), "rb").read()
        extra.append((name, "DAT", amsdos(name, "DAT", org, org, data)))
    rom = open(os.path.join(disk, "HELLO.ROM"), "rb").read()
    extra.append(("HELLO", "ROM", amsdos("HELLO", "ROM", 0x4000, 0x4000, rom)))
    build(ORDER, MC, "disk", "ultraboost.dsk", "ULTRABOOST", extra)
    build(SW_ORDER, SW_MC, "disk_speedway", "speedway.dsk", "SPEEDWAY")


if __name__ == "__main__":
    main()
