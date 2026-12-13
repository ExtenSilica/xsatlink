/* SPDX-License-Identifier: Apache-2.0  Copyright 2026 ExtenSilica
 *
 * Host test suite for sw/xsatlink.h (software model, -DXSAT_SOFT).
 *  1. the stateful golden vector sequence from tests/gen_vectors.py
 *  2. algebraic properties on random operands: S2 = -S0, S3 = -S1, S0 = bscore, |S| <= 96
 *  3. xsat_window() against a bit-by-bit reference at every alignment
 *  4. xsat_best() picks the injected phase for a clean rotated marker
 *
 * Build: cc -O2 -Wall -Wextra -DXSAT_SOFT -o test_host sw/test_host.c
 */
#include <stdio.h>
#include "xsatlink.h"
#include "xsatlink_vectors.h"

static unsigned checks, errors;

static void expect(const char *what, uint32_t got, uint32_t want) {
  checks++;
  if (got != want) {
    errors++;
    printf("FAIL %s: got 0x%08X expected 0x%08X\n", what, (unsigned)got, (unsigned)want);
  }
}

static uint32_t rng = 0xC0FFEE01u;
static uint32_t xr(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

int main(void) {
  /* 1 */
  for (unsigned i = 0; i < XSAT_NVEC; i++) {
    const xsat_vec_t *v = &xsat_vectors[i];
    uint32_t r;
    switch (v->op) {
      case XSAT_F3_QSCORE: r = xsat_qscore(v->rs1, v->rs2); break;
      case XSAT_F3_BSCORE: r = (uint32_t)xsat_bscore(v->rs1, v->rs2); break;
      case XSAT_F3_SETM:   r = xsat_setm(v->rs1); break;
      default:             r = xsat_getm();
    }
    expect("vector", r, v->rd);
  }
  /* 2 */
  for (int i = 0; i < 20000; i++) {
    uint32_t a = xr(), b = xr();
    xsat_setm(xr());
    uint32_t q = xsat_qscore(a, b);
    int s0 = (int8_t)q, s1 = (int8_t)(q >> 8), s2 = (int8_t)(q >> 16), s3 = (int8_t)(q >> 24);
    expect("S2 = -S0", (uint32_t)s2, (uint32_t)-s0);
    expect("S3 = -S1", (uint32_t)s3, (uint32_t)-s1);
    expect("S0 = bscore", (uint32_t)s0, (uint32_t)xsat_bscore(a, b));
    expect("range", (uint32_t)(s0 >= -96 && s0 <= 96 && s1 >= -96 && s1 <= 96), 1);
  }
  xsat_setm(XSAT_ASM_CCSDS);
  /* 3 */
  uint32_t st[8];
  for (int i = 0; i < 8; i++) st[i] = xr();
  for (unsigned p = 0; p < 40; p++) {
    uint32_t lo, hi, rlo = 0, rhi = 0;
    xsat_window(st, p, &lo, &hi);
    for (unsigned k = 0; k < 64; k++) {
      unsigned bit = 4 * p + k;
      uint32_t v = (st[bit >> 5] >> (bit & 31)) & 1u;
      if (k < 32) rlo |= v << k; else rhi |= v << (k - 32);
    }
    expect("window lo", lo, rlo);
    expect("window hi", hi, rhi);
  }
  /* 4 */
  for (int h = 0; h < 4; h++) {
    uint32_t lo = 0, hi = 0;
    for (int j = 0; j < 16; j++) {
      int I = ((XSAT_ASM_CCSDS >> (31 - 2 * j)) & 1u) ? -1 : 1, Q = ((XSAT_ASM_CCSDS >> (30 - 2 * j)) & 1u) ? -1 : 1;
      for (int t = 0; t < h; t++) { int x = I; I = -Q; Q = x; }
      uint32_t nib = (uint32_t)((I < 0) << 1 | 1) | (uint32_t)((Q < 0) << 1 | 1) << 2;
      if (j < 8) lo |= nib << (4 * j); else hi |= nib << (4 * (j - 8));
    }
    int ph, sc = xsat_best(xsat_qscore(lo, hi), &ph);
    expect("best phase", (uint32_t)ph, (uint32_t)h);
    expect("best score", (uint32_t)sc, 96);
  }
  printf("C model: %u checks, %u errors\n", checks, errors);
  return errors ? 1 : 0;
}
