#!/usr/bin/env bash
# meridian/tools/bench_all.sh [--runs N] [--quick] [--no-compare]
# Runs every Meridian bench N times (default 3) from a release build, takes the per-row median of p50, compares it with
# the checked-in baselines (fails above 1.5x, 2.0x for rows marked @noisy) and writes results/bench_targets.csv with
# the [S] targets of ARCHITECTURE section 8 marked met or missed. Build first:  ./build.sh release
# Run it on an otherwise idle machine, under the build lock if other builds may be running.
set -euo pipefail
MER=$(cd "$(dirname "$0")/.." && pwd)
ROOT=$(dirname "$MER")
BUILD=$ROOT/build/release
LIBS=$BUILD/meridian/libs
RUNS=3; QUICK=""; COMPARE=1
while [[ $# -gt 0 ]]; do
  case $1 in
    --runs) RUNS=$2; shift ;;
    --quick) QUICK=--quick ;;
    --no-compare) COMPARE=0 ;;
    *) echo "usage: bench_all.sh [--runs N] [--quick] [--no-compare]" >&2; exit 2 ;;
  esac
  shift
done
[[ -x $LIBS/exchange/mer_bench_engine ]] || { echo "no release build: run ./build.sh release first" >&2; exit 2; }
OUT=$BUILD/bench_all
rm -rf "$OUT"; mkdir -p "$OUT"

# lib:binary:output file (relative to the run directory). The benches that take no --out write bench/<lib>.csv.
BENCHES="core:mer_bench_core numerics:mer_bench_numerics pricing:mer_bench_pricing journal:mer_bench_journal
exchange:mer_bench_engine risk:mer_bench_risk feed:mer_bench_feed gateway:mer_bench_gateway flow:mer_bench_flow
backtest:mer_bench_backtest eval:mer_bench_eval ml:mer_bench_ml alpha:mer_bench_alpha portfolio:mer_bench_portfolio"

for ((run = 1; run <= RUNS; ++run)); do
  D=$OUT/run$run; mkdir -p "$D/bench"
  for entry in $BENCHES; do
    lib=${entry%%:*}; bin=${entry#*:}
    case $lib in
      eval|ml|numerics|portfolio|risk) (cd "$D" && "$LIBS/$lib/$bin" $QUICK >"$lib.log" 2>&1 && cp "bench/$lib.csv" "$lib.csv") ;;
      pricing) (cd "$D" && "$LIBS/$lib/$bin" >"$lib.log" 2>&1 && cp mer_bench_pricing.csv "$lib.csv") ;;
      *) (cd "$D" && "$LIBS/$lib/$bin" $QUICK --out "$lib.csv" >"$lib.log" 2>&1) ;;
    esac || { echo "bench $lib FAILED, see build/release/bench_all/run$run/$lib.log" >&2; exit 1; }
  done
  (cd "$D" && "$BUILD/meridian/apps/mer_bench_apps" $QUICK --out apps.csv >apps.log 2>&1)
  echo "bench run $run/$RUNS done"
done

# Median over runs of one column, keyed by name. Writes <lib>.median.csv with the header of run 1.
median() {  # $1 = lib, $2 = value column
  awk -F, -v col="$2" '
    FNR == 1 { if (NR == 1) { header = $0; n = split($0, h, ","); for (i = 1; i <= n; ++i) if (h[i] == col) c = i }; next }
    { if (!($1 in cnt)) order[++rows] = $1; v[$1, ++cnt[$1]] = $c; line[$1] = $0 }
    END { print header
      for (r = 1; r <= rows; ++r) { k = order[r]; m = cnt[k]
        for (i = 1; i <= m; ++i) a[i] = v[k, i] + 0
        for (i = 2; i <= m; ++i) { x = a[i]; for (j = i - 1; j >= 1 && a[j] > x; --j) a[j + 1] = a[j]; a[j + 1] = x }
        med = (m % 2) ? a[(m + 1) / 2] : (a[m / 2] + a[m / 2 + 1]) / 2
        nf = split(line[k], f, ","); f[c] = med; out = f[1]; for (i = 2; i <= nf; ++i) out = out "," f[i]
        print out } }' "$OUT"/run*/"$1".csv >"$OUT/$1.median.csv"
}

