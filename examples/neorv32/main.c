/* SPDX-License-Identifier: Apache-2.0  Copyright 2026 ExtenSilica
 *
 * Xsatlink on the NEORV32: self-test + benchmark.
 *  1. golden vectors (stateful sequence) through the real instructions, and the C model
 *  2. reserved encodings (funct3 = 1xx, other funct7) must raise an illegal-instruction trap
 *  3. frame-sync search over NPOS symbol positions of a QPSK soft stream with the CCSDS ASM
 *     hidden at a known position and phase. Every kernel scores the 4 phase hypotheses at
 *     every position and returns the best (position, phase, score). Cycles per position:
 *       naive   straightforward C on the packed soft stream (RV32I code)
 *       table   8 x 256-entry tables per score (4 KB), packed soft stream (RV32I code)
 *       zbb     bit-sliced soft stream + Zbb cpop, the strongest software we found
 *       hard    hard decisions only, xor + cpop (lower detection quality; see docs)
 *       xsat    xsat.qscore on the packed soft stream
 *     The soft kernels must return identical scores. Format conversions for the table/zbb/
 *     hard kernels are done before timing (best case for software).
 * Requires the NEORV32 with RISCV_ISA_Xcfu = true and this package's CFU (see Makefile).
 */
#include <neorv32.h>
#include "../../sw/xsatlink.h"
#include "../../sw/xsatlink_vectors.h"

#define BAUD_RATE 19200
#define NPOS 256                       /* positions searched */
#define NSYM (NPOS + 16 + 16)          /* symbols in the stream (+ window + slack) */
#define NW (NSYM / 8 + 3)              /* packed words: 8 symbols (4 bits each) per word */
#define MARK_POS 173                   /* where the ASM is hidden */
#define MARK_PHASE 1                   /* ... rotated by 90 degrees */

static unsigned checks, errors;
static volatile unsigned illegal_traps;

static void expect(const char *what, uint32_t got, uint32_t want) {
  checks++;
  if (got != want) {
    errors++;
    neorv32_uart0_printf("FAIL %s: got 0x%x expected 0x%x\n", what, got, want);
  }
}

static void illegal_handler(void) { illegal_traps++; } /* RTE skips the instruction */

static uint32_t run_insn(unsigned op, uint32_t a, uint32_t b) {
  switch (op) {
    case XSAT_F3_QSCORE: return xsat_qscore(a, b);
    case XSAT_F3_BSCORE: return (uint32_t)xsat_bscore(a, b);
    case XSAT_F3_SETM:   return xsat_setm(a);
    case XSAT_F3_GETM:   return xsat_getm();
    default: return 0xDEADBEEFu;
  }
}

/* ---- test stream ------------------------------------------------------------------------ */
static uint32_t packed[NW];                       /* 4 bits per symbol: dI rI dQ rQ -> [1:0]=I, [3:2]=Q */
static uint32_t sl_dI[NSYM / 32 + 2], sl_rI[NSYM / 32 + 2], sl_dQ[NSYM / 32 + 2], sl_rQ[NSYM / 32 + 2];
static uint32_t hardw[NSYM / 16 + 2];             /* 2 bits per symbol: bit 2s = dI, bit 2s+1 = dQ */

