#!/bin/bash
# tools/soak.sh [HOURS] - samples both services every 5 s into logs/soak/<start>/; run with nohup.
set -u
. "$(dirname "$0")/lib.sh"

HOURS=${1:-48}
OUT=$LOGS/soak/$(stamp)
mkdir -p "$OUT" || die "cannot create $OUT"
CSV=$OUT/resources.csv
END=$(( $(date +%s) + HOURS * 3600 ))
echo "unix,elapsed_s,daemon_rss_kb,daemon_cpu_pct,ui_rss_kb,ui_cpu_pct,heartbeat_age_ms" > "$CSV"
event() { echo "$(date '+%Y-%m-%d %H:%M:%S') $*" >> "$OUT/events.log"; }
finish() { event "soak ended"; "$ROOT/tools/soak-report.sh" "$OUT"; exit 0; }
trap finish INT TERM

START=$(date +%s)
event "soak started"
dpid=""; upid=""; d0=""; u0=""; t0=$(now_ms); stale=0
pct() { [ -n "$1" ] && [ -n "$2" ] && awk -v a="$1" -v b="$2" -v hz="$HZ" -v ms="$3" 'BEGIN { printf "%.2f", (b - a) / hz * 100000 / ms }'; }
while [ "$(date +%s)" -lt "$END" ]; do
    sleep 5 & wait $!
    t1=$(now_ms); span=$(( t1 - t0 )); t0=$t1
    d=$(unit_pid enkakumon); u=$(unit_pid enkakumon-ui)
    [ "$d" != "$dpid" ] && { [ -n "$dpid" ] && event "daemon restarted (pid $dpid -> ${d:-none})"; dpid=$d; d0=""; }
    [ "$u" != "$upid" ] && { [ -n "$upid" ] && event "ui restarted (pid $upid -> ${u:-none})"; upid=$u; u0=""; }
    dt=""; ut=""; [ -n "$d" ] && dt=$(cpu_ticks "$d"); [ -n "$u" ] && ut=$(cpu_ticks "$u")
    age=$(( t1 - $(date -r "$HB" +%s%3N 2>/dev/null || echo 0) ))
    if [ "$age" -gt 5000 ] && [ $stale = 0 ]; then event "heartbeat stale (${age} ms)"; stale=1; fi
    [ "$age" -le 5000 ] && stale=0
    echo "$(( t1 / 1000 )),$(( t1 / 1000 - START )),$( [ -n "$d" ] && rss_kb "$d"),$(pct "$d0" "$dt" $span),$( [ -n "$u" ] && rss_kb "$u"),$(pct "$u0" "$ut" $span),$age" >> "$CSV"
    d0=$dt; u0=$ut
done
finish
