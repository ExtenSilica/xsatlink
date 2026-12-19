/* Xsatlink search as one call each, both sides with word loads.
 *
 * xs_ref, no tables: the soft score with nibble sums. Every soft bit is a two-bit code u
 * (level = 2u - 3), so a score is 2 * sum(u) - 96 over 32 codes, and changing the sign of a
 * level is the complement of its code. Each window is split into the codes of I and of Q,
 * eight per word; an XOR applies the marker and plain additions count. Any marker works.
 *
 * xs_acc: one xsat.qscore per position, over a window kept in registers.
 * The output is the best position, phase and score, three int32. */
#include <stddef.h>
#include <stdint.h>
#include "xsatlink.h"
#include "xs.h"

#define NPOS 256
#define NSYM (NPOS + 16 + 16)
#define NW (NSYM / 8 + 3)
#define NSLICE (NSYM / 32 + 2)
#define OFF_MI 1u
#define OFF_MQ 2u
#define OFF_SL 3u
#define OFF_PACKED (OFF_SL + 4u * NSLICE)

#define THREES 0x33333333u
#define ONES 0x01010101u
/* d is the sign and r the reliable flag of each pair: code = ~d, d ^ r */
static inline uint32_t codes(uint32_t p) { return p ^ ((p >> 1) & 0x55555555u) ^ 0xAAAAAAAAu; }
static inline uint32_t bytes(uint32_t v) { return (v & 0x0F0F0F0Fu) + ((v >> 4) & 0x0F0F0F0Fu); }

/* Top byte = sum of the four bytes. The compiler would spell this product as shifts. */
static inline uint32_t total(uint32_t v, uint32_t ones) {
  uint32_t r;
  __asm__("mul %0, %1, %2" : "=r"(r) : "r"(v), "r"(ones));
  return r;
}

__attribute__((noinline))
void xs_ref(const uint8_t *in, size_t n_in, uint8_t *out) {
  if (n_in < (OFF_PACKED + (unsigned)NW) * 4u) return;
  const uint32_t *w = (const uint32_t *)(const void *)in;
  uint32_t ki0 = 0, ki1 = 0, kq0 = 0, kq1 = 0;
  for (unsigned j = 8; j-- > 0;) {
    ki0 = (ki0 << 4) | (3u * ((w[OFF_MI] >> j) & 1u)); ki1 = (ki1 << 4) | (3u * ((w[OFF_MI] >> (j + 8)) & 1u));
    kq0 = (kq0 << 4) | (3u * ((w[OFF_MQ] >> j) & 1u)); kq1 = (kq1 << 4) | (3u * ((w[OFF_MQ] >> (j + 8)) & 1u));
  }
  const uint32_t *p = w + OFF_PACKED, *end = p + NPOS / 8, *bp = p;
  uint32_t a[8], b[8], lo = codes(p[0]), cur = codes(p[1]);
  for (unsigned i = 0; i < 8; i++) {
    uint32_t x = i ? (lo >> (4 * i)) | (cur << (32 - 4 * i)) : lo;
    a[i] = x & THREES; b[i] = (x >> 2) & THREES;
  }
  /* The sums times 2^24 plus lower bytes: |sum - 48| > h when sum - (48 - h) > 2h, unsigned. */
  uint32_t low = 48u << 24, span = 0x00FFFFFFu, best = 0, at = 0, s0b = 48, s1b = 48;
  p += 2;
  for (const uint32_t *q = p, *qe = end + 2; q != qe; q++) {
    uint32_t next = codes(*q);
#define POS(i) do { \
      uint32_t x = (i) ? (cur >> (4 * (i))) | (next << ((32 - 4 * (i)) & 31)) : cur; \
      uint32_t a0 = a[i], b0 = b[i], a1 = x & THREES, b1 = (x >> 2) & THREES; \
      a[i] = a1; b[i] = b1; \
      uint32_t s0 = total(bytes((a0 ^ ki0) + (a1 ^ ki1) + (b0 ^ kq0) + (b1 ^ kq1)), ONES); \
      uint32_t s1 = total(bytes((b0 ^ ki0) + (b1 ^ ki1) + 2 * THREES - (a0 ^ kq0) - (a1 ^ kq1)), ONES); \
      if (s0 - low > span || s1 - low > span) { \
        int32_t d0 = (int32_t)(s0 >> 24) - 48, d1 = (int32_t)(s1 >> 24) - 48; \
        uint32_t m0 = (uint32_t)(d0 < 0 ? -d0 : d0), m1 = (uint32_t)(d1 < 0 ? -d1 : d1); \
        best = m0 >= m1 ? m0 : m1; \
        low = (48u - best) << 24; span = (best << 25) | 0x00FFFFFFu; \
        bp = q; at = (i); s0b = s0 >> 24; s1b = s1 >> 24; \
      } } while (0)
    POS(0); POS(1); POS(2); POS(3); POS(4); POS(5); POS(6); POS(7);
    cur = next;
  }
  int32_t d0 = (int32_t)s0b - 48, d1 = (int32_t)s1b - 48;
  int32_t m0 = d0 < 0 ? -d0 : d0, m1 = d1 < 0 ? -d1 : d1;
  int32_t *o = (int32_t *)(void *)out;
  o[0] = (int32_t)((uint32_t)(bp - p) * 8u + at);
  o[1] = m0 >= m1 ? (d0 >= 0 ? 0 : 2) : (d1 >= 0 ? 1 : 3);
  o[2] = (int32_t)(2u * best);
}

