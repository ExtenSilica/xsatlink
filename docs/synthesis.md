> Medições históricas do SoC anterior; os números atuais estão no README e na página da extensão.
>
> Historical measurements of the previous SoC; the current numbers are in the README and on the extension page.

# Synthesis: cost on a Lattice ECP5

No FPGA board was used. These are synthesis and place-and-route results from the open flow
(GHDL → Verilog, Yosys `synth_ecp5`, nextpnr-ecp5) for an LFE5U-45F, CABGA381, speed grade 6,
with a 100 MHz target and three placement seeds. `fpga/ecp5-compare/compare.sh` reproduces
them. The raw table is `fpga/ecp5-compare/results.txt`.

## The unit alone

`rtl/xsatlink_core.vhd` synthesized out of context:

| LUT4 | PFUMX | L6MUX21 | CCU2C | Flip-flops | Fmax (seeds 1 / 2 / 3) |
| ---: | ---: | ---: | ---: | ---: | --- |
| 445 | 56 | 8 | 16 | 197 | 87.7 / 89.1 / 90.8 MHz |

The flip-flops are the 64-bit operand latch, the 32-bit marker, 2 × 32 bits of pipeline
register, the 32-bit result and control. The two 32-term sums are balanced trees of narrow
unsigned adders, split by a pipeline register after the second level. That register is why
the latency is 3 cycles. Timing drove two redesigns. A first version summed each score through
one long chain of signed adders and lowered the SoC to 63–64 MHz (4,688 LUT4). The balanced
tree without the register cut the area (4,343 LUT4 in the SoC; 688 LUT4 alone) but was still
deep after synthesis: 60.5–65.4 MHz on its own and 61–65 MHz in the SoC.

## Inside the NEORV32 SoC (v1.13.8.2)

The SoC is the same in every variant: RV32IMC, fast multiplier and barrel shifter, 16 KB
IMEM, 8 KB DMEM, two UARTs, 16 GPIO, SPI, CLINT, WDT and the bootloader
(`fpga/ecp5-compare/soc_wrapper.vhd.in`).

| Variant | LUT4 | CCU2C | Flip-flops | EBR | DSP | Fmax, seeds 1 / 2 / 3 |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| base (no CFU, no Zbb) | 3,782 | 414 | 1,853 | 14 | 4 | 82.7 / 82.0 / 81.1 MHz |
| + Zbb (`RISCV_ISA_Zbb`) | 4,176 | 490 | 1,956 | 14 | 4 | 16.4 / 16.1 / 16.1 MHz |
| + NEORV32's example CFU (control) | 4,215 | 510 | 2,145 | 14 | 4 | 70.0 / 79.4 / 78.2 MHz |
| **+ Xsatlink** | **4,128** | **430** | **2,084** | 14 | 4 | **81.4 / 81.4 / 78.5 MHz** |

- **Cost of Xsatlink:** +346 LUT4, +16 CCU2C, +231 flip-flops, no block RAM and no DSP. The
  SoC uses 12.6 % of the device's logic cells (5,518 of 43,848 TRELLIS_COMB after packing),
  against 11.7 % for the base.
- **Timing:** in none of the three seeds does the critical path pass through Xsatlink. It runs
  through the multiplier (seeds 2 and 3, as in the base SoC) or from the CPU front end to the
  IMEM (seed 1). Fmax is 1–3 % below the base SoC with the same seed (−1.5 %, −0.7 %, −3.2 %). NEORV32's
  own example CFU, used as a control, costs more, both in area and in Fmax.
- **Zbb:** the fastest software baseline in [`benchmarks.md`](benchmarks.md) needs Zbb's
  single-cycle `cpop`. With `CPU_FAST_SHIFT_EN = true` in this flow, the NEORV32 bit-manipulation
  unit becomes the critical path in all three seeds and limits the SoC to about 16 MHz. This is
  a property of this NEORV32 version and this toolchain (the population count is synthesized
  as a long chain), not of Zbb as such. A different `cpop` implementation, or the iterative
  mode, would avoid it. The iterative mode makes `cpop` multi-cycle, though, and the software
  baseline was measured with the fast version. So the cycle counts of the Zbb baseline are the
  best case, measured with a configuration that cost a lot of frequency in our synthesis.

## What these numbers do not show

- Results from one device family, one toolchain version and three seeds. A different
  placement or vendor tool can move Fmax by several percent either way.
- No board measurement. The unit is verified in simulation (unit testbench and the full
  NEORV32 running firmware), not in silicon.
