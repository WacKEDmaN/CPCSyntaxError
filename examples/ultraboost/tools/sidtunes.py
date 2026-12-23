"""sidtunes.py - the SID player disc's own tunes (original music, written for the Ultraboost), as C64 .sid files.

A tiny tracker: each tune is three voices of patterns, a step a few frames long; a voice plays with an
instrument (its waveform, envelope, pulse width, vibrato, arpeggio, drums) and the filter follows the tune's
own curve. The frames become a PSID file with a small 6502 player (sidmake.py), checked here by playing it in
sidconv.py's 6502: its SID writes must give the frames back.

  python -I sidtunes.py OUTDIR      -> OUTDIR/THEME.SID, NEONRUN.SID, NIGHTDRV.SID
"""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sidmake  # noqa: E402
import sidconv  # noqa: E402

NOTE = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}


def midi(tok):
    """'C-4', 'C#4', 'Bb3' -> a MIDI note number"""
    n = NOTE[tok[0]]
    acc = tok[1]
    if acc == "#":
        n += 1
    elif acc == "b":
        n -= 1
    return n + 12 * (int(tok[2]) + 1)


def freq(m, cents=0.0):
    hz = 440.0 * 2 ** ((m - 69 + cents / 100.0) / 12.0)
    return max(0, min(0xFFFF, int(hz * 16777216 / 985248 + 0.5)))   # (the PAL C64's SID clock)


def steps(text):
    """a pattern: tokens split by spaces: a note (C-4, C#4), '---' hold, '...' release; K S H drums; X chord"""
    return text.split()


class Voice:
    def __init__(self, inst, pattern, step):
        self.inst, self.tokens, self.step = inst, pattern, step
        self.note = None
        self.age = 0
        self.gate = False


# ---- instruments: f(age, note, frame) -> (freq, waveform bits, pulse width); and their envelopes
def lead(age, note, f, vib=True):
    cents = 0.0
    if vib and age > 10:
        cents = 22 * math.sin(age * 2 * math.pi * 5.5 / 50)
    pw = 0x800 + int(0x500 * math.sin(f * 2 * math.pi / 180))
    return freq(note, cents), 0x40, pw


def lead_soft(age, note, f):
    cents = 15 * math.sin(age * 2 * math.pi * 5 / 50) if age > 14 else 0
    return freq(note, cents), 0x10, 0x800


def bass(age, note, f):
    return freq(note), 0x20, 0x800


def bass_pulse(age, note, f):
    return freq(note), 0x40, 0x300 + (age * 40 & 0x3FF)


def arp_maker(chords):
    def arp(age, note, f):
        ch = chords(f)
        return freq(note + ch[age % len(ch)]), 0x40, 0x400
    return arp


def drums(age, kind, f):
    if kind == "K":                         # a kick: noise for a frame, then a falling triangle
        if age == 0:
            return freq(60), 0x80, 0x800
        return freq(max(20, 50 - 6 * age)), 0x10, 0x800
    if kind == "S":                         # a snare: noise, and a pulse under it at first
        return (freq(84), 0x80, 0x800) if age != 1 else (freq(55), 0x40, 0x800)
    return freq(96), 0x80, 0x800            # a hi-hat: high noise


ENV = {  # instrument -> (attack/decay, sustain/release)
    "lead": (0x09, 0xA6), "lead_soft": (0x48, 0xC8), "bass": (0x08, 0x84), "bass_pulse": (0x06, 0x63),
    "arp": (0x05, 0x52), "drums": (0x00, 0xF5),
}


