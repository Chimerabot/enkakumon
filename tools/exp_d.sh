#!/bin/bash
# tools/exp_d.sh policies|crash|powercut-write|powercut-verify ACK - Mechanism D results in logs/mechD/.
set -u
. "$(dirname "$0")/lib.sh"

D=$LOGS/mechD
WORK=$D/work
SB=$ROOT/build/storagebench
mkdir -p "$D" "$WORK/powercut" || die "cannot create $D"
build_tools

case ${1:-} in
policies)
    out=$D/$(stamp)-policies; mkdir -p "$out"
    "$SB" policies "$WORK" "$out" "${2:-600}" || die "storagebench policies failed"
    say "done: $out/policies.md"
    ;;
crash)
    out=$D/$(stamp)-crash; mkdir -p "$out"
    "$SB" crash "$WORK" "$out" "${2:-50}"
    say "done: $out/crash.md"
    ;;
powercut-write)
    exec "$SB" powercut-write "$WORK/powercut"
    ;;
powercut-verify)
    ACK=${2:?usage: tools/exp_d.sh powercut-verify LAST_ACK}
    [ -f "$D/powercut.csv" ] || echo "verified_at,last_ack,highest_on_disk,torn,missing,pet_ok,verdict" > "$D/powercut.csv"
    row=$("$SB" verify "$WORK/powercut" "$ACK" | tail -n 1)
    echo "$(date '+%Y-%m-%d %H:%M:%S'),$row" >> "$D/powercut.csv"
    say "power cut: $row (all cuts: $D/powercut.csv)"
    ;;
*) echo "usage: tools/exp_d.sh policies [OPS] | crash [ROUNDS] | powercut-write | powercut-verify LAST_ACK" >&2; exit 2 ;;
esac
