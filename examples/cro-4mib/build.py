#!/usr/bin/env python3
"""Build a self-contained 4 MiB CPC Plus group-switch validation cartridge."""
import argparse
import hashlib
import operator
import shutil
import struct
import subprocess
import tempfile
from functools import reduce
from pathlib import Path

HERE = Path(__file__).resolve().parent
PAGE_SIZE = 16384
# Five pixels per row. The same small alphabet draws the static screen and the
# status tiles that the Z80 writes while scanning the cartridge.
FONT = {
    " ": "00 00 00 00 00 00 00", "-": "00 00 00 1F 00 00 00",
    "/": "01 02 02 04 08 08 10", ".": "00 00 00 00 00 0C 0C",
    "0": "0E 11 13 15 19 11 0E", "1": "04 0C 04 04 04 04 0E",
    "2": "0E 11 01 02 04 08 1F", "3": "1E 01 01 0E 01 01 1E",
    "4": "02 06 0A 12 1F 02 02", "5": "1F 10 10 1E 01 01 1E",
    "6": "0E 10 10 1E 11 11 0E", "7": "1F 01 02 04 08 08 08",
    "8": "0E 11 11 0E 11 11 0E", "9": "0E 11 11 0F 01 01 0E",
    "A": "0E 11 11 1F 11 11 11", "B": "1E 11 11 1E 11 11 1E",
    "C": "0F 10 10 10 10 10 0F", "D": "1E 11 11 11 11 11 1E",
    "E": "1F 10 10 1E 10 10 1F", "F": "1F 10 10 1E 10 10 10",
    "G": "0F 10 10 13 11 11 0F", "H": "11 11 11 1F 11 11 11",
    "I": "0E 04 04 04 04 04 0E", "J": "07 02 02 02 02 12 0C",
    "K": "11 12 14 18 14 12 11", "L": "10 10 10 10 10 10 1F",
    "M": "11 1B 15 15 11 11 11", "N": "11 19 19 15 13 13 11",
    "O": "0E 11 11 11 11 11 0E", "P": "1E 11 11 1E 10 10 10",
    "Q": "0E 11 11 11 15 12 0D", "R": "1E 11 11 1E 14 12 11",
    "S": "0F 10 10 0E 01 01 1E", "T": "1F 04 04 04 04 04 04",
    "U": "11 11 11 11 11 11 0E", "V": "11 11 11 11 11 0A 04",
    "W": "11 11 11 15 15 1B 11", "X": "11 11 0A 04 0A 11 11",
    "Y": "11 11 0A 04 04 04 04", "Z": "1F 01 02 04 08 10 1F",
}


