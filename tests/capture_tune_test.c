/*
 * The AIR tuner's pure parts (tools/capture/capture_tune.c; ADR-016
 * amendment 4, rules 22, 23 and 28): the verified driver list, channel to
 * frequency, the nl80211 messages it may build, and what a failed channel
 * change does to a capture.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "capture_tune.h"

#include <errno.h>
#include <linux/genetlink.h>
#include <linux/netlink.h>
#include <linux/nl80211.h>
#include <stdio.h>
#include <string.h>

static int failed;

static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failed++;
    }
}

static unsigned genl_cmd(const uint8_t *m, size_t len)
{
    const struct nlmsghdr *h = (const struct nlmsghdr *)(const void *)m;

    if (len < NLMSG_LENGTH(GENL_HDRLEN) || h->nlmsg_len != len) {
        return 0xffffu;
    }
    return ((const struct genlmsghdr *)NLMSG_DATA(h))->cmd;
}

int main(void)
{
    uint8_t m[256];
    uint32_t f = 0;
    uint32_t c1 = 0;
    size_t n;

    check("the verified driver only (rule 22)", tune_driver_ok("rtw_8822bu") && !tune_driver_ok("rtl8189fs") &&
                                                    !tune_driver_ok("") && !tune_driver_ok("rtw_8822b"));
    check("channel 1 is 2412 MHz", tune_chan_freqs(1, 20, &f, &c1) == 0 && f == 2412);
    check("channel 36 is 5180 MHz", tune_chan_freqs(36, 20, &f, &c1) == 0 && f == 5180);

    n = tune_msg_set_channel(m, sizeof(m), 0x1c, 7, 5, 5180, 20, 5180);
    check("a set-channel message is a SET_WIPHY", n > 0 && genl_cmd(m, n) == NL80211_CMD_SET_WIPHY);
    n = tune_msg_new_monitor(m, sizeof(m), 0x1c, 8, 0, TUNE_MON_IFNAME);
    check("a monitor interface is a NEW_INTERFACE", n > 0 && genl_cmd(m, n) == NL80211_CMD_NEW_INTERFACE);
    n = tune_msg_del_iface(m, sizeof(m), 0x1c, 9, 5);
    check("a deletion is a DEL_INTERFACE", n > 0 && genl_cmd(m, n) == NL80211_CMD_DEL_INTERFACE);
    check("a message that does not fit is not built", tune_msg_new_monitor(m, 16, 0x1c, 10, 0, TUNE_MON_IFNAME) == 0);

    /* What a failed channel change does (the merge-readiness review,
     * 2026-12-01): one channel the driver refuses is skipped, not the end
     * of the capture; the adapter gone ends it at once. */
    check("a refused channel on a survey of 11 is skipped", !tune_fail_ends(-EINVAL, 1, 11) &&
                                                               !tune_fail_ends(-EINVAL, 3, 11) &&
                                                               !tune_fail_ends(-EINVAL, 10, 11));
    check("a whole round of refusals ends it", tune_fail_ends(-EINVAL, 11, 11));
    check("a short plan ends after three", !tune_fail_ends(-EBUSY, 2, 2) && tune_fail_ends(-EBUSY, 3, 2));
    check("the adapter gone (ENODEV) ends it at once", tune_fail_ends(-ENODEV, 1, 16));

    /* What the end puts back (G11 on Unit B, 2026-12-01): after an unplug
     * no station is made on an adapter the kernel is unregistering. */
    check("a stop with the adapter present puts its interface back", tune_put_back(0, 0));
    check("the monitor interface already gone (ENODEV): nothing put back", !tune_put_back(-ENODEV, 0));
    check("a channel change said ENODEV: nothing put back", !tune_put_back(0, 1));
    check("another deletion failure still tries to put it back", tune_put_back(-EBUSY, 0));

    /* Recovery of a psk-mon0 left by a tuner killed outright (rule 27):
     * the adapter is put back under the next free wlanN, a name it never
     * had to know. */
    {
        char o[16];

        tune_orig_name("wlan2", o, sizeof(o));
        check("an adapter's own name is put back as it was", strcmp(o, "wlan2") == 0);
        tune_orig_name(TUNE_MON_IFNAME, o, sizeof(o));
        check("a recovered psk-mon0 is put back as wlan%d (the kernel's next free wlanN)",
              strcmp(o, "wlan%d") == 0);
        n = tune_msg_new_station(m, sizeof(m), 0x1c, 11, 0, o);
        check("that station's message is built", n > 0 && genl_cmd(m, n) == NL80211_CMD_NEW_INTERFACE);
    }

    printf("capture_tune_test: %d failure(s)\n", failed);
    return failed ? 1 : 0;
}
