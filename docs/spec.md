> Medições históricas do SoC anterior; os números atuais estão no README e na página da extensão.
>
> Historical measurements of the previous SoC; the current numbers are in the README and on the extension page.

# Xsatlink specification, version 0.1.0

Xsatlink adds four RV32 instructions for frame synchronization of satellite telemetry on
small RISC-V cores. Two of them score a window of received soft decisions against a known
32-bit sync marker. The other two read and write that marker.

The instructions work on data that is already demodulated and quantized. They do not replace
the radio, the demodulator or the error-correcting decoder. They cannot recover a frame the
channel destroyed.

## 1. Encoding

All four instructions are R-type in the CUSTOM-0 major opcode (`0001011`) with
`funct7 = 0000001`.

| Mnemonic | funct3 | Operation |
| --- | --- | --- |
| `xsat.qscore rd, rs1, rs2` | `000` | QPSK: scores of the 4 phase hypotheses, packed as 4 × int8 |
| `xsat.bscore rd, rs1, rs2` | `001` | BPSK: weighted correlation with the marker, signed 32-bit |
| `xsat.setm rd, rs1` | `010` | marker ← `rs1`; `rd` ← previous marker (`rs2` ignored) |
| `xsat.getm rd` | `011` | `rd` ← marker (`rs1`, `rs2` ignored) |
| reserved | `1xx` | raises illegal instruction (see 6.1) |

Any other `funct7` in CUSTOM-0 is outside Xsatlink. In the NEORV32 integration it also raises
illegal instruction. The `funct7` value keeps Xsatlink's encodings apart from other ExtenSilica
packages that use `funct7 = 0000000` in CUSTOM-0, such as Xcrcind.

Assembler without toolchain changes:

```asm
.insn r CUSTOM_0, 0, 1, rd, rs1, rs2   # xsat.qscore
.insn r CUSTOM_0, 1, 1, rd, rs1, rs2   # xsat.bscore
.insn r CUSTOM_0, 2, 1, rd, rs1, x0    # xsat.setm
.insn r CUSTOM_0, 3, 1, rd, x0,  x0    # xsat.getm
```

## 2. Operand format: 32 soft bits in two registers

`{rs2, rs1}` is a 64-bit value holding 32 soft bits in reception order. Soft bit *k*
(*k* = 0..31) is the 2-bit field at bits `[2k+1:2k]`: *k* < 16 sits in `rs1` and *k* ≥ 16 in `rs2`.

| Field bit | Meaning |
| --- | --- |
| 1 | hard decision *d*: 0 = sample ≥ 0 (bit "0"), 1 = sample < 0 (bit "1") |
| 0 | reliability *r*: 1 = strong (\|sample\| ≥ threshold), 0 = weak |

The level of a soft bit is **L = (1 − 2d)·(1 + 2r)**, one of +1, +3, −1 or −3. This is a 2-bit
soft decision with reconstruction levels 1 and 3. The demodulator chooses the threshold. The
study in `study/` found 0.25–0.5 of the nominal amplitude best (0.75 is slightly worse), and
it used 0.5.

For QPSK, soft bit 2*j* is the I component and soft bit 2*j*+1 is the Q component of symbol *j*.
So one register pair holds 16 QPSK symbols, 4 bits per symbol, which is the same layout as
32 BPSK soft bits. A stream packed at 4 bits per symbol advances one symbol per 4-bit shift.
`xsat_window()` in `sw/xsatlink.h` extracts the window.

## 3. The marker register

Xsatlink has one 32-bit architectural register, the marker *M*. Its reset value is
**0x1ACFFC1D**, the attached sync marker (ASM) of CCSDS 131.0-B-5. The marker is sent MSB first,
so stream bit *k* is `M[31−k]`. The expected sign is *c_k* = +1 for a 0 bit and −1 for a 1 bit.

`xsat.setm` writes *M* and returns the old value, so software can save and restore the marker.
*M* is not saved on context switches by any operating system. Code that changes the marker
owns it.

## 4. Semantics

```
xsat.bscore:  S0 = Σ_{k=0..31} c_k · L_k                          range −96..96
              rd = sign_extend(S0)

xsat.qscore:  for each symbol j: (I, Q) = (L_2j, L_2j+1), marker (cI, cQ) = (c_2j, c_2j+1)
              hypothesis h removes a carrier rotation of h·90°, i.e. multiplies by (−j)^h:
                h0: ( I,  Q)   h1: ( Q, −I)   h2: (−I, −Q)   h3: (−Q,  I)
              S_h = Σ_j cI·I'_j + cQ·Q'_j                          range −96..96 each
              rd = { S3[7:0], S2[7:0], S1[7:0], S0[7:0] }          S0 in rd[7:0]
```

