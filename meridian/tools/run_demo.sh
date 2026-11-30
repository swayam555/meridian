#!/usr/bin/env bash
# meridian/tools/run_demo.sh [--quick] [--sizes reduced] [--threads N] [--with-fuzz-long]
# The DEMO.md showcase: nine acts (act 9 in two parts), the throughput benches and the correctness counts, every number written under
# meridian/results/. Budget (full run): 15 minutes wall and 3 GB peak RSS, both measured with /usr/bin/time -v and
# enforced. Needs a release build (./build.sh release). Everything binds 127.0.0.1 only; no process outlives the run.
#   --quick           about a one-minute smoke run (sizes are NOT the headline sizes; writes to build/release instead)
#   --sizes reduced   about 60% sizes, the documented fallback if the time budget is missed
#   --with-fuzz-long  rerun the long fuzz runs (journal_segment alone takes over an hour) instead of reading
#                     results/fuzz_long.csv
set -euo pipefail
MER=$(cd "$(dirname "$0")/.." && pwd)
ROOT=$(dirname "$MER")
BUILD=$ROOT/build/release
cd "$ROOT"
QUICK=0; REDUCED=0; THREADS=12; FUZZ_LONG=0; ARGS=("$@")
while [[ $# -gt 0 ]]; do
  case $1 in
    --quick) QUICK=1 ;;
    --sizes) [[ ${2:-} == reduced ]] || { echo "only --sizes reduced" >&2; exit 2; }; REDUCED=1; shift ;;
    --threads) THREADS=$2; shift ;;
    --with-fuzz-long) FUZZ_LONG=1 ;;
    *) echo "usage: run_demo.sh [--quick] [--sizes reduced] [--threads N] [--with-fuzz-long]" >&2; exit 2 ;;
  esac
  shift
done
DEMO=$BUILD/meridian/apps/mer_demo
LIBS=$BUILD/meridian/libs
[[ -x $DEMO ]] || { echo "error: build first with ./build.sh release" >&2; exit 2; }

# Re-exec under /usr/bin/time -v and check the budget. "Maximum resident set size" is the largest single process;
# the script never runs two heavy steps at once.
if [[ -z ${MER_DEMO_TIMED:-} ]]; then
  [[ -x /usr/bin/time ]] || { echo "error: /usr/bin/time is required to measure the budget" >&2; exit 2; }
  T=$BUILD/demo_time.txt
  rc=0
  MER_DEMO_TIMED=1 /usr/bin/time -v -o "$T" "$0" "${ARGS[@]+"${ARGS[@]}"}" || rc=$?
  rss=$(awk -F': ' '/Maximum resident set size/ {print $2}' "$T")
  wall=$(awk -F': ' '/Elapsed \(wall clock\)/ {print $2}' "$T")
  secs=$(echo "$wall" | awk -F: '{s = 0; for (i = 1; i <= NF; ++i) s = s * 60 + $i; printf "%d", s}')
  echo
  echo "budget: wall ${secs} s (limit 900), peak RSS $((rss / 1024)) MiB (limit 3072)"
  if [[ $QUICK -eq 0 ]]; then
    echo "wall_s,peak_rss_mib,limit_wall_s,limit_rss_mib,sizes,exit" >"$MER/results/budget.csv"
    echo "$secs,$((rss / 1024)),900,3072,$([[ $REDUCED -eq 1 ]] && echo reduced || echo full),$rc" >>"$MER/results/budget.csv"
  fi
  if [[ $secs -gt 900 ]]; then echo "BUDGET MISSED: time. Rerun with --sizes reduced and say so." >&2; exit 1; fi
  if [[ $rss -gt $((3 * 1024 * 1024)) ]]; then echo "BUDGET MISSED: memory" >&2; exit 1; fi
  exit "$rc"
fi

if [[ $QUICK -eq 1 ]]; then OUT=build/release/demo_quick; else OUT=meridian/results; fi
LOG=$OUT/logs
mkdir -p "$LOG"
SIZE=()
[[ $QUICK -eq 1 ]] && SIZE+=(--quick)
[[ $REDUCED -eq 1 ]] && SIZE+=(--reduced)
FAILED=()

