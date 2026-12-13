# Detection quality: what 2-bit soft decisions buy

The instructions only make sense if their input format detects frames better than the
standard software approach, which is hard decisions with `xor` + `cpop`. This study
measures that with a Monte Carlo simulation (`study/study.py`, numpy). All numbers below come
from `study/results.json`. `study/plot.py` makes the figure and the table.

## Setup

- **Signal:** QPSK in AWGN. The carrier phase is unknown and comes out of
  {0°, 90°, 180°, 270°} at random for each trial. The CCSDS ASM 0x1ACFFC1D is mapped onto
  16 QPSK symbols (bit 2*j* → I, bit 2*j*+1 → Q, MSB first).
- **Decision rule, the same for every detector:** compute the score of each of the 4 phase
  hypotheses, keep the best one, and declare a marker if it reaches the threshold.
- **False alarms:** the threshold is calibrated on 10⁶ marker-free windows of random data at
  the same SNR, for **Pfa = 10⁻⁴ per tested position**. The hard and 2-bit scores take only
  integer values. For those two the test is randomized at the threshold value, so every
  detector works at exactly the same false-alarm rate. A plain integer threshold would
  undershoot the target and penalize them.
- **Pd:** probability of declaring the marker at the true position with the true phase.
  40 000 trials per point.
- **Acquisition:** sequential search over a 128-symbol window with the marker at a random
  position. The first threshold crossing must be at the true position with the true phase.
  4 000 trials per point.

The detectors:

| Name | Input | Score |
| --- | --- | --- |
| hard | sign decisions | correlation with ±1, i.e. what `xor` + `cpop` computes |
| soft2 | 2-bit soft decisions, levels ±1/±3, strong if \|y\| ≥ 0.5·A | `xsat.qscore` |
| float | unquantized samples | plain correlation Σ c·y |
| massey | unquantized samples, known SNR | Massey's optimum rule (1972) |

The soft threshold was chosen from a sweep at 2 dB. The sweep gave Pd 0.902 / 0.910 / 0.873 /
0.807 / 0.718 for τ = 0.25 / 0.5 / 0.75 / 1.0 / 1.25 of the amplitude. The first two differ by
less than the Monte Carlo noise, so anything around half the amplitude works.

## Results

![Pd vs Es/N0](../study/pd_vs_esn0.png)

| Es/N0 (dB) | hard | soft2 (qscore) | float | Massey |
|---:|---:|---:|---:|---:|
| −2 | 0.200 | 0.288 | 0.253 | 0.403 |
| −1 | 0.327 | 0.450 | 0.365 | 0.623 |
| 0 | 0.467 | 0.616 | 0.484 | 0.797 |
| 1 | 0.636 | 0.771 | 0.630 | 0.922 |
| 2 | 0.801 | 0.892 | 0.774 | 0.983 |
| 3 | 0.914 | 0.964 | 0.851 | 0.998 |
| 4 | 0.974 | 0.992 | 0.929 | 1.000 |
| 5 | 0.995 | 0.999 | 0.978 | 1.000 |
| 6 | 0.999 | 1.000 | 0.992 | 1.000 |

Es/N0 needed for a given Pd (linear interpolation):

| Pd | hard | soft2 | gain of soft2 over hard | Massey | soft2 behind Massey |
|---:|---:|---:|---:|---:|---:|
| 0.5 | 0.20 dB | −0.70 dB | **0.90 dB** | −1.56 dB | 0.86 dB |
| 0.8 | 2.00 dB | 1.24 dB | **0.76 dB** | 0.03 dB | 1.21 dB |
| 0.9 | 2.87 dB | 2.11 dB | **0.76 dB** | 0.83 dB | 1.29 dB |

The acquisition success rate follows Pd closely (`study/run.log`). Above about 5 dB every
detector saturates near 0.995. The missing 0.5 % is the false alarms allowed by Pfa = 10⁻⁴ on
the positions searched before the marker, not misses.

## What this means

1. **2-bit soft decisions are worth about 0.8 dB over hard decisions** at the detection rates
   that matter (Pd 0.8–0.9), with the same false-alarm rate. That is the quality argument for
   the input format of `xsat.qscore`.
2. **Unquantized correlation is not better than 2-bit soft.** Above 1 dB it is worse even than
   hard decisions. Plain correlation is not the optimum frame-sync statistic: random data with
   large amplitudes inflates it, and Massey's correction term exists for exactly that reason.
   The two reliability levels clip those samples. More bits of soft input do not help unless
   the rule changes too.
3. **The optimum is still about 1.2 dB away.** Getting it needs the SNR and a log-cosh
   correction per sample. That is a different instruction (or a table) and is not part of 0.1.0.
4. **Instruction count is a separate question from detection quality.**
   [`benchmarks.md`](benchmarks.md) answers it: the same soft score computed in software, and
   the cheaper hard score, against `xsat.qscore`.

## Limits of the study

- Ideal AGC (the soft threshold is set relative to the true amplitude), ideal symbol timing,
  no frequency offset and AWGN only.
- Only the 4-fold phase ambiguity. Spectral inversion (I/Q swap) doubles the hypotheses. It
  can be handled by scoring a second, swapped window, but that was not simulated.
- One marker (the 32-bit CCSDS ASM).