status=0
for lib in core numerics journal exchange risk feed gateway flow backtest eval ml alpha portfolio apps; do
  median "$lib" ns_p50
  if [[ $lib == apps ]]; then base=$MER/apps/bench_mm_exec_baseline.csv; else base=$MER/libs/$lib/bench/baseline.csv; fi
  [[ $COMPARE -eq 1 ]] || continue
  echo "== $lib"
  # rows marked @noisy are compared at 2.0x (TESTPLAN 9.3); mer_benchcmp gates the rest at 1.5x
  grep -v '@noisy' "$base" >"$OUT/$lib.base.csv"
  grep -v '@noisy' "$OUT/$lib.median.csv" >"$OUT/$lib.cur.csv"
  "$LIBS/core/mer_benchcmp" "$OUT/$lib.base.csv" "$OUT/$lib.cur.csv" || status=1
  awk -F, 'NR == FNR { if ($1 ~ /@noisy/) b[$1] = $2; next }
           ($1 in b) { r = $2 / b[$1]; printf "%-8s %-28s p50=%.1f baseline=%.1f ratio=%.3f (noisy, limit 2.0)\n",
                       (r > 2.0 ? "REGRESS" : "OK"), $1, $2, b[$1], r; if (r > 2.0) bad = 1 }
           END { exit bad }' "$base" "$OUT/$lib.median.csv" || status=1
done
median pricing value
if [[ $COMPARE -eq 1 ]]; then
  echo "== pricing (microseconds per call)"
  awk -F, 'NR == FNR { if (FNR > 1) b[$1] = $3; next }
           FNR > 1 && $2 == "us" && ($1 in b) { r = $3 / b[$1]; printf "%-8s %-28s us=%.2f baseline=%.2f ratio=%.3f\n",
                       (r > 1.5 ? "REGRESS" : "OK"), $1, $3, b[$1], r; if (r > 1.5) bad = 1 }
           END { exit bad }' "$MER/libs/pricing/bench/baseline.csv" "$OUT/pricing.median.csv" || status=1
fi

# [S] targets (ARCHITECTURE section 8): recorded, never gating.
TARGETS=$MER/results/bench_targets.csv
MACHINE="$(sed -n 's/^model name[^:]*: //p' /proc/cpuinfo | head -1 | tr ',' ' '); $(nproc) hardware threads; $(date +%F)"
mkdir -p "$MER/results"
echo "name,median_ns,target,limit_ns,verdict,runs,machine" >"$TARGETS"
target() {  # lib row limit_ns text [scale to ns, value column]
  local col=${6:-2} scale=${5:-1}
  awk -F, -v k="$2" -v lim="$3" -v txt="$4" -v sc="$scale" -v c="$col" -v runs="$RUNS" -v m="$MACHINE" \
    '$1 == k || $1 == k "@noisy" { ns = $c * sc; printf "%s,%.3f,%s,%s,%s,%s,%s\n", k, ns, txt, lim, (ns <= lim ? "met" : "missed"), runs, m }' \
    "$OUT/$1.median.csv" >>"$TARGETS"
}
target exchange engine_mix_1sym 250 ">= 4 Mops/s"
target exchange engine_mix_8sym 250 ">= 4 Mops/s"
target exchange engine_deep_1e6 250 ">= 4 Mops/s"
target feed itch_decode_mix 20 ">= 50 M msg/s"
target core spsc_hop_b64 200 "p50 <= 200 ns"
target gateway loopback_rtt 50000 "p50 <= 50 us"
target pricing cos_heston_n256_1strike 50000 "<= 50 us" 1000 3
target ml gbt_predict_200x4 5000 "<= 5 us/row"
target ml gbt_hist_1e5x20 20000000 "<= 20 ms"
target alpha kalman_step 50 "<= 50 ns"
target alpha adf_1000 1000000 "<= 1 ms"
echo; echo "[S] targets (never gating):"; cut -d, -f1-5 "$TARGETS" | column -t -s,

# Soft checks that failed in the last release test run (TESTPLAN 2.2).
if [[ -f $BUILD/soft_checks.csv ]]; then
  echo; echo "soft checks that failed in the last test run (name, count):"
  awk -F, '$NF == 0 { n[$1]++ } END { for (k in n) print "  " k, n[k] }' "$BUILD/soft_checks.csv" | sort
fi
if [[ $status -ne 0 ]]; then echo "bench comparison: REGRESSION" ; else echo "bench comparison: OK"; fi
exit $status
