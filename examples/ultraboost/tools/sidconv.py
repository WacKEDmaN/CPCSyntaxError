"""sidconv.py - a C64 .sid file (PSID or RSID) to a UBS song for SIDPLAY (ubs.py).

A CPC can't run the tune's 6502 code, so this does, here: a 6502 (the documented instructions and the
undocumented ones players use) in a 64K C64 memory with no ROMs, the tune's init once and then its play
routine (or, for RSID and play address 0, the interrupt handler it sets) at its rate, the writes to the SID
($D400-$D41C) noted a frame at a time. The frequencies are retuned from the C64's clock (985248 Hz, PAL)
to the card's SID (1 MHz). CIA-timed tunes are played at the nearest of 50, 60, 100 and 150 Hz.

  python -I sidconv.py tune.sid out.UBS [--song N] [--seconds S]

Not done: KERNAL or BASIC calls (no ROMs), digis written to $D418 faster than a frame, the 6502's cycle
timing within a frame.
"""
import argparse
import struct
import sys
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ubs  # noqa: E402

C64_HZ = 985248.0
SID_HZ = 1000000.0


class Stop(Exception):
    pass


class CPU:
    def __init__(self, mem):
        self.m = mem
        self.a = self.x = self.y = 0
        self.s = 0xFF
        self.p = 0x24
        self.pc = 0
        self.writes = []          # (reg, value) to the SID this frame
        self.cia_timer = None
        self.lfsr = 0x7FFFF8

    # ---- memory
    def rd(self, a):
        a &= 0xFFFF
        if 0xD400 <= a <= 0xD7FF:
            r = a & 0x1F
            if r == 0x1B:          # OSC3: something that changes (players use it for noise)
                self.lfsr = ((self.lfsr << 1) | (((self.lfsr >> 22) ^ (self.lfsr >> 17)) & 1)) & 0x7FFFFF
                return self.lfsr & 0xFF
            return 0
        if a == 0xD012:            # the raster line: moving, so waits on it end
            self.m[0xD012] = (self.m[0xD012] + 1) & 0xFF
        return self.m[a]

    def wr(self, a, v):
        a &= 0xFFFF
        v &= 0xFF
        if 0xD400 <= a <= 0xD7FF:
            r = a & 0x1F
            if r < 25:
                self.writes.append((r, v))
            return
        if a in (0xDC04, 0xDC05):
            self.m[a] = v
            self.cia_timer = self.m[0xDC04] | self.m[0xDC05] << 8
            return
        self.m[a] = v

    def rd16(self, a):
        return self.rd(a) | self.rd(a + 1) << 8

    def push(self, v):
        self.m[0x100 + self.s] = v & 0xFF
        self.s = (self.s - 1) & 0xFF

    def pull(self):
        self.s = (self.s + 1) & 0xFF
        return self.m[0x100 + self.s]

    # ---- flags
    def nz(self, v):
        v &= 0xFF
        self.p = (self.p & 0x7D) | (v & 0x80) | (0 if v else 2)
        return v

    def flag(self, bit, on):
        self.p = (self.p | bit) if on else (self.p & ~bit & 0xFF)

    # ---- run until the routine returns to 'until' (an RTS or RTI to it), or n instructions
    def call(self, addr, a=0, rti=False, limit=2000000):
        self.a = a & 0xFF
        ret = 0xFFF0
        if rti:
            self.push(ret >> 8); self.push(ret & 0xFF); self.push(self.p)
        else:
            self.push((ret - 1) >> 8); self.push((ret - 1) & 0xFF)
        self.pc = addr
        for _ in range(limit):
            if self.pc == ret or self.pc in (0xEA31, 0xEA81, 0xFEBC):   # (back, or into the KERNAL's interrupt end)
                return True
            self.step()
        return False

    def adr(self, mode):
        pc = self.pc
        m = self.m
        if mode == "imm":
            self.pc = pc + 1; return pc
        if mode == "zp":
            self.pc = pc + 1; return m[pc]
        if mode == "zpx":
            self.pc = pc + 1; return (m[pc] + self.x) & 0xFF
        if mode == "zpy":
            self.pc = pc + 1; return (m[pc] + self.y) & 0xFF
        if mode == "abs":
            self.pc = pc + 2; return m[pc] | m[(pc + 1) & 0xFFFF] << 8
        if mode == "abx":
            self.pc = pc + 2; return ((m[pc] | m[(pc + 1) & 0xFFFF] << 8) + self.x) & 0xFFFF
        if mode == "aby":
            self.pc = pc + 2; return ((m[pc] | m[(pc + 1) & 0xFFFF] << 8) + self.y) & 0xFFFF
        if mode == "izx":
            self.pc = pc + 1; z = (m[pc] + self.x) & 0xFF; return m[z] | m[(z + 1) & 0xFF] << 8
        if mode == "izy":
            self.pc = pc + 1; z = m[pc]; return ((m[z] | m[(z + 1) & 0xFF] << 8) + self.y) & 0xFFFF
        raise ValueError(mode)

    def adc(self, v):
        c = self.p & 1
        if self.p & 8:             # decimal
            lo = (self.a & 15) + (v & 15) + c
            hi = (self.a >> 4) + (v >> 4)
            if lo > 9: lo += 6; hi += 1
            self.flag(0x40, (~(self.a ^ v) & (self.a ^ (hi << 4)) & 0x80) != 0)
            if hi > 9: hi += 6
            self.flag(1, hi > 15)
            self.a = self.nz(((hi << 4) | (lo & 15)) & 0xFF)
            return
        r = self.a + v + c
        self.flag(0x40, (~(self.a ^ v) & (self.a ^ r) & 0x80) != 0)
        self.flag(1, r > 0xFF)
        self.a = self.nz(r)

    def sbc(self, v):
        if self.p & 8:
            c = self.p & 1
            lo = (self.a & 15) - (v & 15) - (1 - c)
            hi = (self.a >> 4) - (v >> 4)
            if lo < 0: lo -= 6; hi -= 1
            if hi < 0: hi -= 6
            r = self.a - v - (1 - c)
            self.flag(0x40, ((self.a ^ v) & (self.a ^ r) & 0x80) != 0)
            self.flag(1, r >= 0)
            self.a = self.nz(((hi << 4) | (lo & 15)) & 0xFF)
            return
        self.adc(v ^ 0xFF)

    def cmp(self, r, v):
        d = r - v
        self.flag(1, d >= 0)
        self.nz(d)

    def asl(self, v): self.flag(1, v & 0x80); return self.nz(v << 1)
    def lsr(self, v): self.flag(1, v & 1); return self.nz(v >> 1)
    def rol(self, v): c = self.p & 1; self.flag(1, v & 0x80); return self.nz(v << 1 | c)
    def ror(self, v): c = self.p & 1; self.flag(1, v & 1); return self.nz(v >> 1 | c << 7)

    def branch(self, cond):
        off = self.m[self.pc]
        self.pc += 1
        if cond:
            self.pc = (self.pc + (off - 256 if off & 0x80 else off)) & 0xFFFF

    def step(self):
        op = self.m[self.pc]
        self.pc = (self.pc + 1) & 0xFFFF
        e = OPS.get(op)
        if e is None:
            raise Stop("6502 instruction $%02X at $%04X not known" % (op, (self.pc - 1) & 0xFFFF))
        e(self)


