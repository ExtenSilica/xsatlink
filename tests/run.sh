#!/bin/sh
# tests/run.sh - entry point for `xsil test`.
#
# Stages:
#   1. golden model self-checks                        (python3)
#   2. vectors and drop-ins reproducible from sources  (python3)
#   3. C model test suite                              (host C compiler)
#   4. demo output vs tests/expected.txt               (host C compiler)
#   5. RTL unit testbench                              (ghdl)
#   6. mutation check: a planted RTL bug must fail 5   (ghdl)
#
# Each stage reports PASS, FAIL or SKIPPED (tool missing). Final result:
#   RESULT: PASS          every stage ran and passed               -> exit 0
#   RESULT: PARTIAL PASS  nothing failed, but some stage skipped   -> exit 0
#                         (exit 2 instead if XSAT_STRICT=1)
#   RESULT: FAIL          at least one stage failed                -> exit 1
# A PARTIAL PASS is not a full validation: the skipped stages did not run.
set -u
cd "$(dirname "$0")/.."
CC="${CC:-cc}"
STRICT="${XSAT_STRICT:-0}"
mkdir -p sim/bin
passed=""; failed=""; skipped=""
result() {
  case "$1" in PASS) passed="$passed|$2" ;; FAIL) failed="$failed|$2" ;; SKIPPED) skipped="$skipped|$2" ;; esac
  if [ $# -ge 3 ]; then printf -- "-- %s: %s (%s)\n\n" "$2" "$1" "$3"; else printf -- "-- %s: %s\n\n" "$2" "$1"; fi
}
have() { command -v "$1" >/dev/null 2>&1; }

printf "== [1/6] golden model (tests/xsatlink_ref.py)\n"
if have python3; then
  if python3 tests/xsatlink_ref.py; then result PASS "golden model"; else result FAIL "golden model"; fi
else result SKIPPED "golden model" "python3 not found"; fi

printf "== [2/6] generated files match their sources\n"
if have python3; then
  tmp="$(mktemp -d)"; cp -r tests rtl sw "$tmp/"
  ok=1
  (cd "$tmp/tests" && python3 gen_vectors.py > /dev/null) || ok=0
  for f in tests/vectors.json rtl/tb/xsatlink_vectors_pkg.vhd sw/xsatlink_vectors.h; do
    cmp -s "$f" "$tmp/$f" || { printf "OUT OF DATE: %s (run python3 tests/gen_vectors.py)\n" "$f"; ok=0; }
  done
  python3 rtl/gen_dropin.py --check || ok=0
  rm -rf "$tmp"
  if [ $ok = 1 ]; then result PASS "generated files"; else result FAIL "generated files"; fi
else result SKIPPED "generated files" "python3 not found"; fi

printf "== [3/6] C model (sw/test_host.c)\n"
if have "$CC"; then
  if "$CC" -O2 -Wall -Wextra -DXSAT_SOFT -o sim/bin/test_host sw/test_host.c && sim/bin/test_host; then
    result PASS "C model"; else result FAIL "C model"; fi
  printf "== [4/6] demo output (sim/run.sh vs tests/expected.txt)\n"
  actual="$(sh sim/run.sh 2>/dev/null || true)"; expected="$(cat tests/expected.txt)"
  if [ "$actual" = "$expected" ]; then printf "demo output matches tests/expected.txt\n"; result PASS "demo output"
  else printf -- "--- expected ---\n%s\n--- actual ---\n%s\n" "$expected" "$actual"; result FAIL "demo output"; fi
else
  result SKIPPED "C model" "C compiler '$CC' not found"
  printf "== [4/6] demo output\n"; result SKIPPED "demo output" "C compiler '$CC' not found"
fi

printf "== [5/6] RTL unit testbench (rtl/tb, GHDL)\n"
if have "${GHDL:-ghdl}"; then
  out="$(sh rtl/tb/run_ghdl.sh 2>&1)"; rc=$?
  printf "%s\n" "$out" | grep -E "XSATLINK TB|error" || true
  if [ $rc = 0 ] && printf "%s\n" "$out" | grep -q "XSATLINK TB PASS"; then result PASS "RTL testbench"; else result FAIL "RTL testbench"; fi
  printf "== [6/6] mutation check (planted bug in the 90-degree correlation)\n"
  mut="$(mktemp -d)"; cp -r rtl "$mut/"
  sed -i 's/code(not (dI xor mQ), rI)/code(dI xor mQ, rI)/' "$mut/rtl/xsatlink_core.vhd"
  if python3 "$mut/rtl/gen_dropin.py" > /dev/null 2>&1 && ! sh "$mut/rtl/tb/run_ghdl.sh" > /dev/null 2>&1; then
    printf "planted bug detected by the testbench\n"; result PASS "mutation check"
  else result FAIL "mutation check" "the testbench did not catch a planted bug"; fi
  rm -rf "$mut"
else
  result SKIPPED "RTL testbench" "ghdl not found; the VHDL implementation was NOT tested"
  printf "== [6/6] mutation check\n"; result SKIPPED "mutation check" "ghdl not found"
fi

list() { printf "%s" "$1" | sed 's/^|//; s/|/, /g'; }
printf "== Summary\nPASS:    %s\nFAIL:    %s\nSKIPPED: %s\n" "$(list "$passed")" "$(list "$failed")" "$(list "$skipped")"
if [ -n "$failed" ]; then printf "RESULT: FAIL\n"; exit 1; fi
if [ -n "$skipped" ]; then
  printf "RESULT: PARTIAL PASS (skipped stages did not run; install the missing tools for a full validation)\n"
  [ "$STRICT" = "1" ] && exit 2; exit 0
fi
printf "RESULT: PASS\n"; exit 0
