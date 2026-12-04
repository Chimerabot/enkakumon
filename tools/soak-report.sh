#!/bin/bash
# tools/soak-report.sh DIR - writes DIR/summary.md and plots; safe to run while the soak continues.
set -u
. "$(dirname "$0")/lib.sh"

DIR=${1:?usage: tools/soak-report.sh logs/soak/<start>}
CSV=$DIR/resources.csv
WARM=600
[ -f "$CSV" ] || die "$CSV not found"
PLOT="awk -F, -f $ROOT/tools/svgplot.awk -v xcol=1 -v xscale=3600 -v xlabel=hours"
$PLOT -v series="daemon:3" -v title="enkakumond memory (RSS)" -v ylabel="kB" "$CSV" > "$DIR/daemon-rss.svg"
$PLOT -v series="daemon:4" -v zero=1 -v title="enkakumond CPU" -v ylabel="% of one core" "$CSV" > "$DIR/daemon-cpu.svg"
$PLOT -v series="UI:5" -v title="enkakumon-ui memory (RSS)" -v ylabel="kB" "$CSV" > "$DIR/ui-rss.svg"
$PLOT -v series="UI:6" -v zero=1 -v title="enkakumon-ui CPU" -v ylabel="% of one core" "$CSV" > "$DIR/ui-cpu.svg"

growth() {
    awk -F, -v c="$1" -v w="$WARM" 'NR > 1 && $2 >= w && $c != "" { if (a == "") a = $c; b = $c }
        END { if (a == "") print "n/a"; else printf "%+d kB (%s -> %s)", b - a, a, b }' "$CSV"
}
t_first=$(awk -F, 'NR == 2 { print $1 }' "$CSV")
t_last=$(awk -F, 'END { print $1 }' "$CSV")

{
    echo "# Soak $(basename "$DIR")"
    echo
    awk -v a="$t_first" -v b="$t_last" 'BEGIN { printf "Length: %.1f hours. Steady state = after the first 10 minutes.\n", (b - a) / 3600 }'
    echo
    echo "## Resource footprint"
    echo
    echo "$PCT_HEADER"
    pct_row "enkakumond CPU (% of one core)" "$CSV" 4 "\$2 >= $WARM"
    pct_row "enkakumond RSS (kB)" "$CSV" 3 "\$2 >= $WARM"
    pct_row "enkakumon-ui CPU (% of one core)" "$CSV" 6 "\$2 >= $WARM"
    pct_row "enkakumon-ui RSS (kB)" "$CSV" 5 "\$2 >= $WARM"
    pct_row "heartbeat age (ms)" "$CSV" 7
    echo
    echo "Memory growth after warm-up: daemon $(growth 3), UI $(growth 5)."
    echo
    echo "Events (restarts, stale heartbeat):"
    echo; echo '```'; grep -v "soak started\|soak ended" "$DIR/events.log" || echo "none"; echo '```'
    echo
    echo "![](daemon-rss.svg) ![](daemon-cpu.svg) ![](ui-rss.svg) ![](ui-cpu.svg)"
    echo
    echo "## Sample rate and drops (domain metric)"
    echo
    if [ -f "$CYCLES" ]; then
        cat "$CYCLES.1" "$CYCLES" 2>/dev/null | awk -F, -v a="$t_first" -v b="$t_last" '
            $1 ~ /^[0-9]+$/ && $1 >= a * 1000 && $1 < b * 1000 { n++; m += $2; for (i = 7; i <= 11; i++) ok[i] += $i }
            END {
                exp_ = b - a
                printf "| Measure | Value |\n| --- | ---: |\n"
                printf "| Seconds in the soak | %d |\n", exp_
                printf "| Samples taken | %d (%.3f %%) |\n", n, (exp_ > 0 ? 100 * n / exp_ : 0)
                printf "| Skipped seconds (daemon stalled) | %d |\n", m
                printf "| Missing seconds (daemon not running) | %d |\n", (exp_ - n - m > 0 ? exp_ - n - m : 0)
                split("CO2 VOC light motion sound", nm, " ")
                for (i = 7; i <= 11; i++) printf "| Valid %s readings | %.2f %% of samples |\n", nm[i - 6], (n ? 100 * ok[i] / n : 0)
            }'
    else
        echo "No $CYCLES found."
    fi
} > "$DIR/summary.md"
echo "wrote $DIR/summary.md"
