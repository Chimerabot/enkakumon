#include "pet.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *const state_names[] = { "idle", "sleeping", "unhealthy", "dead" };
static const char *const task_names[] = { NULL, "red", "green", "blue", "walk", "music", "talk" };

static void reset_window(struct pet *p)
{
    p->window_s = 0.0;
    memset(p->sum, 0, sizeof(p->sum));
    memset(p->n, 0, sizeof(p->n));
}

/* No task; the next one starts event_min to 2 x event_min of awake time from now. */
static void schedule_next(struct pet *p)
{
    long gap = 60L * p->set.event_min;

    p->task = TASK_NONE;
    p->task_s = gap + random() % (gap + 1);
}

void pet_init(struct pet *p, const struct conf *c)
{
    memset(p, 0, sizeof(*p));
    p->conf = c;
    p->set = (struct pet_settings){ .events = true, .event_min = PET_EVENT_MIN, .screen_sleep = true,
                                    .voice = true };
    p->health = PET_HEALTH_START;
    p->last_steps = NAN;
    schedule_next(p);
}

void pet_start_task(struct pet *p, enum pet_task t)
{
    p->task = t;
    p->task_s = t == TASK_TALK ? PET_TALK_S : PET_TASK_S;
    p->progress = 0.0;
}

static enum pet_task random_task(void)
{
    long k = random() % 4;

    return k == 0 ? (enum pet_task)(TASK_RED + random() % 3)
           : k == 1 ? TASK_WALK : k == 2 ? TASK_MUSIC : TASK_TALK;
}

void pet_surprise(struct pet *p)
{
    if (p->health > 0 && !p->asleep && p->task == TASK_NONE)
        pet_start_task(p, random_task());
}

static bool color_shown(const struct pet *p, const struct readings *r)
{
    double want = r->red, a = r->green, b = r->blue;

    if (p->task == TASK_GREEN)
        want = r->green, a = r->red;
    else if (p->task == TASK_BLUE)
        want = r->blue, b = r->red;
    if (isnan(want) || isnan(a) || isnan(b))
        return false;
    return want > 0 && want >= p->conf->pet_color_ratio * a &&
           want >= p->conf->pet_color_ratio * b;
}

static bool task_done(struct pet *p, const struct readings *r, double dt, double new_steps)
{
    switch (p->task) {
    case TASK_WALK:
        p->progress += new_steps;
        return p->progress >= p->conf->pet_walk_steps;
    case TASK_MUSIC:
        if (!isnan(r->db) && r->db >= p->conf->pet_music_db)
            p->progress += dt;
        return p->progress >= p->conf->pet_music_s;
    case TASK_TALK:
        return false;
    default:
        return color_shown(p, r);
    }
}

void pet_update(struct pet *p, const struct readings *r, double dt)
{
    const struct conf *c = p->conf;
    double new_steps = 0.0;

    /* The step counter restarts at 0 when the sensor re-inits: never negative. */
    if (!isnan(r->steps)) {
        if (!isnan(p->last_steps) && r->steps > p->last_steps)
            new_steps = r->steps - p->last_steps;
        p->last_steps = r->steps;
    }
    if (p->health == 0)
        return; /* dead until a tap hatches a new pet */

    /* Dark but not covered means night: a covered pet is smothered, not asleep. */
    bool covered = !isnan(r->proximity) && r->proximity > c->pet_prox_max;
    bool dark = !isnan(r->light) && r->light < c->pet_dark_light && !covered;
    p->dark_s = dark ? p->dark_s + dt : 0.0;
    p->asleep = p->dark_s >= c->pet_sleep_s;
    if (p->asleep) {
        if (p->task != TASK_NONE)
            schedule_next(p); /* cancelled, no penalty */
        return;
    }

    const double v[SIG_COUNT] = { r->co2, r->temp_c, r->voc, r->db, r->proximity };
    for (int i = 0; i < SIG_COUNT; i++) {
        if (!isnan(v[i])) {
            p->sum[i] += v[i];
            p->n[i]++;
        }
    }
    p->window_s += dt;
    if (p->window_s >= PET_UPDATE_S) {
        const double max[SIG_COUNT] = { c->pet_co2_max, c->pet_temp_max, c->pet_voc_max,
                                        c->pet_db_max, c->pet_prox_max };
        bool seen = false, bad = false;
        for (int i = 0; i < SIG_COUNT; i++) {
            if (p->n[i] > 0) {
                seen = true;
                bad = bad || p->sum[i] / p->n[i] > max[i];
            }
        }
        if (seen)
            p->health += bad ? -1 : 1;
        reset_window(p);
    }

    if (p->task == TASK_NONE) {
        if (p->set.events && !p->hold && (p->task_s -= dt) <= 0)
            pet_start_task(p, random_task());
    } else if (task_done(p, r, dt, new_steps)) {
        p->health += PET_TASK_REWARD;
        schedule_next(p);
    } else if ((p->task_s -= dt) <= 0) {
        if (p->task != TASK_TALK)
            p->health -= PET_TASK_REWARD;
        schedule_next(p);
    }

    if (p->health > 100)
        p->health = 100;
    if (p->health <= 0) {
        p->health = 0;
        p->task = TASK_NONE;
    }
}

void pet_tap(struct pet *p)
{
    if (p->health != 0)
        return;
    struct pet_settings s = p->set; /* a new pet, same settings */
    pet_init(p, p->conf);
    pet_configure(p, &s);
}