class Tune:
    def __init__(self, name, title, author, step, voices, filt, route, res, mode, bars):
        self.name, self.title, self.author, self.step = name, title, author, step
        self.voices, self.filt, self.route, self.res, self.mode, self.bars = voices, filt, route, res, mode, bars

    def frames(self):
        out = []
        regs = [0] * 25
        length = max(len(p) for _, _, p in self.voices) * self.step
        vs = [Voice(inst, pat, self.step) for inst, _, pat in self.voices]
        kinds = [k for _, k, _ in self.voices]
        for vc, k in enumerate(kinds):
            ad, sr = ENV[k]
            regs[vc * 7 + 5], regs[vc * 7 + 6] = ad, sr
        regs[23] = (self.res << 4) | self.route
        for f in range(length):
            pre = {}
            for vc, v in enumerate(vs):
                base = vc * 7
                if f % self.step == 0:
                    tok = v.tokens[(f // self.step) % len(v.tokens)]
                    if tok == "...":
                        v.gate = False
                    elif tok != "---":
                        v.note = tok if kinds[vc] == "drums" else midi(tok)
                        v.age = 0
                        if v.gate:              # a hard restart: the gate off and on again in this frame
                            pre[vc] = regs[base + 4] & 0xFE
                        v.gate = True
                if v.note is None:
                    continue
                fq, wave, pw = v.inst(v.age, v.note, f)
                if kinds[vc] == "drums" and v.age > 6:
                    v.gate = False
                regs[base], regs[base + 1] = fq & 0xFF, fq >> 8
                regs[base + 2], regs[base + 3] = pw & 0xFF, (pw >> 8) & 15
                regs[base + 4] = wave | (1 if v.gate else 0)
                v.age += 1
            fc = max(0, min(2047, int(self.filt(f))))
            regs[21], regs[22] = fc & 7, fc >> 3
            regs[24] = self.mode | 15
            out.append((list(regs), pre))
        return out


def rep(s, n):
    return (" " + s) * n


# ---------------------------------------------------------------- the tunes (all original)
def theme():
    """ULTRABOOST THEME: A minor, a bright lead over broken chords and a filtered bass"""
    prog = [[0, 3, 7], [0, 4, 7], [0, 4, 7], [0, 4, 7]]     # Am F C G (as chord shapes over the arp's note)
    arp_notes = rep("A-4 --- --- ---", 4) + rep("F-4 --- --- ---", 4) + rep("C-4 --- --- ---", 4) + rep("G-4 --- --- ---", 4)
    chords = lambda f: prog[(f // (6 * 16)) % 4]
    lead_pat = ("A-5 --- C-6 --- E-6 --- D-6 C-6 B-5 --- C-6 --- D-6 --- --- ... "
                "A-5 --- C-6 --- F-6 --- E-6 D-6 C-6 --- --- --- G-5 --- --- ... "
                "C-6 --- E-6 --- G-6 --- F-6 E-6 D-6 --- E-6 --- C-6 --- --- ... "
                "B-5 --- D-6 --- G-6 --- --- F-6 E-6 --- D-6 --- B-5 --- --- ...")
    bass_pat = (rep("A-2 A-2 A-3 A-2", 4) + rep("F-2 F-2 F-3 F-2", 4) + rep("C-3 C-3 C-4 C-3", 4) + rep("G-2 G-2 G-3 G-2", 4))
    intro = rep("...", 16)
    return Tune("THEME", "Ultraboost Theme", "Ultraboost (original)", 6,
                [(lead, "lead", steps(intro + " " + lead_pat + " " + lead_pat)),
                 (arp_maker(chords), "arp", steps(arp_notes + arp_notes)),
                 (bass, "bass", steps(bass_pat + bass_pat))],
                filt=lambda f: 300 + 700 * (0.5 - 0.5 * math.cos(f * 2 * math.pi / 384)),
                route=4, res=9, mode=0x10, bars=8)


def neon_run():
    """NEON RUN: E minor, fast; a pulse bass in sixteenths, drums, and a sawtooth lead"""
    b = "E-2 E-3 E-2 E-2 E-3 E-2 D-3 E-2"
    c = "C-2 C-3 C-2 C-2 C-3 C-2 B-2 C-2"
    d = "D-2 D-3 D-2 D-2 D-3 D-2 A-2 D-2"
    bass_pat = rep(b, 4) + rep(c, 2) + rep(d, 2)
    drum_bar = "K H S H K K S H"
    drum_pat = rep(drum_bar, 8)
    lead_pat = ("E-5 --- --- G-5 --- --- B-5 --- A-5 --- G-5 --- F#5 --- E-5 --- "
                "D-5 --- --- E-5 --- --- F#5 --- G-5 --- A-5 --- B-5 --- --- --- "
                "C-6 --- B-5 --- A-5 --- G-5 --- A-5 --- --- --- E-5 --- --- --- "
                "D-5 --- E-5 --- F#5 --- A-5 --- G-5 --- F#5 --- E-5 --- --- ...")
    return Tune("NEONRUN", "Neon Run", "Ultraboost (original)", 4,
                [(lambda a, n, f: (freq(n, 10 * math.sin(a * 0.7) if a > 8 else 0), 0x20, 0x800), "lead", steps(rep("...", 64) + " " + lead_pat + " " + lead_pat)),
                 (bass_pulse, "bass_pulse", steps(bass_pat + bass_pat + bass_pat)),
                 (drums, "drums", steps(drum_pat + drum_pat + drum_pat))],
                filt=lambda f: 500 + 900 * (0.5 - 0.5 * math.cos(f * 2 * math.pi / 256)),
                route=2, res=12, mode=0x10, bars=8)


def night_drive():
    """NIGHT DRIVE: D major, slow; a soft triangle lead over a resonant swept pad"""
    pad = rep("D-4 --- --- --- --- --- --- ---", 2) + rep("B-3 --- --- --- --- --- --- ---", 2) + \
          rep("G-3 --- --- --- --- --- --- ---", 2) + rep("A-3 --- --- --- --- --- --- ---", 2)
    prog = [[0, 4, 7, 11], [0, 3, 7, 10], [0, 4, 7, 11], [0, 4, 7, 9]]
    chords = lambda f: prog[(f // (8 * 16)) % 4]
    lead_pat = ("F#5 --- --- --- E-5 --- D-5 --- E-5 --- --- --- --- --- ... ... "
                "D-5 --- --- --- C#5 --- B-4 --- C#5 --- --- --- --- --- ... ... "
                "B-4 --- --- --- D-5 --- G-5 --- F#5 --- --- --- E-5 --- D-5 --- "
                "C#5 --- --- --- E-5 --- A-5 --- --- --- --- --- --- --- ... ...")
    bass_pat = rep("D-2 --- --- --- D-2 --- A-2 ---", 2) + rep("B-1 --- --- --- B-1 --- F#2 ---", 2) + \
               rep("G-1 --- --- --- G-1 --- D-2 ---", 2) + rep("A-1 --- --- --- A-1 --- E-2 ---", 2)
    return Tune("NIGHTDRV", "Night Drive", "Ultraboost (original)", 8,
                [(lead_soft, "lead_soft", steps(lead_pat + " " + lead_pat)),
                 (lambda a, n, f: (freq(n + chords(f)[(a // 2) % 4]), 0x40, 0x600 + int(0x300 * math.sin(f / 40.0))), "arp", steps(pad + pad)),
                 (bass, "bass", steps(bass_pat + bass_pat))],
                filt=lambda f: 250 + 450 * (0.5 - 0.5 * math.cos(f * 2 * math.pi / 512)),
                route=2, res=13, mode=0x10, bars=8)


TUNES = [theme, neon_run, night_drive]


def check(path, frames):
    """play the .sid in the 6502 (sidconv.py) and compare its registers, frame by frame"""
    sid = sidconv.load_sid(open(path, "rb").read())
    mem = bytearray(65536)
    mem[sid["load"]:sid["load"] + len(sid["body"])] = sid["body"]
    cpu = sidconv.CPU(mem)
    assert cpu.call(sid["init"], 0)
    regs = [0] * 25
    for k, (want, pre) in enumerate(frames + frames[:5]):    # (and on into the song again)
        cpu.writes = []
        assert cpu.call(sid["play"]), "play did not return"
        ctrl = {}
        for r, v in cpu.writes:
            if r < 21 and r % 7 == 4:
                ctrl.setdefault(r // 7, []).append(v)
            regs[r] = v
        assert regs == want, "frame %d: %s != %s" % (k, regs, want)
        for vc, p in pre.items():
            assert ctrl.get(vc, [None])[0] == p, "frame %d: voice %d's gate off not first" % (k, vc)


def main():
    outdir = sys.argv[1] if len(sys.argv) > 1 else "."
    for mk in TUNES:
        t = mk()
        fr = t.frames()
        path = os.path.join(outdir, t.name + ".SID")
        size = sidmake.write_sid(path, fr, t.title, t.author, "2026 Ultraboost")
        check(path, fr)
        print("%s: \"%s\", %d frames (%.0f s), %d bytes; played back right" % (path, t.title, len(fr), len(fr) / 50, size))


if __name__ == "__main__":
    main()
