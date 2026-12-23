"""Boot generated uncompressed snapshots through the M4 ROM on a disposable card."""
import argparse
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile


def snapshot(kib):
    header = bytearray(256)
    header[:8] = b"MV - SNA"
    header[0x10] = 2
    struct.pack_into("<HH", header, 0x21, 0xbff0, 0x8000)
    header[0x25] = 1
    header[0x40] = 0x8d
    header[0x43:0x43+14] = bytes([63,40,46,142,38,0,25,30,0,7,0,0,48,0])
    header[0x58] = 0x82
    header[0x6b] = kib
    header[0x6d] = 2
    ram = bytearray(kib * 1024)
    # Only code executed at the restored PC can write the marker at 9000.
    ram[0x8000:0x8008] = bytes.fromhex("f3 21 a5 5a 22 00 90 76")
    if kib == 128:
        ram[0x1ff00:0x1ff04] = b"BANK"
    return header + ram


def run(args, kib):
    with tempfile.TemporaryDirectory(prefix="m4-sna-") as tmp:
        work = Path(tmp)
        (work / "sd").mkdir()
        (work / "sd/TEST.SNA").write_bytes(snapshot(kib))
        shutil.copyfile(args.slot7, work / "slot7.rom")
        # The M4 ROM sends three bytes beyond the BASIC string. Terminate
        # explicitly so unrelated bytes in the BASIC workspace cannot leak in.
        options = ["--type", r'a$="TEST.SNA"+CHR$(0):|SNA,@a$\n']
        if args.navigator:
            shutil.copyfile(args.navigator, work / "nav.rom")
            options = ["--xrom", "5=nav.rom", "--type", r"|NAV\n", "--keys", "r180,Enter,r300"]
        subprocess.run([str(args.emulator.resolve(strict=True)), "--model", "cpc6128plus",
                        "--m4", "sd", "--xrom", "7=slot7.rom", *options, "--frames", "550",
                        "--shot", "out.bmp", "--dumpram", "ram.bin"], cwd=work,
                       check=True, timeout=90, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        ram = (work / "ram.bin").read_bytes()
        if ram[0x9000:0x9002] != b"\xa5Z":
            raise RuntimeError(f"{kib} KiB: snapshot code did not run")
        if kib == 128 and ram[0x1ff00:0x1ff04] != b"BANK":
            raise RuntimeError("Missing upper RAM marker")
        print(kib, "KiB snapshot restored")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("emulator", type=Path)
    parser.add_argument("slot7", type=Path)
    parser.add_argument("--navigator", type=Path)
    args = parser.parse_args()
    for size in (64, 128):
        run(args, size)
