#!/usr/bin/env python3
"""Exercise the CRO cartridge bus and a mid-command SNA on the real Z80.

Run: python3 tools/tests/cro_groups.py [path/to/cpcse]
The executable's roms/ directory must include the CPC 6128 Plus firmware.
"""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
RAM_CODE = 0x8000
RESULT = 0x9000
MARKER = 0x0333


def word(n):
    return struct.pack("<H", n)


def chunk(name, data):
    return name + struct.pack("<I", len(data)) + data + bytes(len(data) & 1)


def number(name, n):
    return chunk(name, struct.pack("<I", n))


def rom(physical, logical, kind, contents):
    desc = (chunk(b"RID ", str(physical).encode("ascii")) + number(b"RTYP", kind) +
            number(b"RLOG", logical) + number(b"RPHY", physical))
    return chunk(b"ROM ", desc + chunk(b"RDT ", contents.ljust(16384, b"\0")))


def group(group_id, *pages, mask=0x7ffff):
    payload = (number(b"GNUM", group_id) + chunk(b"GLBL", b"group") +
               number(b"GMSK", mask) + b"".join(pages))
    return chunk(b"GRRO", payload)


def read(address):
    return b"\x3a" + word(address)  # LD A,(nn)


def store(address):
    return b"\x32" + word(address)  # LD (nn),A


def command(n):
    return read(0x133c) + read(0x25c4) + read(n)


def cartridge():
    # The Z80 runs the protocol from RAM. An intervening cartridge read breaks
    # the contact sequence, whereas a write to RAM beneath a ROM does not.
    code = bytearray(read(0x133c) + read(0x0038) + read(0x25c4) + read(0x10) + read(5))
    code += read(MARKER) + store(RESULT)
    code += read(0x133c) + store(0x0038) + read(0x25c4) + read(0x10) + read(5)
    code += read(MARKER) + store(RESULT + 1)
    # An unknown ID must keep group 5 and latch UNKNOWN_ID. Save halfway
    # through its query, with the CPU spinning in RAM until the test resumes it.
    code += command(0x10) + read(255) + command(0x11) + read(0) + store(RESULT + 2)
    code += b"\x18\xfe"  # JR $
    resume = RAM_CODE + len(code)
    code += read(0) + store(RESULT + 3) + read(MARKER) + store(RESULT + 4)
    code += b"\x18\xfe"

    boot = bytearray(16384)
    source = 0x0100
    # DI / LD HL,source / LD DE,RAM_CODE / LD BC,size / LDIR / JP RAM_CODE.
    loader = (b"\xf3\x21" + word(source) + b"\x11" + word(RAM_CODE) +
              b"\x01" + word(len(code)) + b"\xed\xb0\xc3" + word(RAM_CODE))
    boot[:len(loader)] = loader
    boot[source:source + len(code)] = code
    boot[MARKER] = 0xb7
    other = bytearray(16384)
    other[MARKER] = 0xc5
    # Start with group 7. A loader that forcibly selects GNUM 0 would never boot.
    boot_page = rom(0, 1, 2, boot)
    other_page = rom(0, 1, 2, other)
    return chunk(b"RIFF", b"CRO " + group(7, boot_page) + group(5, other_page) + group(0, other_page)), resume


def run(exe, directory, args, error=None):
    cmd = [exe, "--model", "cpc6128plus", "--shot", directory / "frame.bmp",
           "--dumpram", directory / "ram.bin", "--frames", "2", *args]
    result = subprocess.run(cmd, cwd=exe.parent, capture_output=True, text=True, timeout=30)
    if error is not None:
        assert result.returncode != 0 and error in result.stdout, result.stdout
        return
    assert result.returncode == 0, result.stdout + result.stderr
    return (directory / "ram.bin").read_bytes()


def bank_reader(slots):
    # DI / enable both ROM windows via &7Fxx / select upper ROM via &DFxx.
    code = bytearray.fromhex("F3 01 80 7F ED 49 01 00 DF")
    for i, slot in enumerate(slots):
        code += bytes([0x3e, slot, 0xed, 0x79])  # LD A,slot / OUT (C),A
        code += read(0xc000) + store(RESULT + i)
    return code + b"\x76"  # HALT


def check_mapping(exe, directory):
    cart = directory / "mapping.cro"
    mount = ["--cart", cart]
    mixed = group(0, rom(0, 1, 2, bank_reader([0x85, 0x9f, 8, 212])),
                  rom(5, 1, 2, b"\x55"), rom(31, 1, 1, b"\x31"),
                  rom(42, 8, 1, b"\x84"), rom(43, 212, 1, b"\x53"))
    cart.write_bytes(chunk(b"RIFF", b"CRO " + mixed))
    ram = run(exe, directory, mount)
    assert ram[RESULT:RESULT + 4] == bytes.fromhex("55 31 84 53")

    mirror = group(0, rom(0, 1, 2, bank_reader([0x85, 0x82])),
                   rom(1, 1, 2, b"\x51"), mask=0xffff)
    cart.write_bytes(chunk(b"RIFF", b"CRO " + mirror))
    ram = run(exe, directory, mount)
    assert ram[RESULT:RESULT + 2] == bytes.fromhex("51 00")

    pages = [rom(0, 0, 2, bank_reader(range(256)))]
    pages.extend(rom(i, i, 2, bytes([i])) for i in range(1, 256))
    cart.write_bytes(chunk(b"RIFF", b"CRO " + group(0, *pages, mask=0xffffffff)))
    run(exe, directory, mount, error="256-page")
    ram = run(exe, directory, [*mount, "--cro-wide-rom"])
    assert ram[RESULT:RESULT + 256] == b"\xf3" + bytes(range(1, 256))
    print("CROMANAGER pages, mixed extension ROMs, group mask and 4 MiB interface passed")


def main():
    exe = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT / "build" / "cpcse"
    with tempfile.TemporaryDirectory(prefix="cpcse-cro-") as temp:
        directory = Path(temp)
        path = directory / "groups.cro"
        image, resume = cartridge()
        path.write_bytes(image)
        for mount in (["--cart", path], ["--picogx", directory, "--picogx-launch", path.name]):
            snap = directory / "mid-query.sna"
            ram = run(exe, directory, [*mount, "--savesna", snap])
            assert ram[RESULT:RESULT + 3] == bytes([0xb7, 0xc5, 5]), ram[RESULT:RESULT + 3]
            state = bytearray(snap.read_bytes())
            state[0x23:0x25] = word(resume)   # resume after the intentional spin loop
            snap.write_bytes(state)
            ram = run(exe, directory, [*mount, "--cro-group", "0", "--sna", snap])
            assert ram[RESULT:RESULT + 5] == bytes([0xb7, 0xc5, 5, 1, 0xc5]), ram[RESULT:RESULT + 5]
            run(exe, directory, ["--sna", snap], error="same CRO")
            # Matching GNUMs are insufficient: one changed byte still makes
            # this a different medium. Also reject a PicoGX/ordinary bus mix.
            different = bytearray(image)
            different[image.index(bytes(16) + b"\xb7" + bytes(16)) + 16] ^= 1
            path.write_bytes(different)
            run(exe, directory, [*mount, "--sna", snap], error="same CRO")
            path.write_bytes(image)
            other_bus = (["--picogx", directory, "--picogx-launch", path.name]
                         if mount[0] == "--cart" else ["--cart", path])
            run(exe, directory, [*other_bus, "--sna", snap], error="same cartridge interface")
            print(f"{mount[0]}: group switch, unknown ID, snapshot and media identity passed")
        check_mapping(exe, directory)


if __name__ == "__main__":
    main()
