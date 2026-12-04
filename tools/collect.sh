#!/bin/bash
# tools/collect.sh [SINCE] - copies the stored history and the journal into logs/export/<now>/.
set -u
. "$(dirname "$0")/lib.sh"

SINCE=${1:--48h}
build_tools
OUT=$LOGS/export/$(stamp)
mkdir -p "$OUT" || die "cannot create $OUT"
HIST=$(conf_val HISTORY_PATH)
case $HIST in /*) ;; *) HIST=$ROOT/$HIST ;; esac

"$ROOT/build/histdump" "$HIST" > "$OUT/history.csv" 2> "$OUT/history.txt"
journalctl -u enkakumon -u enkakumon-ui --since "$SINCE" -o short-iso-precise --no-pager > "$OUT/journal.log" 2>&1
say "export in $OUT"
cat "$OUT/history.txt"
