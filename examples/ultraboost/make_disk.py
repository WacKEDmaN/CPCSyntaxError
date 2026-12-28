"""Build ultraboost.dsk (the test programs, demos and games in disk/) and speedway.dsk (SPEEDWAY 500
on its own disc: disk_speedway/SPEEDWAY.BAS, the track menu, and its machine code) and darkbase.dsk (DARK BASE
on its own disc too, disk_darkbase/).

  *.BAS  ASCII BASIC (AMSDOS loads an ASCII file as if it were typed); CR LF, &1A at the end
  *.ROM  binary with an AMSDOS header, load address &4000
  *.BIN  machine code, assembled here from asm/<name>.asm (RASM), load and run address &8000;
         each has a BASIC loader <NAME>.BAS that the menu runs

disk_flight/ (COAST FLYER) is a folder for an M4's memory card, not a disc: its land is 14 MB. COAST.BIN is assembled
into it with its AMSDOS header; tools/make_flightland.py and make_flightplanes.py make the rest

music.dsk: the song player (disk_music/MUSIC.BAS) and its own tune (tools/opltune.py). Each folder in songs/ makes
a disc of its own, music_<folder>.dsk, of the MOD, VGM and VGZ files in it (yours: never in the repository)

Usage: python -I make_disk.py   (writes ultraboost.dsk, speedway.dsk, darkbase.dsk and music.dsk beside this script)
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "tools"))
from make_dsk import amsdos, build_dsk  # noqa: E402

ORDER = ["DISC", "SELFTEST", "SELFTST2", "SETUP", "INFO", "GFXTEST", "CANVAS", "BUS", "MATHS", "V9990", "ROMDEMO",
         "TEXT", "MANDEL", "CUBE", "CCUBE", "CUBEMC", "DUAL", "DUALMC", "SOLID", "SOLIDMC", "TEXCUBE", "VECTORS", "BOING", "BOINGMC", "QIX", "QIXMC", "DISCS", "DISCSMC",
         "TILES", "TILESMC", "SCROLL", "CONSOLE",
         "SPRITES", "BLOBS", "ASTRO", "ASTROMC", "SNAKE", "SNAKEMC", "DODGE", "DODGEMC",
         "BRICKS", "BRICKSMC", "RAYTRACE"]
MC = {"ASTROMC": "astro.asm", "BLOBS": "blobs.asm", "CUBEMC": "cube.asm", "DUALMC": "dual.asm", "SOLIDMC": "solid.asm", "BOINGMC": "boing.asm", "TILESMC": "tiles.asm", "QIXMC": "qix.asm",
      "DISCSMC": "discs.asm", "DODGEMC": "dodge.asm", "SNAKEMC": "snake.asm",
      "BRICKSMC": "bricks.asm"}   # machine code: name -> source in asm/
MC_ORG = 0x8000
MC_ORGS = {"DARKBASE": 0x4000, **{"DBART%d" % n: 0x4000 for n in range(1, 6)}, "DBSND": 0x4000, "SWART": 0x4000, "SWINDY": 0x4000, "SWDAYT": 0x4000, "SWBATH": 0x4000, "SWSND": 0x4000}   # the ones that load lower (after MEMORY &3FFF)
DATA = {}   # name.DAT -> its load address (binary data a BASIC program loads)
# speedway.dsk: the menu, the logo's sender, the sounds' (tools/make_swsound.py), the tracks (asm/swindy.asm and swdayt.asm each
# include speedway.asm, TRACK 0 or 1)
DB_ORDER = ["DARKBASE"]   # darkbase.dsk: the loader, the art's and levels' senders (tools/make_darkbase.py), the sounds' (tools/make_dbsound.py), the game
DB_MC = dict({"DBART%d" % n: "dbart%d.asm" % n for n in range(1, 6)}, DBSND="dbsnd.asm", DARKBASE="darkbase.asm")
SW_ORDER = ["SPEEDWAY"]
SW_MC = {"SWART": "swart.asm", "SWSND": "swsnd.asm", "SWINDY": "swindy.asm", "SWDAYT": "swdayt.asm", "SWBATH": "swbath.asm"}


def assemble(src, out):
    rasm = os.path.join(HERE, "tools", "rasm.exe")
    r = subprocess.run([rasm, src, "-amper", "-ob", out], cwd=os.path.join(HERE, "asm"),
                       capture_output=True, text=True)
    if r.returncode or not os.path.exists(out):
        raise SystemExit("rasm %s: %s%s" % (src, r.stdout, r.stderr))


def comment(line):
    """The comment of a BASIC line (after ' or REM, outside quotes)."""
    quoted = False
    for i, c in enumerate(line):
        if c == '"':
            quoted = not quoted
        elif not quoted and (c == "'" or line[i:i + 4] == "REM "):
            return line[i:]
    return ""


def basic_file(path):
    text = open(path, encoding="ascii").read().replace("\r\n", "\n").rstrip("\n\x1a")
    for n, line in enumerate(text.split("\n"), 1):
        if len(line) > 255:
            raise SystemExit("%s line %d: over 255 characters" % (path, n))
        if "|" in comment(line):             # (BASIC 1.0, the 464, takes it for a command there and loses its way)
            raise SystemExit("%s line %d: | in a comment, a 464 can't run it" % (path, n))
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


PART = 24576   # (a song file bigger than this goes in parts, S01 S02 ...: MUSIC.BAS loads one after another)


def song_disk(sub=None):
    """music.dsk, or music_<sub>.dsk of songs/<sub>: the player and the songs, gzipped (the card unpacks them); the
    menu's list from the names in the files"""
    import glob
    import gzip
    import re
    folder = os.path.join(HERE, "songs", sub) if sub else os.path.join(HERE, "disk_music")
    if not sub:
        subprocess.run([sys.executable, "-I", os.path.join(HERE, "tools", "opltune.py"), folder], check=True, capture_output=True)
    files, data, used = [], [], set()
    for path in sorted(glob.glob(os.path.join(folder, "*"))):
        raw = open(path, "rb").read()
        if raw[:2] == b"\x1f\x8b":
            raw = gzip.decompress(raw)
        if raw[:4] == b"Vgm ":
            at = int.from_bytes(raw[0x14:0x18], "little")
            gd = raw[0x14 + at + 12:].decode("utf-16-le", "replace").split("\0")[0] if at else ""
            title, kind = gd, "FM"
        elif len(raw) > 1084 and (raw[1080:1084] in (b"M.K.", b"M!K!", b"FLT4") or raw[1081:1084] == b"CHN"):
            title, kind = raw[:20].split(b"\0")[0].decode("latin-1").strip(), "MOD"
        else:
            continue
        stem = os.path.basename(path).split(".")[0]
        base = re.sub(r"[^A-Z0-9]", "", stem.upper().split(" - ")[-1])[:8] or "SONG"
        name, k = base, 1
        while name in used:
            k += 1
            name = base[:8 - len(str(k))] + str(k)
        used.add(name)
        pack = gzip.compress(raw, 9, mtime=0)
        for k in range((len(pack) + PART - 1) // PART):
            ext = "S%02d" % (k + 1)
            files.append((name, ext, amsdos(name, ext, 0x3000, 0, pack[k * PART:(k + 1) * PART])))
        title = re.sub(r'["\x00-\x1f\x7f-\xff]', "", title)[:32] or stem[:32]
        data.append('"%s","%s","%s",%d' % (name, title, kind, len(pack)))
    text = open(os.path.join(HERE, "disk_music", "MUSIC.BAS"), encoding="ascii").read().replace("\r\n", "\n")
    lines = [l for l in text.split("\n") if l.strip()]
    lines += ["%d DATA %s" % (1000 + 10 * i, d) for i, d in enumerate(data + ['"*","","",0'])]
    files = [("MUSIC", "BAS", "\r\n".join(lines).encode("ascii") + b"\r\n\x1a")] + files
    dsk = os.path.join(HERE, "music_%s.dsk" % sub if sub else "music.dsk")
    size, room = sum((len(d) + 1023) // 1024 for _, _, d in files), 178
    if size > room:
        raise SystemExit("%s: %d K, the disc holds %d K: put some in another folder of songs/" % (dsk, size, room))
    open(dsk, "wb").write(build_dsk(files, label="MUSIC"))
    print("%s: %d songs, %d K" % (dsk, len(data), size))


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
    build(DB_ORDER, DB_MC, "disk_darkbase", "darkbase.dsk", "DARKBASE")
    flight = os.path.join(HERE, "disk_flight", "COAST.BIN")
    text = basic_file(flight[:-3] + "BAS")        # (as the CPC must have it: CR LF, and its end)
    open(flight[:-3] + "BAS", "wb").write(text)
    assemble("flight.asm", flight)
    code = open(flight, "rb").read()
    open(flight, "wb").write(amsdos("COAST", "BIN", 0x4000, 0x4000, code))
    print("%s: %d bytes" % (flight, len(code)))
    song_disk()
    root = os.path.join(HERE, "songs")
    for sub in sorted(os.listdir(root)) if os.path.isdir(root) else []:
        if os.path.isdir(os.path.join(root, sub)):
            song_disk(sub)


if __name__ == "__main__":
    main()
