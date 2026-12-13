/* SPDX-License-Identifier: Apache-2.0  Copyright 2026 ExtenSilica
 *
 * Xsatlink demo: find a CCSDS frame in a noisy QPSK soft-decision stream.
 *
 * A deterministic "demodulator" produces 2-bit soft decisions (hard bit + reliability) for
 * 300 QPSK symbols: random data, the ASM 0x1ACFFC1D hidden at symbol 201 behind a 270-degree
 * carrier ambiguity, and a few decisions flipped by "noise". The receiver slides a 16-symbol
 * window one symbol at a time, scores the 4 phase hypotheses with one xsat.qscore per
 * position, and declares sync at the first position whose best score reaches the threshold.
 *
 * Host:   cc -O2 -DXSAT_SOFT -o demo examples/demo.c && ./demo     (software model)
 * RISC-V: build without -DXSAT_SOFT for a core with Xsatlink.
 */
#include <stdio.h>
#include "../sw/xsatlink.h"

#define NSYM 300
#define MARK 201
#define PHASE 3
#define THRESHOLD 64        /* out of 96; see docs/spec.md and study/ for how to choose it */

static uint32_t stream[NSYM / 8 + 3];
static uint32_t rng = 0x00C0FFEEu;
static uint32_t xr(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

int main(void) {
  int flipped = 0;
  for (int s = 0; s < NSYM; s++) {
    uint32_t r = xr();
    unsigned dI = r & 1, dQ = (r >> 1) & 1, rI = (r >> 2) & 1, rQ = (r >> 3) & 1;
    if (s >= MARK && s < MARK + 16) {
      int j = s - MARK;
      int I = ((XSAT_ASM_CCSDS >> (31 - 2 * j)) & 1u) ? -1 : 1, Q = ((XSAT_ASM_CCSDS >> (30 - 2 * j)) & 1u) ? -1 : 1;
      for (int t = 0; t < PHASE; t++) { int x = I; I = -Q; Q = x; }
      dI = I < 0; dQ = Q < 0; rI = rQ = 1;
      if (j == 5)  { dQ ^= 1; rQ = 0; flipped++; }   /* weak wrong decision */
      if (j == 12) { dI ^= 1; rI = 1; flipped++; }   /* strong wrong decision */
      if (j == 9)  { rI = 0; }                       /* weak right decision */
    }
    stream[s >> 3] |= ((dI << 1 | rI) | (dQ << 1 | rQ) << 2) << (4 * (s & 7));
  }
  printf("Stream: %d QPSK symbols, ASM 0x%08X at symbol %d, carrier phase %d deg, %d decisions wrong\n",
         NSYM, (unsigned)xsat_getm(), MARK, 90 * PHASE, flipped);

  int found = -1, phase = -1, score = 0, best_noise = 0;
  for (int p = 0; p + 16 <= NSYM; p++) {
    uint32_t lo, hi;
    xsat_window(stream, (unsigned)p, &lo, &hi);
    int ph, sc = xsat_best(xsat_qscore(lo, hi), &ph);
    if (sc >= THRESHOLD) { found = p; phase = ph; score = sc; break; }
    if (sc > best_noise) best_noise = sc;
  }
  printf("Highest score on random data before the marker: %d / 96\n", best_noise);
  if (found < 0) { printf("No sync\n"); return 1; }
  printf("Sync at symbol %d, phase %d deg, score %d / 96 (threshold %d)\n", found, 90 * phase, score, THRESHOLD);

  /* all four hypothesis scores; bscore on the same operands equals S0 */
  uint32_t lo, hi;
  xsat_window(stream, (unsigned)found, &lo, &hi);
  uint32_t q = xsat_qscore(lo, hi);
  printf("qscore = 0x%08X  (S0=%d S1=%d S2=%d S3=%d), bscore = %d\n", (unsigned)q,
         (int8_t)q, (int8_t)(q >> 8), (int8_t)(q >> 16), (int8_t)(q >> 24), (int)xsat_bscore(lo, hi));
  return (found == MARK && phase == PHASE) ? 0 : 1;
}
