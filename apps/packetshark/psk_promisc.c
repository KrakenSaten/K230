/*
 * PacketShark: what a MIRROR capture leaves of the interface. See
 * psk_promisc.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_promisc.h"

#include "app.h"
#include "pocketlog/pocketlog.h"
#include "pocketpcap/ppc_proto.h"

#include "lvgl.h"

#include <stdio.h>
#include <string.h>

#define FLAG_PROMISC 0x100u /* include/uapi/linux/if.h */

bool psk_mirror_offered = PPC_MIRROR != 0;

static struct {
    const char *root;
    char iface[PPC_IFACE_MAX]; /* "" when none has begun */
    int before;
    uint32_t end_tick;
    lv_timer_t *timer;
    char said[128];
} pr;

void psk_promisc_root(const char *dir)
{
    pr.root = dir;
}

int psk_promisc_read(const char *iface)
{
    char path[160];
    unsigned flags;
    FILE *f;
    int n;

    if (!ppc_iface_ok(iface)) {
        return -1;
    }
    snprintf(path, sizeof(path), "%s/%s/flags", pr.root ? pr.root : "/sys/class/net", iface);
    f = fopen(path, "re");
    if (!f) {
        return -1;
    }
    n = fscanf(f, "%x", &flags);
    fclose(f);
    return n == 1 ? (flags & FLAG_PROMISC) != 0 : -1;
}

static void look_over(void)
{
    if (pr.timer) {
        lv_timer_delete(pr.timer);
        pr.timer = NULL;
    }
    pr.iface[0] = '\0';
}

void psk_promisc_begin(const char *iface)
{
    look_over();
    pr.said[0] = '\0';
    snprintf(pr.iface, sizeof(pr.iface), "%s", iface);
    pr.before = psk_promisc_read(iface);
    if (pr.before == 1) {
        LOG_WARN("packetshark: %s was promiscuous before the mirror capture", iface);
    }
}

static void look(lv_timer_t *t)
{
    int now = psk_promisc_read(pr.iface);

    (void)t;
    if (now == 1 && lv_tick_elaps(pr.end_tick) < PSK_PROMISC_WAIT_MS) {
        return;
    }
    if (now == 1 && pr.before == 1) {
        snprintf(pr.said, sizeof(pr.said), "%s IS PROMISCUOUS, AS IT WAS BEFORE THIS CAPTURE", pr.iface);
        LOG_INFO("packetshark: %s is promiscuous after the mirror capture, as it was before", pr.iface);
    } else if (now == 1) {
        struct pocketos_notice n;

        snprintf(pr.said, sizeof(pr.said), "%s IS STILL IN PROMISCUOUS MODE. RESTART THE DEVICE TO CLEAR IT.", pr.iface);
        LOG_ERROR("packetshark: %s is still promiscuous after the mirror capture ended", pr.iface);
        memset(&n, 0, sizeof(n));
        n.app_id = "packetshark";
        n.source = "PacketShark";
        n.title = "Promiscuous mode was not lifted";
        n.body = "The mirror capture has ended, but its interface still takes in other devices' traffic. Restart the "
                 "device to clear it.";
        pocketos_shell_notify(&n);
    } else {
        LOG_INFO("packetshark: %s: promiscuous mode %s", pr.iface, now == 0 ? "lifted" : "not known, the interface is gone");
    }
    look_over();
}

void psk_promisc_ended(void)
{
    if (!pr.iface[0] || pr.timer) {
        return;
    }
    pr.end_tick = lv_tick_get();
    pr.timer = lv_timer_create(look, PSK_PROMISC_POLL_MS, NULL);
    if (!pr.timer) {
        pr.iface[0] = '\0';
    }
}

const char *psk_promisc_said(void)
{
    return pr.said;
}
