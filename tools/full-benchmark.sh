#!/bin/bash
# tools/full-benchmark.sh [--manual] - runs the whole docs/EVALUATION.md sequence in its required order:
#   build, fault injection (service stopped), latency, Mechanism D policies + crash rounds,
#   Mechanism E kill rounds, the 48 h soak, then the stored-data snapshot.
# Real power cuts (§5c) need someone to pull the plug, so they are not run here: do them by hand
# before starting this script, or between runs.
#
# Takes about 49 h. Run it inside tmux (or screen) so a dropped SSH session does not kill it:
#   tmux new -s bench 'tools/full-benchmark.sh'      # detach with Ctrl-b d, reattach: tmux a -t bench
# It asks for the sudo password once at the start; every sudo use falls in the first ~50 min.
# With --manual, stay at the Pi for the first step's unplug-the-cable prompts.
# SOAK_HOURS=N overrides the soak length (default 48). Progress goes to logs/full-benchmark-<start>.log.
set -u
. "$(dirname "$0")/lib.sh"

FI_ARGS=()
for a in "$@"; do
    case $a in --manual) FI_ARGS+=(--manual) ;; *) die "usage: tools/full-benchmark.sh [--manual]" ;; esac
done
SOAK_HOURS=${SOAK_HOURS:-48}
T=$ROOT/tools
mkdir -p "$LOGS" || die "cannot create $LOGS"
RUNLOG=$LOGS/full-benchmark-$(stamp).log
exec > >(tee -a "$RUNLOG") 2>&1

FAILED=""
step() {  # step NAME CMD... - runs one step, records a failure but carries on
    local name=$1; shift
    say "=== $name"
    "$@" || { say "!!! $name failed (exit $?)"; FAILED="$FAILED\n  - $name"; }
}
service_up() {
    sudo systemctl start enkakumon enkakumon-ui || die "cannot start the services"
    sleep 10
    systemctl is-active --quiet enkakumon || die "enkakumon.service did not come up"
}

# Steps need sudo several times over two days: ask once and keep the ticket fresh.
sudo -v || die "needs sudo"
( while sleep 240; do sudo -n -v 2>/dev/null || exit; done ) & KEEPALIVE=$!
trap 'kill $KEEPALIVE 2>/dev/null' EXIT

say "=== 0. build"
make -C "$ROOT" && make -C "$ROOT" test && make -C "$ROOT" tools || die "build or unit tests failed"

say "=== 1. fault injection (service stopped)"
sudo systemctl stop enkakumon || die "cannot stop enkakumon"
step "fault injection" "$T/faultinject.sh" "${FI_ARGS[@]}"
service_up

step "2. latency, idle vs loaded" "$T/exp_latency.sh"
step "3a. Mechanism D: write policies" "$T/exp_d.sh" policies
step "3b. Mechanism D: crash rounds" "$T/exp_d.sh" crash
say "=== 4. Mechanism D: real power cuts - skipped (manual, see EVALUATION.md §5c)"
step "5. Mechanism E: kill rounds" "$T/exp_e.sh"

# Let the last restart and the VOC warm-up settle so they do not land in the soak window.
systemctl is-active --quiet enkakumon || service_up
sleep 60
step "6. soak (${SOAK_HOURS} h)" "$T/soak.sh" "$SOAK_HOURS"
step "7. stored-data snapshot" "$T/collect.sh" "-$(( SOAK_HOURS + 1 ))h"

say "=== finished"
if [ -n "$FAILED" ]; then printf "Steps that failed:%b\n" "$FAILED"; exit 1; fi
say "all steps succeeded; results are under $LOGS/"
