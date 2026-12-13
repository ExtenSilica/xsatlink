#!/usr/bin/env python3
"""Xsatlink golden model (bit-exact). Specification: docs/spec.md.

Operand format ("soft-pair stream", 64 bits = {rs2, rs1}):
  32 soft bits in reception order. Soft bit k (k = 0..31) sits at bits [2k+1:2k] of the 64-bit
  value, i.e. k < 16 in rs1, k >= 16 in rs2.
    bit 1 = hard decision d   (0: received sample >= 0, i.e. bit "0"; 1: sample < 0, bit "1")
    bit 0 = reliability r     (1: |sample| >= threshold, "strong"; 0: "weak")
  Level: L = (1 - 2d) * (1 + 2r)  ->  +1, +3, -1, -3

Marker: 32-bit register M (reset value 0x1ACFFC1D, the CCSDS ASM), transmitted MSB first, so
  marker bit k = M[31 - k]; expected sign c_k = +1 for bit 0, -1 for bit 1.

xsat.bscore  rd = sum_k c_k * L_k                       (signed, -96..96, sign-extended to 32 bits)
xsat.qscore  QPSK: symbol j (0..15) = (I, Q) = (L_2j, L_2j+1), marker symbol (c_2j, c_2j+1).
             Phase hypothesis h removes a rotation of h * 90 degrees, (I + jQ) * (-j)^h:
               h0: ( I,  Q)   h1: ( Q, -I)   h2: (-I, -Q)   h3: (-Q,  I)
             S_h = sum_j c_2j * I'_j + c_2j+1 * Q'_j     (each -96..96)
             rd = {S3, S2, S1, S0} as four int8, S0 in rd[7:0]
xsat.setm    rd = M (old value); M = rs1
xsat.getm    rd = M
"""

ASM_CCSDS = 0x1ACFFC1D
MASK32 = 0xFFFFFFFF

# encoding (CUSTOM-0, R-type)
OPCODE = 0b0001011
FUNCT7 = 0b0000001
FUNCT3 = {"qscore": 0b000, "bscore": 0b001, "setm": 0b010, "getm": 0b011}


def levels(rs1, rs2):
    v = (rs2 & MASK32) << 32 | (rs1 & MASK32)
    out = []
    for k in range(32):
        f = (v >> (2 * k)) & 3
        d, r = f >> 1, f & 1
        out.append((1 - 2 * d) * (1 + 2 * r))
    return out


def marker_signs(m):
    return [1 - 2 * ((m >> (31 - k)) & 1) for k in range(32)]


def bscore(rs1, rs2, m=ASM_CCSDS):
    L, c = levels(rs1, rs2), marker_signs(m)
    return sum(ci * li for ci, li in zip(c, L))


def qscores(rs1, rs2, m=ASM_CCSDS):
    L, c = levels(rs1, rs2), marker_signs(m)
    S = [0, 0, 0, 0]
    for j in range(16):
        I, Q = L[2 * j], L[2 * j + 1]
        cI, cQ = c[2 * j], c[2 * j + 1]
        rot = [(I, Q), (Q, -I), (-I, -Q), (-Q, I)]
        for h, (i2, q2) in enumerate(rot):
            S[h] += cI * i2 + cQ * q2
    return S


def qscore(rs1, rs2, m=ASM_CCSDS):
    S = qscores(rs1, rs2, m)
    return sum((s & 0xFF) << (8 * h) for h, s in enumerate(S))


def u32(x):
    return x & MASK32


class Unit:
    """Architectural state: the marker register."""

    def __init__(self):
        self.m = ASM_CCSDS

    def execute(self, op, rs1=0, rs2=0):
        if op == "qscore":
            return qscore(rs1, rs2, self.m)
        if op == "bscore":
            return u32(bscore(rs1, rs2, self.m))
        if op == "setm":
            old, self.m = self.m, rs1 & MASK32
            return old
        if op == "getm":
            return self.m
        raise ValueError(op)


def encode(op, rd, rs1, rs2):
    return FUNCT7 << 25 | rs2 << 20 | rs1 << 15 | FUNCT3[op] << 12 | rd << 7 | OPCODE


# ---- helpers shared by the study and the tests -------------------------------------------
def pack_soft(d_bits, r_bits):
    """32 hard decisions + 32 reliability bits (lists of 0/1) -> (rs1, rs2)."""
    v = 0
    for k in range(32):
        v |= ((d_bits[k] & 1) << 1 | (r_bits[k] & 1)) << (2 * k)
    return v & MASK32, v >> 32


def int8(x):
    x &= 0xFF
    return x - 256 if x >= 128 else x


if __name__ == "__main__":
    # self-checks of the algebra the hardware relies on
    import random
    rnd = random.Random(1)
    for _ in range(2000):
        a, b, m = rnd.getrandbits(32), rnd.getrandbits(32), rnd.getrandbits(32)
        S = qscores(a, b, m)
        assert S[2] == -S[0] and S[3] == -S[1]
        assert S[0] == bscore(a, b, m)
        assert all(-96 <= s <= 96 for s in S)
        r = qscore(a, b, m)
        assert [int8(r >> (8 * h)) for h in range(4)] == S
    # perfect strong marker, no rotation: S0 = 96
    d = [(ASM_CCSDS >> (31 - k)) & 1 for k in range(32)]
    a, b = pack_soft(d, [1] * 32)
    assert qscores(a, b) == [96, qscores(a, b)[1], -96, -qscores(a, b)[1]]
    print("xsatlink_ref: self-checks passed")