No result can overflow: every score fits in int8. The reference is `tests/xsatlink_ref.py`,
and `sw/xsatlink.h` (`xsat_soft_*`) is a C model that gives the same results.

**Only two of the four scores are independent.** S2 = −S0 and S3 = −S1 always hold, and
S0 equals `xsat.bscore` on the same operands. The hardware computes two correlations and gets
the other two by negation. The software baselines in `docs/benchmarks.md` take the same
shortcut, so the comparison stays fair. The instruction still returns all four, because
choosing the best hypothesis (`xsat_best()`) is then a fixed, branch-light step.

**What the score is.** It is the weighted correlation that a 2-bit soft decision makes
possible. It is not Massey's optimum frame-sync rule (1972), which adds a correction term that
depends on the SNR. The study measures the gap: about 1.2 dB at Pd = 0.9.

## 5. Timing (NEORV32 integration)

The core takes three clock cycles from start to valid. In the first it latches the operands.
In the second it registers the first half of both 32-term adder trees. In the third it
finishes the sums and registers the result (`rtl/xsatlink_core.vhd`). Every instruction has
the same latency, including `setm` and `getm`. The pipeline register keeps the unit at about
89 MHz on its own on an ECP5, above the 81–83 MHz of the NEORV32 SoC around it
(`docs/synthesis.md`). Measured on the NEORV32 CPU, `xsat.qscore` costs 6 cycles more than a
`nop` in the same timed block (`docs/benchmarks.md`).

## 6. Integration

`rtl/xsatlink_core.vhd` is the portable core. Its interface is start pulse, `funct3`, rs1,
rs2 → result, valid, and it depends on no SoC or vendor library. `rtl/neorv32/cfu_adapter.vhd`
maps it to the NEORV32 Custom Functions Unit. `rtl/gen_dropin.py` combines the two into
single-file drop-ins:

| File | NEORV32 version |
| --- | --- |
| `rtl/neorv32/neorv32_cpu_alu_cfu.vhd` | v1.13.8.2 and later (CFU port `rs3_i`, unused) |
| `rtl/neorv32/legacy/neorv32_cpu_alu_cfu.vhd` | before v1.13.8.2 (no `rs3_i`); elaborated with v1.13.7.6 |

### 6.1 Reserved encodings

The adapter starts the core only for `funct7 = 0000001` and `funct3 = 0xx` in CUSTOM-0. For
anything else routed to the CFU (reserved `funct3`, another `funct7`, CUSTOM-1), the CFU never
signals valid. The NEORV32 then raises the illegal-instruction exception after its CFU timeout,
not at decode. On the simulated system this cost 460 cycles more than a decode-time illegal
instruction. Reserved encodings never change the marker. Both the unit testbench and the
firmware check this.

## 7. Verification

| Level | What | Where |
| --- | --- | --- |
| Model | algebraic self-checks (S2 = −S0, S3 = −S1, S0 = bscore, range) on 2000 random cases | `tests/xsatlink_ref.py` |
| Unit | 419-step stateful vector sequence (edge cases, 4 rotations × weak/strong markers, random operands, 4 marker changes), latency = 3, 6 reserved encodings rejected | `rtl/tb/` (GHDL) |
| Mutation | a sign error planted in the 90° correlation makes the unit test fail | `tests/run.sh` |
| System | same vectors through the real instructions on the NEORV32 v1.13.8.2 (and through the C model), reserved encodings trap and leave the marker alone, 5 search kernels agree: 852 checks, 0 errors | `examples/neorv32/` |

## 8. Prior art and what is new

Weighted (soft) correlation for frame synchronization is not new. Massey derived the optimum
rule in 1972. FPGA CCSDS synchronizers with soft decisions and parallel correlators have been
published, for example in 2025. Hamming-distance marker search with `xor` + `cpop` (Zbb) is
the standard software approach. What Xsatlink adds is an architectural interface: one scalar
RV32 instruction that scores all four QPSK phase hypotheses from 2-bit soft decisions, with
results that are bit-exact against a published model. It needs no vector unit, no DMA and no
custom SoC. We did not find this specific interface in the literature, but our search was not
exhaustive.

## 9. Out of scope in 0.1.0

The scope study also listed `xsat.hunt`, `xsat.prbs.w` / `xsat.prbs.next` (CCSDS randomizer,
PN8 and the PN17 sequence of 131.0-B-5) and `xsat.crc16.w`. They have known precedents and are
not needed to show the contribution of the scoring instructions, so they are not implemented.
Markers longer than 32 bits (for example the 64-bit ASM of some CCSDS codes) can be scored as
two windows with two `setm` values.
