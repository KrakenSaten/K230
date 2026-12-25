/*
 * doors capture live: a capture's packets on standard output, as pcapng, for
 * Wireshark at the other end of an SSH session (ADR-016 amendment 13;
 * docs/apps/packetshark/LIVE.md).
 *
 *   ssh root@unit doors capture live --iface eth0 | wireshark -k -i -
 *
 * It asks; a person at the unit answers with a tap. It makes a pipe in the
 * runtime folder, names it to the shell, and copies what the capture helper
 * writes into it. It opens no socket but the shell's, reads no packet and
 * changes none. Everything it has to say goes to standard error.
 *
 * It ends when the capture does, when nobody reads its output, and on
 * SIGINT, SIGTERM and SIGHUP; closing its end of the pipe stops the capture.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "pocketipc/pocketipc.h"
#include "pocketpaths.h"
#include "pos_cli.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

int cmd_capture(int argc, char **argv);

#define TOKEN_BYTES 16
#define ASK_MS 500
#define ANSWER_MS 75000 /* the sheet's 60 s, and what opening the app takes */

static volatile sig_atomic_t stop_now;

static void on_stop(int sig)
{
    (void)sig;
    stop_now = 1;
}

static int usage(void)
{
    fprintf(stderr,
            "usage: %s capture live [--iface eth0] [--minutes 5|15|60] [--full]\n"
            "  Sends a capture to standard output as pcapng. Run it over SSH and pipe it:\n"
            "    ssh root@<unit> %s capture live --iface eth0 | wireshark -k -i -\n"
            "  Somebody taps START on the unit. --full keeps payload too; it is headers otherwise.\n",
            pos_cli_name, pos_cli_name);
    return 2;
}

/* One question to the shell. The result, or NULL with the code and words. */
static cJSON *ask(const char *method, cJSON *params, int *code, char *err, size_t errlen)
{
    int fd = pocketipc_connect("shell");
    cJSON *r;

    *code = 0;
    if (fd < 0) {
        cJSON_Delete(params);
        snprintf(err, errlen, "the shell does not answer");
        return NULL;
    }
    r = pocketipc_call(fd, method, params, code, err, errlen);
    close(fd);
    return r;
}

/* The connection this runs over, as sshd says it: "client port server port".
 * Left out, with a word, when there is none; the helper reads each part as
 * an address or a port before it uses it. */
static int connection(cJSON *p)
{
    const char *env = getenv("SSH_CONNECTION");
    char c[64];
    char s[64];
    unsigned cp;
    unsigned sp;
    char *z;

    if (!env || sscanf(env, "%63s %u %63s %u", c, &cp, s, &sp) != 4 || cp == 0 || cp > 65535 || sp == 0 || sp > 65535) {
        return 0;
    }
    /* a link-local address carries its interface ("fe80::1%eth0") */
    if ((z = strchr(c, '%')) != NULL) {
        *z = '\0';
    }
    if ((z = strchr(s, '%')) != NULL) {
        *z = '\0';
    }
    cJSON_AddStringToObject(p, "client_addr", c);
    cJSON_AddNumberToObject(p, "client_port", cp);
    cJSON_AddStringToObject(p, "server_addr", s);
    cJSON_AddNumberToObject(p, "server_port", sp);
    return 1;
}

static cJSON *about(const char *token)
{
    cJSON *p = cJSON_CreateObject();

    cJSON_AddStringToObject(p, "request", token);
    return p;
}

static void take_back(const char *token)
{
    char err[160];
    int code;

    cJSON_Delete(ask("capture.live_cancel", about(token), &code, err, sizeof(err)));
}

/* 1 the capture runs or is starting, 0 the sheet waits, -1 it is over, said. */
static int answered(const char *token)
{
    char err[160];
    int code;
    cJSON *r = ask("capture.live_status", about(token), &code, err, sizeof(err));
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(r, "state");
    const cJSON *why = cJSON_GetObjectItemCaseSensitive(r, "why");
    int rc = -1;

    if (!r) {
        fprintf(stderr, "%s: the request is gone: the unit was locked, or PacketShark was closed\n", pos_cli_name);
    } else if (!cJSON_IsString(st)) {
        fprintf(stderr, "%s: the shell gave no state\n", pos_cli_name);
    } else if (strcmp(st->valuestring, "shown") == 0) {
        rc = 0;
    } else if (strcmp(st->valuestring, "running") == 0) {
        rc = 1;
    } else if (strcmp(st->valuestring, "timeout") == 0) {
        fprintf(stderr, "%s: nobody answered on the unit\n", pos_cli_name);
    } else if (strcmp(st->valuestring, "refused") == 0) {
        fprintf(stderr, "%s: refused on the unit\n", pos_cli_name);
    } else {
        fprintf(stderr, "%s: the capture could not start%s%s\n", pos_cli_name,
                cJSON_IsString(why) && why->valuestring[0] ? ": " : "",
                cJSON_IsString(why) ? why->valuestring : "");
    }
    cJSON_Delete(r);
    return rc;
}

