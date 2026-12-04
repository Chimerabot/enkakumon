/* test_metrics.c - one "metrics: mkdir ..." line printed during the run is expected. */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "metrics.h"

static int checks, failures;

#define CHECK(cond)                                                                 \
    do {                                                                            \
        checks++;                                                                   \
        if (!(cond)) {                                                              \
            failures++;                                                             \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                           \
    } while (0)

static char lines[8][256];

static int read_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    if (f == NULL)
        return -1;
    int n = 0;
    while (n < 8 && fgets(lines[n], sizeof(lines[n]), f) != NULL)
        n++;
    fclose(f);
    return n;
}

int main(void)
{
    char base[] = "/tmp/enkakumon-metrics-XXXXXX", dir[PATH_MAX], path[PATH_MAX];
    struct metrics m;
    struct cycle_timing c = { .unix_ms = 1700000000123LL, .missed = 2, .jitter_us = 150,
                              .detect_us = 40150, .total_us = 42000, .store_us = -1,
                              .valid = { true, false, true, true, true } };

    if (mkdtemp(base) == NULL) {
        perror("mkdtemp");
        return 2;
    }
    snprintf(dir, sizeof(dir), "%s/a/b", base);
    snprintf(path, sizeof(path), "%s/cycles.csv", dir);

    metrics_open(&m, dir);
    CHECK(m.f != NULL);
    metrics_cycle(&m, &c);
    c.store_us = 9000;
    metrics_cycle(&m, &c);
    metrics_close(&m);
    CHECK(read_lines(path) == 3);
    CHECK(strncmp(lines[0], "unix_ms,missed,", 15) == 0);
    CHECK(strcmp(lines[1], "1700000000123,2,150,40150,42000,,1,0,1,1,1\n") == 0);
    CHECK(strcmp(lines[2], "1700000000123,2,150,40150,42000,9000,1,0,1,1,1\n") == 0);

    metrics_open(&m, dir);
    metrics_cycle(&m, &c);
    metrics_close(&m);
    CHECK(read_lines(path) == 4);
    CHECK(strncmp(lines[3], "unix_ms", 7) != 0);

    CHECK(unlink(path) == 0);
    CHECK(rmdir(dir) == 0);
    snprintf(dir, sizeof(dir), "%s/a", base);
    CHECK(rmdir(dir) == 0);
    CHECK(rmdir(base) == 0);

    fprintf(stderr, "--- expected metrics error follows ---\n");
    metrics_open(&m, "/proc/enkakumon-none/logs");
    CHECK(m.f == NULL);
    metrics_cycle(&m, &c);
    metrics_close(&m);
    fprintf(stderr, "--- end of expected metrics error ---\n");

    printf("test_metrics: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
