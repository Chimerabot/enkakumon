/* metrics.h - one line per cycle in LOG_DIR/cycles.csv; columns in docs/EVALUATION.md. */
#ifndef ENKAKUMON_METRICS_H
#define ENKAKUMON_METRICS_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "conf.h"

#define METRICS_PATH_MAX (CONF_STR_MAX + 16)

enum { MV_CO2, MV_VOC, MV_LIGHT, MV_MOTION, MV_DB, MV_COUNT };

struct cycle_timing {
    int64_t unix_ms;
    unsigned missed;
    long jitter_us, detect_us, total_us;
    long store_us; /* -1 when no history record was written */
    bool valid[MV_COUNT];
};

struct metrics {
    FILE *f;
    char path[METRICS_PATH_MAX];
    long lines;
    bool logged;
};

void metrics_open(struct metrics *m, const char *dir);
void metrics_cycle(struct metrics *m, const struct cycle_timing *c);
void metrics_close(struct metrics *m);

#endif
