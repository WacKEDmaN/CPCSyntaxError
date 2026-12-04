#!/usr/bin/env python3
"""Run the CRO mapping, metadata and machine-policy tests against a built emulator."""
import subprocess
import sys
import tempfile
from pathlib import Path

from cro_groups import ROOT, chunk, number, read, store


def rom(page, kind, slot, payload):
    fields = chunk(b"RDT ", payload) + number(b"RPHY", page)
    return chunk(b"ROM ", fields + number(b"RTYP", kind) + number(b"RLOG", slot))


def group(group_id, roms, hint=0):
    return chunk(b"GRRO", number(b"GNUM", group_id) + number(b"GTGT", hint) + b"".join(roms))


def read_slots(slots):
    # Enable upper ROM, select a slot with OUT (&DFxx),A, copy its byte into RAM.
    code = bytes.fromhex("F3 01 00 7F 3E 80 ED 79 01 00 DF")
    for i, slot in enumerate(slots):
        code += bytes([0x3E, slot, 0xED, 0x79]) + read(0xC000) + store(0x9000 + i)
    return code + bytes.fromhex("76 18 FD")


def main():
    exe = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT / "build" / "cpcse"
    with tempfile.TemporaryDirectory(prefix="cpcse-mapping-") as name:
        tmp = Path(name)
        cart = tmp / "test.cro"
        ram = tmp / "ram.bin"

        def run(*options, model=None, marker=None, error=None):
            args = [exe, "--shot", tmp / "frame.bmp", "--dumpram", ram,
                    "--frames", "1", "--cart", cart, *options]
            result = subprocess.run(args, cwd=exe.parent, capture_output=True, timeout=30, text=True)
            out = result.stdout + result.stderr
            if error:
                assert result.returncode != 0 and error in out, out
                return
            assert result.returncode == 0 and f"model={model} " in out, out
            if marker:
                actual = ram.read_bytes()[0x9000:0x9000 + len(marker)]
                assert actual == marker, (actual, marker)

        # Real CROMANAGER placement and an extension logical number independent of RPHY.
        plus = [rom(0, 2, 1, read_slots([0x9F, 42])), rom(31, 1, 1, b"\x31"),
                rom(32, 1, 42, b"\x2a")]
        classic = [rom(0, 0, 0, read_slots([42])), rom(50, 1, 42, b"\xc4")]
        cart.write_bytes(chunk(b"RIFF", b"CRO " + group(7, plus, 1 << 4) +
                               group(0xFFFFFFFF, classic, 1 << 2)))
        run(model="Amstrad 6128 Plus", marker=b"\x31\x2a")
        run("--cro-group", "4294967295", model="Amstrad CPC 6128", marker=b"\xc4")
        run("--cro-ignore-hint", model="Amstrad GX4000", marker=b"\x31\x2a")
        run("--model", "cpc464", model="Amstrad CPC 464")
        run("--model", "cpc464", "--cro-machine", "auto", model="Amstrad 6128 Plus")
        run("--cro-group", "1", error="No group")
        run("--cro-group", "4294967296", error="requires")
        run("--cro-machine", "ask", error="confirmation")

        cart.write_bytes(chunk(b"RIFF", b"CRO " + group(0, [
            rom(0, 2, 1, read_slots([255, 254])), rom(255, 2, 1, b"\xa5")])))
        run(error="256-page")
        run("--cro-wide-rom", model="Amstrad GX4000", marker=b"\xa5\x00")
        cart.write_bytes(cart.read_bytes()[:-1])
        run(error="RIFF size")
    print("CRO placement, machine selection, page 255 and rejection checks passed")


if __name__ == "__main__":
    main()
