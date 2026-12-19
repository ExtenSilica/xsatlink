#!/usr/bin/env python3
"""Xsatlink search stream from examples/neorv32/main.c.

The CCSDS marker is hidden at position 173, rotated by 90 degrees. The
payload carries the marker, the bit-sliced streams the Zbb kernel reads,
and the packed stream xsat.qscore reads. The bench builds those layouts
before it starts the timer; so does this generator. A host replay of the
naive model and of the Zbb kernel must find the same position, phase and
score before the file is written.
"""
import struct
import sys

NPOS = 256
NSYM = NPOS + 16 + 16
NW = NSYM // 8 + 3
NSLICE = NSYM // 32 + 2
MARK_POS = 173
MARK_PHASE = 1
MARKER = 0x1ACFFC1D
MAGIC = 0x5853494E


def xr(state):
    state[0] ^= (state[0] << 13) & 0xFFFFFFFF
    state[0] ^= state[0] >> 17
    state[0] ^= (state[0] << 5) & 0xFFFFFFFF
    state[0] &= 0xFFFFFFFF
    return state[0]


def marker_bits():
    mI = mQ = 0
    for j in range(16):
        mI |= ((MARKER >> (31 - 2 * j)) & 1) << j
        mQ |= ((MARKER >> (30 - 2 * j)) & 1) << j
    return mI, mQ


def payload():
    packed = [0] * NW
    sl = {k: [0] * NSLICE for k in ("dI", "rI", "dQ", "rQ")}
    state = [0x2545F491]

    def put(s, dI, rI, dQ, rQ):
        nib = (dI << 1 | rI) | ((dQ << 1 | rQ) << 2)
        packed[s >> 3] = (packed[s >> 3] | (nib << (4 * (s & 7)))) & 0xFFFFFFFF
        sl["dI"][s >> 5] |= dI << (s & 31)
        sl["rI"][s >> 5] |= rI << (s & 31)
        sl["dQ"][s >> 5] |= dQ << (s & 31)
        sl["rQ"][s >> 5] |= rQ << (s & 31)

    for s in range(NSYM):
        r = xr(state)
        dI, dQ = r & 1, (r >> 1) & 1
        rI = int(((r >> 2) & 3) != 0)
        rQ = int(((r >> 4) & 3) != 0)
        if MARK_POS <= s < MARK_POS + 16:
            j = s - MARK_POS
            I = -1 if (MARKER >> (31 - 2 * j)) & 1 else 1
            Q = -1 if (MARKER >> (30 - 2 * j)) & 1 else 1
            for _h in range(MARK_PHASE):
                I, Q = -Q, I
            dI = int(I < 0)
            dQ = int(Q < 0)
            if j == 3 or j == 11:
                rQ = 0
        put(s, dI, rI, dQ, rQ)
    naive = check_naive(packed)
    mI, mQ = marker_bits()
    zbb = check_zbb(sl, mI, mQ)
    if naive != zbb:
        raise SystemExit(f"naive {naive} and zbb {zbb} disagree")
    print(f"host naive pos {naive[0]} phase {naive[1]} score {naive[2]}")
    print(f"host zbb   pos {zbb[0]} phase {zbb[1]} score {zbb[2]}")
    out = struct.pack("<III", MARKER, mI, mQ)
    for name in ("dI", "rI", "dQ", "rQ"):
        for w in sl[name]:
            out += struct.pack("<I", w & 0xFFFFFFFF)
    for w in packed:
        out += struct.pack("<I", w)
    return out


def window(stream, p):
    w, s = p >> 3, (p & 7) * 4
    a, b, c = stream[w], stream[w + 1], stream[w + 2]
    if s == 0:
        return a, b
    lo = ((a >> s) | (b << (32 - s))) & 0xFFFFFFFF
    hi = ((b >> s) | (c << (32 - s))) & 0xFFFFFFFF
    return lo, hi


def level(lo, hi, k):
    f = (lo >> (2 * k)) & 3 if k < 16 else (hi >> (2 * (k - 16))) & 3
    mag = 3 if f & 1 else 1
    return -mag if f & 2 else mag


def scores(lo, hi, m):
    a0 = a1 = 0
    for j in range(16):
        I, Q = level(lo, hi, 2 * j), level(lo, hi, 2 * j + 1)
        cI = -1 if (m >> (31 - 2 * j)) & 1 else 1
        cQ = -1 if (m >> (30 - 2 * j)) & 1 else 1
        a0 += cI * I + cQ * Q
        a1 += cI * Q - cQ * I
    return a0, a1


def best_of(s0, s1, p, best):
    a0, a1 = abs(s0), abs(s1)
    if a0 >= a1:
        sc, ph = a0, 0 if s0 >= 0 else 2
    else:
        sc, ph = a1, 1 if s1 >= 0 else 3
    if sc > best[2]:
        return (p, ph, sc)
    return best


def check_naive(packed):
    best = (-1, -1, -1000)
    for p in range(NPOS):
        lo, hi = window(packed, p)
        s0, s1 = scores(lo, hi, MARKER)
        best = best_of(s0, s1, p, best)
    if best[0] != MARK_POS or best[1] != MARK_PHASE:
        raise SystemExit(f"naive replay found {best}, want pos {MARK_POS} phase {MARK_PHASE}")
    return best


def win16(words, p):
    i, s = p >> 5, p & 31
    v = words[i]
    if s:
        v = ((v >> s) | (words[i + 1] << (32 - s))) & 0xFFFFFFFF
    return v & 0xFFFF


def check_zbb(sl, mI, mQ):
    best = (-1, -1, -1000)
    for p in range(NPOS):
        dI, rI = win16(sl["dI"], p), win16(sl["rI"], p)
        dQ, rQ = win16(sl["dQ"], p), win16(sl["rQ"], p)
        cr = 2 * rI.bit_count() + 2 * rQ.bit_count()
        e0, e1 = dI ^ mI, dQ ^ mQ
        e2, e3 = dQ ^ mI, dI ^ mQ
        s0 = 32 + cr - 2 * (e0.bit_count() + e1.bit_count()) - 4 * ((e0 & rI).bit_count() + (e1 & rQ).bit_count())
        s1 = (2 * rQ.bit_count() - 2 * rI.bit_count() - 2 * e2.bit_count() + 2 * e3.bit_count()
              - 4 * (e2 & rQ).bit_count() + 4 * (e3 & rI).bit_count())
        best = best_of(s0, s1, p, best)
    if best[0] != MARK_POS or best[1] != MARK_PHASE:
        raise SystemExit(f"zbb replay found {best}, want pos {MARK_POS} phase {MARK_PHASE}")
    return best


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: gen_input.py xs_input.bin")
    body = payload()
    blob = struct.pack("<II", MAGIC, len(body)) + body
    with open(sys.argv[1], "wb") as f:
        f.write(blob)
    print(f"xs_input {len(blob)} bytes n_in {len(body)}")


if __name__ == "__main__":
    main()
