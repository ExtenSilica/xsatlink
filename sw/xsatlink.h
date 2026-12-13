/*
 * xsatlink.h - Xsatlink intrinsics and bit-exact software model.
 * Specification: docs/spec.md. Copyright 2026 ExtenSilica. SPDX-License-Identifier: Apache-2.0
 *
 * Operands: {rs2, rs1} hold 32 soft bits in reception order, soft bit k in bits [2k+1:2k]
 * (bit 1 = hard decision, 1 means "received a 1"; bit 0 = reliability, 1 = strong).
 * Level = (1 - 2d) * (1 + 2r) in {+1, +3, -1, -3}.
 *
 *   xsat_qscore(lo, hi)  -> four int8 scores {S3, S2, S1, S0} for phase hypotheses
 *                           0, 90, 180, 270 deg (S2 = -S0, S3 = -S1); S0 in bits [7:0]
 *   xsat_bscore(lo, hi)  -> BPSK weighted correlation with the marker, -96..96
 *   xsat_setm(m)         -> sets the 32-bit marker, returns the previous one
 *   xsat_getm()          -> current marker (reset value 0x1ACFFC1D, CCSDS ASM)
 *
 * Build with -DXSAT_SOFT to use the software model (host or any RISC-V without the unit).
 * The intrinsics use .insn, so stock GCC/Clang assemble them; no toolchain patch needed.
 */
#ifndef XSATLINK_H
#define XSATLINK_H
#include <stdint.h>

#define XSAT_ASM_CCSDS 0x1ACFFC1Du
#define XSAT_FUNCT7 1
#define XSAT_F3_QSCORE 0
#define XSAT_F3_BSCORE 1
#define XSAT_F3_SETM 2
#define XSAT_F3_GETM 3

/* ---- bit-exact software model --------------------------------------------------------- */
static uint32_t xsat_soft_marker = XSAT_ASM_CCSDS;

static inline int xsat_soft_level(uint32_t lo, uint32_t hi, int k)
{
  uint32_t f = (k < 16) ? (lo >> (2 * k)) & 3u : (hi >> (2 * (k - 16))) & 3u;
  int mag = (f & 1u) ? 3 : 1;
  return (f & 2u) ? -mag : mag;
}

static inline void xsat_soft_scores(uint32_t lo, uint32_t hi, uint32_t m, int *s0, int *s1)
{
  int a0 = 0, a1 = 0;
  for (int j = 0; j < 16; j++) {
    int I = xsat_soft_level(lo, hi, 2 * j), Q = xsat_soft_level(lo, hi, 2 * j + 1);
    int cI = ((m >> (31 - 2 * j)) & 1u) ? -1 : 1, cQ = ((m >> (30 - 2 * j)) & 1u) ? -1 : 1;
    a0 += cI * I + cQ * Q;
    a1 += cI * Q - cQ * I;
  }
  *s0 = a0;
  *s1 = a1;
}

static inline uint32_t xsat_soft_qscore(uint32_t lo, uint32_t hi)
{
  int s0, s1;
  xsat_soft_scores(lo, hi, xsat_soft_marker, &s0, &s1);
  return ((uint32_t)(uint8_t)(-s1) << 24) | ((uint32_t)(uint8_t)(-s0) << 16) |
         ((uint32_t)(uint8_t)s1 << 8) | (uint32_t)(uint8_t)s0;
}

static inline int32_t xsat_soft_bscore(uint32_t lo, uint32_t hi)
{
  int s0, s1;
  xsat_soft_scores(lo, hi, xsat_soft_marker, &s0, &s1);
  return s0;
}

/* ---- intrinsics ------------------------------------------------------------------------ */
#ifndef XSAT_SOFT
static inline uint32_t xsat_qscore(uint32_t lo, uint32_t hi)
{
  uint32_t rd;
  __asm__ volatile(".insn r CUSTOM_0, 0, 1, %0, %1, %2" : "=r"(rd) : "r"(lo), "r"(hi));
  return rd;
}
static inline int32_t xsat_bscore(uint32_t lo, uint32_t hi)
{
  int32_t rd;
  __asm__ volatile(".insn r CUSTOM_0, 1, 1, %0, %1, %2" : "=r"(rd) : "r"(lo), "r"(hi));
  return rd;
}
static inline uint32_t xsat_setm(uint32_t m)
{
  uint32_t rd;
  __asm__ volatile(".insn r CUSTOM_0, 2, 1, %0, %1, x0" : "=r"(rd) : "r"(m));
  return rd;
}
static inline uint32_t xsat_getm(void)
{
  uint32_t rd;
  __asm__ volatile(".insn r CUSTOM_0, 3, 1, %0, x0, x0" : "=r"(rd));
  return rd;
}
#else
static inline uint32_t xsat_qscore(uint32_t lo, uint32_t hi) { return xsat_soft_qscore(lo, hi); }
static inline int32_t xsat_bscore(uint32_t lo, uint32_t hi) { return xsat_soft_bscore(lo, hi); }
static inline uint32_t xsat_setm(uint32_t m) { uint32_t o = xsat_soft_marker; xsat_soft_marker = m; return o; }
static inline uint32_t xsat_getm(void) { return xsat_soft_marker; }
#endif

/* ---- helpers ----------------------------------------------------------------------------- */
/* score of the best phase hypothesis and its index (0..3) from a qscore result */
static inline int xsat_best(uint32_t q, int *phase)
{
  int s0 = (int8_t)(q & 0xFF), s1 = (int8_t)((q >> 8) & 0xFF);
  int a0 = s0 < 0 ? -s0 : s0, a1 = s1 < 0 ? -s1 : s1;
  if (a0 >= a1) { *phase = s0 >= 0 ? 0 : 2; return a0; }
  *phase = s1 >= 0 ? 1 : 3;
  return a1;
}

/* 64-bit window of the soft stream starting at symbol position p (4 bits per QPSK symbol,
 * 8 symbols per 32-bit word, symbol 0 in the low nibble). Needs stream[p/8 + 2] readable. */
static inline void xsat_window(const uint32_t *stream, unsigned p, uint32_t *lo, uint32_t *hi)
{
  unsigned w = p >> 3, s = (p & 7u) * 4u;
  uint32_t a = stream[w], b = stream[w + 1], c = stream[w + 2];
  if (s == 0) { *lo = a; *hi = b; return; }
  *lo = (a >> s) | (b << (32 - s));
  *hi = (b >> s) | (c << (32 - s));
}

#endif /* XSATLINK_H */
