> Medições históricas do SoC anterior; os números atuais estão no README e na página da extensão.
>
> Historical measurements of the previous SoC; the current numbers are in the README and on the extension page.

# Benchmarks: cycles on the NEORV32

All numbers come from the firmware in `examples/neorv32/` running on the complete NEORV32
v1.13.8.2 processor in GHDL simulation. The processor is the stock `sim/neorv32_tb.vhd`
configuration: dual-core (the second core stays idle), RV32IMC + Zba/Zbb/Zbkb/Zbs and more, fast
multiplier, fast (barrel) shifter, I-cache and D-cache, with this package's CFU installed. Cycles are read from `mcycle`. The raw output
is `examples/neorv32/results_neorv32_v1.13.8.2.txt`. Every reported run is the second
(warm-cache) pass.

## The task

The firmware searches a stream of QPSK soft decisions for the CCSDS ASM. The marker is hidden
at symbol 173 behind a 90° carrier rotation, with two weak decisions. At each of 256 symbol
positions, every kernel scores the four phase hypotheses and keeps the best (position, phase,
score) found so far. This is the acquisition loop, in which a receiver has to test every
position. All five kernels must find position 173 and phase 90°. The three soft kernels must
also return the same score, which they do (72 of 96).

| Kernel | What it is | Data layout |
| --- | --- | --- |
| naive | the C reference model per position | packed soft stream (4 bits/symbol) |
| table | 8 × 256-entry tables for each score (4 KB), built for the marker | packed soft stream |
| zbb | bit-sliced identity f(e,r) = 16 − 2·cpop(e) + 2·cpop(r) − 4·cpop(e∧r), 10 × `cpop` per position | 4 separate bit streams (dI, rI, dQ, rQ) |
| hard | `xor` + `cpop` on hard decisions; the 90° score uses an I/Q pair swap | hard bit stream (2 bits/symbol) |
| xsat | one `xsat.qscore` per position | packed soft stream |

Converting the stream for the table, zbb and hard kernels is done before timing, which is the
best case for software. The firmware is compiled with `-O2` and `-march=…_zbb` for the whole
file, so the kernels written in plain C may also use Zbb instructions. That can only help the
baselines.

## Results

| Kernel | Cycles for 256 positions | Cycles per position | xsat is … | Detection quality |
| --- | ---: | ---: | ---: | --- |
| naive (C model) | 474,681 | 1,854 | 14.4× faster | soft (2-bit) |
| table (4 KB) | 148,245 | 579 | 4.5× faster | soft (2-bit) |
| zbb bit-sliced | 69,870 | 273 | 2.1× faster | soft (2-bit) |
| hard (`xor` + `cpop`) | 32,632 | 127 | 1.01× slower | hard, about 0.8 dB worse |
| **xsat (`xsat.qscore`)** | **33,003** | **129** | — | **soft (2-bit)** |

**The result in one sentence:** `xsat.qscore` gives the detection quality of 2-bit soft
decisions at the cost of the hard-decision `xor` + `cpop` loop. It is 2.1× faster than the
best soft software we wrote, and that software needs Zbb's single-cycle `cpop`. See
[`synthesis.md`](synthesis.md) for what that `cpop` cost in our synthesis.

**Where the cycles go.** Most of the 129 cycles per position are not the instruction. A
`qscore` inside a timed block costs 6 cycles more than a `nop` (54 against 48). The rest is
shared loop work: extracting the 64-bit window from the stream (`xsat_window`, three loads and
funnel shifts) and keeping the running best. The hard kernel pays a similar overhead, which is
why the two end up equal. A tighter loop, for example one that keeps the window in registers
and shifts in one nibble per symbol, would lower both. The table and zbb kernels have more to
extract (eight table lookups per score, or four 16-bit windows), so their overhead is larger
too.

## What it means for a receiver

The fraction of CPU that a continuous search needs is (symbol rate × cycles per position) /
clock. For example, at 64 ksymbol/s (128 kbit/s QPSK) on a NEORV32 at 80 MHz:

| Kernel | CPU for continuous acquisition |
| --- | ---: |
| naive | 148 % (cannot keep up) |
| table | 46 % |
| zbb | 22 %, assuming Zbb at 80 MHz, which our synthesis did not reach |
| hard | 10 % (with hard-decision quality) |
| **xsat** | **10 %** |

Once the receiver is locked, it only checks the expected position once per frame, and the
cost of sync becomes negligible for every kernel. The instruction matters during
**acquisition and reacquisition**, when every position is a candidate. Those are exactly the
times when the link is weakest, so they are the times when soft decisions help.

## Other measurements in the same run

- **Reserved encodings:** a reserved Xsatlink encoding traps after 1,008 cycles. An
  instruction that is illegal at decode traps after 548. The 460-cycle difference is the
  NEORV32 CFU timeout (see `spec.md`, 6.1).
- **Self-test:** 852 checks passed, 0 errors. They cover the 419-step vector sequence through
  the real instructions, the same sequence through the C model, trapping of the reserved
  encodings, the marker left unchanged by a reserved `setm`, and agreement of all five
  kernels.

## Limits

- Simulation of one processor configuration (NEORV32 v1.13.8.2 with caches and the fast
  shifter). A different core or a different memory system changes the absolute numbers.
- One marker and one search length. The ratio between kernels depends on the loop overhead,
  which the kernels share only in part.