def _build():
    t = {}
    modes = {"imm": None}
    # loads, stores
    def ld(reg, mode):
        def f(c):
            setattr(c, reg, c.nz(c.rd(c.adr(mode))))
        return f
    def st(reg, mode):
        def f(c):
            c.wr(c.adr(mode), getattr(c, reg))
        return f
    for op, mode in ((0xA9, "imm"), (0xA5, "zp"), (0xB5, "zpx"), (0xAD, "abs"), (0xBD, "abx"), (0xB9, "aby"), (0xA1, "izx"), (0xB1, "izy")):
        t[op] = ld("a", mode)
    for op, mode in ((0xA2, "imm"), (0xA6, "zp"), (0xB6, "zpy"), (0xAE, "abs"), (0xBE, "aby")):
        t[op] = ld("x", mode)
    for op, mode in ((0xA0, "imm"), (0xA4, "zp"), (0xB4, "zpx"), (0xAC, "abs"), (0xBC, "abx")):
        t[op] = ld("y", mode)
    for op, mode in ((0x85, "zp"), (0x95, "zpx"), (0x8D, "abs"), (0x9D, "abx"), (0x99, "aby"), (0x81, "izx"), (0x91, "izy")):
        t[op] = st("a", mode)
    for op, mode in ((0x86, "zp"), (0x96, "zpy"), (0x8E, "abs")):
        t[op] = st("x", mode)
    for op, mode in ((0x84, "zp"), (0x94, "zpx"), (0x8C, "abs")):
        t[op] = st("y", mode)
    # ALU with A
    alu = {0x09: "ora", 0x29: "and", 0x49: "eor", 0x69: "adc", 0xC9: "cmp", 0xE9: "sbc"}
    offs = {"imm": 0, "zp": -4, "zpx": 12, "abs": 4, "abx": 20, "aby": 16, "izx": -8, "izy": 8}
    def aluf(kind, mode):
        def f(c):
            v = c.rd(c.adr(mode))
            if kind == "ora": c.a = c.nz(c.a | v)
            elif kind == "and": c.a = c.nz(c.a & v)
            elif kind == "eor": c.a = c.nz(c.a ^ v)
            elif kind == "adc": c.adc(v)
            elif kind == "sbc": c.sbc(v)
            else: c.cmp(c.a, v)
        return f
    for base, kind in alu.items():
        for mode, o in offs.items():
            t[base + o] = aluf(kind, mode)
    t[0xEB] = aluf("sbc", "imm")
    for op, reg, mode in ((0xE0, "x", "imm"), (0xE4, "x", "zp"), (0xEC, "x", "abs"), (0xC0, "y", "imm"), (0xC4, "y", "zp"), (0xCC, "y", "abs")):
        t[op] = (lambda reg, mode: lambda c: c.cmp(getattr(c, reg), c.rd(c.adr(mode))))(reg, mode)
    # read-modify-write
    def rmw(kind, mode):
        def f(c):
            if mode == "acc":
                c.a = getattr(c, kind)(c.a)
                return
            a = c.adr(mode)
            c.wr(a, getattr(c, kind)(c.rd(a)))
        return f
    for base, kind in ((0x06, "asl"), (0x46, "lsr"), (0x26, "rol"), (0x66, "ror")):
        t[base] = rmw(kind, "zp"); t[base + 16] = rmw(kind, "zpx"); t[base + 8] = rmw(kind, "abs"); t[base + 24] = rmw(kind, "abx")
        t[base + 4] = rmw(kind, "acc")
    def incdec(d, mode):
        def f(c):
            a = c.adr(mode)
            c.wr(a, c.nz(c.rd(a) + d))
        return f
    for base, d in ((0xE6, 1), (0xC6, -1)):
        t[base] = incdec(d, "zp"); t[base + 16] = incdec(d, "zpx"); t[base + 8] = incdec(d, "abs"); t[base + 24] = incdec(d, "abx")
    t[0xE8] = lambda c: setattr(c, "x", c.nz(c.x + 1))
    t[0xCA] = lambda c: setattr(c, "x", c.nz(c.x - 1))
    t[0xC8] = lambda c: setattr(c, "y", c.nz(c.y + 1))
    t[0x88] = lambda c: setattr(c, "y", c.nz(c.y - 1))
    # transfers
    t[0xAA] = lambda c: setattr(c, "x", c.nz(c.a))
    t[0x8A] = lambda c: setattr(c, "a", c.nz(c.x))
    t[0xA8] = lambda c: setattr(c, "y", c.nz(c.a))
    t[0x98] = lambda c: setattr(c, "a", c.nz(c.y))
    t[0xBA] = lambda c: setattr(c, "x", c.nz(c.s))
    t[0x9A] = lambda c: setattr(c, "s", c.x)
    # stack
    t[0x48] = lambda c: c.push(c.a)
    t[0x68] = lambda c: setattr(c, "a", c.nz(c.pull()))
    t[0x08] = lambda c: c.push(c.p | 0x30)
    t[0x28] = lambda c: setattr(c, "p", (c.pull() & 0xEF) | 0x20)
    # flags
    for op, bit, on in ((0x18, 1, 0), (0x38, 1, 1), (0x58, 4, 0), (0x78, 4, 1), (0xB8, 0x40, 0), (0xD8, 8, 0), (0xF8, 8, 1)):
        t[op] = (lambda bit, on: lambda c: c.flag(bit, on))(bit, on)
    # BIT
    def bit(mode):
        def f(c):
            v = c.rd(c.adr(mode))
            c.p = (c.p & 0x3D) | (v & 0xC0) | (0 if (c.a & v) else 2)
        return f
    t[0x24] = bit("zp"); t[0x2C] = bit("abs")
    # branches
    for op, bit_, want in ((0x10, 0x80, 0), (0x30, 0x80, 1), (0x50, 0x40, 0), (0x70, 0x40, 1), (0x90, 1, 0), (0xB0, 1, 1), (0xD0, 2, 0), (0xF0, 2, 1)):
        t[op] = (lambda b, w: lambda c: c.branch(bool(c.p & b) == bool(w)))(bit_, want)
    # jumps
    def jmp(c): c.pc = c.m[c.pc] | c.m[(c.pc + 1) & 0xFFFF] << 8
    def jmpi(c):
        a = c.m[c.pc] | c.m[(c.pc + 1) & 0xFFFF] << 8
        c.pc = c.rd(a) | c.rd((a & 0xFF00) | ((a + 1) & 0xFF)) << 8
    def jsr(c):
        a = c.m[c.pc] | c.m[(c.pc + 1) & 0xFFFF] << 8
        r = (c.pc + 1) & 0xFFFF
        c.push(r >> 8); c.push(r & 0xFF)
        c.pc = a
    def rts(c): lo = c.pull(); c.pc = ((c.pull() << 8 | lo) + 1) & 0xFFFF
    def rti(c): c.p = (c.pull() & 0xEF) | 0x20; lo = c.pull(); c.pc = c.pull() << 8 | lo
    def brk(c): raise Stop("BRK at $%04X" % ((c.pc - 1) & 0xFFFF))
    t[0x4C] = jmp; t[0x6C] = jmpi; t[0x20] = jsr; t[0x60] = rts; t[0x40] = rti; t[0x00] = brk
    t[0xEA] = lambda c: None
    # undocumented ones players use
    for op, n in ((0x1A, 0), (0x3A, 0), (0x5A, 0), (0x7A, 0), (0xDA, 0), (0xFA, 0), (0x80, 1), (0x82, 1), (0x89, 1), (0xC2, 1), (0xE2, 1),
                  (0x04, 1), (0x44, 1), (0x64, 1), (0x14, 1), (0x34, 1), (0x54, 1), (0x74, 1), (0xD4, 1), (0xF4, 1),
                  (0x0C, 2), (0x1C, 2), (0x3C, 2), (0x5C, 2), (0x7C, 2), (0xDC, 2), (0xFC, 2)):
        t[op] = (lambda n: lambda c: setattr(c, "pc", (c.pc + n) & 0xFFFF))(n)
    def lax(mode):
        def f(c):
            v = c.nz(c.rd(c.adr(mode))); c.a = v; c.x = v
        return f
    for op, mode in ((0xA7, "zp"), (0xB7, "zpy"), (0xAF, "abs"), (0xBF, "aby"), (0xA3, "izx"), (0xB3, "izy")):
        t[op] = lax(mode)
    def sax(mode):
        return lambda c: c.wr(c.adr(mode), c.a & c.x)
    for op, mode in ((0x87, "zp"), (0x97, "zpy"), (0x8F, "abs"), (0x83, "izx")):
        t[op] = sax(mode)
    def combo(first, then):
        def mk(mode):
            def f(c):
                a = c.adr(mode)
                v = c.rd(a)
                if first == "dec": v = (v - 1) & 0xFF
                elif first == "inc": v = (v + 1) & 0xFF
                else: v = getattr(c, first)(v)
                c.wr(a, v)
                if then == "cmp": c.cmp(c.a, v)
                elif then == "sbc": c.sbc(v)
                elif then == "ora": c.a = c.nz(c.a | v)
                elif then == "and": c.a = c.nz(c.a & v)
                elif then == "eor": c.a = c.nz(c.a ^ v)
                else: c.adc(v)
            return f
        return mk
    for base, first, then in ((0xC3, "dec", "cmp"), (0xE3, "inc", "sbc"), (0x03, "asl", "ora"), (0x23, "rol", "and"), (0x43, "lsr", "eor"), (0x63, "ror", "adc")):
        mk = combo(first, then)
        for o, mode in ((4, "zp"), (20, "zpx"), (12, "abs"), (28, "abx"), (24, "aby"), (0, "izx"), (16, "izy")):
            t[base + o] = mk(mode)
    t[0x0B] = t[0x2B] = lambda c: (setattr(c, "a", c.nz(c.a & c.rd(c.adr("imm")))), c.flag(1, c.a & 0x80))
    t[0x4B] = lambda c: setattr(c, "a", c.lsr(c.a & c.rd(c.adr("imm"))))
    t[0xCB] = lambda c: (lambda v: (setattr(c, "x", c.nz((c.a & c.x) - v)), c.flag(1, (c.a & c.x) >= v)))(c.rd(c.adr("imm")))
    return t


