# Xsatlink self-test and benchmark for the NEORV32 (>= v1.13.8.2; for older versions use
# rtl/neorv32/legacy/neorv32_cpu_alu_cfu.vhd).
#
#   1. Copy ../../rtl/neorv32/neorv32_cpu_alu_cfu.vhd over $(NEORV32_HOME)/rtl/core/neorv32_cpu_alu_cfu.vhd
#   2. Enable the CFU in your processor instance: RISCV_ISA_Xcfu => true
#   3. make NEORV32_HOME=/path/to/neorv32 clean_all exe                    (bootloader upload)
#      make NEORV32_HOME=/path/to/neorv32 SIM=1 clean_all install sim      (GHDL)
#   Other toolchain prefix: RISCV_PREFIX=riscv64-unknown-elf-   picolibc-based toolchain: PICOLIBC=1
#   (with picolibc, also comment out the two errno lines near the top of
#    $(NEORV32_HOME)/sw/lib/source/neorv32_newlib.c; they clash with picolibc's errno)
#
# The zbb and hard kernels use Zbb cpop; the default MARCH enables Zbb for the whole file,
# so the RV32I-style kernels may also use Zbb instructions (only helps the baselines).

MARCH = rv32imc_zicsr_zifencei_zbb
EFFORT = -O2
USER_FLAGS += -Wl,--defsym,__neorv32_rom_size=32k
USER_FLAGS += -Wl,--defsym,__neorv32_ram_size=8k
ifdef SIM
USER_FLAGS += -DSIM
endif
# toolchains whose C library is picolibc (e.g. Debian/Ubuntu gcc-riscv64-unknown-elf): PICOLIBC=1
ifdef PICOLIBC
USER_FLAGS += --specs=picolibc.specs
endif

NEORV32_HOME ?= ../../../neorv32
include $(NEORV32_HOME)/sw/common/common.mk
