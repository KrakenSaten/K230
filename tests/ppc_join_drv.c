/*
 * A capture source opened and held, for tests/ppc_source_join_test.sh
 * (PORT's receive-side memberships, ADR-016 amendment 7 rule 42):
 *
 *   ppc_join_drv backend       the capture backend of this build: pcap, none
 *   ppc_join_drv open <spec>   opens <spec> as the helper does (HEADERS, not
 *                              promiscuous, no capture filter) and says
 *                              "joined <hex>" (ppc_source_joined()) or
 *                              "error <code> <why>"; then, from stdin:
 *                                close  closes the source: "closed <hex>"
 *                                quit   ends
 *
 * It holds the source as the helper would, without dropping privileges:
 * what the test looks at is the kernel's list of the interface's groups
 * (/proc/net/dev_mcast) while it is open, after close and after kill -9.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketpcap/ppc_source.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    struct ppc_open_opts o;
    struct ppc_source s;
    enum ppc_open_err e;
    char line[64];
    int open = 0;

    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc == 2 && strcmp(argv[1], "backend") == 0) {
        printf("%s\n", ppc_source_backend());
        return 0;
    }
    if (argc != 3 || strcmp(argv[1], "open") != 0) {
        fprintf(stderr, "usage: ppc_join_drv backend | open <spec>\n");
        return 2;
    }
    memset(&o, 0, sizeof(o));
    o.keep = PPC_KEEP_HEADERS;
    o.promisc = 0;
    o.cfilter = PPC_CFILTER_ALL;
    e = ppc_source_open(&s, argv[2], &o);
    if (e != PPC_OPEN_OK) {
        printf("error %s %s\n", ppc_open_err_code(e), s.err);
        return 1;
    }
    open = 1;
    printf("joined %02x\n", (unsigned)ppc_source_joined(&s));
    while (fgets(line, sizeof(line), stdin)) {
        if (strncmp(line, "close", 5) == 0 && open) {
            ppc_source_close(&s);
            open = 0;
            printf("closed %02x\n", (unsigned)ppc_source_joined(&s));
        } else if (strncmp(line, "quit", 4) == 0) {
            break;
        }
    }
    if (open) {
        ppc_source_close(&s);
    }
    return 0;
}