OPS = _build()


def load_sid(data):
    magic = data[:4]
    if magic not in (b"PSID", b"RSID"):
        raise SystemExit("not a .sid file (PSID or RSID)")
    ver, off, load, init, play, songs, start, speed = struct.unpack_from(">HHHHHHHI", data, 4)
    name, author, released = (data[0x16 + 32 * k:0x36 + 32 * k].split(b"\0")[0].decode("latin-1") for k in range(3))
    body = data[off:]
    if load == 0:
        load = body[0] | body[1] << 8
        body = body[2:]
    return dict(rsid=magic == b"RSID", load=load, init=init, play=play, songs=songs, start=start, speed=speed,
                name=name, author=author, released=released, body=body)


def convert(sid, song, seconds):
    mem = bytearray(65536)
    mem[sid["load"]:sid["load"] + len(sid["body"])] = sid["body"][:65536 - sid["load"]]
    cpu = CPU(mem)
    init = sid["init"] or sid["load"]
    if not cpu.call(init, song - 1):
        raise SystemExit("init did not return")
    play = sid["play"]
    irq = play == 0
    cia = bool((sid["speed"] >> min(song - 1, 31)) & 1) or sid["rsid"]
    rate_hz = 50.0
    if cia and cpu.cia_timer:
        rate_hz = C64_HZ / (cpu.cia_timer + 1)
    rate = min((50, 60, 100, 150), key=lambda r: abs(r - rate_hz))
    # registers as the tune leaves them after init (its first frame is a key frame: all of them)
    regs = [0] * 25
    for r, v in cpu.writes:
        regs[r] = v
    cpu.writes = []
    frames = []
    calls_per_frame = max(1, round(rate_hz / rate)) if rate_hz > rate * 1.5 else 1
    for f in range(int(seconds * rate)):
        for _ in range(calls_per_frame):
            if irq:
                vec = mem[0x314] | mem[0x315] << 8
                if vec in (0, 0xEA31):
                    vec = mem[0xFFFE] | mem[0xFFFF] << 8
                ok = cpu.call(vec, rti=True, limit=200000)
            else:
                ok = cpu.call(play, limit=200000)
            if not ok:
                raise SystemExit("the play routine did not return (frame %d)" % f)
        pre = {}
        # a voice's control register written more than once with its gate going off then on: the off first
        seen = {}
        for r, v in cpu.writes:
            if r < 21 and r % 7 == 4:
                seen.setdefault(r // 7, []).append(v)
            regs[r] = v
        for vc, vals in seen.items():
            if len(vals) > 1 and any(not (x & 1) for x in vals[:-1]) and (vals[-1] & 1):
                pre[vc] = next(x for x in vals[:-1] if not (x & 1))
        cpu.writes = []
        out = list(regs)
        for vc in range(3):                       # retuned to 1 MHz
            fq = regs[vc * 7] | regs[vc * 7 + 1] << 8
            fq = min(0xFFFF, int(fq * C64_HZ / SID_HZ + 0.5))
            out[vc * 7], out[vc * 7 + 1] = fq & 0xFF, fq >> 8
        frames.append((out, pre))
    return frames, rate


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("sid")
    ap.add_argument("out")
    ap.add_argument("--song", type=int, default=0, help="the tune in the file (default: its start song)")
    ap.add_argument("--seconds", type=float, default=150)
    a = ap.parse_args()
    sid = load_sid(open(a.sid, "rb").read())
    song = a.song or sid["start"] or 1
    frames, rate = convert(sid, song, a.seconds)
    size, raw = ubs.write(a.out, frames, sid["name"], sid["author"], sid["released"], rate)
    print("%s: \"%s\" by %s, song %d of %d, %d frames at %d Hz, %d bytes (%d before repeats)"
          % (a.out, sid["name"], sid["author"], song, sid["songs"], len(frames), rate, size, raw))


if __name__ == "__main__":
    main()
