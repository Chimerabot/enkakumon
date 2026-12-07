# tools/lib.sh - shared helpers for the evaluation scripts (sourced).

ROOT=$(cd "$(dirname "$0")/.." && pwd)
LOGS=$ROOT/logs
conf_val() { awk -F= -v k="$1" '$0 ~ "^[ \t]*" k "[ \t]*=" { v = $2; sub(/#.*/, "", v); gsub(/[ \t]/, "", v); print v }' "$ROOT/enkakumon.conf"; }
SOCK=$(conf_val SOCKET_PATH); SOCK=${SOCK:-/tmp/enkakumon.sock}
HB=$(conf_val HEARTBEAT_PATH); HB=${HB:-/dev/shm/enkakumon.heartbeat}
CYCLES=$ROOT/$(conf_val LOG_DIR)/cycles.csv
HZ=$(getconf CLK_TCK)

stamp() { date +%Y%m%d-%H%M%S; }
now_ms() { date +%s%3N; }
say() { echo "[$(date '+%H:%M:%S')] $*"; }
die() { echo "$(basename "$0"): $*" >&2; exit 2; }
build_tools() { make -s -C "$ROOT" enkakumond tools >/dev/null || die "make enkakumond tools failed"; }

unit_pid() {
    local p; p=$(systemctl show -p MainPID --value "$1" 2>/dev/null)
    [ -n "$p" ] && [ "$p" != 0 ] && echo "$p"
}
cpu_ticks() { sed 's/.*) //' "/proc/$1/stat" 2>/dev/null | awk '{ print $12 + $13 }'; }
rss_kb() { awk '/^VmRSS:/ { print $2 }' "/proc/$1/status" 2>/dev/null; }

# pct_row LABEL FILE COLUMN [AWK_CONDITION] -> | LABEL | n | p50 | p99 | max |
pct_row() {
    awk -F, -v c="$3" "NR > 1 && (${4:-1}) && \$c != \"\" { print \$c }" "$2" | sort -n |
        awk -v label="$1" 'function pk(p,   x, k) { x = p / 100 * NR; k = int(x); if (x - k > 1e-9) k++; return k < 1 ? 1 : k }
            { v[NR] = $1 }
            END { if (NR == 0) printf "| %s | 0 | | | |\n", label; else printf "| %s | %d | %s | %s | %s |\n", label, NR, v[pk(50)], v[pk(99)], v[NR] }'
}
PCT_HEADER='| Measure | samples | typical (p50) | bad case (p99) | worst |
| --- | ---: | ---: | ---: | ---: |'
