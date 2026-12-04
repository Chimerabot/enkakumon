/* histdump.c - history.bin as CSV on stdout, with a summary on stderr. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "history.h"

static const char *const states[] = { "idle", "sleeping", "unhealthy", "dead" };
static struct hist_rec recs[HIST_SLOTS];

static int by_seq(const void *a, const void *b)
{
    uint32_t x = ((const struct hist_rec *)a)->seq, y = ((const struct hist_rec *)b)->seq;
    return (x > y) - (x < y);
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "history.bin";
    uint8_t b[HIST_REC_SIZE];
    int n = 0, torn = 0, empty = 0, full = 0, skips = 0;

    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "histdump: %s: %s\n", path, strerror(errno));
        return 2;
    }
    for (int i = 0; i < HIST_SLOTS && fread(b, 1, sizeof(b), f) == sizeof(b); i++) {
        struct hist_rec r;
        if (hist_decode(b, &r) && r.seq % HIST_SLOTS == (uint32_t)i)
            recs[n++] = r;
        else if (b[0] != 0 || b[60] != 0 || b[61] != 0 || b[62] != 0 || b[63] != 0)
            torn++;
        else
            empty++;
    }
    if (ferror(f)) {
        fprintf(stderr, "histdump: %s: read error\n", path);
        fclose(f);
        return 2;
    }
    fclose(f);
    qsort(recs, (size_t)n, sizeof(recs[0]), by_seq);

    puts("seq,unix,time,co2,temp_c,rh,voc,light,proximity,motion,db,steps,health,state,samples");
    for (int i = 0; i < n; i++) {
        const struct hist_rec *r = &recs[i];
        char when[32];
        time_t t = (time_t)r->t;
        struct tm tm;
        if (localtime_r(&t, &tm) == NULL || strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &tm) == 0)
            snprintf(when, sizeof(when), "@%lld", (long long)r->t);
        printf("%u,%lld,%s", r->seq, (long long)r->t, when);
        for (int k = 0; k < HV_COUNT; k++) {
            if (isnan(r->v[k]))
                printf(",");
            else
                printf(",%.2f", r->v[k]);
        }
        printf(",%u,%u,%s,%u\n", r->steps, r->health, r->state < 4 ? states[r->state] : "?", r->samples);
        if (r->samples >= 60)
            full++;
        if (i > 0 && (r->t - recs[i - 1].t > HIST_SKIP_S || r->t < recs[i - 1].t))
            skips++;
    }

    fprintf(stderr, "histdump: %s: %d valid record(s), %d torn, %d empty slot(s)\n", path, n, torn, empty);
    if (n > 0) {
        double span_h = (double)(recs[n - 1].t - recs[0].t + 60) / 3600.0;
        fprintf(stderr, "histdump: span %.2f h, %d time skip(s) (device off), %d of %d minutes "
                        "with a full 60 samples (%.2f %%)\n",
                span_h, skips, full, n, 100.0 * full / n);
    }
    return 0;
}