static uint32_t rng = 0x2545F491u;
static uint32_t xr(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

static void put_symbol(unsigned s, unsigned dI, unsigned rI, unsigned dQ, unsigned rQ) {
  uint32_t nib = (dI << 1 | rI) | (dQ << 1 | rQ) << 2;
  packed[s >> 3] |= nib << (4 * (s & 7));
  sl_dI[s >> 5] |= dI << (s & 31); sl_rI[s >> 5] |= rI << (s & 31);
  sl_dQ[s >> 5] |= dQ << (s & 31); sl_rQ[s >> 5] |= rQ << (s & 31);
  hardw[s >> 4] |= (dI | dQ << 1) << (2 * (s & 15));
}

static void make_stream(uint32_t m) {
  for (unsigned s = 0; s < NSYM; s++) {
    uint32_t r = xr();
    /* random data with random reliabilities (about 3/4 strong) */
    unsigned dI = r & 1, dQ = (r >> 1) & 1, rI = ((r >> 2) & 3) != 0, rQ = ((r >> 4) & 3) != 0;
    if (s >= MARK_POS && s < MARK_POS + 16) {     /* ASM symbol, rotated by MARK_PHASE * 90 deg */
      unsigned j = s - MARK_POS;
      int I = ((m >> (31 - 2 * j)) & 1) ? -1 : 1, Q = ((m >> (30 - 2 * j)) & 1) ? -1 : 1;
      for (int h = 0; h < MARK_PHASE; h++) { int t = I; I = -Q; Q = t; }
      dI = I < 0; dQ = Q < 0;
      if (j == 3 || j == 11) rQ = 0;              /* a couple of weak decisions */
    }
    put_symbol(s, dI, rI, dQ, rQ);
  }
}

typedef struct { int pos, phase, score; } best_t;

static void keep(best_t *b, int p, int s0, int s1) {
  int a0 = s0 < 0 ? -s0 : s0, a1 = s1 < 0 ? -s1 : s1;
  int sc = a0 >= a1 ? a0 : a1, ph = a0 >= a1 ? (s0 >= 0 ? 0 : 2) : (s1 >= 0 ? 1 : 3);
  if (sc > b->score) { b->score = sc; b->pos = p; b->phase = ph; }
}

/* naive: the reference C model per position (same arithmetic the instruction defines) */
static best_t __attribute__((noinline)) k_naive(uint32_t m) {
  best_t b = {-1, -1, -1000};
  for (int p = 0; p < NPOS; p++) {
    uint32_t lo, hi; int s0, s1;
    xsat_window(packed, p, &lo, &hi);
    xsat_soft_scores(lo, hi, m, &s0, &s1);
    keep(&b, p, s0, s1);
  }
  return b;
}

/* table: T0/T1[byte index][byte value] = contribution of 2 symbols to S0 / S1 */
static int8_t T0[8][256], T1[8][256];
static void make_tables(uint32_t m) {
  for (int jb = 0; jb < 8; jb++)
    for (int v = 0; v < 256; v++) {
      uint32_t lo = (jb < 4) ? (uint32_t)v << (8 * jb) : 0, hi = (jb >= 4) ? (uint32_t)v << (8 * (jb - 4)) : 0;
      int a0 = 0, a1 = 0;
      for (int j = 2 * jb; j < 2 * jb + 2; j++) {
        int I = xsat_soft_level(lo, hi, 2 * j), Q = xsat_soft_level(lo, hi, 2 * j + 1);
        int cI = ((m >> (31 - 2 * j)) & 1u) ? -1 : 1, cQ = ((m >> (30 - 2 * j)) & 1u) ? -1 : 1;
        a0 += cI * I + cQ * Q; a1 += cI * Q - cQ * I;
      }
      T0[jb][v] = (int8_t)a0; T1[jb][v] = (int8_t)a1;
    }
}
static best_t __attribute__((noinline)) k_table(void) {
  best_t b = {-1, -1, -1000};
  for (int p = 0; p < NPOS; p++) {
    uint32_t lo, hi;
    xsat_window(packed, p, &lo, &hi);
    int s0 = T0[0][lo & 255] + T0[1][(lo >> 8) & 255] + T0[2][(lo >> 16) & 255] + T0[3][lo >> 24]
           + T0[4][hi & 255] + T0[5][(hi >> 8) & 255] + T0[6][(hi >> 16) & 255] + T0[7][hi >> 24];
    int s1 = T1[0][lo & 255] + T1[1][(lo >> 8) & 255] + T1[2][(lo >> 16) & 255] + T1[3][lo >> 24]
           + T1[4][hi & 255] + T1[5][(hi >> 8) & 255] + T1[6][(hi >> 16) & 255] + T1[7][hi >> 24];
    keep(&b, p, s0, s1);
  }
  return b;
}

/* zbb: bit-sliced, f(e, r) = sum_j (1 - 2e_j)(1 + 2r_j) = 16 - 2cpop(e) + 2cpop(r) - 4cpop(e & r) */
static inline uint32_t win16(const uint32_t *w, unsigned p) {
  unsigned i = p >> 5, s = p & 31;
  uint32_t v = s ? (w[i] >> s) | (w[i + 1] << (32 - s)) : w[i];
  return v & 0xFFFFu;
}
#define CPOP(x) __builtin_popcount(x)
static best_t __attribute__((noinline)) k_zbb(uint32_t mI, uint32_t mQ) {
  best_t b = {-1, -1, -1000};
  for (int p = 0; p < NPOS; p++) {
    uint32_t dI = win16(sl_dI, p), rI = win16(sl_rI, p), dQ = win16(sl_dQ, p), rQ = win16(sl_rQ, p);
    int cr = 2 * CPOP(rI) + 2 * CPOP(rQ);
    uint32_t e0 = dI ^ mI, e1 = dQ ^ mQ, e2 = dQ ^ mI, e3 = dI ^ mQ;
    int s0 = 32 + cr - 2 * (CPOP(e0) + CPOP(e1)) - 4 * (CPOP(e0 & rI) + CPOP(e1 & rQ));
    int s1 = 2 * CPOP(rQ) - 2 * CPOP(rI) - 2 * CPOP(e2) + 2 * CPOP(e3) - 4 * CPOP(e2 & rQ) + 4 * CPOP(e3 & rI);
    keep(&b, p, s0, s1);
  }
  return b;
}

/* hard: xor + cpop on hard decisions; S1 uses the I/Q pair swap */
static best_t __attribute__((noinline)) k_hard(uint32_t mh) {
  best_t b = {-1, -1, -1000};
  for (int p = 0; p < NPOS; p++) {
    unsigned i = p >> 4, s = 2 * (p & 15);
    uint32_t w = s ? (hardw[i] >> s) | (hardw[i + 1] << (32 - s)) : hardw[i];
    uint32_t sw = ((w & 0x55555555u) << 1) | ((w >> 1) & 0x55555555u);
    int s0 = 32 - 2 * CPOP(w ^ mh), s1 = 32 - 2 * CPOP(sw ^ mh ^ 0xAAAAAAAAu);
    keep(&b, p, s0, s1);
  }
  return b;
}

/* xsat: one instruction per position */
static best_t __attribute__((noinline)) k_xsat(void) {
  best_t b = {-1, -1, -1000};
  for (int p = 0; p < NPOS; p++) {
    uint32_t lo, hi;
    xsat_window(packed, p, &lo, &hi);
    uint32_t q = xsat_qscore(lo, hi);
    keep(&b, p, (int8_t)(q & 0xFF), (int8_t)((q >> 8) & 0xFF));
  }
  return b;
}

#define TIME(var, expr) do { uint32_t t0 = (uint32_t)neorv32_cpu_get_cycle(); \
  var = (expr); var##_cyc = (uint32_t)neorv32_cpu_get_cycle() - t0; } while (0)

static void report(const char *name, best_t b, uint32_t cyc, best_t ref) {
  neorv32_uart0_printf("BENCH %s %u cycles %u.%u per position  best pos=%d phase=%d score=%d\n", name, cyc,
                       cyc / NPOS, (10 * (cyc % NPOS)) / NPOS, b.pos, b.phase, b.score);
  expect(name, (uint32_t)(b.pos == ref.pos && b.phase == ref.phase), 1);
}

int main(void) {
  neorv32_rte_setup();
  neorv32_uart0_setup(BAUD_RATE, 0, 0);
#ifdef SIM
  NEORV32_UART0->CTRL |= (1u << UART_CTRL_TX_SIM_EN);
#endif
  neorv32_uart0_printf("\nXsatlink on NEORV32\n");
  if ((neorv32_cpu_csr_read(CSR_MXISA) & (1u << CSR_MXISA_XCFU)) == 0) {
    neorv32_uart0_printf("ERROR: CFU (Xcfu) not implemented\n");
    return 1;
  }

  /* 1. golden vectors, in order (setm changes state), on the hardware and on the C model */
  for (unsigned i = 0; i < XSAT_NVEC; i++) {
    const xsat_vec_t *v = &xsat_vectors[i];
    expect("vector", run_insn(v->op, v->rs1, v->rs2), v->rd);
  }
  for (unsigned i = 0; i < XSAT_NVEC; i++) {           /* the software model, same sequence */
    const xsat_vec_t *v = &xsat_vectors[i];
    uint32_t r;
    switch (v->op) {
      case 0: r = xsat_soft_qscore(v->rs1, v->rs2); break;
      case 1: r = (uint32_t)xsat_soft_bscore(v->rs1, v->rs2); break;
      case 2: r = xsat_soft_marker; xsat_soft_marker = v->rs1; break;
      default: r = xsat_soft_marker;
    }
    expect("C model vector", r, v->rd);
  }
  expect("marker after vectors", xsat_getm(), XSAT_ASM_CCSDS);

  /* 2. reserved encodings must trap and must not change the marker */
  neorv32_rte_handler_install(TRAP_CODE_I_ILLEGAL, illegal_handler);
  uint32_t dummy = 0, t0, cyc_reserved = 0, cyc_decode = 0;
  for (int i = 0; i < 3; i++) {
    t0 = (uint32_t)neorv32_cpu_get_cycle();
    __asm__ volatile(".insn r CUSTOM_0, 4, 1, %0, %1, %2" : "=r"(dummy) : "r"(1), "r"(2));   /* funct3 = 100 */
    cyc_reserved = (uint32_t)neorv32_cpu_get_cycle() - t0;
  }
  __asm__ volatile(".insn r CUSTOM_0, 2, 0, %0, %1, x0" : "=r"(dummy) : "r"(0xFFFFFFFFu)); /* setm with funct7 = 0 */
  (void)dummy;
  expect("reserved encodings trap", illegal_traps, 4);
  expect("marker unchanged by reserved setm", xsat_getm(), XSAT_ASM_CCSDS);
  for (int i = 0; i < 3; i++) {
    t0 = (uint32_t)neorv32_cpu_get_cycle();
    __asm__ volatile(".word 0x0000007F");
    cyc_decode = (uint32_t)neorv32_cpu_get_cycle() - t0;
  }
  expect("decode-time illegal traps", illegal_traps, 7);
  neorv32_uart0_printf("Illegal-instruction trap (warm): reserved Xsatlink encoding %u cycles, "
                       "decode-time illegal %u cycles, difference %u cycles\n",
                       cyc_reserved, cyc_decode, cyc_reserved - cyc_decode);

  /* single-instruction cost, warm */
  uint32_t q = 0, q_cyc = 0, n_cyc = 0;
  for (int i = 0; i < 3; i++) {
    t0 = (uint32_t)neorv32_cpu_get_cycle();
    __asm__ volatile("nop");
    n_cyc = (uint32_t)neorv32_cpu_get_cycle() - t0;
    TIME(q, xsat_qscore(0x12345678u, 0x9ABCDEF0u));
  }
  neorv32_uart0_printf("Cycles: qscore measured block %u, nop block %u\n", q_cyc, n_cyc);
  expect("qscore spot", q, xsat_soft_qscore(0x12345678u, 0x9ABCDEF0u));

  /* 3. search benchmark */
  const uint32_t M = XSAT_ASM_CCSDS;
  make_stream(M);
  make_tables(M);
  uint32_t mI = 0, mQ = 0, mh = 0;
  for (int j = 0; j < 16; j++) { mI |= ((M >> (31 - 2 * j)) & 1u) << j; mQ |= ((M >> (30 - 2 * j)) & 1u) << j; }
  for (int k = 0; k < 32; k++) mh |= ((M >> (31 - k)) & 1u) << k;
  neorv32_uart0_printf("Search: %u positions, ASM hidden at %u, phase %u\n", NPOS, MARK_POS, MARK_PHASE);
  best_t r, ref;
  uint32_t r_cyc, ref_cyc;
  for (int warm = 0; warm < 2; warm++) {              /* second pass = warm caches, reported */
    TIME(ref, k_naive(M));
    if (warm) {
      expect("naive finds the marker", (uint32_t)(ref.pos == MARK_POS && ref.phase == MARK_PHASE), 1);
      report("naive", ref, ref_cyc, ref);
    }
    TIME(r, k_table());          if (warm) { report("table", r, r_cyc, ref); expect("table score", (uint32_t)r.score, (uint32_t)ref.score); }
    TIME(r, k_zbb(mI, mQ));      if (warm) { report("zbb", r, r_cyc, ref);   expect("zbb score", (uint32_t)r.score, (uint32_t)ref.score); }
    TIME(r, k_hard(mh));         if (warm) report("hard", r, r_cyc, ref);
    TIME(r, k_xsat());           if (warm) { report("xsat", r, r_cyc, ref);  expect("xsat score", (uint32_t)r.score, (uint32_t)ref.score); }
  }

  neorv32_uart0_printf("XSATLINK NEORV32 TEST: %s (%u checks, %u errors)\n",
                       errors ? "FAIL" : "PASS", checks, errors);
  return errors ? 1 : 0;
}
