/*
 * PacketShark: what a MIRROR capture leaves of the interface (ADR-016
 * amendment 12, rule 87).
 *
 * The kernel takes promiscuous mode back when the capture's socket closes,
 * however the helper ends. This looks: the interface's flags are read before
 * START and after the capture's end (a read of sysfs; nothing is set, and
 * the shell could not). It outlives the app's screen, as a capture's end may
 * come after it.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_PROMISC_H
#define PSK_PROMISC_H

#include <stdbool.h>
#include <stddef.h>

#define PSK_PROMISC_WAIT_MS 1500 /* from the end asked for: the helper has a moment to go */
#define PSK_PROMISC_POLL_MS 100

/* Whether MIRROR is offered: PPC_MIRROR (ppc_proto.h), 0 in every shipped
 * build; the app's own test turns it on. The helper has its own say. */
extern bool psk_mirror_offered;

/* 1 promiscuous, 0 not, -1 not known (no such interface). */
int psk_promisc_read(const char *iface);

/* A MIRROR capture starts on iface: remembers how the interface was. */
void psk_promisc_begin(const char *iface);
/* It has ended, or was told to: looked at until it is clear, or
 * PSK_PROMISC_WAIT_MS have passed. Nothing when none had begun. */
void psk_promisc_ended(void);
/* What was found, for setup: "" when there is nothing to say. Kept until
 * the next begin, or until the interface is found clear. */
const char *psk_promisc_said(void);

/* The interfaces' folder, for the tests: NULL is /sys/class/net. */
void psk_promisc_root(const char *dir);

#endif
