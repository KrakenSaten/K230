/*
 * The AIR tuner (capture_tune.h; ADR-016 amendment 4, rule 27).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "capture_tune.h"

#include "pocketpcap/ppc_proto.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/genetlink.h>
#include <linux/netlink.h>
#include <linux/nl80211.h>
#include <linux/seccomp.h>
#include <net/if.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#ifndef POS_CAPTURE_TEST_HOOKS
#define POS_CAPTURE_TEST_HOOKS 0
#endif

#define NL_BUF 8192
#define SET_FAILS_MAX 3

/* ---- what the tuner may tune ----------------------------------------------------------- */

int tune_driver_ok(const char *driver)
{
    /* VERIFIED on Unit B, 2026-11-30: monitor mode, radiotap, channel
     * changes (USB_WIFI_MONITOR_GATE.md §4). A driver is added here only
     * after the same gate on hardware. */
    static const char *const verified[] = { "rtw_8822bu" };
    size_t i;

    for (i = 0; driver && i < sizeof(verified) / sizeof(verified[0]); i++) {
        if (strcmp(driver, verified[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

int tune_chan_freqs(unsigned chan, unsigned width, uint32_t *freq, uint32_t *center1)
{
    static const uint8_t b40[] = { 36, 44, 52, 60, 100, 108, 116, 124, 132, 140, 149, 157 };
    static const uint8_t b80[] = { 36, 52, 100, 116, 132, 149 };
    unsigned i;

    if (chan >= 1 && chan <= 13) {
        *freq = 2407u + 5u * chan;
    } else if (chan == 14) {
        *freq = 2484u;
    } else if (chan >= 32 && chan <= 177) {
        *freq = 5000u + 5u * chan;
    } else {
        return -1;
    }
    *center1 = *freq;
    if (width == 20) {
        return 0;
    }
    if (chan < 32) {
        return -1;
    }
    if (width == 40) {
        for (i = 0; i < sizeof(b40); i++) {
            if (chan >= b40[i] && chan < b40[i] + 8u) {
                *center1 = 5000u + 5u * (b40[i] + 2u);
                return 0;
            }
        }
        return -1;
    }
    if (width == 80) {
        for (i = 0; i < sizeof(b80); i++) {
            if (chan >= b80[i] && chan < b80[i] + 16u) {
                *center1 = 5000u + 5u * (b80[i] + 6u);
                return 0;
            }
        }
    }
    return -1;
}

/* ---- generic netlink messages ------------------------------------------------------------ */

struct msg {
    uint8_t *b;
    size_t max;
    size_t len;
    int bad;
};

static void put(struct msg *m, const void *p, size_t n)
{
    if (m->bad || m->len + n > m->max) {
        m->bad = 1;
        return;
    }
    memcpy(m->b + m->len, p, n);
    m->len += n;
}

static void pad4(struct msg *m)
{
    static const uint8_t z[4];

    put(m, z, NLMSG_ALIGN(m->len) - m->len);
}

static void begin(struct msg *m, uint8_t *buf, size_t max, uint16_t type, uint32_t seq, uint8_t cmd)
{
    struct nlmsghdr h;
    struct genlmsghdr g;

    m->b = buf;
    m->max = max;
    m->len = 0;
    m->bad = 0;
    memset(&h, 0, sizeof(h));
    h.nlmsg_type = type;
    h.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
    h.nlmsg_seq = seq;
    put(m, &h, sizeof(h));
    memset(&g, 0, sizeof(g));
    g.cmd = cmd;
    g.version = 1;
    put(m, &g, sizeof(g));
}

static void attr(struct msg *m, uint16_t type, const void *p, uint16_t n)
{
    struct nlattr a;

    a.nla_len = (uint16_t)(NLA_HDRLEN + n);
    a.nla_type = type;
    put(m, &a, sizeof(a));
    put(m, p, n);
    pad4(m);
}

static void attr_u32(struct msg *m, uint16_t type, uint32_t v)
{
    attr(m, type, &v, sizeof(v));
}

static size_t end(struct msg *m)
{
    if (m->bad || m->len < NLMSG_HDRLEN) {
        return 0;
    }
    ((struct nlmsghdr *)(void *)m->b)->nlmsg_len = (uint32_t)m->len;
    return m->len;
}

size_t tune_msg_get_family(uint8_t *buf, size_t max, uint32_t seq)
{
    struct msg m;

    begin(&m, buf, max, GENL_ID_CTRL, seq, CTRL_CMD_GETFAMILY);
    attr(&m, CTRL_ATTR_FAMILY_NAME, "nl80211", 8);
    return end(&m);
}

static size_t new_iface(uint8_t *buf, size_t max, uint16_t family, uint32_t seq, uint32_t wiphy, const char *ifname,
                        uint32_t type)
{
    struct msg m;
    size_t l = strlen(ifname);

    if (l == 0 || l >= IFNAMSIZ) {
        return 0;
    }
    begin(&m, buf, max, family, seq, NL80211_CMD_NEW_INTERFACE);
    attr_u32(&m, NL80211_ATTR_WIPHY, wiphy);
    attr(&m, NL80211_ATTR_IFNAME, ifname, (uint16_t)(l + 1));
    attr_u32(&m, NL80211_ATTR_IFTYPE, type);
    return end(&m);
}

size_t tune_msg_new_monitor(uint8_t *buf, size_t max, uint16_t family, uint32_t seq, uint32_t wiphy, const char *ifname)
{
    return new_iface(buf, max, family, seq, wiphy, ifname, NL80211_IFTYPE_MONITOR);
}

size_t tune_msg_new_station(uint8_t *buf, size_t max, uint16_t family, uint32_t seq, uint32_t wiphy, const char *ifname)
{
    return new_iface(buf, max, family, seq, wiphy, ifname, NL80211_IFTYPE_STATION);
}

size_t tune_msg_del_iface(uint8_t *buf, size_t max, uint16_t family, uint32_t seq, uint32_t ifindex)
{
    struct msg m;

    begin(&m, buf, max, family, seq, NL80211_CMD_DEL_INTERFACE);
    attr_u32(&m, NL80211_ATTR_IFINDEX, ifindex);
    return end(&m);
}

size_t tune_msg_set_channel(uint8_t *buf, size_t max, uint16_t family, uint32_t seq, uint32_t ifindex, uint32_t freq,
                            unsigned width, uint32_t center1)
{
    struct msg m;
    uint32_t w = width == 80 ? NL80211_CHAN_WIDTH_80 : width == 40 ? NL80211_CHAN_WIDTH_40 : NL80211_CHAN_WIDTH_20;

    /* the same message as `iw dev <if> set channel <c> HT20`, which the gate used */
    begin(&m, buf, max, family, seq, NL80211_CMD_SET_WIPHY);
    attr_u32(&m, NL80211_ATTR_IFINDEX, ifindex);
    attr_u32(&m, NL80211_ATTR_WIPHY_FREQ, freq);
    attr_u32(&m, NL80211_ATTR_CHANNEL_WIDTH, w);
    attr_u32(&m, NL80211_ATTR_CENTER_FREQ1, center1);
    return end(&m);
}

/* ---- talking to the kernel ------------------------------------------------------------------- */

struct tuner {
    int nl;
    uint16_t family;
    uint32_t seq;
    uint32_t wiphy;
    char orig[IFNAMSIZ];   /* the adapter's own interface, put back at the end */
    uint32_t mon_ifindex;
    int mon_made;
    int orig_gone;
    int adapter_gone;      /* the kernel said ENODEV: the adapter left */
    struct ppc_air_plan plan;
    unsigned at;           /* the plan entry being listened on */
    uint32_t freq;
    struct timespec since; /* when it was tuned there */
    int fake;              /* test builds only: no kernel */
};

static volatile sig_atomic_t stop_flag;

static void on_term(int sig)
{
    (void)sig;
    stop_flag = 1;
}

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void say(const char *fmt, ...)
{
    char line[192];
    va_list ap;
    int n;
    ssize_t w;

    va_start(ap, fmt);
    n = vsnprintf(line, sizeof(line) - 1, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    if ((size_t)n > sizeof(line) - 2) {
        n = (int)sizeof(line) - 2;
    }
    line[n++] = '\n';
    do {
        w = write(STDOUT_FILENO, line, (size_t)n);
    } while (w < 0 && errno == EINTR);
}

/* Send one request and read to its acknowledgement. 0, or a negative errno
 * from the kernel's answer. A GETFAMILY answer's family id goes to *family. */
static int talk(struct tuner *t, const uint8_t *req, size_t len, uint16_t *family)
{
    static uint8_t rx[NL_BUF];
    struct sockaddr_nl to;
    uint32_t seq = ((const struct nlmsghdr *)(const void *)req)->nlmsg_seq;
    unsigned rounds;

    memset(&to, 0, sizeof(to));
    to.nl_family = AF_NETLINK;
    if (sendto(t->nl, req, len, 0, (const struct sockaddr *)&to, sizeof(to)) != (ssize_t)len) {
        return -errno;
    }
    for (rounds = 0; rounds < 64; rounds++) {
        ssize_t n = recvfrom(t->nl, rx, sizeof(rx), 0, NULL, NULL);
        const struct nlmsghdr *h;
        size_t left;

        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -errno;
        }
        left = (size_t)n;
        for (h = (const struct nlmsghdr *)(const void *)rx; NLMSG_OK(h, left); h = NLMSG_NEXT(h, left)) {
            if (h->nlmsg_seq != seq) {
                continue;
            }
            if (h->nlmsg_type == NLMSG_ERROR) {
                const struct nlmsgerr *e = (const struct nlmsgerr *)NLMSG_DATA(h);

                if (h->nlmsg_len < NLMSG_LENGTH(sizeof(*e))) {
                    return -EPROTO;
                }
                return e->error;
            }
            if (family && h->nlmsg_type == GENL_ID_CTRL) {
                const uint8_t *p = (const uint8_t *)NLMSG_DATA(h) + GENL_HDRLEN;
                size_t plen;
                unsigned k;

                if (h->nlmsg_len < NLMSG_LENGTH(GENL_HDRLEN)) {
                    continue; /* too short to hold its own header */
                }
                plen = h->nlmsg_len - NLMSG_LENGTH(GENL_HDRLEN);

                for (k = 0; k < 64 && plen >= NLA_HDRLEN; k++) {
                    const struct nlattr *a = (const struct nlattr *)(const void *)p;
                    size_t al = NLA_ALIGN(a->nla_len);

                    if (a->nla_len < NLA_HDRLEN || a->nla_len > plen) {
                        break;
                    }
                    if ((a->nla_type & NLA_TYPE_MASK) == CTRL_ATTR_FAMILY_ID && a->nla_len >= NLA_HDRLEN + 2) {
                        memcpy(family, p + NLA_HDRLEN, 2);
                    }
                    if (al >= plen) {
                        break;
                    }
                    p += al;
                    plen -= al;
                }
            }
        }
    }
    return -ETIMEDOUT;
}

static uint64_t ms_since(const struct timespec *a)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)(now.tv_sec - a->tv_sec) * 1000u + (uint64_t)((now.tv_nsec - a->tv_nsec) / 1000000);
}

/* The adapter gone ends the capture at once; a channel the driver or the
 * regulatory domain refuses is skipped for one dwell, and only a whole
 * round of refusals (at least SET_FAILS_MAX) ends it. Before, three
 * refusals of one channel, retried at once, ended the capture. */
int tune_fail_ends(int rc, int fails, unsigned plan_n)
{
    int round = plan_n > SET_FAILS_MAX ? (int)plan_n : SET_FAILS_MAX;

    return rc == -ENODEV || fails >= round;
}

static int tune_to(struct tuner *t, unsigned idx)
{
    uint8_t m[256];
    uint32_t freq;
    uint32_t c1;
    uint32_t prev = t->freq;
    uint64_t dwell = t->freq ? ms_since(&t->since) : 0;
    size_t len;
    int rc = 0;

    if (tune_chan_freqs(t->plan.chans[idx], t->plan.width, &freq, &c1) != 0) {
        return -EINVAL;
    }
    if (!t->fake) {
        len = tune_msg_set_channel(m, sizeof(m), t->family, ++t->seq, t->mon_ifindex, freq, t->plan.width, c1);
        rc = len ? talk(t, m, len, NULL) : -EINVAL;
    }
    if (rc != 0) {
        return rc;
    }
    t->at = idx;
    t->freq = freq;
    clock_gettime(CLOCK_MONOTONIC, &t->since);
    say("ch %u %u %u %llu", (unsigned)freq, (unsigned)t->plan.width, (unsigned)prev, (unsigned long long)dwell);
    return 0;
}

/* ---- the adapter (as root, before the drop) ---------------------------------------------- */

static int read_line(const char *path, char *out, size_t n)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t r;

    if (fd < 0) {
        return -1;
    }
    r = read(fd, out, n - 1);
    close(fd);
    if (r <= 0) {
        return -1;
    }
    out[r] = '\0';
    out[strcspn(out, "\n")] = '\0';
    return 0;
}

static int iface_flags(const char *ifname, unsigned *flags)
{
    char path[96];
    char v[32];

    snprintf(path, sizeof(path), "/sys/class/net/%s/flags", ifname);
    if (read_line(path, v, sizeof(v)) != 0) {
        return -1;
    }
    *flags = (unsigned)strtoul(v, NULL, 16);
    return 0;
}

static int set_up(const char *ifname)
{
    struct ifreq ifr;
    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    int rc = -1;

    if (s < 0) {
        return -1;
    }
    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", ifname);
    if (ioctl(s, SIOCGIFFLAGS, &ifr) == 0) {
        ifr.ifr_flags = (short)(ifr.ifr_flags | IFF_UP);
        rc = ioctl(s, SIOCSIFFLAGS, &ifr);
    }
    close(s);
    return rc;
}

void tune_orig_name(const char *iface, char *out, size_t n)
{
    snprintf(out, n, "%s", strcmp(iface, TUNE_MON_IFNAME) == 0 ? TUNE_STATION_PATTERN : iface);
}

/* 1 when ifname is a monitor interface (ARPHRD_IEEE80211_RADIOTAP). */
static int is_monitor(const char *ifname)
{
    char path[96];
    char v[16];

    snprintf(path, sizeof(path), "/sys/class/net/%s/type", ifname);
    return read_line(path, v, sizeof(v)) == 0 && strcmp(v, "803") == 0;
}

static int setup(struct tuner *t, const char *iface)
{
    /* Recovery (rule 27): the adapter left as psk-mon0 by a tuner killed
     * outright. Only one capture runs at a time (the helper's lock), so a
     * psk-mon0 seen by a new tuner is nobody's: it is used as the adapter,
     * made again, and at the end the station is put back under the next
     * free wlanN. */
    int recover = strcmp(iface, TUNE_MON_IFNAME) == 0;
    char path[128];
    char v[64];
    char link[256];
    const char *drv;
    unsigned flags = 0;
    uint8_t m[256];
    size_t len;
    ssize_t ll;
    int rc;
    struct sockaddr_nl me;
    uint32_t ifindex;

    snprintf(path, sizeof(path), "/sys/class/net/%s/phy80211/index", iface);
    if (read_line(path, v, sizeof(v)) != 0) {
        say("err nophy %s is not a Wi-Fi interface", iface);
        return -1;
    }
    t->wiphy = (uint32_t)strtoul(v, NULL, 10);
    snprintf(path, sizeof(path), "/sys/class/net/%s/device/driver", iface);
    ll = readlink(path, link, sizeof(link) - 1);
    if (ll <= 0) {
        say("err nodriver the adapter's driver cannot be read");
        return -1;
    }
    link[ll] = '\0';
    drv = strrchr(link, '/') ? strrchr(link, '/') + 1 : link;
    if (!tune_driver_ok(drv)) {
        say("err driver this adapter's driver is not verified for monitor mode");
        return -1;
    }
    if (recover ? !is_monitor(iface) : (iface_flags(iface, &flags) != 0 || (flags & IFF_UP))) {
        say("err busy the adapter's interface is up: in use");
        return -1;
    }
    ifindex = if_nametoindex(iface);
    if (!ifindex) {
        say("err nodev the adapter's interface went away");
        return -1;
    }
    tune_orig_name(iface, t->orig, sizeof(t->orig));
    t->nl = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_GENERIC);
    if (t->nl < 0) {
        say("err netlink no netlink socket");
        return -1;
    }
    memset(&me, 0, sizeof(me));
    me.nl_family = AF_NETLINK;
    if (bind(t->nl, (const struct sockaddr *)&me, sizeof(me)) != 0) {
        say("err netlink cannot bind");
        return -1;
    }
    len = tune_msg_get_family(m, sizeof(m), ++t->seq);
    if (!len || talk(t, m, len, &t->family) != 0 || !t->family) {
        say("err netlink nl80211 not found");
        return -1;
    }
    /* A monitor interface left beside the adapter's own (a restore that
     * deleted nothing). A tuner killed outright leaves psk-mon0 and no
     * adapter interface: that is the recovery above, where iface is it. */
    if (!recover && if_nametoindex(TUNE_MON_IFNAME)) {
        len = tune_msg_del_iface(m, sizeof(m), t->family, ++t->seq, if_nametoindex(TUNE_MON_IFNAME));
        talk(t, m, len, NULL);
    }
    len = tune_msg_del_iface(m, sizeof(m), t->family, ++t->seq, ifindex);
    rc = len ? talk(t, m, len, NULL) : -EINVAL;
    if (rc != 0) {
        say("err delete the adapter's interface could not be removed (%d)", rc);
        return -1;
    }
    t->orig_gone = 1;
    len = tune_msg_new_monitor(m, sizeof(m), t->family, ++t->seq, t->wiphy, TUNE_MON_IFNAME);
    rc = len ? talk(t, m, len, NULL) : -EINVAL;
    if (rc != 0) {
        say("err monitor the monitor interface could not be made (%d)", rc);
        return -1;
    }
    t->mon_made = 1;
    t->mon_ifindex = if_nametoindex(TUNE_MON_IFNAME);
    if (!t->mon_ifindex || set_up(TUNE_MON_IFNAME) != 0) {
        say("err up the monitor interface could not be brought up");
        return -1;
    }
    return 0;
}

int tune_put_back(int del_rc, int adapter_gone)
{
    return !adapter_gone && del_rc != -ENODEV;
}

/* Put the adapter back: the monitor interface gone, its own interface
 * there again, down. Best effort: each step is tried. Not when the adapter
 * has left (unplugged): the kernel removes its interfaces itself, and a
 * station made while it unregisters the adapter is never removed (G11,
 * Unit B, 2026-12-01: a WARNING in wiphy_unregister and an orphaned
 * wlan2). The replugged adapter gets its own interface. */
static void restore(struct tuner *t)
{
    uint8_t m[256];
    size_t len;
    int ok = 1;
    int del_rc = 0;

    if (t->fake) {
        say("restored");
        return;
    }
    if (t->mon_made && t->mon_ifindex) {
        len = tune_msg_del_iface(m, sizeof(m), t->family, ++t->seq, t->mon_ifindex);
        del_rc = len ? talk(t, m, len, NULL) : -EINVAL;
        ok &= del_rc == 0 || del_rc == -ENODEV;
        t->mon_made = 0;
    }
    if (t->orig_gone && !tune_put_back(del_rc, t->adapter_gone)) {
        t->orig_gone = 0;
        say("gone");
        return;
    }
    if (t->orig_gone) {
        len = tune_msg_new_station(m, sizeof(m), t->family, ++t->seq, t->wiphy, t->orig);
        ok &= len && talk(t, m, len, NULL) == 0;
        t->orig_gone = 0;
    }
    say(ok ? "restored" : "err restore the adapter could not be put back as it was");
}

/* ---- least privilege after the set-up ------------------------------------------------------- */

#if defined(__x86_64__)
#define TUNE_ARCH AUDIT_ARCH_X86_64
#elif defined(__riscv) && __riscv_xlen == 64
#define TUNE_ARCH AUDIT_ARCH_RISCV64
#elif defined(__aarch64__)
#define TUNE_ARCH AUDIT_ARCH_AARCH64
#endif

static const int tune_allow[] = {
    SYS_read, SYS_write, SYS_close, SYS_sendto, SYS_recvfrom, SYS_ppoll,
#ifdef SYS_poll
    SYS_poll,
#endif
    SYS_clock_gettime, SYS_clock_nanosleep, SYS_gettimeofday,
#ifdef SYS_nanosleep
    SYS_nanosleep,
#endif
    SYS_rt_sigaction, SYS_rt_sigprocmask, SYS_rt_sigreturn, SYS_restart_syscall, SYS_exit, SYS_exit_group,
    SYS_brk, SYS_munmap, SYS_futex, SYS_getpid,
};

static int confine(void)
{
#ifdef TUNE_ARCH
    struct sock_filter f[2 * (sizeof(tune_allow) / sizeof(tune_allow[0])) + 16];
    struct sock_fprog prog;
    struct __user_cap_header_struct hdr;
    struct __user_cap_data_struct data[2];
    unsigned n = 0;
    unsigned i;
    int cap;

    /* Only CAP_NET_ADMIN: in the bounding set, and in effect. */
    for (cap = 0; cap <= 63; cap++) {
        if (cap != CAP_NET_ADMIN && prctl(PR_CAPBSET_DROP, cap, 0, 0, 0) != 0 && errno != EINVAL) {
            return -1;
        }
    }
    memset(&hdr, 0, sizeof(hdr));
    memset(data, 0, sizeof(data));
    hdr.version = _LINUX_CAPABILITY_VERSION_3;
    data[0].effective = data[0].permitted = 1u << CAP_NET_ADMIN;
    if (syscall(SYS_capset, &hdr, data) != 0) {
        return -1;
    }
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
        return -1;
    }
    f[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch));
    f[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, TUNE_ARCH, 1, 0);
    f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS);
    f[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr));