static void account(const char *token, uint64_t bytes)
{
    char err[160];
    int code;
    cJSON *r = ask("capture.live_status", about(token), &code, err, sizeof(err));
    const cJSON *sent = cJSON_GetObjectItemCaseSensitive(r, "sent");
    const cJSON *not_sent = cJSON_GetObjectItemCaseSensitive(r, "not_sent");

    if (cJSON_IsNumber(sent) && cJSON_IsNumber(not_sent)) {
        fprintf(stderr, "%s: %.0f packets sent, %.0f not sent (the receiver was slow), %llu bytes\n", pos_cli_name,
                sent->valuedouble, not_sent->valuedouble, (unsigned long long)bytes);
    } else {
        fprintf(stderr, "%s: ended after %llu bytes\n", pos_cli_name, (unsigned long long)bytes);
    }
    cJSON_Delete(r);
}

/* Everything read goes out whole. -1 when nobody takes it. */
static int put(const char *b, size_t n)
{
    while (n > 0) {
        ssize_t w = write(STDOUT_FILENO, b, n);

        if (w < 0 && errno == EINTR && !stop_now) {
            continue;
        }
        if (w <= 0) {
            return -1;
        }
        b += w;
        n -= (size_t)w;
    }
    return 0;
}

static int copy_out(int fd, const char *token, uint64_t *bytes)
{
    static char buf[65536];
    int waited = 0;
    int begun = 0;

    while (!stop_now) {
        struct pollfd p[2] = { { .fd = fd, .events = POLLIN }, { .fd = STDOUT_FILENO, .events = 0 } };
        int pr = poll(p, 2, ASK_MS);

        if (pr < 0 && errno != EINTR) {
            return 1;
        }
        if (pr > 0 && (p[1].revents & (POLLERR | POLLNVAL))) {
            return 0; /* Wireshark was closed, or the SSH session went */
        }
        if (pr > 0 && (p[0].revents & (POLLIN | POLLHUP))) {
            ssize_t n = read(fd, buf, sizeof(buf));

            if (n > 0) {
                if (!begun) {
                    fprintf(stderr, "%s: capturing\n", pos_cli_name);
                    begun = 1;
                }
                *bytes += (uint64_t)n;
                if (put(buf, (size_t)n) != 0) {
                    return 0;
                }
                continue;
            }
            if (n == 0) {
                if (begun) {
                    return 0;
                }
                answered(token); /* the helper opened the pipe and could not go on */
                return 1;
            }
        }
        if (pr == 0 && !begun) {
            waited += ASK_MS;
            if (answered(token) < 0) {
                return 1;
            }
            if (waited >= ANSWER_MS) {
                fprintf(stderr, "%s: no capture came\n", pos_cli_name);
                return 1;
            }
        }
    }
    return 0;
}

static int live(const char *iface, int minutes, int full)
{
    unsigned char raw[TOKEN_BYTES];
    char token[2 * TOKEN_BYTES + 1];
    char path[POCKETOS_PATH_MAX];
    char err[160];
    struct sigaction sa;
    uint64_t bytes = 0;
    cJSON *p;
    cJSON *r;
    int code;
    int fd;
    int rc;
    int i;

    if (isatty(STDOUT_FILENO)) {
        fprintf(stderr, "%s: standard output is a terminal; pipe it to a file or to Wireshark\n", pos_cli_name);
        return usage();
    }
    if (getrandom(raw, sizeof(raw), 0) != (ssize_t)sizeof(raw)) {
        fprintf(stderr, "%s: no random name for the pipe\n", pos_cli_name);
        return 1;
    }
    for (i = 0; i < TOKEN_BYTES; i++) {
        snprintf(token + 2 * i, 3, "%02x", raw[i]);
    }
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_stop;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    snprintf(path, sizeof(path), "%s/live-%s", pocketos_runtime_dir(), token);
    umask(077);
    if (mkfifo(path, 0600) != 0 || (fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0) {
        fprintf(stderr, "%s: cannot make the pipe: %s\n", pos_cli_name, strerror(errno));
        unlink(path);
        return 1;
    }
    p = about(token);
    cJSON_AddStringToObject(p, "iface", iface);
    cJSON_AddNumberToObject(p, "limit_s", minutes * 60);
    cJSON_AddBoolToObject(p, "full", full);
    if (!connection(p)) {
        fprintf(stderr, "%s: not run over SSH that says its addresses: all of TCP port 22 is left out\n", pos_cli_name);
    }
    r = ask("capture.request_live", p, &code, err, sizeof(err));
    if (!r) {
        fprintf(stderr, "%s: %s\n", pos_cli_name, err);
        rc = 1;
    } else {
        cJSON_Delete(r);
        fprintf(stderr, "%s: tap START on the unit\n", pos_cli_name);
        rc = copy_out(fd, token, &bytes);
        close(fd);
        fd = -1;
        if (bytes) {
            usleep(300000); /* the helper's last word on its way to the shell */
            account(token, bytes);
        } else {
            take_back(token);
        }
    }
    if (fd >= 0) {
        close(fd);
    }
    unlink(path);
    return rc;
}

int cmd_capture(int argc, char **argv)
{
    const char *iface = "eth0";
    int minutes = 60;
    int full = 0;
    int i;

    if (argc < 1 || strcmp(argv[0], "live") != 0) {
        return usage();
    }
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--iface") == 0 && i + 1 < argc) {
            iface = argv[++i];
        } else if (strcmp(argv[i], "--minutes") == 0 && i + 1 < argc) {
            minutes = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--full") == 0) {
            full = 1;
        } else {
            return usage();
        }
    }
    if (minutes != 5 && minutes != 15 && minutes != 60) {
        return usage();
    }
    return live(iface, minutes, full);
}
