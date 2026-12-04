#!/usr/bin/env python3
"""
Build a bootable Amstrad CPC .DSK from a raw binary.

Produces a 40-track / 9-sector CPC DATA-format image containing the binary
(with a correct AMSDOS header) plus a one-line BASIC loader, so the disk boots
with  RUN"DISC".

    python make_dsk.py out.bin --org 0x4000 --name PROG --out dist/prog.dsk

The generated loader reserves memory before loading:

    10 MEMORY &3FFF:LOAD"PROG.BIN":CALL &4000

That MEMORY statement is load-bearing. BASIC only uses memory *below* HIMEM,
and HIMEM defaults high (~&A67B with the disc ROM), so without reserving,
BASIC's variable/string space and the AMSDOS disc buffers overlap the loaded
code and any RAM it later uses. The symptom is not a clean failure - it loads,
runs, and corrupts unpredictably.

By default MEMORY is set to ORG-1. If the program also scribbles on RAM ABOVE
its own image (lookup tables, buffers, a second screen), that is already
covered. If it uses RAM BELOW its ORG, pass --memory explicitly to protect it.
"""
import argparse, os, struct, sys

NTRACK, SPT = 40, 9          # CPC DATA format


def amsdos(name, ext, load, exec_, data, ftype=2):
    """Prefix DATA with a 128-byte AMSDOS header."""
    h = bytearray(128)
    h[1:9]   = name.ljust(8)[:8].encode()
    h[9:12]  = ext.ljust(3)[:3].encode()
    h[18]    = ftype
    h[19:21] = struct.pack("<H", len(data) & 0xFFFF)
    h[21:23] = struct.pack("<H", load)
    h[23]    = 0xFF
    h[24:26] = struct.pack("<H", len(data) & 0xFFFF)
    h[26:28] = struct.pack("<H", exec_)
    h[64:67] = struct.pack("<I", len(data))[:3]
    h[67:69] = struct.pack("<H", sum(h[0:67]) & 0xFFFF)
    return bytes(h) + data


def build_dsk(files, label="CPCDISK"):
    """files = [(name, ext, payload), ...] -> .dsk bytes."""
    nblk = (NTRACK * SPT) // 2
    blocks = [bytearray(1024) for _ in range(nblk)]
    entries = []
    nb = 2                                    # blocks 0,1 hold the directory
    for name, ext, data in files:
        used = []
        for k in range((len(data) + 1023) // 1024):
            blocks[nb][:] = data[k * 1024:(k + 1) * 1024].ljust(1024, b'\0')
            used.append(nb); nb += 1
        recs = (len(data) + 127) // 128
        bi = xt = 0
        while bi < len(used):
            chunk = used[bi:bi + 16]
            e = bytearray(32)
            e[1:9]  = name.ljust(8)[:8].encode()
            e[9:12] = ext.ljust(3)[:3].encode()
            e[12] = xt & 0x1F
            e[14] = (xt >> 5) & 0x3F
            e[15] = min(128, recs - xt * 128)
            for j, b in enumerate(chunk):
                e[16 + j] = b
            entries.append(bytes(e)); bi += 16; xt += 1

    dirb = bytearray(b'\xE5' * 2048)
    for i, e in enumerate(entries):
        dirb[i * 32:(i + 1) * 32] = e
    blocks[0][:] = dirb[:1024]
    blocks[1][:] = dirb[1024:]

    secs = [bytes(blocks[b][s * 512:(s + 1) * 512])
            for b in range(nblk) for s in (0, 1)]
    while len(secs) < NTRACK * SPT:
        secs.append(b'\xE5' * 512)

    out = bytearray(256)
    out[0:34]  = b"MV - CPCEMU Disk-File\r\nDisk-Info\r\n"
    out[34:48] = label.ljust(14)[:14].encode()
    out[48] = NTRACK; out[49] = 1; out[50] = 0; out[51] = 0x13
    si = 0
    for t in range(NTRACK):
        th = bytearray(256)
        th[0:12] = b"Track-Info\r\n"
        th[0x10] = t; th[0x14] = 2; th[0x15] = SPT
        th[0x16] = 0x4E; th[0x17] = 0xE5
        for s in range(SPT):
            o = 0x18 + s * 8
            th[o] = t; th[o + 2] = 0xC1 + s; th[o + 3] = 2
        out += th
        for s in range(SPT):
            out += secs[si]; si += 1
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("binary", help="raw assembled binary")
    ap.add_argument("--org", required=True,
                    help="load/exec address, e.g. 0x4000 or &4000")
    ap.add_argument("--name", default="PROG", help="8.3 basename (default PROG)")
    ap.add_argument("--out", default="dist/prog.dsk")
    ap.add_argument("--memory", default=None,
                    help="MEMORY value for the loader (default ORG-1)")
    ap.add_argument("--mode", type=int, default=None,
                    help="optional MODE n at the start of the loader")
    ap.add_argument("--label", default="CPCDISK", help="disk label")
    args = ap.parse_args()

    org = int(args.org.replace("&", "0x"), 0)
    mem = int(args.memory.replace("&", "0x"), 0) if args.memory else org - 1
    if mem >= org:
        sys.exit(f"--memory &{mem:04X} must be below --org &{org:04X}, "
                 "otherwise BASIC can still overwrite the program")

    name = args.name.upper()[:8]
    data = open(args.binary, "rb").read()

    loader = b"10 "
    if args.mode is not None:
        loader += b"MODE %d:" % args.mode
    loader += b'MEMORY &%04X:LOAD"%s.BIN":CALL &%04X\r\n' % (
        mem, name.encode(), org)

    dsk = build_dsk([
        ("DISC", "BAS", loader),
        (name,   "BIN", amsdos(name, "BIN", org, org, data)),
    ], label=args.label)

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    open(args.out, "wb").write(dsk)
    print(f"  {name}.BIN: {len(data)} bytes @ &{org:04X}")
    print(f"  loader   : {loader.decode('latin1').strip()}")
    print(f"  wrote    : {args.out} ({len(dsk)} bytes)")
    print('Boot in an emulator with  RUN"DISC"')


if __name__ == "__main__":
    main()
