/*
 * The AIR tuner (ADR-016 amendment 4, rule 27): the one process that may
 * change a monitor radio's channel.
 *
 *   pos-capture tune <iface> <plan>
 *
 * Started by pos-capture for an AIR capture, before pos-capture's own
 * privilege drop, with its stdin a pipe from the helper (end of file: stop)
 * and its stdout a pipe to it (status lines). It never reads a frame.
 *
 * As root it checks the adapter (a driver verified for monitor mode, the
 * interface down: not in use), deletes the adapter's interface, adds the
 * monitor interface psk-mon0 and brings it up. Then it keeps CAP_NET_ADMIN
 * alone, sets no_new_privs and installs its own system call filter, and
 * runs the plan: one channel, or a list hopped in order. When its input
 * ends, it is told to stop (SIGTERM) or its parent dies, it deletes
 * psk-mon0, puts the adapter's interface back under its old name (down)
 * and ends.
 *
 * It sends nl80211 commands of four kinds only: family lookup, new
 * interface (monitor, or the station put back), delete interface, set
 * channel. Never a frame, a scan, an association (tests/packetshark_lint.sh).
 *
 * Lines it writes:
 *   ready <ifname>
 *   ch <freq_mhz> <width> <prev_freq_mhz> <prev_dwell_ms>
 *   err <code> <text>
 *   restored
 *   gone        (the adapter left; nothing to put back)
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef CAPTURE_TUNE_H
#define CAPTURE_TUNE_H

#include <stddef.h>
#include <stdint.h>

#define TUNE_MON_IFNAME "psk-mon0"
/* The name a recovered adapter's station is put back under: the kernel
 * gives the next free wlanN (mac80211 calls dev_alloc_name on it). */
#define TUNE_STATION_PATTERN "wlan%d"

/* The adapter's own interface name to put back at the end: iface itself,
 * or, when iface is a psk-mon0 left by a tuner killed outright (recovery,
 * rule 27), TUNE_STATION_PATTERN. */
void tune_orig_name(const char *iface, char *out, size_t n);

/* The drivers whose monitor mode has been verified on hardware
 * (docs/hardware/USB_WIFI_MONITOR_GATE.md). 1 when listed. */
int tune_driver_ok(const char *driver);

/* The frequency to tune and the centre of its block for a channel and a
 * width (20, 40, 80 MHz). 0, or -1 when that width has no block there. */
int tune_chan_freqs(unsigned chan, unsigned width, uint32_t *freq, uint32_t *center1);

/* Generic netlink messages, built into buf (max bytes); each returns the
 * length, or 0 when it does not fit. Exposed for tests/capture_tune_test.c. */
size_t tune_msg_get_family(uint8_t *buf, size_t max, uint32_t seq);
size_t tune_msg_new_monitor(uint8_t *buf, size_t max, uint16_t family, uint32_t seq, uint32_t wiphy, const char *ifname);
size_t tune_msg_new_station(uint8_t *buf, size_t max, uint16_t family, uint32_t seq, uint32_t wiphy, const char *ifname);
size_t tune_msg_del_iface(uint8_t *buf, size_t max, uint16_t family, uint32_t seq, uint32_t ifindex);
size_t tune_msg_set_channel(uint8_t *buf, size_t max, uint16_t family, uint32_t seq, uint32_t ifindex, uint32_t freq,
                            unsigned width, uint32_t center1);

/* After a channel change failed with rc (a negative errno), the fails-th in
 * a row, on a plan of plan_n channels: 1 when the capture ends (the adapter
 * gone, or a whole round refused, at least three), 0 when that channel is
 * skipped for one dwell. */
int tune_fail_ends(int rc, int fails, unsigned plan_n);

/* At the end, whether the adapter's own interface is made again: not when
 * deleting the monitor interface said ENODEV (del_rc) or a channel change
 * did (adapter_gone): the adapter was unplugged, and a station made while
 * the kernel unregisters it is orphaned. 1 when it is put back. */
int tune_put_back(int del_rc, int adapter_gone);

/* The command: never returns to the caller's main loop. Exit codes: 0 done
 * and restored, 1 failure (the err line says what), 2 usage. */
int capture_tune_main(int argc, char **argv);

#endif