class Bitmap:
    def __init__(self, stride, height):
        self.stride = stride
        self.bytes = bytearray(stride * height)

    def text(self, x, y, message, sx=2, sy=1):
        for char in message:
            for row, bits in enumerate(bytes.fromhex(FONT[char])):
                for col in range(5):
                    if bits & (16 >> col):
                        for dx in range(sx):
                            for dy in range(sy):
                                px = x + col * sx + dx
                                py = y + row * sy + dy
                                assert 0 <= px < 8 * self.stride and 0 <= py < len(self.bytes) // self.stride
                                self.bytes[py * self.stride + px // 8] |= 128 >> (px % 8)
            x += 6 * sx


def screens(directory):
    screen = Bitmap(80, 200)
    screen.text(32, 7, "VALIDATION CRO", 3, 2)
    screen.text(516, 8, "4 MIO", 3, 2)
    screen.text(32, 29, "CPC PLUS / 8 GROUPES / 256 PAGES DE 16 KIO")
    screen.text(32, 52, "GR.")
    for x, label in [(112, "SEL/ID"), (238, "ROM 00-0F"), (369, "ROM 10-1F"), (520, "XOR 16K")]:
        screen.text(x, 52, label)
    for group in range(8):
        y = 67 + 12 * group
        screen.text(32, y, f"{group:02X}")
        for x in (120, 264, 392, 520):
            screen.text(x, y, "-")
    screen.text(32, 162, "GNUM ABSENT")
    screen.text(315, 162, "CONTACT INTERROMPU")
    screen.text(32, 175, "TEST EN COURS")
    screen.text(32, 190, "PROTOCOLE EXPERIMENTAL / 10 SELECT / 11 QUERY", 1)
    for y in (41, 63, 160, 172):
        screen.bytes[80*y+4:80*y+76] = bytes([255]) * 72
    # Mode 2 screen RAM is interleaved by scanline within each character row.
    video = bytearray(PAGE_SIZE)
    for y in range(200):
        address = (y % 8) * 2048 + (y // 8) * 80
        video[address:address+80] = screen.bytes[y*80:(y+1)*80]

    cells = []
    for label in ("OK", "ECHEC", "..."):
        tile = Bitmap(8, 8)
        tile.text(0, 0, label)
        cells.append(tile.bytes)
    (directory / "cells.bin").write_bytes(b"".join(cells))
    banner = Bitmap(64, 9)
    banner.text(0, 1, "PASS / 256 PAGES VERIFIEES / RETOUR 00")
    fail = Bitmap(64, 9)
    fail.text(0, 1, "ECHEC")
    fail.text(264, 1, "GROUPE")
    fail.text(396, 1, "PAGE")
    (directory / "result.bin").write_bytes(banner.bytes + fail.bytes)
    digits = []
    for digit in "0123456789ABCDEF":
        tile = Bitmap(1, 8)
        tile.text(0, 0, digit, 1)
        digits.append(tile.bytes)
    (directory / "digits.bin").write_bytes(b"".join(digits))
    return video


def chunk(tag, data):
    return struct.pack("<4sI", tag, len(data)) + data + bytes(len(data) & 1)


def number(tag, n):
    return chunk(tag, struct.pack("<I", n))


def assemble(directory, rasm, name):
    shutil.copyfile(HERE / (name + ".asm"), directory / (name + ".asm"))
    subprocess.run([rasm, name + ".asm", "-o", name], cwd=directory, check=True)
    return (directory / (name + ".bin")).read_bytes()


def build(rasm):
    with tempfile.TemporaryDirectory(prefix="cro4-") as name:
        tmp = Path(name)
        screen = screens(tmp)
        boot = assemble(tmp, rasm, "diagnostic")
        display = assemble(tmp, rasm, "display")
    if len(boot) > 0x2000 or len(display) > 0x1800:
        raise ValueError("The Z80 program exceeds its assigned ROM space")
    groups = []
    for group in range(8):
        roms = []
        for page in range(32):
            # Every physical page has different, reproducible content.
            seed = b"CPC CRO diagnostic v1" + bytes([group, page])
            payload = bytearray(hashlib.shake_256(seed).digest(PAGE_SIZE))
            if page == 0:
                payload[:len(boot)] = boot
                payload[0x2000:0x2000+len(display)] = display
            elif page == 1:
                payload[:] = screen
            linear = group * 32 + page
            payload[0x3FE0:0x3FE4] = bytes((0x43, group, page, linear ^ 0xA5))
            payload[-1] = reduce(operator.xor, payload[:-1], 0)
            fields = (chunk(b"RID ", f"G{group:02X}P{page:02X}".encode("ascii")) +
                      number(b"RTYP", 2) + number(b"RLOG", 7 if page == 3 else 1) +
                      number(b"RPHY", page) + chunk(b"RDT ", payload))
            roms.append(chunk(b"ROM ", fields))
        metadata = (number(b"GNUM", group) + chunk(b"GLBL", f"Groupe {group:02X}".encode("ascii")) +
                    number(b"GMSK", 0x7FFFF) + number(b"GTGT", 0x70))
        groups.append(chunk(b"GRRO", metadata + b"".join(roms)))
    return chunk(b"RIFF", b"CRO " + b"".join(groups))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rasm", default="rasm", help="RASM executable")
    parser.add_argument("--output", type=Path, default=HERE / "Diagnostic-CRO-4Mio.cro")
    args = parser.parse_args()
    exe = shutil.which(args.rasm)
    if not exe:
        parser.error("RASM is required to rebuild the cartridge. Specify --rasm /path/to/rasm.")
    data = build(str(Path(exe).resolve()))
    args.output.write_bytes(data)
    print(f"{args.output}: {len(data)} bytes, SHA-256 {hashlib.sha256(data).hexdigest()}")
