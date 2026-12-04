#include "metrics.h"

#include <errno.h>
#include <string.h>
#include <sys/stat.h>

#define HEADER "unix_ms,missed,jitter_us,detect_us,total_us,store_us,co2_ok,voc_ok,light_ok,motion_ok,db_ok\n"
#define ROTATE_BYTES (64L * 1024 * 1024)

static void fail(struct metrics *m, const char *what)
{
    if (!m->logged)
        fprintf(stderr, "enkakumond: metrics: %s %s: %s (metrics off)\n", what, m->path, strerror(errno));
    m->logged = true;
    if (m->f != NULL)
        (void)fclose(m->f);
    m->f = NULL;
}

static int make_dirs(const char *dir)
{
    char buf[CONF_STR_MAX];

    snprintf(buf, sizeof(buf), "%s", dir);
    for (char *p = buf + 1; *p != '\0'; p++) {
        if (*p != '/')
            continue;
        *p = '\0';
        if (mkdir(buf, 0755) != 0 && errno != EEXIST)
            return -1;
        *p = '/';
    }
    return mkdir(buf, 0755) != 0 && errno != EEXIST ? -1 : 0;
}

static void open_file(struct metrics *m)
{
    m->f = fopen(m->path, "ae");
    if (m->f == NULL) {
        fail(m, "open");
        return;
    }
    long pos = fseek(m->f, 0, SEEK_END) == 0 ? ftell(m->f) : -1;
    if (pos < 0 || (pos == 0 && fputs(HEADER, m->f) == EOF))
        fail(m, "write");
}

void metrics_open(struct metrics *m, const char *dir)
{
    memset(m, 0, sizeof(*m));
    int n = snprintf(m->path, sizeof(m->path), "%s/cycles.csv", dir);
    if (n < 0 || (size_t)n >= sizeof(m->path)) {
        errno = ENAMETOOLONG;
        fail(m, "path");
        return;
    }
    if (make_dirs(dir) != 0) {
        fail(m, "mkdir");
        return;
    }
    open_file(m);
}

static void flush(struct metrics *m)
{
    char old[METRICS_PATH_MAX + 2];

    if (fflush(m->f) != 0) {
        fail(m, "write");
        return;
    }
    if (ftell(m->f) < ROTATE_BYTES)
        return;
    snprintf(old, sizeof(old), "%s.1", m->path);
    int rc = fclose(m->f);
    m->f = NULL;
    if (rc != 0) {
        fail(m, "close");
        return;
    }
    if (rename(m->path, old) != 0) {
        fail(m, "rename");
        return;
    }
    open_file(m);
}

void metrics_cycle(struct metrics *m, const struct cycle_timing *c)
{
    char store[24] = "";

    if (m->f == NULL)
        return;
    if (c->store_us >= 0)
        snprintf(store, sizeof(store), "%ld", c->store_us);
    if (fprintf(m->f, "%lld,%u,%ld,%ld,%ld,%s,%d,%d,%d,%d,%d\n", (long long)c->unix_ms, c->missed,
                c->jitter_us, c->detect_us, c->total_us, store, c->valid[MV_CO2], c->valid[MV_VOC],
                c->valid[MV_LIGHT], c->valid[MV_MOTION], c->valid[MV_DB]) < 0) {
        fail(m, "write");
        return;
    }
    if (++m->lines % 60 == 0)
        flush(m);
}

void metrics_close(struct metrics *m)
{
    if (m->f == NULL)
        return;
    int rc = fclose(m->f);
    m->f = NULL;
    if (rc != 0)
        fail(m, "close");
}
