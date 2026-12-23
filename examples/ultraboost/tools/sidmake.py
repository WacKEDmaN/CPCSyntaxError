"""sidmake.py - a C64 .sid file (PSID v2) from SID register frames: a small 6502 player and the frames as data.

The frames are coded as ubs.py's (without its repeats): a byte of groups, then each group's mask and its
values. The player (assembled here) is the PSID's init ($1000) and play ($1003) routines; the data follows.
Played on a C64, in a SID player, or by the Ultraboost (SIDPLAY loads the file into the card, which runs it).
"""
import struct
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ubs  # noqa: E402


class Asm:
    """just the 6502 the player needs: emit bytes, labels, 16-bit and branch fixups"""
    def __init__(self, org):
        self.org, self.b, self.lab, self.fix = org, bytearray(), {}, []

    def pc(self):
        return self.org + len(self.b)

    def label(self, n):
        self.lab[n] = self.pc()

    def op(self, code, *args):
        self.b.append(code)
        for a in args:
            if isinstance(a, str):              # a label: 16-bit, or a branch's 8-bit offset when it starts with '>'
                if a.startswith("~"):
                    self.fix.append(("rel", len(self.b), a[1:])); self.b.append(0)
                elif a.startswith("<") or a.startswith(">"):
                    self.fix.append((a[0], len(self.b), a[1:])); self.b.append(0)
                else:
                    self.fix.append(("abs", len(self.b), a)); self.b += b"\0\0"
            elif a > 0xFF or a < 0:
                self.b += struct.pack("<H", a & 0xFFFF)
            else:
                self.b.append(a)

    def done(self):
        for kind, at, n in self.fix:
            v = self.lab[n]
            if kind == "abs":
                self.b[at:at + 2] = struct.pack("<H", v)
            elif kind == "<":
                self.b[at] = v & 0xFF
            elif kind == ">":
                self.b[at] = v >> 8
            else:
                d = v - (self.org + at + 1)
                assert -128 <= d <= 127, "branch to %s too far" % n
                self.b[at] = d & 0xFF
        return bytes(self.b)


PTR, G, M, CNT = 0xFB, 0xFD, 0xFE, 0xF8   # zero page: the data pointer, the groups, a mask, frames left (2)


def player(nframes):
    a = Asm(0x1000)
    a.op(0x4C, "init")                      # $1000 init
    a.op(0x4C, "play")                      # $1003 play
    a.label("init")
    a.op(0xA9, "<data"); a.op(0x85, PTR)    # lda #<data : sta ptr
    a.op(0xA9, ">data"); a.op(0x85, PTR + 1)
    a.op(0xA9, nframes & 0xFF); a.op(0x85, CNT)
    a.op(0xA9, nframes >> 8); a.op(0x85, CNT + 1)
    a.op(0x60)                              # rts
    a.label("play")
    a.op(0xA0, 0)                           # ldy #0
    a.op(0xB1, PTR); a.op(0xC8); a.op(0x85, G)   # lda (ptr),y : iny : sta g
    for vc, nxt in ((0, "v1"), (7, "v2"), (14, "vf")):
        a.op(0xA2, vc)                      # ldx #base
        a.op(0x46, G)                       # lsr g
        a.op(0x90, "~" + nxt)               # bcc next
        a.op(0x20, "voice")                 # jsr voice
        a.label(nxt)
    a.op(0x46, G); a.op(0x90, "~adv"); a.op(0x20, "filt")
    a.label("adv")
    a.op(0x98); a.op(0x18); a.op(0x65, PTR); a.op(0x85, PTR)   # tya : clc : adc ptr : sta ptr
    a.op(0x90, "~nc"); a.op(0xE6, PTR + 1)  # bcc : inc ptr+1
    a.label("nc")
    a.op(0xA5, CNT); a.op(0xD0, "~dl"); a.op(0xC6, CNT + 1)   # lda cnt : bne : dec cnt+1
    a.label("dl")
    a.op(0xC6, CNT); a.op(0xA5, CNT); a.op(0x05, CNT + 1)     # dec cnt : lda cnt : ora cnt+1
    a.op(0xD0, "~out"); a.op(0x4C, "init")  # bne out : jmp init (the song again)
    a.label("out")
    a.op(0x60)
    # voice: X = its first register, Y -> its mask
    a.label("voice")
    a.op(0xB1, PTR); a.op(0xC8); a.op(0x85, M)   # lda (ptr),y : iny : sta m
    a.op(0x24, M)                           # bit m (N its bit 7: iny took the load's)
    a.op(0x10, "~nopre")                    # bpl: no control byte first
    a.op(0xB1, PTR); a.op(0xC8); a.op(0x9D, 0xD404)   # lda (ptr),y : iny : sta $d404,x
    a.label("nopre")
    for bit, reg in ((1, 0), (2, 1), (4, 2), (8, 3), (0x20, 5), (0x40, 6), (0x10, 4)):
        lab = "vs%d" % reg
        a.op(0xA5, M); a.op(0x29, bit); a.op(0xF0, "~" + lab)   # lda m : and #bit : beq
        a.op(0xB1, PTR); a.op(0xC8); a.op(0x9D, 0xD400 + reg)   # lda (ptr),y : iny : sta $d400+reg,x
        a.label(lab)
    a.op(0x60)
    a.label("filt")
    a.op(0xB1, PTR); a.op(0xC8); a.op(0x85, M)
    for bit, reg in ((1, 21), (2, 22), (4, 23), (8, 24)):
        lab = "fs%d" % reg
        a.op(0xA5, M); a.op(0x29, bit); a.op(0xF0, "~" + lab)
        a.op(0xB1, PTR); a.op(0xC8); a.op(0x8D, 0xD400 + reg)   # sta $d400+reg
        a.label(lab)
    a.op(0x60)
    a.label("data")
    return a


def write_sid(path, frames, name, author, released):
    """frames: ubs.py's (state, pre) list, the frequencies for the C64's clock -> a PSID file"""
    enc = ubs.frames_to_bytes(frames)
    a = player(len(frames))
    code = a.done() + b"".join(enc)
    if 0x1000 + len(code) > 0xD000:
        raise SystemExit("%s: %d bytes, too long for memory under $D000" % (path, len(code)))
    def text(s):
        return s.encode("latin-1", "replace")[:32].ljust(32, b"\0")
    head = (b"PSID" + struct.pack(">HHHHHHHI", 2, 0x7C, 0, 0x1000, 0x1003, 1, 1, 0)
            + text(name) + text(author) + text(released)
            + struct.pack(">HBBH", 0x0024, 0, 0, 0))   # flags: PAL, 8580; no relocation info
    assert len(head) == 0x7C
    data = head + struct.pack("<H", 0x1000) + code
    open(path, "wb").write(data)
    return len(data)
