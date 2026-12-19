# Xsatlink: soft-decision frame sync for RISC-V

Four RISC-V instructions that find the sync marker of a satellite telemetry frame in a stream
of **2-bit soft decisions**. One instruction scores all four QPSK carrier-phase hypotheses at
a stream position. Built for small RV32 cores that receive telemetry over weak links and have
no vector unit.

**ISA:** RV32I or later · **Standard status:** custom · **Opcode:** CUSTOM-0, `funct7 = 0000001` · **License:** Apache-2.0

**DOI:** [10.5281/zenodo.25167807](https://doi.org/10.5281/zenodo.25167807) · **Paper:** [10.5281/zenodo.25400621](https://doi.org/10.5281/zenodo.25400621)

| Mnemonic | funct3 | Operation |
| --- | --- | --- |
| `xsat.qscore rd, rs1, rs2` | 000 | 16 QPSK symbols of soft I/Q decisions → 4 × int8 scores (0°, 90°, 180°, 270°) against the marker |
| `xsat.bscore rd, rs1, rs2` | 001 | 32 BPSK soft bits → weighted correlation with the marker |
| `xsat.setm rd, rs1` | 010 | set the 32-bit marker, return the old one |
| `xsat.getm rd` | 011 | read the marker (reset value 0x1ACFFC1D, the CCSDS ASM) |

Full definition: [`docs/spec.md`](docs/spec.md). Resumo em português: [`docs/LEIAME.md`](docs/LEIAME.md).

## Results

- **Quality.** At the same false-alarm rate (10⁻⁴ per position), 2-bit soft decisions need
  about **0.8 dB less Es/N0** than hard decisions for a 0.8–0.9 detection probability. That
  makes the input format worth having. Massey's optimum is still about 1.2 dB better.
  ([`docs/quality.md`](docs/quality.md))
- **Speed.** Searching 256 positions takes 9,216 cycles and 117.087 µs with the extension (ExtenSilica server, NEORV32 v1.13.8.2, ECP5 LFE5U-45F, five place-and-route seeds).
  - **1.7× faster** in time than the fastest software we know, which has **8 KB of tables** made
    for the CCSDS marker: 16,377 cycles, 200.799 µs.
  - **3.8× faster** than the fastest software without tables, for any marker: 36,624 cycles,
    449.564 µs.

  Cycles include an empty call of 34. Both sides are in [`examples/server/`](examples/server/).
  Earlier versions of this page showed 6.8× (3.0× with Zbb on both sides). That comparison used software that was not the fastest one we know; the erratum is on the [extension page](https://extensilica.com/package/xsatlink).
- **Cost.** Inside the same SoC: **+264 LUT4, +231 flip-flops**, no block RAM, no multiplier.
  Median Fmax is 78.42 MHz against 81.39 MHz without the unit.

In short: soft-decision quality during acquisition, when the link is at its worst, without
tables and in less time than software.

## What is in the package

| Path | Content |
| --- | --- |
| `docs/spec.md` | Encoding, operand format, semantics, marker register, timing, integration, prior art |
| `docs/quality.md` | Monte Carlo study: hard vs 2-bit soft vs unquantized vs Massey, at equal Pfa |
| `docs/benchmarks.md` | Cycle counts on the NEORV32 against four software implementations |
| `docs/synthesis.md` | Area and Fmax on an ECP5: the unit alone and inside the SoC |
| `rtl/xsatlink_core.vhd` | Portable VHDL core (no SoC or vendor dependency) |
| `rtl/neorv32/` | NEORV32 CFU adapter and generated single-file drop-ins (v1.13.8.2+ and `legacy/`) |
| `rtl/tb/` | GHDL unit testbench and generated vectors |
| `sw/xsatlink.h` | C intrinsics (`.insn`, stock GCC/Clang), bit-exact software model, stream helpers |
| `examples/demo.c` | Find a CCSDS frame in a noisy QPSK stream (host or RISC-V) |
| `examples/neorv32/` | Self-test and search benchmark firmware for the NEORV32, plus its raw output |
| `study/` | Detection-quality simulation, results and figure |
| `fpga/ecp5-compare/` | Script and SoC wrapper to reproduce the synthesis numbers |
| `tests/` | Golden model (`xsatlink_ref.py`), vector generator, vectors, test runner |
| `paper/` | Preprint (PDF and LaTeX source), its raw data and the script that draws its figures |
| `opcodes.json`, `opcodes.h` | Machine-readable encodings |

## Run and test

```bash
xsil run .     # builds examples/demo.c against the software model and runs it
xsil test .    # model, generated files, C model, demo, GHDL testbench, mutation check
```

Without the CLI: `sh sim/run.sh` and `sh tests/run.sh`. The test runner reports PASS, FAIL
or SKIPPED for each stage. A PARTIAL PASS means some stage could not run.

## Use it on the NEORV32

1. Copy `rtl/neorv32/neorv32_cpu_alu_cfu.vhd` over `rtl/core/neorv32_cpu_alu_cfu.vhd` in your
   NEORV32 tree. For versions before v1.13.8.2, use `rtl/neorv32/legacy/neorv32_cpu_alu_cfu.vhd`.
2. Set `RISCV_ISA_Xcfu => true` on the processor.
3. Include `sw/xsatlink.h`, pack your demodulator's soft decisions (hard bit + reliability bit
   per component) and call `xsat_qscore()`. `examples/demo.c` shows a complete search loop.

Reserved encodings raise the illegal-instruction exception only after the NEORV32 CFU timeout,
not at decode. See `docs/spec.md`, 6.1.

## Status

| Target | Status |
| --- | --- |
| Portable VHDL core | working, verified in GHDL (unit testbench, mutation check) |
| NEORV32 RTL (v1.13.8.2) | working, verified in GHDL (unit and full system with firmware) |
| NEORV32 RTL (legacy, < v1.13.8.2) | generated from the same sources; elaborates in the full v1.13.7.6 processor (GHDL), not simulated with firmware |
| C intrinsics + software model | working |
| FPGA board | not tested on hardware |
| binutils / LLVM mnemonics | planned (`.insn` works today) |

Out of scope in 0.1.0: `xsat.hunt`, the CCSDS randomizer (`xsat.prbs.*`) and `xsat.crc16.w`
from the scope study. See `docs/spec.md`, section 9.
