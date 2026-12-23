"""UBS: a SID song as the writes to its registers, a frame at a time, for SIDPLAY (asm/sidplay.asm).

The file (on the disc; SIDPLAY loads it into card memory and plays it from there):
  0   "UBS1"
  4   frames, 2 bytes (little endian): the song's length; then it starts again
  6   rate: frames a second (50, 60, 100 or 150: the CPC plays one each 300 / rate of its 300 Hz ticks)
  7   reserved (9 bytes, 0)
  16  title, 32 bytes, then author 32, then released 32 (ASCII, 0-padded)
  112 the frames
A frame: a byte g, its bits 0-3 the groups that change (voice 1, 2, 3: registers 0-6, 7-13, 14-20; the
filter and volume: 21-24); 0: nothing changes. Then for each, a mask byte: a voice's bits 0-6 its registers,
bit 7 a byte first that its control register gets before the rest (a gate turned off and on again within
the frame: a hard restart); the filter's bits 0-3. Then the values: a voice's in the order 0 1 2 3 5 6 4 (the
control register last, as players write it), the filter's 21 22 23 24.
g = &80 (a repeat): 2 bytes d, 1 byte n: the n frames that start d bytes before this &80 again (they are
frames as above, never repeats), then on after these 4 bytes. Frame 0 sets all 25 registers.
"""
import struct

HEADER = 112
VOICE_ORDER = (0, 1, 2, 3, 5, 6, 4)


def _frame_bytes(prev, cur, pre):
    """prev, cur: 25 register values; pre: {voice: control value written before the last} -> bytes"""
    out = bytearray([0])
    for v in range(3):
        m = 0
        for r in range(7):
            if cur[v * 7 + r] != prev[v * 7 + r]:
                m |= 1 << r
        if v in pre:
            m |= 0x80 | 1 << 4
        if m:
            out[0] |= 1 << v
            out.append(m)
            if m & 0x80:
                out.append(pre[v])
            for r in VOICE_ORDER:
                if m & (1 << r):
                    out.append(cur[v * 7 + r])
    m = 0
    for r in range(4):
        if cur[21 + r] != prev[21 + r]:
            m |= 1 << r
    if m:
        out[0] |= 8
        out.append(m)
        for r in range(4):
            if m & (1 << r):
                out.append(cur[21 + r])
    return bytes(out)


def frames_to_bytes(frames):
    """frames: a list of (state, pre): state the 25 registers after the frame, pre as above -> a list of
    each frame's bytes (frame 0 a key frame: every register)"""
    enc = []
    prev = None
    for state, pre in frames:
        if prev is None:
            enc.append(_frame_bytes([~x & 0xFF for x in state], state, pre))   # (all differ: all sent)
        else:
            enc.append(_frame_bytes(prev, state, pre))
        prev = state
    return enc


def compress(enc, min_run=3, window=60000):
    """frame encodings -> the stream, runs of frames seen before as repeats (of frames written out)"""
    out = bytearray()
    lit_at = {}          # frame bytes -> the offsets in out where that frame was written as itself
    lit_pos = []         # (offset in out, frame index) of the frames written as themselves, in order
    pos_frame = {}       # offset in out -> index into enc of the frame written there
    next_lit = {}        # offset of a literal frame -> offset of the literal frame written right after it, if it was next
    i, n = 0, len(enc)
    last_lit_off = None
    while i < n:
        best_len, best_off = 0, None
        for off in lit_at.get(enc[i], ())[-64:]:
            if len(out) - off > window:
                continue
            k, o = 0, off
            while i + k < n and o is not None and k < 255 and enc[pos_frame[o]] == enc[i + k]:
                k += 1
                o = next_lit.get(o)
            if k > best_len:
                best_len, best_off = k, off
        if best_len >= min_run:
            out += bytes([0x80]) + struct.pack("<H", len(out) - best_off) + bytes([best_len])
            i += best_len
            last_lit_off = None
            continue
        off = len(out)
        out += enc[i]
        lit_at.setdefault(enc[i], []).append(off)
        pos_frame[off] = i
        if last_lit_off is not None:
            next_lit[last_lit_off] = off
        last_lit_off = off
        i += 1
    return bytes(out)


def write(path, frames, title, author, released="", rate=50):
    enc = frames_to_bytes(frames)
    body = compress(enc)
    def text(s):
        return s.encode("ascii", "replace")[:31].ljust(32, b"\0")
    head = b"UBS1" + struct.pack("<HB", len(frames), rate) + bytes(9) + text(title) + text(author) + text(released)
    assert len(head) == HEADER
    data = head + body
    open(path, "wb").write(data)
    return len(data), sum(len(e) for e in enc)


def decode(data):
    """the file -> a list of (state, pre) as SIDPLAY would play them (to check the encoder)"""
    assert data[:4] == b"UBS1"
    nframes = struct.unpack_from("<H", data, 4)[0]
    state = [0] * 25
    out = []
    pos = HEADER

    def one(p):
        pre = {}
        g = data[p]; p += 1
        for v in range(3):
            if g & (1 << v):
                m = data[p]; p += 1
                if m & 0x80:
                    pre[v] = data[p]; p += 1
                for r in VOICE_ORDER:
                    if m & (1 << r):
                        state[v * 7 + r] = data[p]; p += 1
        if g & 8:
            m = data[p]; p += 1
            for r in range(4):
                if m & (1 << r):
                    state[21 + r] = data[p]; p += 1
        out.append((list(state), pre))
        return p

    while len(out) < nframes:
        if data[pos] == 0x80:
            d, k = struct.unpack_from("<HB", data, pos + 1)
            q = pos - d
            for _ in range(k):
                q = one(q)
            pos += 4
        else:
            pos = one(pos)
    return out
