/*
 * ipc.h — local Unix stream socket: one JSON line per second to every client.
 *
 * Sends never block: a client whose send would block, or is short, is dropped.
 * Clients may send "tap\n", "surprise\n" (start a random surprise now), "history <minutes>\n" (answered to that client
 * alone with one history line, see history.h), or a setting:
 * "set events 0|1\n", "set event_min 1..60\n", "set screen_sleep 0|1\n", "set voice 0|1\n",
 * or "hold 0|1\n" (1: this client is away from the pet, so no surprise
 * starts; cleared when it disconnects). Anything else is ignored.
 * Connections beyond MAX_CLIENTS are accepted and closed at once.
 *
 * Acceptance tests (test/test_main.c):
 *   the JSON line matches the contract with all values and with nulls;
 *   "tap\n" and "surprise\n" are counted, "history N\n" recorded for its client, valid "set"
 *   lines recorded, "hold" kept per client and cleared on disconnect, other
 *   input ignored; a closed client is dropped.
 * On the Pi: socat - UNIX-CONNECT:<SOCKET_PATH> shows one JSON line per second.
 */
#ifndef ENKAKUMON_IPC_H
#define ENKAKUMON_IPC_H

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include "conf.h"
#include "sensors.h"

#define IPC_MAX_CLIENTS 64
#define IPC_LINE_MAX 64

struct ipc_client {
    int fd; /* -1 when the slot is free */
    size_t in_len;
    bool discarding; /* current input line overflowed; skip to newline */
    char in[IPC_LINE_MAX];
    int history_req; /* minutes asked for by "history <minutes>", 0 if none */
    int hold;        /* 1 after "hold 1" */
};

/* Settings asked for by "set" lines since the daemon last took them; -1 = none. */
struct ipc_settings {
    int events, event_min, screen_sleep, voice;
};

struct ipc {
    int listen_fd;
    int max_clients;
    char path[CONF_STR_MAX];
    unsigned taps;
    unsigned surprises;
    struct ipc_settings set;
    struct ipc_client clients[IPC_MAX_CLIENTS];
};

/* Sets every slot free without opening anything (also used by tests). */
void ipc_reset(struct ipc *p, int max_clients);

/* Returns 0, or -1 after logging (the daemon exits 2). */
int ipc_open(struct ipc *p, const struct conf *c);

void ipc_accept(struct ipc *p);
/* Clears p->set to "none asked". */
void ipc_settings_clear(struct ipc *p);
void ipc_client_input(struct ipc *p, int slot);
void ipc_drop(struct ipc *p, int slot);
/* True if any connected client is holding surprises. */
bool ipc_holding(const struct ipc *p);
void ipc_publish(struct ipc *p, const char *line, size_t len);
/* To one client; like publish, a send that would block drops it. */
void ipc_send(struct ipc *p, int slot, const char *line, size_t len);
void ipc_close(struct ipc *p);

/* The pet's part of the JSON line, settings included. task may be NULL
 * (published as null); state and task are fixed names, so they are not escaped. */
struct pet_status {
    int health;
    const char *state;
    const char *task;
    bool events;
    int event_min;
    bool screen_sleep;
    bool voice;
};

/* Formats the contract line, newline included. Returns its length, or -1. */
int ipc_format_json(char *buf, size_t size, time_t t, const struct readings *r,
                    const struct pet_status *pet);

#endif
