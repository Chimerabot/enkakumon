/* probe.c - test client: "watch SOCKET OUT.csv [S]" logs each line, "stall SOCKET [S]" never reads. */
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop;

static void on_signal(int sig)
{
    (void)sig;
    stop = 1;
}

static int64_t ms(clockid_t clock)
{
    struct timespec ts;
    clock_gettime(clock, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int connect_to(const char *path)
{
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    if (strlen(path) >= sizeof(a.sun_path)) {
        fprintf(stderr, "probe: socket path too long\n");
        exit(2);
    }
    memcpy(a.sun_path, path, strlen(path) + 1);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        perror("probe: socket");
        exit(2);
    }
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static long long json_int(const char *line, const char *key)
{
    const char *p = strstr(line, key);
    if (p == NULL)
        return -1;
    p += strlen(key);
    char *end;
    long long v = strtoll(p, &end, 10);
    return end == p ? -1 : v;
}

static int watch(const char *sock, const char *out, long seconds)
{
    char buf[65536];
    size_t len = 0;
    int fd = -1;
    int64_t deadline = seconds > 0 ? ms(CLOCK_MONOTONIC) + seconds * 1000 : INT64_MAX;

    FILE *f = fopen(out, "w");
    if (f == NULL || fputs("recv_unix_ms,t,health\n", f) == EOF) {
        fprintf(stderr, "probe: %s: %s\n", out, strerror(errno));
        return 2;
    }
    while (!stop && ms(CLOCK_MONOTONIC) < deadline) {
        if (fd < 0) {
            fd = connect_to(sock);
            if (fd < 0) {
                struct timespec ts = { 0, 50000000L };
                nanosleep(&ts, NULL);
                continue;
            }
            len = 0;
        }
        struct pollfd p = { .fd = fd, .events = POLLIN };
        if (poll(&p, 1, 200) <= 0)
            continue;
        ssize_t n = read(fd, buf + len, sizeof(buf) - 1 - len);
        if (n <= 0) {
            close(fd);
            fd = -1;
            continue;
        }
        int64_t now = ms(CLOCK_REALTIME);
        len += (size_t)n;
        buf[len] = '\0';
        char *start = buf, *nl;
        while ((nl = strchr(start, '\n')) != NULL) {
            *nl = '\0';
            if (strncmp(start, "{\"t\":", 5) == 0)
                fprintf(f, "%lld,%lld,%lld\n", (long long)now, json_int(start, "\"t\":"),
                        json_int(start, "\"health\":"));
            start = nl + 1;
        }
        len = strlen(start);
        memmove(buf, start, len);
        if (len >= sizeof(buf) - 1)
            len = 0;
        if (fflush(f) != 0)
            break;
    }
    if (fd >= 0)
        close(fd);
    return fclose(f) == 0 ? 0 : 2;
}

static int stall(const char *sock, long seconds)
{
    int fd = connect_to(sock);
    if (fd < 0) {
        fprintf(stderr, "probe: cannot connect to %s\n", sock);
        return 2;
    }
    int64_t t0 = ms(CLOCK_MONOTONIC), deadline = t0 + seconds * 1000;
    while (!stop && ms(CLOCK_MONOTONIC) < deadline) {
        struct pollfd p = { .fd = fd, .events = 0 };
        bool gone = poll(&p, 1, 50) > 0 && (p.revents & (POLLHUP | POLLERR));
        if (!gone && send(fd, "history 2880\n", 13, MSG_NOSIGNAL | MSG_DONTWAIT) < 0)
            gone = errno == EPIPE || errno == ECONNRESET;
        if (gone) {
            printf("dropped by the daemon after %lld ms\n", (long long)(ms(CLOCK_MONOTONIC) - t0));
            close(fd);
            return 0;
        }
    }
    printf("NOT dropped within %ld s\n", seconds);
    close(fd);
    return 1;
}

int main(int argc, char **argv)
{
    struct sigaction sa = { .sa_handler = on_signal };
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    if (argc >= 4 && strcmp(argv[1], "watch") == 0)
        return watch(argv[2], argv[3], argc > 4 ? atol(argv[4]) : 0);
    if (argc >= 3 && strcmp(argv[1], "stall") == 0)
        return stall(argv[2], argc > 3 ? atol(argv[3]) : 180);
    fprintf(stderr, "usage: probe watch SOCKET OUT.csv [SECONDS] | probe stall SOCKET [SECONDS]\n");
    return 2;
}