void pet_configure(struct pet *p, const struct pet_settings *s)
{
    bool reschedule = s->events != p->set.events || s->event_min != p->set.event_min;

    p->set = *s;
    if (reschedule && p->health > 0)
        schedule_next(p); /* also cancels a running surprise, without penalty */
}

enum pet_state pet_state(const struct pet *p)
{
    if (p->health == 0)
        return PET_DEAD;
    if (p->asleep)
        return PET_SLEEPING;
    return p->health <= PET_UNHEALTHY_AT ? PET_UNHEALTHY : PET_IDLE;
}

const char *pet_state_name(enum pet_state s)
{
    return state_names[s];
}

const char *pet_task_name(enum pet_task t)
{
    return task_names[t];
}

/* ---------- persistence ---------- */

/* fsync the directory holding path, so the rename itself is durable. */
static int fsync_dir(const char *path)
{
    char dir[PATH_MAX];
    const char *slash = strrchr(path, '/');

    if (slash == NULL)
        strcpy(dir, ".");
    else if (slash == path)
        strcpy(dir, "/");
    else {
        size_t len = (size_t)(slash - path);
        if (len >= sizeof(dir)) {
            errno = ENAMETOOLONG;
            return -1;
        }
        memcpy(dir, path, len);
        dir[len] = '\0';
    }

    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    int rc = fsync(fd);
    int err = errno;
    if (close(fd) != 0 && rc == 0)
        return -1;
    errno = err;
    return rc;
}

int pet_save(const struct pet *p, const char *path, bool clean)
{
    char tmp[PATH_MAX], buf[96];
    int fd = -1;
    const char *step = "path";

    int len = snprintf(buf, sizeof(buf),
                       "health=%d\nevents=%d\nevent_min=%d\nscreen_sleep=%d\nvoice=%d\nclean_exit=%d\n",
                       p->health, p->set.events, p->set.event_min, p->set.screen_sleep,
                       p->set.voice, clean);
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (n < 0 || (size_t)n >= sizeof(tmp)) {
        errno = ENAMETOOLONG;
        goto fail;
    }

    step = "open";
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        goto fail;
    step = "write";
    ssize_t w = write(fd, buf, (size_t)len);
    if (w != len) {
        if (w >= 0)
            errno = EIO; /* short write */
        goto fail;
    }
    step = "fsync";
    if (fsync(fd) != 0)
        goto fail;
    step = "close";
    int cr = close(fd);
    fd = -1;
    if (cr != 0)
        goto fail;
    step = "rename";
    if (rename(tmp, path) != 0)
        goto fail;
    step = "fsync directory";
    if (fsync_dir(path) != 0)
        goto fail;
    return 0;

fail:
    fprintf(stderr, "enkakumond: pet: save %s failed at %s: %s\n", path, step, strerror(errno));
    if (fd >= 0 && close(fd) != 0)
        fprintf(stderr, "enkakumond: pet: close %s: %s\n", tmp, strerror(errno));
    if (strcmp(step, "path") != 0 && unlink(tmp) != 0 && errno != ENOENT)
        fprintf(stderr, "enkakumond: pet: unlink %s: %s\n", tmp, strerror(errno));
    return -1;
}

/* "key=N\n" with lo <= N <= hi. */
static bool parse_line(const char *line, const char *key, long lo, long hi, long *out)
{
    size_t k = strlen(key);
    char *end;

    if (strncmp(line, key, k) != 0 || line[k] != '=')
        return false;
    errno = 0;
    *out = strtol(line + k + 1, &end, 10);
    return errno == 0 && end != line + k + 1 && (*end == '\n' || *end == '\0') && *out >= lo &&
           *out <= hi;
}

int pet_load(struct pet *p, const char *path)
{
    char line[32];
    const char *why = NULL;
    long health = -1, v;
    int clean = -1;
    struct pet_settings s = p->set; /* lines after health are optional */

    FILE *f = fopen(path, "re");
    if (f == NULL) {
        fprintf(stderr, "enkakumond: pet: %s: %s, starting a new pet\n", path,
                errno == ENOENT ? "no saved state" : strerror(errno));
        return -1;
    }
    if (fgets(line, sizeof(line), f) == NULL || !parse_line(line, "health", 0, 100, &health))
        why = "corrupt";
    while (why == NULL && fgets(line, sizeof(line), f) != NULL) {
        if (parse_line(line, "events", 0, 1, &v))
            s.events = v;
        else if (parse_line(line, "event_min", 1, PET_EVENT_MIN_MAX, &v))
            s.event_min = (int)v;
        else if (parse_line(line, "screen_sleep", 0, 1, &v))
            s.screen_sleep = v;
        else if (parse_line(line, "voice", 0, 1, &v))
            s.voice = v;
        else if (parse_line(line, "clean_exit", 0, 1, &v))
            clean = (int)v;
        else
            why = "corrupt";
    }
    if (ferror(f))
        why = "read error";
    if (fclose(f) != 0)
        fprintf(stderr, "enkakumond: pet: close %s: %s\n", path, strerror(errno));
    if (why != NULL) {
        fprintf(stderr, "enkakumond: pet: %s: %s, starting a new pet\n", path, why);
        return -1;
    }
    p->health = (int)health;
    pet_configure(p, &s);
    if (clean == 0)
        fprintf(stderr, "enkakumond: previous run ended uncleanly (crash, kill or power loss)\n");
    return 0;
}