step() {  # name, command...
  local name=$1; shift
  local t0=$SECONDS
  if "$@" >"$LOG/$name.txt" 2>&1; then
    cat "$LOG/$name.txt"; echo "--- $name ok, $((SECONDS - t0)) s"
  else
    cat "$LOG/$name.txt"; echo "--- $name FAILED, $((SECONDS - t0)) s"; FAILED+=("$name")
  fi
}
act() { step "$1" "$DEMO" "$1" --threads "$THREADS" --out "$OUT" "${SIZE[@]+"${SIZE[@]}"}"; }

for a in price book wire gateway sim mm exec alpha risk; do act "$a"; done

# H2: throughput, median of 3 runs of the engine and feed benches.
h2() {
  local d=$BUILD/demo_h2 runs=3
  [[ $QUICK -eq 1 ]] && runs=1
  rm -rf "$d"; mkdir -p "$d"
  for ((i = 1; i <= runs; ++i)); do
    "$LIBS/exchange/mer_bench_engine" ${SIZE[0]:+--quick} --out "$d/engine$i.csv" >/dev/null
    "$LIBS/feed/mer_bench_feed" ${SIZE[0]:+--quick} --out "$d/feed$i.csv" >/dev/null
  done
  echo "row,median_ns_per_op,mops,runs,machine" >"$OUT/h2_throughput.csv"
  local machine
  machine="$(sed -n 's/^model name[^:]*: //p' /proc/cpuinfo | head -1 | tr ',' ' '); $(nproc) hardware threads; $(date +%F)"
  for row in engine_mix_1sym engine_mix_8sym engine_deep_1e6 itch_decode_mix itch_encode_mix l3_apply; do
    cat "$d"/*.csv | awk -F, -v r="$row" '$1 == r {print $2}' | sort -g |
      awk -v r="$row" -v n="$runs" -v m="$machine" '{a[NR] = $1} END {med = a[int((NR + 1) / 2)]; printf "%s,%.3f,%.2f,%d,%s\n", r, med, 1000 / med, n, m}' >>"$OUT/h2_throughput.csv"
  done
  column -t -s, "$OUT/h2_throughput.csv" | cut -c1-80
}
step h2_throughput h2

# H5 companion: the gateway bench (its ping row runs with the journal off; act 4 has the journal-on ping).
step h5_ping "$LIBS/gateway/mer_bench_gateway" ${SIZE[0]:+--quick} --out "$BUILD/demo_gateway_bench.csv"
if [[ $QUICK -eq 0 ]]; then
  { echo "row,p50_ns,p90_ns,p99_ns"; awk -F, 'NR > 1 {print $1 "," $2 "," $3 "," $4}' "$BUILD/demo_gateway_bench.csv"; } >"$OUT/h5_gateway_bench.csv"
fi

# H3: correctness by volume. Counts are summed from what the tests and fuzzers print.
h3() {
  local d=$BUILD/demo_h3 csv=$OUT/h3_correctness_counts.csv
  mkdir -p "$d"
  echo "source,kind,count,failures" >"$csv"
  local t n
  for t in diff_random_slow diff_full_slow; do
    if [[ $QUICK -eq 1 ]]; then continue; fi
    (cd "$d" && "$LIBS/exchange/mer_exchange_$t" >"$t.log" 2>&1) || { echo "$t FAILED"; return 1; }
    n=$(sed -n 's/.*commands=\([0-9]*\).*/\1/p' "$d/$t.log" | head -1)
    echo "$t,engine_commands_vs_reference,$n,0" >>"$csv"
  done
  n=$(sed -n 's/^DIFF-COUNT \([0-9]*\).*/\1/p' "$LOG/book.txt" | head -1)
  [[ -n $n ]] && echo "demo_act2,engine_commands_vs_reference,$n,0" >>"$csv"
  (cd "$d" && "$LIBS/numerics/mer_numerics_qp_random" -s >qp.log 2>&1) || { echo "qp_random FAILED"; return 1; }
  n=$(sed -n 's/.*solved \([0-9]*\)\/200.*/\1/p' "$d/qp.log" | head -1)
  echo "qp_random,qps_cross_checked,${n:-0},0" >>"$csv"
  # the short fuzz runs with the ctest iteration counts (also part of release --test)
  for t in codec:exchange:50000 itch:feed:100000 mold:feed:50000 parser:gateway:200000 session:gateway:50000 segment:journal:20000; do
    local name lib iters
    IFS=: read -r name lib iters <<<"$t"
    (cd "$d" && "$LIBS/$lib/mer_fuzz_$name" --iters "$iters" --seed 1 >"short_$name.log" 2>&1) || { echo "fuzz $name FAILED"; return 1; }
    echo "fuzz_${name}_short,fuzz_executions,$(sed -n 's/.*execs=\([0-9]*\).*/\1/p' "$d/short_$name.log"),0" >>"$csv"
  done
  if [[ $FUZZ_LONG -eq 1 ]]; then
    echo "target,iters,seed,accepted,exit" >"$OUT/fuzz_long.csv"
    for t in codec:exchange itch:feed mold:feed parser:gateway session:gateway segment:journal; do
      local name=${t%:*} lib=${t#*:} rc=0
      (cd "$d" && "$LIBS/$lib/mer_fuzz_$name" --iters 10000000 --seed 1 >"fuzz_$name.log" 2>&1) || rc=$?
      echo "$name,10000000,1,$(sed -n 's/.*accepted=\([0-9]*\).*/\1/p' "$d/fuzz_$name.log"),$rc" >>"$OUT/fuzz_long.csv"
    done
  fi
  if [[ -f $MER/results/fuzz_long.csv ]]; then
    awk -F, 'NR > 1 {print "fuzz_" $1 "_long,fuzz_executions," $2 "," ($5 == 0 ? 0 : 1)}' "$MER/results/fuzz_long.csv" >>"$csv"
  fi
  column -t -s, "$csv"
  awk -F, 'NR > 1 {c[$2] += $3; f += $4} END {for (k in c) printf "total %s: %.0f\n", k, c[k]; print "failures: " f + 0}' "$csv"
}
step h3_correctness h3

# H4: add the I-10 crash-recovery scenario (5 SIGKILLs, 7 truncations) to the act 4 checks.
h4() {
  local d=$BUILD/demo_h4
  mkdir -p "$d"
  (cd "$d" && "$BUILD/meridian/tests/integration/mer_integration_crash_recovery" >i10.log 2>&1) || { cat "$d/i10.log"; return 1; }
  local n
  n=$(sed -n 's/^I-10: .* \([0-9]*\) checkpoint hashes verified/\1/p' "$d/i10.log")
  echo "I-10: 5 SIGKILLs and 7 truncations passed, $n checkpoint hashes verified"
  echo "i10_5_sigkills_7_truncations_checkpoints_verified,$n,identical" >>"$OUT/h4_replay.csv"
}
step h4_recovery h4

# Act 9b / H9 (pricing-III) runs last; if its binary step fails it is reported and the other results stand.
act american

echo
echo "=================== headline lines (full text in $OUT/logs) ==================="
show() { echo "[$1]"; shift; grep -h -E "$1" "$LOG/$2.txt" 2>/dev/null | sed 's/^/   /' || echo "   (not available)"; }
show H1 "N=500 against|^  (256|500) " price
show H2 "engine_mix_1sym|engine_deep|itch_decode" h2_throughput
show H3 "^total|^failures" h3_correctness
show H4 "kill -9|live engine hash|I-10" gateway
grep -h "^I-10" "$LOG/h4_recovery.txt" 2>/dev/null | sed 's/^/   /' || true
show H5 "^single-order|^  p50|^flood" gateway
show H6 "^delta =|^OUTCOME" exec
show H7 "^  (symmetric|as|glft) .*sd\(q\) .*below|per-seed average" mm
show H8 "planted pair|3x3x3|purged CV|shuffled|12-config|pure-noise" alpha
show H9 "^American|^LSM|^Bermudan|^rough" american
show H10 "^  (normal|hist|evt) " risk
if [[ ${#FAILED[@]} -gt 0 ]]; then echo "FAILED steps: ${FAILED[*]}"; exit 1; fi
echo "all steps ok; CSVs in $OUT"
