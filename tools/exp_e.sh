#!/bin/bash
# tools/exp_e.sh [ROUNDS] - SIGKILLs the installed daemon at random moments; writes logs/mechE/<start>/report.md.
set -u
. "$(dirname "$0")/lib.sh"

ROUNDS=${1:-10}
systemctl is-active --quiet enkakumon || die "enkakumon.service is not running"
sudo -v || die "needs sudo for systemctl kill"
build_tools
OUT=$LOGS/mechE/$(stamp)
mkdir -p "$OUT/journal" || die "cannot create $OUT"
"$ROOT/build/probe" watch "$SOCK" "$OUT/probe.csv" & PROBE=$!
trap 'kill $PROBE 2>/dev/null' EXIT
echo "round,restart_ms,data_back_ms,seconds_missed,health_before,health_after,unclean_logged" > "$OUT/rounds.csv"
sleep 5

for r in $(seq "$ROUNDS"); do
    sleep "$(( 20 + RANDOM % 41 )).$(printf %03d $(( RANDOM % 1000 )))"
    old=$(unit_pid enkakumon); t0=$(now_ms)
    say "round $r: SIGKILL"
    sudo systemctl kill -s KILL enkakumon
    t_pid=$t0
    for _ in $(seq 1000); do
        new=$(unit_pid enkakumon)
        [ -n "$new" ] && [ "$new" != "$old" ] && { t_pid=$(now_ms); break; }
        sleep 0.02
    done
    sleep 8
    view=$(awk -F, -v k="$t0" 'NR > 1 { if ($1 < k) { bt = $2; bh = $3 } else if (ar == "") { ar = $1; at = $2; ah = $3 } }
                               END { printf "%s,%s,%s,%s", ar - k, at - bt - 1, bh, ah }' "$OUT/probe.csv")
    journalctl -u enkakumon --since "@$(( t0 / 1000 - 2 ))" --until "@$(( t0 / 1000 + 15 ))" -o short-iso-precise --no-pager > "$OUT/journal/round-$r.log" 2>&1
    unclean=no; grep -q "previous run ended uncleanly" "$OUT/journal/round-$r.log" && unclean=yes
    echo "$r,$(( t_pid - t0 )),$view,$unclean" >> "$OUT/rounds.csv"
done
kill $PROBE 2>/dev/null; trap - EXIT

{
    echo "# Mechanism E: killing the daemon ($(basename "$OUT"))"
    echo
    echo "$ROUNDS rounds, 20-60 s apart: \`systemctl kill -s KILL enkakumon\` while a C client stays connected."
    echo
    echo "$PCT_HEADER"
    pct_row "kill → systemd restarted it (ms)" "$OUT/rounds.csv" 2
    pct_row "kill → client gets data again (ms)" "$OUT/rounds.csv" 3
    pct_row "seconds of data missed" "$OUT/rounds.csv" 4
    echo
    echo "| Round | Restart (ms) | Data back (ms) | Missed s | Pet health before → after | Unclean exit logged |"
    echo "| ---: | ---: | ---: | ---: | --- | --- |"
    awk -F, 'NR > 1 { printf "| %s | %s | %s | %s | %s → %s | %s |\n", $1, $2, $3, $4, $5, $6, $7 }' "$OUT/rounds.csv"
    echo
    echo "Journal of round 1 (all rounds in \`journal/\`):"
    echo; echo '```'; head -n 20 "$OUT/journal/round-1.log"; echo '```'
} > "$OUT/report.md"
say "done: $OUT/report.md"
