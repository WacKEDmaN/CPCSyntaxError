"""Run with python tools/tests/picogx_capacity.py path/to/cpcse."""
from pathlib import Path
import sys
import tempfile

from cro_groups import chunk, group, rom, run


def main():
    exe = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="cpcse-capacity-") as tmp:
        directory = Path(tmp)
        cart = directory / "capacity.cro"
        pico = ["--picogx", directory, "--picogx-launch", cart.name]
        # Each sparse group takes 32 pages even though only two are populated.
        boot = b"\xf3\x18\xfe"
        groups = b"".join(group(i, rom(0, 1, 2, boot), rom(31, 31, 2, b"x"))
                          for i in range(3))
        cart.write_bytes(chunk(b"RIFF", b"CRO " + groups))
        run(exe, directory, pico)
        extra = group(3, rom(0, 1, 2, boot))
        cart.write_bytes(chunk(b"RIFF", b"CRO " + groups + extra))
        run(exe, directory, pico, error="1.5 MiB")
        run(exe, directory, pico + ["--cro-group", "3", "--cro-wide-rom"], error="1.5 MiB")
        run(exe, directory, ["--cart", cart, "--cro-group", "3"])

        cart = directory / "capacity.cpr"
        pico[-1] = cart.name
        banks = chunk(b"cb00", boot.ljust(16384, b"\0")) + chunk(b"cb95", bytes(16384))
        cart.write_bytes(chunk(b"RIFF", b"AMS!" + banks))
        run(exe, directory, pico)
        cart.write_bytes(chunk(b"RIFF", b"AMS!" + banks + chunk(b"cb96", bytes(16384))))
        run(exe, directory, pico, error="1.5 MiB")
        print("PicoGX 96-page limit and direct CRO launch passed")


if __name__ == "__main__":
    main()