#if defined(__x86_64__)
    f[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 0x40000000u, 0, 1);
    f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS);
#endif
    for (i = 0; i < sizeof(tune_allow) / sizeof(tune_allow[0]); i++) {
        f[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)tune_allow[i], 0, 1);
        f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    }
    f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS);
    prog.len = (unsigned short)n;
    prog.filter = f;
    if (syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &prog) != 0) {
        return -1;
    }
    return 0;
#else
    return -1; /* an architecture this filter has no numbers for: refuse */
#endif
}

/* ---- the command ----------------------------------------------------------------------------- */

int capture_tune_main(int argc, char **argv)
{
    struct tuner t;
    struct sigaction sa;
    char plan_text[PPC_AIR_PLAN_TEXT];
    sigset_t hold;
    sigset_t waiting;
    int fails = 0;

    if (argc != 4 || !ppc_iface_ok(argv[2])) {
        fprintf(stderr, "usage: pos-capture tune <iface> <plan>\n");
        return 2;
    }
    memset(&t, 0, sizeof(t));
    t.nl = -1;
    if (ppc_air_plan_parse(argv[3], &t.plan) != 0 || ppc_air_plan_format(&t.plan, plan_text, sizeof(plan_text)) < 0) {
        say("err plan the channel plan does not parse");
        return 1;
    }
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    /* SIGTERM and SIGINT are held until the wait in ppoll, which lets them
     * in: one that comes between the check of stop_flag and the wait is
     * not lost (a single-channel plan has no time-out to notice it). */
    sigemptyset(&hold);
    sigaddset(&hold, SIGTERM);
    sigaddset(&hold, SIGINT);
    sigprocmask(SIG_BLOCK, &hold, &waiting);
    sigdelset(&waiting, SIGTERM);
    sigdelset(&waiting, SIGINT);
    prctl(PR_SET_PDEATHSIG, SIGTERM, 0, 0, 0);
#if POS_CAPTURE_TEST_HOOKS
    {
        const char *fake = getenv("POS_CAPTURE_TEST_TUNER");

        t.fake = fake && strcmp(fake, "fake") == 0;
    }
#endif
    if (!t.fake) {
        if (setup(&t, argv[2]) != 0) {
            restore(&t);
            return 1;
        }
        if (confine() != 0) {
            say("err privilege the tuner could not reduce its privilege");
            restore(&t);
            return 1;
        }
    }
    say("ready %s", t.fake ? "psk-fake0" : TUNE_MON_IFNAME);
    if (tune_to(&t, 0) != 0) {
        say("err tune the first channel could not be set");
        restore(&t);
        return 1;
    }
    while (!stop_flag) {
        struct pollfd p = { STDIN_FILENO, POLLIN, 0 };
        struct timespec ts;
        uint64_t left = 0;
        int rc;

        if (t.plan.n > 1) {
            uint64_t passed = ms_since(&t.since);

            left = passed >= t.plan.dwell_ms ? 0 : t.plan.dwell_ms - passed;
        }
        ts.tv_sec = (time_t)(left / 1000u);
        ts.tv_nsec = (long)(left % 1000u) * 1000000L;
        rc = ppoll(&p, 1, t.plan.n > 1 ? &ts : NULL, &waiting);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (rc > 0) {
            char junk[64];
            ssize_t r = read(STDIN_FILENO, junk, sizeof(junk));

            if (r == 0 || (r < 0 && errno != EINTR && errno != EAGAIN)) {
                break; /* the helper closed its end: the capture stopped */
            }
            continue;
        }
        {
            unsigned next = (t.at + 1u) % t.plan.n;

            rc = tune_to(&t, next);
            if (rc == 0) {
                fails = 0;
                continue;
            }
            if (rc == -ENODEV) {
                t.adapter_gone = 1;
            }
            if (tune_fail_ends(rc, ++fails, t.plan.n)) {
                say("err tune the channel could not be changed");
                break;
            }
            t.at = next;
            clock_gettime(CLOCK_MONOTONIC, &t.since);
        }
    }
    restore(&t);
    return 0;
}
