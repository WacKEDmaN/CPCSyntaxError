"""Build ultraboost.dsk (the test programs, demos and games in disk/) and speedway.dsk (SPEEDWAY 500
on its own disc: disk_speedway/SPEEDWAY.BAS, the track menu, and its machine code).

  *.BAS  ASCII BASIC (AMSDOS loads an ASCII file as if it were typed); CR LF, &1A at the end
  *.ROM  binary with an AMSDOS header, load address &4000
  *.BIN  machine code, assembled here from asm/<name>.asm (RASM), load and run address &8000;
         each has a BASIC loader <NAME>.BAS that the menu runs

sidplay.dsk: the SID player (disk_sidplay/SIDPLAY.BAS, asm/sidplay.asm), its own tunes (made by
tools/sidtunes.py) and any .sid files in sid/ (yours: that folder is never in the repository)

Usage: python -I make_disk.py   (writes ultraboost.dsk, speedway.dsk and sidplay.dsk beside this script)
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


PART = 24576   # (a whole number of 256-byte pages: SIDPLAY sends each part on from where the last ended)


def sid_disk(sub=None):
    """sidplay.dsk: the player, the disc's own tunes, and sid/*.sid; the menu's list from their names. Each folder
    in sid/ makes a disc of its own, sidplay_<folder>.dsk (the player and that folder's tunes)"""
    import re
    import glob
    folder = os.path.join(HERE, "disk_sidplay")
    subprocess.run([sys.executable, "-I", os.path.join(HERE, "tools", "sidtunes.py"), folder], check=True, capture_output=True)
    tunes = [] if sub else sorted(glob.glob(os.path.join(folder, "*.SID")))
    own = os.path.join(HERE, "sid", sub) if sub else os.path.join(HERE, "sid")
    if os.path.isdir(own):
        seen = set()                            # (Windows: *.sid and *.SID are the same files)
        for t in sorted(glob.glob(os.path.join(own, "*.[sS][iI][dD]"))):
            if os.path.normcase(os.path.abspath(t)) not in seen:
                seen.add(os.path.normcase(os.path.abspath(t)))
                tunes.append(t)
    files, data, used = [], [], set()
    for path in tunes:
        raw = open(path, "rb").read()
        if raw[:4] not in (b"PSID", b"RSID"):
            print("  (not a .sid file: %s)" % path)
            continue
        base = re.sub(r"[^A-Z0-9]", "", os.path.splitext(os.path.basename(path))[0].upper())[:8] or "TUNE"
        name, k = base, 1
        while name in used:                     # (8 letters: two the same get a number)
            k += 1
            name = base[:8 - len(str(k))] + str(k)
        used.add(name)
        title = raw[0x16:0x36].split(b"\0")[0].decode("latin-1")
        title = re.sub(r'["\x00-\x1f\x7f-\xff]', "", title)[:30] or name
        if len(raw) <= PART:
            files.append((name, "SID", amsdos(name, "SID", 0, 0, raw)))
            data.append('"%s.SID","%s",1' % (name, title))
        else:                                   # over the CPC's 28K: in parts of 24K (S01, S02...), loaded one after another
            parts = (len(raw) + PART - 1) // PART
            for k in range(parts):
                ext = "S%02d" % (k + 1)
                files.append((name, ext, amsdos(name, ext, 0, 0, raw[k * PART:(k + 1) * PART])))
            data.append('"%s.S","%s",%d' % (name, title, parts))
    lines = [l for l in open(os.path.join(folder, "SIDPLAY.BAS"), encoding="ascii").read().replace("\r\n", "\n").split("\n") if l.strip()]
    n = 1000
    for d in data:
        lines.append("%d DATA %s" % (n, d))
        n += 10
    lines.append('%d DATA "*","",0' % n)
    basic = "\r\n".join(lines).encode("ascii") + b"\r\n\x1a"
    out = os.path.join(folder, "SIDPLAY.BIN")
    assemble("sidplay.asm", out)
    code = open(out, "rb").read()
    files = [("SIDPLAY", "BAS", basic), ("SIDPLAY", "BIN", amsdos("SIDPLAY", "BIN", 0x8000, 0x8000, code))] + files
    dsk = os.path.join(HERE, "sidplay_%s.dsk" % sub if sub else "sidplay.dsk")
    room = 178 * 1024 - 2048                    # (the data format's 178 blocks, but for the directory's two)
    used = sum((len(d) + 1023) // 1024 * 1024 for _, _, d in files)
    if used > room:
        raise SystemExit("%s: %d K of tunes, the disc holds %d K: put some in another folder of sid/" % (dsk, used // 1024, room // 1024))
    open(dsk, "wb").write(build_dsk(files, label="SIDPLAY"))
    print("%s: %d files, %d bytes" % (dsk, len(files), sum(len(d) for _, _, d in files)))
    for nme, e, d in files:
        print("  %-8s.%s %6d" % (nme, e, len(d)))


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
    sid_disk()
    sid_root = os.path.join(HERE, "sid")
    if os.path.isdir(sid_root):
        for sub in sorted(os.listdir(sid_root)):
            if os.path.isdir(os.path.join(sid_root, sub)):
                sid_disk(sub)


if __name__ == "__main__":
    main()
