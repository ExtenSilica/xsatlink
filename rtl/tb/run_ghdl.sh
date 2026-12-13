#!/bin/sh
# Unit test of the NEORV32 drop-in (adapter + core) against the golden vectors.
# Usage: sh rtl/tb/run_ghdl.sh            (needs GHDL)
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
cd "$W"
ghdl -a --std=08 "$HERE/../neorv32/neorv32_cpu_alu_cfu.vhd"
ghdl -a --std=08 "$HERE/xsatlink_vectors_pkg.vhd"
ghdl -a --std=08 "$HERE/xsatlink_cfu_tb.vhd"
ghdl -e --std=08 xsatlink_cfu_tb
ghdl -r --std=08 xsatlink_cfu_tb --assert-level=error 2>&1 | grep -E "XSATLINK TB|error|failure" || true
ghdl -r --std=08 xsatlink_cfu_tb --assert-level=error > /dev/null 2>&1
