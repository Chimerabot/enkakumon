#!/bin/bash
# tools/exp_latency.sh [SECONDS] - idle then loaded CPU phases; writes logs/latency/<start>/report.md.
set -u
. "$(dirname "$0")/lib.sh"

S=${1:-600}
systemctl is-active --quiet enkakumon || die "enkakumon.service is not running"
OUT=$LOGS/latency/$(stamp)
mkdir -p "$OUT" || die "cannot create $OUT"
CPUS=$(nproc)
LOAD_PIDS=""
trap '[ -n "$LOAD_PIDS" ] && kill $LOAD_PIDS 2>/dev/null' EXIT

say "phase idle: $S s"
I0=$(now_ms); sleep "$S"; I1=$(now_ms)
say "phase loaded: $S s, $CPUS busy loop(s)"
for _ in $(seq "$CPUS"); do ( while :; do :; done ) & LOAD_PIDS="$LOAD_PIDS $!"; done
sleep 5
B0=$(now_ms); sleep "$S"; B1=$(now_ms)
kill $LOAD_PIDS 2>/dev/null; LOAD_PIDS=""
say "waiting 65 s for the daemon to flush cycles.csv"
sleep 65

window() { head -n 1 "$CYCLES"; cat "$CYCLES.1" "$CYCLES" 2>/dev/null | awk -F, -v a="$1" -v b="$2" '$1 ~ /^[0-9]+$/ && $1 >= a && $1 < b'; }
window "$I0" "$I1" > "$OUT/idle.csv"
window "$B0" "$B1" > "$OUT/loaded.csv"
[ "$(wc -l < "$OUT/idle.csv")" -gt 10 ] || die "no cycles in the idle window: is $CYCLES the running daemon's?"

{ awk -F, 'NR > 1 { print "idle," $4 }' "$OUT/idle.csv"; awk -F, 'NR > 1 { print "loaded," $4 }' "$OUT/loaded.csv"; } |
    awk -F, -f "$ROOT/tools/svgplot.awk" -v mode=cdf -v logx=1 -v title="Event to detection" -v xlabel="µs (log scale)" > "$OUT/cdf-detect.svg"

phase() {
    echo "$PCT_HEADER"
    pct_row "event → detection (µs)" "$1" 4
    pct_row "  of which timer jitter (µs)" "$1" 3
    pct_row "sample → storage (µs)" "$1" 6
    pct_row "whole cycle (µs, budget 100000)" "$1" 5
    echo
    awk -F, 'NR > 1 { n++; m += $2; if ($5 > 100000) o++ } END { printf "Cycles %d, skipped seconds %d, over budget %d.\n", n, m, o + 0 }' "$1"
}
{
    echo "# Latency: idle vs loaded CPU ($(basename "$OUT"))"
    echo
    echo "$S s per phase on \`$(uname -n)\` ($CPUS cores). Loaded = one busy loop per core."
    echo
    echo "## Idle"
    echo
    phase "$OUT/idle.csv"
    echo
    echo "## Loaded"
    echo
    phase "$OUT/loaded.csv"
    echo
    echo "![event to detection](cdf-detect.svg)"
} > "$OUT/report.md"
say "done: $OUT/report.md"