__attribute__((noinline))
void xs_acc(const uint8_t *in, size_t n_in, uint8_t *out) {
  if (n_in < (OFF_PACKED + (unsigned)NW) * 4u) return;
  const uint32_t *w = (const uint32_t *)(const void *)in;
  const uint32_t *p = w + OFF_PACKED, *end = p + NPOS / 8;
  (void)xsat_setm(w[0]);
  const uint32_t ones = 0x01010101u, flip = ones << 6, top = ones << 7;
  uint32_t over = 63u * ones, bq = 0, at = 0, b = p[1];
  const uint32_t *bp = p;
  /* The upper word of the window at p is the lower word at p + 8. */
  uint32_t r0 = p[0], r1 = (p[0] >> 4) | (b << 28), r2 = (p[0] >> 8) | (b << 24), r3 = (p[0] >> 12) | (b << 20),
           r4 = (p[0] >> 16) | (b << 16), r5 = (p[0] >> 20) | (b << 12), r6 = (p[0] >> 24) | (b << 8),
           r7 = (p[0] >> 28) | (b << 4);
  /* Scores are even, so half of each signed byte fits in seven bits. A byte beats the
   * best when adding 63 - best / 2 carries into bit 7. */
#define TEST(i) \
    if ((((q >> 1) ^ flip) + over) & top) { \
      int32_t s0 = (int8_t)q, s1 = (int8_t)(q >> 8); \
      int32_t a0 = s0 < 0 ? -s0 : s0, a1 = s1 < 0 ? -s1 : s1; \
      over = (63u - (uint32_t)(a0 >= a1 ? a0 : a1) / 2u) * ones; bq = q; bp = p; at = (i); }
#define STEP(i, r) do { uint32_t hi = (b >> (4 * (i))) | (c << (32 - 4 * (i))); \
    uint32_t q = xsat_qscore(r, hi); r = hi; TEST(i) } while (0)
  do {
    uint32_t c = p[2], q = xsat_qscore(r0, b);
    r0 = b;
    TEST(0)
    STEP(1, r1); STEP(2, r2); STEP(3, r3); STEP(4, r4); STEP(5, r5); STEP(6, r6); STEP(7, r7);
    b = c;
    p++;
  } while (p != end);
  int32_t s0 = (int8_t)bq, s1 = (int8_t)(bq >> 8);
  int32_t a0 = s0 < 0 ? -s0 : s0, a1 = s1 < 0 ? -s1 : s1;
  int32_t *o = (int32_t *)(void *)out;
  o[0] = (int32_t)((uint32_t)(bp - (w + OFF_PACKED)) * 8u + at);
  o[1] = a0 >= a1 ? (s0 >= 0 ? 0 : 2) : (s1 >= 0 ? 1 : 3);
  o[2] = a0 >= a1 ? a0 : a1;
}
