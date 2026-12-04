/* storagebench.c - Mechanism D experiments on the real record format; run via tools/exp_d.sh. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "analysis/pet.h"
#include "conf.h"
#include "history.h"

#define RING_SIZE ((off_t)HIST_SLOTS * HIST_REC_SIZE)

static struct conf conf;
static struct history hist;
static char ring_path[PATH_MAX], pet_path[PATH_MAX];

static void die(const char *what)
{
    fprintf(stderr, "storagebench: %s: %s\n", what, strerror(errno));
    exit(2);
}

static int64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static void set_paths(const char *dir)
{
    if (mkdir(dir, 0755) != 0 && errno != EEXIST)
        die(dir);
    snprintf(ring_path, sizeof(ring_path), "%s/history.bin", dir);
    snprintf(pet_path, sizeof(pet_path), "%s/pet.state", dir);
}

static void fresh_files(void)
{
    int fd = open(ring_path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0 || ftruncate(fd, RING_SIZE) != 0 || fsync(fd) != 0 || close(fd) != 0)
        die(ring_path);
    if (unlink(pet_path) != 0 && errno != ENOENT)
        die(pet_path);
}

static int put(int fd, uint32_t seq)
{
    uint8_t b[HIST_REC_SIZE];
    struct hist_rec r = { .valid = true, .seq = seq, .t = 1700000000 + (int64_t)seq * 60, .samples = 60 };
    hist_encode(&r, b);
    return pwrite(fd, b, sizeof(b), (off_t)(seq % HIST_SLOTS) * HIST_REC_SIZE) == (ssize_t)sizeof(b) ? 0 : -1;
}

static int cmp_long(const void *a, const void *b)
{
    long x = *(const long *)a, y = *(const long *)b;
    return (x > y) - (x < y);
}

static long pick(const long *sorted, int n, double p)
{
    double r = p / 100.0 * n;
    int k = (int)r;
    if (r - k > 1e-9)
        k++;
    return sorted[(k < 1 ? 1 : k > n ? n : k) - 1];
}


enum kind { HIST_SYNC_EVERY, HIST_SYNC_60, HIST_NO_SYNC, PET_ATOMIC, PET_OVERWRITE };

static const struct {
    const char *name;
    enum kind kind;
    const char *loss;
} policies[] = {
    { "history: sync every record (built)", HIST_SYNC_EVERY, "the record being written" },
    { "history: sync every 60 records", HIST_SYNC_60, "up to 60 records (1 hour)" },
    { "history: never sync", HIST_NO_SYNC, "everything not yet written back by the kernel (~30 s)" },
    { "pet: temp file + fsync + rename (built)", PET_ATOMIC, "nothing: the old file survives" },
    { "pet: overwrite in place, no sync", PET_OVERWRITE, "the whole file (empty or stale)" },
};

static int pet_overwrite(const struct pet *p)
{
    char buf[32];
    int len = snprintf(buf, sizeof(buf), "health=%d\n", p->health);
    int fd = open(pet_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    int rc = write(fd, buf, (size_t)len) == len ? 0 : -1;
    return close(fd) == 0 ? rc : -1;
}

static int run_policies(const char *out, int ops)
{
    char path[PATH_MAX];
    long *us = malloc(sizeof(long) * (size_t)ops);
    if (us == NULL)
        die("malloc");
    snprintf(path, sizeof(path), "%s/policies.md", out);
    FILE *md = fopen(path, "w");
    if (md == NULL)
        die(path);
    fprintf(md, "# Mechanism D: how often to force data onto the SD card\n\n"
                "%d saves per row. Time is per save, in microseconds.\n\n"
                "| Policy | typical (p50) | p99 | worst | A power cut can lose |\n"
                "| --- | ---: | ---: | ---: | --- |\n",
            ops);
    for (size_t k = 0; k < sizeof(policies) / sizeof(policies[0]); k++) {
        struct pet p;
        pet_init(&p, &conf);
        fresh_files();
        int fd = open(ring_path, O_RDWR | O_CLOEXEC);
        if (fd < 0)
            die(ring_path);
        for (int i = 0; i < ops; i++) {
            int64_t t0 = now_us();
            int rc;
            p.health = i % 101;
            switch (policies[k].kind) {
            case PET_ATOMIC:
                rc = pet_save(&p, pet_path, false);
                break;
            case PET_OVERWRITE:
                rc = pet_overwrite(&p);
                break;
            default:
                rc = put(fd, (uint32_t)i);
                if (rc == 0 && (policies[k].kind == HIST_SYNC_EVERY ||
                                (policies[k].kind == HIST_SYNC_60 && (i + 1) % 60 == 0)))
                    rc = fdatasync(fd);
            }
            if (rc != 0)
                die(policies[k].name);
            us[i] = (long)(now_us() - t0);
        }
        if (close(fd) != 0)
            die(ring_path);
        qsort(us, (size_t)ops, sizeof(long), cmp_long);
        fprintf(md, "| %s | %ld | %ld | %ld | %s |\n", policies[k].name, pick(us, ops, 50), pick(us, ops, 99),
                us[ops - 1], policies[k].loss);
        printf("%-42s p50 %6ld us  worst %7ld us\n", policies[k].name, pick(us, ops, 50), us[ops - 1]);
    }
    free(us);
    if (fclose(md) != 0)
        die(path);
    unlink(ring_path);
    unlink(pet_path);
    return 0;
}


static void writer(int ack_fd)
{
    struct pet p;
    pet_init(&p, &conf);
    int fd = open(ring_path, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        die(ring_path);
    for (uint32_t seq = 0;; seq++) {
        if (put(fd, seq) != 0 || fdatasync(fd) != 0)
            die("append");
        p.health = (int)(seq % 101);
        if (pet_save(&p, pet_path, false) != 0)
            die("pet_save");
        if (ack_fd >= 0) {
            if (write(ack_fd, &seq, sizeof(seq)) != (ssize_t)sizeof(seq))
                die("ack");
        } else {
            printf("ack %u\n", seq);
            fflush(stdout);
        }
    }
}

struct verdict {
    long long ack, highest;
    int torn, missing;
    bool pet_ok, pass;
};

static struct verdict verify(long long ack)
{
    static uint8_t buf[HIST_SLOTS * HIST_REC_SIZE];
    static bool seen[HIST_SLOTS];
    struct verdict v = { .ack = ack, .highest = -1 };
    long long lowest = -1;

    memset(seen, 0, sizeof(seen));
    int fd = open(ring_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        die(ring_path);
    ssize_t n = read(fd, buf, sizeof(buf));
    if (n != (ssize_t)sizeof(buf) || close(fd) != 0)
        die(ring_path);
    for (int i = 0; i < HIST_SLOTS; i++) {
        const uint8_t *b = buf + (size_t)i * HIST_REC_SIZE;
        struct hist_rec r;
        if (hist_decode(b, &r) && r.seq % HIST_SLOTS == (uint32_t)i) {
            seen[i] = true;
            if ((long long)r.seq > v.highest)
                v.highest = r.seq;
            if (lowest < 0 || (long long)r.seq < lowest)
                lowest = r.seq;
        } else {
            for (int k = 0; k < HIST_REC_SIZE; k++)
                if (b[k] != 0) {
                    v.torn++;
                    break;
                }
        }
    }
    for (long long s = lowest; v.highest >= 0 && s <= v.highest; s++)
        v.missing += !seen[s % HIST_SLOTS];

    history_open(&hist, ring_path);
    bool resumes = hist.next_seq == (uint32_t)(v.highest + 1);
    history_close(&hist);

    struct pet p;
    pet_init(&p, &conf);
    bool loaded = access(pet_path, F_OK) == 0 && pet_load(&p, pet_path) == 0;
    v.pet_ok = ack < 0 || (loaded && (p.health == (int)(ack % 101) || p.health == (int)((ack + 1) % 101)));
    v.pass = v.highest >= ack && v.missing == 0 && v.torn <= 1 && resumes && v.pet_ok;
    return v;
}

static void sleep_ms(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR)
        ;
}

static int run_crash(const char *out, int rounds)
{
    char path[PATH_MAX];
    int pass = 0, torn = 0;

    snprintf(path, sizeof(path), "%s/crash.md", out);
    FILE *md = fopen(path, "w");
    if (md == NULL)
        die(path);
    srandom((unsigned)time(NULL) ^ (unsigned)getpid());
    fprintf(md, "# Mechanism D: killing a writer in the middle of saving\n\n"
                "| Round | Killed after (ms) | Last confirmed save | Highest on disk | Torn | Pet ok | Result |\n"
                "| ---: | ---: | ---: | ---: | ---: | --- | --- |\n");
    for (int r = 1; r <= rounds; r++) {
        int pfd[2];
        fresh_files();
        if (pipe(pfd) != 0)
            die("pipe");
        fflush(NULL);
        pid_t pid = fork();
        if (pid < 0)
            die("fork");
        if (pid == 0) {
            close(pfd[0]);
            writer(pfd[1]);
            _exit(2);
        }
        close(pfd[1]);
        long delay = 20 + random() % 981;
        sleep_ms(delay);
        if (kill(pid, SIGKILL) != 0 || waitpid(pid, NULL, 0) < 0)
            die("kill");
        long long ack = -1;
        uint32_t seq;
        while (read(pfd[0], &seq, sizeof(seq)) == (ssize_t)sizeof(seq))
            ack = seq;
        close(pfd[0]);
        struct verdict v = verify(ack);
        fprintf(md, "| %d | %ld | %lld | %lld | %d | %s | %s |\n", r, delay, ack, v.highest, v.torn,
                v.pet_ok ? "yes" : "NO", v.pass ? "PASS" : "FAIL");
        pass += v.pass;
        torn += v.torn;
    }
    fprintf(md, "\n**%d of %d rounds passed; %d torn record(s).**\n", pass, rounds, torn);
    if (fclose(md) != 0)
        die(path);
    printf("%d of %d rounds passed\n", pass, rounds);
    unlink(ring_path);
    unlink(pet_path);
    return pass == rounds ? 0 : 1;
}

int main(int argc, char **argv)
{
    conf_defaults(&conf);
    if (argc >= 4 && strcmp(argv[1], "policies") == 0) {
        set_paths(argv[2]);
        return run_policies(argv[3], argc > 4 && atoi(argv[4]) > 0 ? atoi(argv[4]) : 600);
    }
    if (argc >= 4 && strcmp(argv[1], "crash") == 0) {
        set_paths(argv[2]);
        return run_crash(argv[3], argc > 4 && atoi(argv[4]) > 0 ? atoi(argv[4]) : 50);
    }
    if (argc == 3 && strcmp(argv[1], "powercut-write") == 0) {
        set_paths(argv[2]);
        fresh_files();
        printf("ready: pull the power whenever you like\n");
        writer(-1);
        return 2;
    }
    if (argc >= 3 && strcmp(argv[1], "verify") == 0) {
        set_paths(argv[2]);
        struct verdict v = verify(argc > 3 ? atoll(argv[3]) : -1);
        printf("%lld,%lld,%d,%d,%s,%s\n", v.ack, v.highest, v.torn, v.missing, v.pet_ok ? "yes" : "NO",
               v.pass ? "PASS" : "FAIL");
        return v.pass ? 0 : 1;
    }
    fprintf(stderr, "usage: storagebench policies|crash WORKDIR OUTDIR [N] | powercut-write WORKDIR | verify WORKDIR [ACK]\n");
    return 2;
}
