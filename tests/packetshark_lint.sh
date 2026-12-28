#!/bin/bash
# PacketShark's boundaries (docs/apps/PACKETSHARK.md, ADR-016 accepted),
# held statically. tests/pos_capture_test.sh and the session and app tests
# hold the same rules at run time.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
cd "$(dirname "$0")/.." || exit 1
failed=0
check() { if [ "$2" -eq 1 ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }
# Source without comments, so a rule may be named in prose.
code() { grep -vE '^[[:space:]]*(/\*|\*|//)' "$@" 2>/dev/null | sed 's|/\*.*\*/||'; }

C=core/pocketpcap
H=tools/capture/pos_capture.c
A=apps/packetshark
ALL="$C/*.c $C/*.h $H $A/*.c $A/*.h $A/ui/*.c $A/ui/*.h"

# ---- receive only (ADR-016 rule 2, PRODUCT_SPEC S8) ------------------------------
# PORT's receive-side multicast memberships in the live source are the one
# PACKET_MR_ allowed (amendment 7, rule 42).
others=$(ls $ALL 2>/dev/null | grep -vx "$C/ppc_source_pcap.c")
hits=$({ code $others; code $C/ppc_source_pcap.c | grep -v 'PACKET_MR_MULTICAST'; } |
       grep -nE '\b(pcap_inject|pcap_sendpacket|sendto|sendmsg|sendmmsg)\(|PACKET_MR_|SOCK_RAW|AF_PACKET|ETH_P_ALL')
check "nothing can transmit a frame: no inject, sendto, sendmsg or raw socket of our own" \
    "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(grep -lE '\bsend\(' $ALL 2>/dev/null | sort | tr '\n' ' ')
check "send() only on the helper's own socketpair ($hits)" \
    "$([ "$hits" = "$A/psk_session.c $H " ] && echo 1 || echo 0)"
hits=$(grep -lE '#include <pcap' $ALL 2>/dev/null | tr '\n' ' ')
check "libpcap is included in one file only ($hits)" \
    "$([ "$hits" = "$C/ppc_source_pcap.c " ] && echo 1 || echo 0)"
hits=$(code $C/ppc_source_pcap.c | grep -nE 'pcap_set_promisc\([^,]+, *1\)')
check "promiscuous mode is never forced on: it is the caller's choice" "$([ -z "$hits" ] && echo 1 || echo 0)"

# ---- PORT: receive-side memberships (ADR-016 amendment 7, rule 42) ---------------
# Six link-layer groups on the capture socket, in the source's open, before
# the helper drops its privileges; nothing else asked of the adapter.
P=$C/ppc_source_pcap.c
with_code() { # pattern files...: the files whose code (comments aside) matches
    local pat=$1 f
    shift
    for f in "$@"; do code "$f" | grep -qE "$pat" && echo "$f"; done | tr '\n' ' '
}
hits=$(with_code 'PACKET_ADD_MEMBERSHIP|PACKET_DROP_MEMBERSHIP|PACKET_MR_|SOL_PACKET' \
       $(ls $ALL tools/capture/*.c tools/capture/*.h 2>/dev/null | sort -u))
check "PORT: link-layer memberships are asked for in the live source alone ($hits)" \
    "$([ "$hits" = "$P " ] && echo 1 || echo 0)"
hits=$(code $P | grep -oE '\bPACKET_[A-Z_]+' | sort -u | tr '\n' ' ')
check "PORT: only PACKET_ADD_MEMBERSHIP of PACKET_MR_MULTICAST, never promiscuous, all-multicast or unicast ($hits)" \
    "$([ "$hits" = "PACKET_ADD_MEMBERSHIP PACKET_MR_MULTICAST " ] &&
       [ "$(code $P | grep -cE '\bsetsockopt\(')" = "1" ] &&
       code $P | grep -qE 'setsockopt\(fd, SOL_PACKET, PACKET_ADD_MEMBERSHIP, &mr, sizeof\(mr\)\)' &&
       code $P | grep -qE 'mr\.mr_type = PACKET_MR_MULTICAST;' && code $P | grep -qE 'mr\.mr_alen = 6;' &&
       code $P | grep -qE 'memcpy\(mr\.mr_address, port_groups\[i\], 6\);' && echo 1 || echo 0)"
groups=$(code $P | awk '/port_groups\[6\]\[6\] = \{/ { on = 1; next } on && /^\};/ { on = 0 } on' | tr -d ' \t\n')
check "PORT: the six groups of rule 42 in PPC_PJ_* order, and no other" \
    "$([ "$groups" = "{0x01,0x80,0xc2,0x00,0x00,0x00},{0x01,0x80,0xc2,0x00,0x00,0x03},{0x01,0x80,0xc2,0x00,0x00,0x0e},{0x01,0x00,0x0c,0xcc,0xcc,0xcc},{0x01,0x00,0x0c,0xcc,0xcc,0xcd},{0x33,0x33,0x00,0x01,0x00,0x02}," ] &&
       echo 1 || echo 0)"
hits=$(code $ALL | grep -nE '\b(IFF_PROMISC|IFF_ALLMULTI|SIOCADDMULTI|SIOCSIFFLAGS|PACKET_MR_PROMISC|PACKET_MR_ALLMULTI)\b')
check "PORT: no promiscuous or all-multicast flag and no interface-wide multicast address of our own" \
    "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
open_at=$(code $H | grep -nE 'e = ppc_source_open\(&h->src, spec, &o\);' | head -1 | cut -d: -f1)
drop_at=$(code $H | grep -nE 'if \(drop_privileges\(h, why, sizeof\(why\)\) != 0\)' | head -1 | cut -d: -f1)
check "PORT: the memberships are made in the source's open, on wired Ethernet only, before the helper drops its privileges" \
    "$([ "$(code $P | grep -cE '\bport_join\(')" = "2" ] &&
       code $P | awk '/^enum ppc_open_err ppc_source_open_live\(/ { on = 1 } on && /port_join\(/ { n++ } on && /^}/ { on = 0 }
                      END { exit n == 1 ? 0 : 1 }' &&
       code $P | grep -qE 'if \(!ps->air && pcap_datalink\(ps->p\) == DLT_EN10MB && !iface_wireless\(o->iface\)\)' &&
       [ -n "$open_at" ] && [ -n "$drop_at" ] && [ "$open_at" -lt "$drop_at" ] && echo 1 || echo 0)"

# ---- MIRROR (ADR-016 amendment 12) ------------------------------------------------
# Held off in the helper as well as in the app: PPC_MIRROR is 0 unless a build
# says otherwise, and nothing that makes an image says so. The helper refuses
# before it makes or opens anything, and never on Wi-Fi.
check "MIRROR: off by default, and no file that builds an image turns it on" \
    "$(grep -A1 '^#ifndef PPC_MIRROR$' $C/ppc_proto.h | grep -qx '#define PPC_MIRROR 0' && grep -qx 'PPC_MIRROR ?= 0' Makefile &&
       grep -qE '^option\(POCKETOS_PPC_MIRROR .* OFF\)$' ui/shell/CMakeLists.txt &&
       ! git grep -lE 'PPC_MIRROR(=| +)(1|ON)' -- ':!tests' ':!docs' ':!Makefile' ':!.github' ':!ui/shell/CMakeLists.txt' 2>/dev/null | grep -q . && echo 1 || echo 0)"
check "MIRROR: the helper refuses a promiscuous start of a build without it, before the lock, a table or the source" \
    "$(sed -n '/^static void cmd_start(/,/^}/p' $H | grep -n 'if (c->promisc && !PPC_MIRROR) {\|h->lock_fd = take_lock();\|ppc_store_init(\|ppc_source_open(' |
       cut -d: -f2- | tr '\n' ' ' | grep -q 'if (c->promisc && !PPC_MIRROR) {.*take_lock().*ppc_store_init(.*ppc_source_open(' && echo 1 || echo 0)"
check "MIRROR: refused on Wi-Fi before the interface is opened" \
    "$(code $P | grep -n 'if (o->promisc && iface_wireless(o->iface)) {\|pcap_create(o->iface' | cut -d: -f2- | tr '\n' ' ' |
       grep -q 'if (o->promisc && iface_wireless(o->iface)) {.*pcap_create(o->iface' && echo 1 || echo 0)"
hits=$(code $C/ppc_mirror.c | grep -nE '\b(malloc|calloc|realloc|printf|snprintf|sprintf|time|clock_gettime)\(')
check "MIRROR: the copies' table is fixed: no allocation, text or clock" "$([ -f $C/ppc_mirror.c ] && [ -z "$hits" ] && echo 1 || echo 0)"
check "protocol 22 (AIR's health): one line, eight fields, a kind of evidence (21 brought server names)" \
    "$(grep -qE '^#define PPC_PROTO_VERSION 22 ' $C/ppc_proto.h && echo 1 || echo 0)"
hits=$(grep -rniE 'evil.?twin|\brogue\b|\bfake (ap|access|network)|\battack' $C/ppc_air.[ch] $A/psk_air.[ch] $A/ui/psk_netview.c)
check "AIR's facts are never a verdict: no attack, rogue, evil twin or fake (ADR-016 amendment 17, rule 114)" \
    "$([ -z "$hits" ] && echo 1 || echo 0)"
check "AIR's facts name no station (rule 116)" \
    "$(! sed -n '/^struct ppc_air_fact {/,/^};/p' $C/ppc_air.h | grep -qiE 'sta|mac' && echo 1 || echo 0)"

# REFERENCE (ADR-016 amendment 14, rules 99-103): the core is pure and links
# into the helper alone; the shell asks by a place's name and opens no file.
hits=$(code $C/ppc_ref.c | grep -nE '\b(malloc|calloc|realloc|fopen|open|openat|read|write|unlink|rename|socket|time|clock_gettime|localtime|getenv)\(|goto')
check "REFERENCE: its core opens, allocates and asks the clock nothing" "$([ -f $C/ppc_ref.c ] && [ -z "$hits" ] && echo 1 || echo 0)"
check "REFERENCE: its reader and its comparison stay out of the shell" \
    "$(! grep -q 'ppc_ref\.c' ui/shell/CMakeLists.txt && ! grep -rqE 'ppc_ref\.h|cJSON' $A/psk_ref.c $A/ui/psk_refview.c && echo 1 || echo 0)"
check "REFERENCE: generated or replayed packets are kept as one by the test build alone" \
    "$(sed -n -E '/^static const char \*ref_put\(/,/^}/p' $H | sed -n '/^#if !POS_CAPTURE_TEST_HOOKS$/,/^#endif$/p' |
       grep -q 'h->reopen ? h->reopen_rr.live != 1 : !h->src.live' && echo 1 || echo 0)"

# DNS over TCP (phase 6): fixed tables, and only lengths and headers are read.
hits=$(code $C/ppc_dnstcp.c | grep -nE '\b(malloc|calloc|realloc|free|printf|snprintf|sprintf|time|clock_gettime|open|read|write)\(|\bwhile *\(1\)|\bfor *\(;;\)|goto')
check "DNS over TCP: its table is fixed: no allocation, text, file or clock" "$([ -f $C/ppc_dnstcp.c ] && [ -z "$hits" ] && echo 1 || echo 0)"

# Server names (ADR-016 amendment 16, rules 105 to 108).
hits=$(code $C/ppc_sni.c | grep -nE '\b(malloc|calloc|realloc|free|printf|snprintf|sprintf|time|clock_gettime|open|read|write)\(|\bwhile *\(1\)|\bfor *\(;;\)|goto')
check "server names: the reader's table is fixed: no allocation, text, file or clock" "$([ -f $C/ppc_sni.c ] && [ -z "$hits" ] && echo 1 || echo 0)"
hits=$(for f in ppc_report ppc_reread ppc_export ppc_rec ppc_hist ppc_rjournal ppc_evid ppc_intel ppc_ref ppc_pcapng ppc_live; do
    [ -f $C/$f.c ] && code $C/$f.c | grep -nE 'ppc_sni|(->|\.)(asked|not_asked|asked_seq)\b' | sed "s/^/$f: /"; done
    code $A/psk_remote.c $A/psk_bg.c $A/psk_ref.c $A/psk_xout.c | grep -nE '(->|\.)(asked|not_asked|asked_seq)\b')
check "server names: none reaches a record, an export, a recording, a reference, the live stream or a companion" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
check "server names: read only when \`names\` came before the start, and never in a recording, AIR, live or a reopened capture" \
    "$([ "$(code $H | grep -c 'ppc_flow_ask_names(')" = "1" ] && code $H | grep -q 'if (h->names && ppc_flow_ask_names(h->flow) != 0)' &&
       code $H | grep -qF 'if (h->names && (c->rec || c->air || h->live_token[0] || h->reopen || h->hread))' && echo 1 || echo 0)"
check "server names: off after every capture, and never a companion's or an SSH session's to ask for" \
    "$([ "$(code $A/psk_app.c | grep -cE '^ *a->names = false;')" = "3" ] &&
       code $A/psk_app.c | grep -qF '!a->run_live && !a->by_companion;' && echo 1 || echo 0)"

# ---- the hot path ---------------------------------------------------------------
hits=$(code $C/ppc_decode.c $C/ppc_stats.c | grep -nE '\b(s?n?printf|fprintf|puts|malloc|calloc|realloc|free)\(')
check "the decoder and the statistics format no text and allocate nothing" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $C/ppc_store.c | grep -cE '\bmalloc\(')
check "the store allocates in one place, at init (2 calls)" "$([ "$hits" = "2" ] && echo 1 || echo 0)"
hits=$(code $C/ppc_decode.c | grep -nE '\bwhile *\(1\)|\bfor *\(;;\)|goto')
check "the decoder has no unbounded loop and no goto" "$([ -z "$hits" ] && echo 1 || echo 0)"
hits=$(code $C/ppc_view.c | grep -cE '\b(malloc|calloc|realloc)\(')
check "the list's view allocates in one place, at init (M5)" "$([ "$hits" = "1" ] && echo 1 || echo 0)"
hits=$(code $C/ppc_dissect.c | grep -nE '\b(malloc|calloc|realloc|free)\(|\bwhile *\(1\)|\bfor *\(;;\)|goto')
check "the dissector allocates nothing and has no unbounded loop or goto (M6)" "$([ -z "$hits" ] && echo 1 || echo 0)"
hits=$(code $C/ppc_decode.c $C/ppc_stats.c $C/ppc_store.c | grep -nE 'ppc_dissect|ppc_view_')
check "the capture path calls neither the view nor the dissector" "$([ -z "$hits" ] && echo 1 || echo 0)"

# ---- layering --------------------------------------------------------------------
hits=$(grep -lE 'lvgl|lv_obj|lv_label|lv_timer' $C/*.[ch] $H $A/psk_session.[ch] $A/psk_model.[ch] $A/psk_net.[ch] \
       $A/psk_ev.[ch] $A/psk_port.[ch] $A/psk_flow.[ch] 2>/dev/null)
check "the library, the helper, the session, the model and its words are free of LVGL" "$([ -z "$hits" ] && echo 1 || echo 0)"
hits=$(code $A/*.c $A/*.h $A/ui/*.c $A/ui/*.h | grep -nE '#include "(pocketpcap/)?(ppc_decode|ppc_store|ppc_stats|ppc_source|ppc_pcapfile|ppc_format)\.h"')
check "the app includes nothing of the capture library but the protocol" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(grep -oE 'core/pocketpcap/[a-z_]+\.c' ui/shell/CMakeLists.txt | sort -u | tr '\n' ' ')
check "the shell links only ppc_proto.c of core/pocketpcap ($hits)" \
    "$([ -z "$hits" ] || [ "$hits" = "core/pocketpcap/ppc_proto.c " ] && echo 1 || echo 0)"
hits=$(code $A/*.c $A/ui/*.c | grep -nE '\b(socket|connect|bind|accept|getaddrinfo)\(')
check "the app opens no network socket (only the helper's socketpair)" "$([ -z "$hits" ] && echo 1 || echo 0)"
hits=$(code $A/psk_app.c $A/psk_model.c $A/ui/*.c | grep -nE '\b(fopen|open|openat|unlink|rename|mkdir|opendir|fork|exec[lv]p?e?)\(')
check "the screens and the model never touch files or start processes" "$([ -z "$hits" ] && echo 1 || echo 0)"
hits=$(code $A/psk_saves.c | grep -nE '\b(fopen|open|openat|read|pread|fread|rename|mkdir|unlink|system|fork|exec[lv]p?e?)\(')
check "the saved captures are listed and deleted, never opened or read by the shell (M8; R5 reopens through the helper)" \
    "$([ -z "$hits" ] && [ "$(code $A/psk_saves.c | grep -cE '\bunlinkat\(')" = "1" ] &&
       code $A/psk_saves.c | grep -q 'AT_SYMLINK_NOFOLLOW' && code $A/psk_saves.c | grep -q 'ppc_save_name_ok(name)' &&
       echo 1 || echo 0)"
# R5: a saved capture is reopened by the helper alone, by its name, through
# the captures folder's descriptor; the record reader is the helper's only.
check "R5: the shell asks for a name only, the helper opens saved files only through the folder, never by a path" \
    "$(code $A/psk_session.c | grep -q 'ppc_cmd_format_reopen(line, sizeof(line), name)' &&
       sed -n -E '/^static int open_saved\(/,/^}/p' $H | grep -q 'openat(dirfd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NOCTTY | O_NONBLOCK)' &&
       sed -n -E '/^static int open_saved\(/,/^}/p' $H | grep -q 'sb.st_nlink != 1' &&
       [ "$(code $H | grep -cE '\bopen_saved\(h->cap_dirfd, ')" = "3" ] && echo 1 || echo 0)"
check "R5: the record is read back in the helper alone, never in the shell" \
    "$(! grep -rq 'ppc_reread' $A ui/shell/CMakeLists.txt && grep -q 'ppc_reread_parse(rec_buf' $H && echo 1 || echo 0)"
hits=$(code $A/psk_app.c | grep -nE 'case (LV_KEY_ENTER|. .|.s.):' -A3 | grep -E 'PSK_ACT_START|psk_sheet_answer|psk_saves_delete')
check "no key starts a capture, answers a sheet or deletes a file (ADR-016 rule 1)" "$([ -z "$hits" ] && echo 1 || echo 0)"
hits=$(grep -rlE '\bfork\(' $A $C tools/capture --include='*.c' | sort | tr '\n' ' ')
check "only the session starts a process, and the helper its AIR tuner and a recording's writer ($hits)" \
    "$([ "$hits" = "$A/psk_session.c tools/capture/capture_rec.c $H " ] && echo 1 || echo 0)"
# AIR (ADR-016 amendment 4, rule 27): the helper's one fork is the tuner's,
# in tuner_start, before the privilege drop; it runs this same program's
# `tune` command and nothing else.
tbody() { sed -n -E '/^static int tuner_start\(/,/^}/p' $H; }
check "AIR: the helper forks once, in tuner_start, and executes only itself as the tuner" \
    "$([ "$(code $H | grep -cE '\bfork\(')" = "1" ] && [ "$(tbody | grep -cE '\bfork\(')" = "1" ] &&
       [ "$(code $H | grep -cE '\bexec[lv]p?e?\(')" = "1" ] &&
       tbody | grep -q 'execl("/proc/self/exe", "pos-capture", "tune", iface, pl, (char \*)NULL);' && echo 1 || echo 0)"
TU=tools/capture/capture_tune.c
check "AIR: the tuner sends four kinds of nl80211 message only (rule 23): family, new and delete interface, channel" \
    "$([ "$(code $TU | grep -oE 'NL80211_CMD_[A-Z_]+' | sort -u | tr '\n' ' ')" = \
        "NL80211_CMD_DEL_INTERFACE NL80211_CMD_NEW_INTERFACE NL80211_CMD_SET_WIPHY " ] &&
       [ "$(code $TU | grep -oE 'CTRL_CMD_[A-Z_]+' | sort -u | tr '\n' ' ')" = "CTRL_CMD_GETFAMILY " ] && echo 1 || echo 0)"
check "AIR: the tuner never transmits, scans or associates (no frame, scan, connect, auth, join or AP command)" \
    "$(! grep -qE 'NL80211_CMD_(FRAME|ACTION|TRIGGER_SCAN|START_SCHED_SCAN|CONNECT|AUTHENTICATE|ASSOCIATE|DEAUTHENTICATE|DISASSOCIATE|JOIN_IBSS|JOIN_MESH|START_AP|NEW_BEACON|SET_BEACON|REMAIN_ON_CHANNEL|PROBE_CLIENT|TDLS_MGMT|EXTERNAL_AUTH|CONTROL_PORT_FRAME)\b' $TU &&
       ! grep -qE '\b(pcap_inject|pcap_sendpacket)\(' $TU $H && echo 1 || echo 0)"
check "AIR: the tuner keeps CAP_NET_ADMIN alone, sets no_new_privs and installs its filter before it runs the plan" \
    "$(code $TU | grep -q 'data\[0\].effective = data\[0\].permitted = 1u << CAP_NET_ADMIN;' &&
       code $TU | grep -q 'PR_SET_NO_NEW_PRIVS' && code $TU | grep -q 'SECCOMP_SET_MODE_FILTER' &&
       sed -n -E '/^int capture_tune_main\(/,/^}/p' $TU | grep -n 'confine()\|say("ready' | cut -d: -f2- | tr '\n' ' ' |
         grep -q 'confine().*say("ready' && echo 1 || echo 0)"
check "AIR: a verified driver only (rule 22): rtw_8822bu, the one the gate validated" \
    "$(sed -n -E '/^int tune_driver_ok\(/,/^}/p' $TU | grep -q 'static const char \*const verified\[\] = { "rtw_8822bu" };' &&
       echo 1 || echo 0)"
check "AIR: the station pseudonyms are made before anything reads the copy, from a key drawn at START and never logged" \
    "$(sed -n -E '/^void ppc_air_decode\(/,/^}/p' $C/ppc_air.c | grep -q 'ppc_air_pseudonym(key, m, m);' &&
       code $H | grep -q 'getrandom(key, sizeof(key), 0)' && code $H | grep -q 'memset(key, 0, sizeof(key));' &&
       ! code $H | grep -E 'LOG_[A-Z]+\(' | grep -qiE 'ssid|bssid|mac|key' && echo 1 || echo 0)"
check "AIR: the fake tuner exists in the test build alone" \
    "$([ "$(cat $H $TU | grep -c 'getenv("POS_CAPTURE_TEST_TUNER")')" = "2" ] &&
       sed -n '/^#if POS_CAPTURE_TEST_HOOKS$/,/^#endif$/p' $H | grep -q 'getenv("POS_CAPTURE_TEST_TUNER")' &&
       sed -n '/^#if POS_CAPTURE_TEST_HOOKS$/,/^#endif$/p' $TU | grep -q 'getenv("POS_CAPTURE_TEST_TUNER")' &&
       grep -q '^#define POS_CAPTURE_TEST_HOOKS 0$' $TU && echo 1 || echo 0)"

# ---- nothing written (D10, ADR-016 rules 8-9) -------------------------------------
hits=$(code $H $C/*.c | grep -nE 'O_CREAT|fopen\([^)]*"[wa]')
check "the helper creates files in two places: its lock, and SAVE's files, new and never followed (M8)" \
    "$([ "$(echo "$hits" | grep -c .)" = "2" ] && echo "$hits" | grep -q 'O_RDWR | O_CREAT' &&
       echo "$hits" | grep -q 'O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600' && echo 1 || echo 0)"
[ "$(echo "$hits" | grep -c .)" != "2" ] && echo "$hits" | head -5
# R1.0: SAVE makes two files through that one place, the capture and its
# session record, both under a part name, renamed when whole; the record is
# made by nothing but SAVE's last step. EVIDENCE OUT (ADR-016 amendment 9,
# proposed, rule 53): an export is the one other file, made through the same
# place under its own part name, by the export command alone.
# Amendment 14: a place's reference, made by ref.save alone, is the last one.
hits=$(code $H | grep -nE '\bsave_create\(h, ' | grep -vE 'save_create\(h, (h->(save_part|rec_part|xp_part)|part)\)')
check "SAVE creates the capture and its record, an export its file, ref.save a reference, and nothing else (amendments 9, 14)" \
    "$([ -z "$hits" ] && [ "$(code $H | grep -cE 'save_create\(h, h->save_part\)')" = "1" ] &&
       [ "$(code $H | grep -cE 'save_create\(h, h->xp_part\)')" = "1" ] &&
       sed -n -E '/^static void cmd_export\(/,/^}/p' $H | grep -q 'h->xp_fd = save_create(h, h->xp_part);' &&
       code $H | grep -q 'openat(h->cap_dirfd, part, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600)' &&
       [ "$(code $H | grep -cE 'save_create\(h, part\)')" = "1" ] &&
       sed -n -E '/^static const char \*ref_put\(/,/^}/p' $H | grep -q 'fd = save_create(h, part);' &&
       [ "$(code $H | grep -cE '\brec_write\(h, ')" = "1" ] &&
       sed -n -E '/^static void save_step\(/,/^}/p' $H | grep -q 'rec_write(h, &rec_code)' && echo 1 || echo 0)"
hits=$(code $H | grep -nE 'ppc_report_write\(' | grep -vE 'ppc_report_write\(&in, rec_buf, sizeof\(rec_buf\)\)')
check "the record is written only into its bounded buffer, and from there only to its part file" \
    "$([ -z "$hits" ] && [ "$(code $H | grep -cE 'rec_buf \+ off')" = "1" ] && echo 1 || echo 0)"
hits=$(code $H | grep -nE 'ppc_pcap_write_(header|record)\(' | grep -vE 'save_fd')
check "packets are written to SAVE's file and nowhere else" "$([ -z "$hits" ] && echo 1 || echo 0)"
hits=$(code $H | grep -cE 'case PPC_CMD_SAVE:')
check "only the save command starts a save" \
    "$([ "$hits" = "1" ] && [ "$(code $H | grep -cE '\bcmd_save\(h, &c\)')" = "1" ] && echo 1 || echo 0)"
hits=$(code $C/ppc_decode.c $C/ppc_signals.c | grep -nE '\b(malloc|calloc|realloc|printf|snprintf|sprintf)\(')
check "the findings allocate once, at init, and format nothing (M7)" \
    "$([ "$(echo "$hits" | grep -c .)" = "1" ] && echo "$hits" | grep -q 'calloc(flows' && echo 1 || echo 0)"
# The network intelligence (M12.1) by the same rules: one allocation, no
# text, no loop without a bound; and passive, as everything here is.
hits=$(code $C/ppc_net.c | grep -nE '\b(malloc|calloc|realloc|printf|snprintf|sprintf)\(')
check "the network intelligence allocates once, at init, and formats nothing (M12.1)" \
    "$([ "$(echo "$hits" | grep -c .)" = "1" ] && echo "$hits" | grep -q 'nt->mem = calloc(1, PPC_NET_HOSTS' && echo 1 || echo 0)"
hits=$(code $C/ppc_net.c | grep -nE '\bwhile *\(1\)|\bfor *\(;;\)|goto|#include <(sys/socket|netinet|arpa|unistd)')
check "it has no unbounded loop, no goto, and nothing of a socket in it" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $A/*.c $A/ui/*.c | grep -cE 'psk_session_net\(')
# (PORT: once more when the PORT tab opens, for the IPv4 router its ROUTERS
# names - once, never each second.)
check "its lists are asked for in one place, while the overview or its sheet shows (psk_session.c's definition aside)" \
    "$([ "$hits" = "2" ] && sed -n -E '/^static void net_poll\(/,/^}/p' $A/psk_app.c | grep -q 'psk_session_net(a->session, a->model)' &&
       sed -n -E '/^static void net_poll\(/,/^}/p' $A/psk_app.c | grep -q 'if ((!wanted && !port_once) || !psk_capture_present(a)) {' &&
       sed -n -E '/^static void net_poll\(/,/^}/p' $A/psk_app.c | grep -q 'bool port_once = psk_port_shown(a) && !m->air && a->net_due;' &&
       sed -n -E '/^static void net_poll\(/,/^}/p' $A/psk_app.c |
           grep -q 'if (!a->net_due && !(running && now - a->net_sent_ms >= PSK_NET_REFRESH_MS)) {' && echo 1 || echo 0)"
# Marks and their evidence (N1.0, docs/apps/PACKETSHARK.md §4d) by the same
# rules: one allocation, no text, no loop without a bound, nothing of a
# socket; and it keeps figures and addresses, never a packet's bytes or a
# name it carried (HEADERS).
hits=$(code $C/ppc_evid.c | grep -nE '\b(malloc|calloc|realloc|printf|snprintf|sprintf)\(')
check "the evidence history allocates once, at init, and formats nothing (N1.0)" \
    "$([ "$(echo "$hits" | grep -c .)" = "1" ] && echo "$hits" | grep -q 'ev->mem = calloc(1, ' && echo 1 || echo 0)"
hits=$(code $C/ppc_evid.c | grep -nE '\bwhile *\(1\)|\bfor *\(;;\)|goto|#include <(sys/socket|netinet|arpa|unistd|time)')
check "it has no unbounded loop, no goto, no clock of its own and nothing of a socket in it" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(sed -n '/^struct ppc_ev_obs {/,/^};/p' $C/ppc_evid.h | grep -E ';' |
       grep -vE '^[[:space:]]*uint(8|32)_t [a-z0-9_]+(\[[0-9]\])?;[[:space:]]*(/\*.*)?$|^};')
check "an observation is 32 bytes of figures and addresses: no text, no bytes of the packet" \
    "$([ -z "$hits" ] && code $C/ppc_evid.h | grep -q "sizeof(struct ppc_ev_obs) == 32" && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $C/ppc_evid.c | grep -nE 'qname|->name\b|payload|->data\b|ppc_store_copy|ppc_dissect')
check "nothing of a DNS name or a payload reaches the history" "$([ -z "$hits" ] && echo 1 || echo 0)"
hits=$(code $A/*.c $A/ui/*.c | grep -cE 'psk_session_evid\(')
check "a mark's evidence is asked for in one function, and never while its page does not show" \
    "$([ "$hits" = "2" ] && sed -n -E '/^static void ev_ask\(/,/^}/p' $A/psk_app.c | grep -q 'psk_session_evid(a->session, a->model, a->ev_id)' &&
       sed -n -E '/^static void ev_poll\(/,/^}/p' $A/psk_app.c | grep -q 'if ((!psk_evp_shown(a) && !a->mark_wait) || !psk_capture_present(a)) {' &&
       echo 1 || echo 0)"
# The intelligence engine's first slice (N1.1, docs/apps/packetshark/neural/N1.1.md)
# by the same rules: one allocation, no text, no clock, no loop without a
# bound, nothing of a socket, no byte of a packet; and host-only until its
# hook, protocol and screen are approved.
hits=$(code $C/ppc_intel.c | grep -nE '\b(malloc|calloc|realloc|printf|snprintf|sprintf|fprintf|puts)\(')
check "the intelligence engine allocates once, at init, and formats nothing (N1.1)" \
    "$([ "$(echo "$hits" | grep -c .)" = "1" ] && echo "$hits" | grep -q 'in->mem = calloc(1, ppc_intel_bytes());' &&
       echo 1 || echo 0)"
hits=$(code $C/ppc_intel.c | grep -nE '\bwhile *\(1\)|\bfor *\(;;\)|goto|#include <(sys/socket|netinet|arpa|unistd|time)|\b(clock_gettime|gettimeofday|time)\(')
check "it has no unbounded loop, no goto, no clock of its own and nothing of a socket in it" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $C/ppc_intel.c | grep -nE 'qname|->name\b|payload|->data\b|ppc_store_copy|ppc_dissect|->mac\b|->ip2?\b')
check "nothing of a packet's bytes, a name or an address reaches the engine: counts, times and packet numbers" \
    "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
# PORT (docs/apps/packetshark/PORT.md, ADR-016 amendment 7): the parsers of
# the switch's protocols and of IPv6's infrastructure allocate nothing and
# format with no printf; PORT's tables are one allocation, in ppc_port_new;
# none of the three has an unbounded loop, a clock, libpcap or a socket. No
# EAP data is read past its header, kept by HEADERS or shown as text.
L2=$C/ppc_l2ctl.c
hits=$(code $L2 $C/ppc_nd6.c | grep -nE '\b(malloc|calloc|realloc|free|v?s?n?printf|fprintf|puts)\(')
check "PORT's parsers allocate nothing and call no printf (amendment 7)" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $C/ppc_port.c | grep -nE '\b(malloc|calloc|realloc|v?s?n?printf|fprintf|puts)\(')
check "PORT's tables allocate once, in ppc_port_new, and call no printf" \
    "$([ "$(echo "$hits" | grep -c .)" = "1" ] &&
       sed -n -E '/^struct ppc_port \*ppc_port_new\(/,/^}/p' $C/ppc_port.c | grep -q 'pt = calloc(1, sizeof(struct ppc_port));' &&
       echo 1 || echo 0)"
hits=$(code $L2 $C/ppc_nd6.c $C/ppc_port.c |
       grep -nE '\bwhile *\(1\)|\bfor *\(;;\)|goto|#include <(pcap|sys/socket|netinet|arpa|unistd|time|net/)|\b(clock_gettime|gettimeofday|time|socket|setsockopt|recv|read)\(')
check "PORT has no unbounded loop, no goto, no clock, nothing of libpcap or a socket" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
E=$(sed -n -E '/^int ppc_eapol_parse\(/,/^}/p' $L2)
check "the EAPOL parser reads EAP's header by index, its type at p[8] the last byte, and copies nothing" \
    "$(! echo "$E" | grep -qE 'memcpy|put_text|put_hex|strn?cpy|p *\+ *(9|[1-9][0-9])|p\[(9|[1-9][0-9]+)\]' &&
       echo "$E" | grep -q 'out->eap_type = p\[8\];' && echo 1 || echo 0)"
K=$(sed -n -E '/^uint32_t ppc_l2c_keep_len\(/,/^}/p' $L2)
check "HEADERS keeps of EAPOL its header and at most 5 bytes of EAP's, never as plumbing (rule 43)" \
    "$(echo "$K" | grep -q 'keep = 4;' && echo "$K" | grep -q '? 5u : 4u;' &&
       sed -n -E '/^int ppc_is_plumbing\(/,/^}/p' $C/ppc_decode.c |
         grep -q 'return r->a == PPC_L2C_LLDP || r->a == PPC_L2C_CDP || r->a == PPC_L2C_STP;' && echo 1 || echo 0)"
D=$(sed -n -E '/^static void eapol_layer\(/,/^}/p' $C/ppc_dissect.c)
check "INSPECT shows EAP's header and the size of what follows, never its bytes as text" \
    "$(echo "$D" | grep -q 'payload_field(w, off + 8u' && ! echo "$D" | grep -qE 'pkt_text|hex_text|ppc_dns_name|%s.*p \+' &&
       echo 1 || echo 0)"
# FLOW (docs/apps/packetshark/FLOW.md §2): the flow engine's tables are one
# allocation, in ppc_flow_new; it formats no text of its own (a row's
# addresses are ppc_format_addr's, a DNS name ppc_dns_name's, cut and
# printable); it has no unbounded loop, no goto, no clock, nothing of
# libpcap, a socket or stdio; and only the helper runs it: the app and the
# shell read protocol 12.
hits=$(code $C/ppc_flow.c | grep -nE '\b(malloc|calloc|realloc|v?s?n?printf|fprintf|puts)\(')
check "FLOW's tables allocate once, in ppc_flow_new, and the server names' where they are chosen; and call no printf" \
    "$([ "$(echo "$hits" | grep -c .)" = "2" ] &&
       sed -n -E '/^int ppc_flow_ask_names\(/,/^}/p' $C/ppc_flow.c | grep -q 'fl->sn = calloc(1, sizeof(\*fl->sn));' &&
       sed -n -E '/^struct ppc_flow \*ppc_flow_new\(/,/^}/p' $C/ppc_flow.c | grep -q 'fl = calloc(1, sizeof(struct ppc_flow));' &&
       echo 1 || echo 0)"
hits=$(code $C/ppc_flow.c |
       grep -nE '\bwhile *\(1\)|\bfor *\(;;\)|goto|#include <(pcap|sys/socket|netinet|arpa|unistd|time|net/|stdio)|\b(clock_gettime|gettimeofday|time|socket|setsockopt|recv|read)\(')
check "FLOW has no unbounded loop, no goto, no clock, nothing of libpcap, a socket or stdio" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(grep -lE 'ppc_flow_(new|frame|tick|blind|list|get|of|filter|talkers|services|totals|set_self)\(' \
       $A/*.c $A/*.h $A/ui/*.c $A/ui/*.h ui/shell/*.c 2>/dev/null | tr '\n' ' ')
check "the flow engine runs in the helper alone: the app and the shell read protocol 12 ($hits)" \
    "$([ -z "$hits" ] && echo 1 || echo 0)"
# RECORDER's history (docs/apps/packetshark/RECORDER.md §5): one allocation,
# in ppc_hist_new; no text of its own (an address is ppc_format_addr's), no
# file, no clock, no unbounded loop; its answers allocate nothing; and only
# the helper has it: the app and the shell read protocol 14.
hits=$(code $C/ppc_hist.c $C/ppc_hist_answer.c | grep -nE '\b(malloc|calloc|realloc|v?s?n?printf|fprintf|puts)\(')
check "the history allocates once, in ppc_hist_new, and calls no printf; its answers allocate nothing" \
    "$([ "$(echo "$hits" | grep -c .)" = "1" ] &&
       sed -n -E '/^struct ppc_hist \*ppc_hist_new\(/,/^}/p' $C/ppc_hist.c | grep -q 'h = calloc(1, sizeof(struct ppc_hist));' &&
       echo 1 || echo 0)"
hits=$(code $C/ppc_hist.c $C/ppc_hist_answer.c |
       grep -nE '\bwhile *\(1\)|\bfor *\(;;\)|goto|#include <(pcap|sys/|netinet|arpa|unistd|time|fcntl|net/|stdio)|\b(clock_gettime|gettimeofday|time|socket|open|openat|read|write)\(')
check "the history has no unbounded loop, no goto, no clock, no file and no socket" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(grep -lE 'ppc_hist_(new|feed|load|now|info|cols|events|flows|segs|bucket|state_at|answer|rec_info)\(' \
       $A/*.c $A/*.h $A/ui/*.c $A/ui/*.h ui/shell/*.c 2>/dev/null | tr '\n' ' ')
check "the history is the helper's alone: the app and the shell read protocol 14 ($hits)" \
    "$([ -z "$hits" ] && echo 1 || echo 0)"
# R1.0: the session record's writer. No allocation, no file, no clock, no
# socket; no text from a packet: a DHCP host name (->name) is never read,
# a network name (->ssid) only to make its pseudonym under HEADERS or to
# write it under FULL (amendment 5, owner 2026-12-01), and only the helper
# links it. Its words are checked at run time (tests/ppc_report_test.c).
R=$C/ppc_report.c
hits=$(code $R | grep -nE '\b(malloc|calloc|realloc|free|fopen|open|openat|write|fwrite|printf|fprintf|puts|time|clock_gettime|gettimeofday|localtime|gmtime|socket)\(|#include <(sys/socket|netinet|arpa|unistd|time|fcntl)')
check "the record's writer allocates nothing, writes no file, reads no clock and opens nothing (R1.0)" \
    "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $R | grep -nE -- '->name\b|qname|->data\b|ppc_store_copy|ppc_dissect|ppc_format_row' |
       grep -vF 'k_u64(w, "data", ch[i]->data);')
check "no host name, DNS name or packet byte reaches the record" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $R | grep -nE -- '->ssid\b' | grep -vE 'ppc_air_ssid_pseudonym\(a->key, \(const uint8_t \*\)b->ssid, b->ssid_len, ps\)' |
       grep -vF 'k_str(w, "name", b->ssid);')
check "a network name is read only for its pseudonym, or written as a FULL record (amendment 5, rule 33)" \
    "$([ -z "$hits" ] && [ "$(code $R | grep -cF 'k_str(w, "name", b->ssid);')" = "1" ] &&
       sed -n -E '/^static void k_ssid\(/,/^}/p' $R | grep -q 'in->keep != PPC_KEEP_FULL' && echo 1 || echo 0)"
hits=$(code $R | grep -nE '"verdict"|ppc_in_verdict_id|\.verdict\b')
check "WHEN goes into the record without a verdict (N1.2: observation-only)" "$([ -z "$hits" ] && echo 1 || echo 0)"
hits=$(grep -lE 'ppc_report' $A/*.c $A/*.h $A/ui/*.c ui/shell/*.c ui/shell/CMakeLists.txt 2>/dev/null | tr '\n' ' ')
check "the record's writer is in the helper alone ($hits)" \
    "$([ -z "$hits" ] && grep -q '^POS_CAPTURE_OBJS := .*\$(PPC_REPORT_OBJS)' Makefile &&
       ! sed -n '/^PPC_CORE_OBJS/,/^PPC_SRC_OBJS/p' Makefile | grep -q ppc_report && echo 1 || echo 0)"
check "the record's test switch is in the test build alone" \
    "$([ "$(code $H | grep -c 'POS_CAPTURE_TEST_RECORD_FAIL')" = "1" ] &&
       sed -n '/^#if POS_CAPTURE_TEST_HOOKS$/,/^#endif$/p' $H | grep -q 'getenv("POS_CAPTURE_TEST_RECORD_FAIL")' && echo 1 || echo 0)"
# FLOW (protocol 12, docs/apps/packetshark/FLOW.md): its tables are one
# allocation at START, before the privilege drop, never for AIR; it counts
# the frames the store keeps, after the shed check; HOLD and shedding make it
# blind; its answers are queued whole after its totals and log nothing; its
# lines have exactly their fields; the record writes no name a DNS answer
# gave; the MIRROR fixture is the synthetic source's option alone.
# a helper's function by its definition (never a call or a declaration)
fbody() { sed -n -E "/^static [a-z ]+\*?$1\([^;]*$/,/^}/p" $H; }
check "FLOW: one allocation at START, before the privilege drop, none for AIR" \
    "$(fbody cmd_start | grep -n 'h->flow = c->air ? NULL : ppc_flow_new();\|drop_privileges(h, why, sizeof(why))' | cut -d: -f2- |
       tr '\n' ' ' | grep -q 'h->flow = c->air ? NULL : ppc_flow_new();.*drop_privileges(h, why, sizeof(why))' &&
       [ "$(code $H | grep -c 'ppc_flow_new(')" = "1" ] && echo 1 || echo 0)"
check "FLOW: fed the frames the store keeps, after the shed check, with their findings set" \
    "$(fbody on_frame | grep -n 'if (h->shed) {\|r.signal = ppc_signals_segment(\|ppc_flow_frame(h->flow, &r, f->data, f->cap_len, pay, h->store.last_seq + 1u);\|ppc_store_add(&h->store, &r, f->data, ppc_store_len' |
       cut -d: -f2- | tr '\n' ' ' |
       grep -q 'if (h->shed) {.*if (h->shed) {.*r.signal = ppc_signals_segment(.*ppc_flow_frame(h->flow.*ppc_store_add(&h->store, &r, f->data, ppc_store_len' &&
       [ "$(code $H | grep -c 'ppc_flow_frame(')" = "1" ] && echo 1 || echo 0)"
check "FLOW: blind on HOLD, while shedding and when the kernel dropped frames" \
    "$(fbody cmd_hold | grep -q 'ppc_flow_blind(h->flow);' && fbody ingest | grep -A20 'h->shed = 1;' | grep -q 'ppc_flow_blind(h->flow);' &&
       fbody read_drops | grep -q 'ppc_flow_blind(h->flow);' && echo 1 || echo 0)"
check "FLOW: its answers queued whole after its totals, logging nothing" \
    "$(fbody flow_answer | grep -n 'say_flow(h, 0);\|memcpy(h->out + h->out_len, buf, len);' | cut -d: -f2 | tr '\n' ' ' |
       grep -q 'say_flow(h, 0);.*memcpy(h->out + h->out_len, buf, len);' &&
       for f in cmd_flows cmd_flow cmd_talkers cmd_services; do fbody $f | grep -q 'flow_answer(h, buf, len);' || exit 0; done &&
       ! { fbody flow_answer; fbody cmd_flows; fbody cmd_flow; fbody cmd_flowof; fbody cmd_talkers; fbody cmd_services; } |
           code /dev/stdin | grep -q 'LOG_' && echo 1 || echo 0)"
check "protocol 12: every FLOW line has exactly its fields (no line taken with more or fewer)" \
    "$(sed -n -E '/^static enum ppc_evt_kind flow_evt_parse\([^;]*$/,/^}/p' $C/ppc_proto.c | grep -q 'n != 1 + ROW_FIELDS' &&
       ! sed -n -E '/^static enum ppc_evt_kind flow_evt_parse\([^;]*$/,/^}/p' $C/ppc_proto.c | code /dev/stdin | grep -qE '\bn < ' &&
       ! sed -n -E '/^static enum ppc_cmd_kind flow_cmd_parse\([^;]*$/,/^}/p' $C/ppc_proto.c | code /dev/stdin | grep -qE '\bn < ' &&
       echo 1 || echo 0)"
hits=$(sed -n -E '/^static void (flow_entry|sec_flows)\(/,/^}/p' $C/ppc_report.c | code /dev/stdin | grep -nE '(\.|->)name\b|name\[')
check "the record writes no name a DNS answer gave (a flow's or a talker's), and says it withheld them" \
    "$([ -z "$hits" ] && [ "$(sed -n -E '/^static void (flow_entry|sec_flows)\(/,/^}/p' $C/ppc_report.c | grep -c .)" -gt 100 ] &&
       grep -q 'k_str(&w, "flow_names", "withheld");' $C/ppc_report.c && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(grep -rlE ':mirror' $A ui/shell platforms/k230/rootfs_overlay 2>/dev/null | tr '\n' ' ')
check "FLOW's MIRROR fixture is the synthetic source's option alone: nothing in the app or the image offers it ($hits)" \
    "$([ -z "$hits" ] && grep -q 'strcmp(tok, "mirror") == 0' $C/ppc_source_synth.c && echo 1 || echo 0)"

# N1.2: the engine is linked into the helper alone. The shell reads its
# comparisons as protocol 7 lines and never links it; Companion's
# capture.status says nothing of them (D7).
hits=$(grep -lE 'ppc_intel' $A/*.c $A/*.h $A/ui/*.c ui/shell/*.c ui/shell/CMakeLists.txt 2>/dev/null | tr '\n' ' ')
check "the engine is in the helper alone: never in the shell, which reads protocol 7 ($hits)" \
    "$([ -z "$hits" ] && grep -q '#include \"pocketpcap/ppc_intel.h\"' $H &&
       ! sed -n '/^PPC_CORE_OBJS/,/^PPC_SRC_OBJS/p' Makefile | grep -q ppc_intel &&
       grep -q '^POS_CAPTURE_OBJS := .*\$(PPC_INTEL_OBJS)' Makefile && echo 1 || echo 0)"
check "the engine's one allocation is made at START, before the privilege drop and the system call filter" \
    "$(sed -n -E "/^(static )?[a-z ]+\*?cmd_start\(/,/^}/p" $H | grep -n 'ppc_intel_init(&h->intl)\|drop_privileges(h, why, sizeof(why))' | cut -d: -f2 | tr '\n' ' ' |
       grep -q 'ppc_intel_init(&h->intl).*drop_privileges(h, why, sizeof(why))' &&
       [ "$(code $H | sed -E '/^static int run_bench\(/,/^}/d' | grep -c 'ppc_intel_init(')" = "1" ] && echo 1 || echo 0)"
check "each of N1.0's call sites feeds the engine beside the evidence (start, frames, ARP/DHCP, DNS, DNS over TCP, readings, ticks, MARK, STOP)" \
    "$(code $H | grep -q 'ppc_intel_frame(&h->intl, t_ms, f->pkttype, h->shed)' && code $H | grep -c 'ppc_intel_note(&h->intl, &o)' | grep -qx 3 &&
       code $H | grep -q 'ppc_intel_counters(&h->intl, t, ok,' && code $H | grep -q 'ppc_intel_tick(&h->intl, t,' &&
       code $H | grep -q 'ppc_intel_mark(&h->intl, m->id, m->at_ms)' && code $H | grep -q 'ppc_intel_stop(&h->intl, t)' && echo 1 || echo 0)"
check "Companion's capture.status is unchanged: it carries no comparison" \
    "$(! code $A/psk_remote.c | grep -qE 'in_cmp|in\.cmp|intel|insight' && echo 1 || echo 0)"
check "the intel answer is queued whole and bounded like evid's, and logs nothing" \
    "$(ib() { sed -n -E "/^static [a-z ]+cmd_intel\(/,/^}/p" $H; }; ib | grep -q 'static char buf\[4096\];' && ib | grep -q 'ppc_evt_format_in_end' &&
       ! ib | code /dev/stdin | grep -q 'LOG_' && echo 1 || echo 0)"
hits=$(code $A/*.c $A/ui/*.c | grep -cE 'psk_session_mark\(')
check "a mark is set in one function, which sends the helper nothing else" \
    "$([ "$hits" = "2" ] && sed -n -E '/^void psk_mark\(/,/^}/p' $A/psk_app.c | grep -q 'psk_session_mark(a->session)' &&
       ! sed -n -E '/^void psk_mark\(/,/^}/p' $A/psk_app.c | grep -qE 'psk_session_(hold|stop|capture|save|discard|view)|capture_command|psk_do\(' &&
       echo 1 || echo 0)"
# What a mark's evidence may claim (the review of PR #188, 2026-11-25). The
# helper's body of a function, as the app's above.
hbody() { sed -n -E "/^(static )?[a-z ]+\*?$1\(/,/^}/p" $H; }
check "shedding is told to the evidence at both of its edges, not left to the 250 ms tick" \
    "$(hbody ingest | grep -B1 -A1 'h->shed = 1;' | grep -c 'ev_tick(h);' | grep -qx 2 &&
       hbody ingest | grep -B1 -A1 'h->shed = 0;' | grep -c 'ev_tick(h);' | grep -qx 2 && echo 1 || echo 0)"
check "and every frame that is only counted marks its own second" \
    "$(hbody on_frame | grep -A6 'if (h->shed) {' | grep -q 'ppc_evid_bypass(&h->ev, t_ms);' && echo 1 || echo 0)"
check "the evidence reports the capture filter only a live source applies, and the analyses that could not start" \
    "$(hbody cmd_start | grep -q 'ppc_evid_coverage(&h->ev, h->src.live ? c->cfilter : PPC_CFILTER_ALL,' &&
       hbody cmd_start | grep -q 'ppc_evid_unanalyzed(h->sig_ready, h->net_ready));' && echo 1 || echo 0)"
# What is lost is known only where the counters were read (the follow-up
# review of PR #188): one function reads them, and tells the history every
# reading, made or not.
check "the drop counters are read in one function, which tells the history whether each reading was made" \
    "$([ "$(code $H | grep -c 'ops->stats(')" = "1" ] && hbody read_drops | grep -q 'h->src.ops->stats(&h->src, &kd, &ifd) == 0' &&
       hbody read_drops | grep -q 'ppc_evid_counters(&h->ev, t, ok, h->st.kdrop + h->st.ifdrop);' &&
       hbody read_drops | grep -q 'uint32_t t = ev_tick(h);' &&
       ! hbody read_drops | grep -q 'return 0;' && echo 1 || echo 0)"
check "the lost-frame counters are read at the mark, before it is set" \
    "$(hbody cmd_mark | grep -n 'read_drops(h);\|ppc_evid_mark(' | cut -d: -f2 | tr '\n' ' ' |
       grep -q 'read_drops(h);.*ppc_evid_mark(' && echo 1 || echo 0)"
check "and for every answer of evidence, at STOP before the windows close, and on the 250 ms tick" \
    "$(hbody cmd_evid | grep -n 'read_drops(h);\|hd.now_ms = ev_tick(h);' | cut -d: -f2 | tr '\n' ' ' |
       grep -q 'read_drops(h);.*hd.now_ms = ev_tick(h);' &&
       hbody stop_capture | grep -n 'read_drops(h);\|ppc_evid_stop(' | cut -d: -f2 | tr '\n' ' ' |
       grep -q 'read_drops(h);.*ppc_evid_stop(' && hbody tick | grep -q 'read_drops(h);' && echo 1 || echo 0)"
# Least privilege before untrusted data (F1 hardening, ADR-016 rule 17
# amended): the helper leaves root for its own identity after the source
# opens and before a frame is read, and a failed reduction refuses the
# capture; SAVE reaches its folder only through the descriptor prepared
# before the drop; the failure switch exists only in the test build.
P=tools/capture/capture_priv.c
check "a start drops privileges after the source opens and before the capture state, and fails closed" \
    "$(hbody cmd_start | grep -n 'h->src_open = 1;\|capture_captures_dir(\|drop_privileges(h, why, sizeof(why))\|start_undo(h);\|say_error(h, \"privilege\", why);\|_exit(3);\|h->state = PPC_STATE_CAPTURING;' |
       cut -d: -f2 | tr '\n' ' ' |
       grep -q 'h->src_open = 1;.*capture_captures_dir(.*drop_privileges(h, why, sizeof(why)).*start_undo(h);.*say_error(h, "privilege", why);.*_exit(3);.*h->state = PPC_STATE_CAPTURING;' &&
       [ "$(code $H | grep -c 'drop_privileges(h')" = "1" ] && echo 1 || echo 0)"
check "frames are analysed only while capturing, so none before the drop" \
    "$(hbody on_frame | grep -q 'if (h->state != PPC_STATE_CAPTURING) {' && echo 1 || echo 0)"
check "the identity switch: no_new_privs, bounding set, own network namespace, groups, gid, uid, capabilities, checks read back" \
    "$(code $P | grep -n 'PR_SET_NO_NEW_PRIVS, 1\|PR_CAPBSET_DROP, cap\|unshare(CLONE_NEWNET)\|setgroups(0, NULL)\|setresgid(gid, gid, gid)\|setresuid(id, id, id)\|SYS_capset\|read_status(p)\|network namespace check\|setresuid(0, 0, 0)' |
       cut -d: -f2 | tr '\n' ' ' |
       grep -q 'PR_SET_NO_NEW_PRIVS, 1.*PR_CAPBSET_DROP, cap.*unshare(CLONE_NEWNET).*setgroups(0, NULL).*setresgid(gid, gid, gid).*setresuid(id, id, id).*SYS_capset.*read_status(p).*network namespace check.*setresuid(0, 0, 0)' &&
       echo 1 || echo 0)"
check "the parent-death signal is set again after the identity change" \
    "$(hbody drop_privileges | grep -n 'capture_drop(&p)\|prctl(PR_SET_PDEATHSIG, SIGTERM' | cut -d: -f2 | tr '\n' ' ' |
       grep -q 'capture_drop(&p).*prctl(PR_SET_PDEATHSIG, SIGTERM' && echo 1 || echo 0)"
check "the log keeps its descriptor across the drop" \
    "$(hbody drop_privileges | grep -n 'pocketlog_keep();\|capture_drop(&p)' | cut -d: -f2 | tr '\n' ' ' |
       grep -q 'pocketlog_keep();.*capture_drop(&p)' && echo 1 || echo 0)"
# The system call filter (amendment 3): the drop's last step, after the
# parent-death signal and its check; once, from there alone; ends what it
# does not list, with no logging, tracing or user-notification action that
# would let a call through; the network side, copies of descriptors,
# execution and prctl are never in its plain allow list; after STOP the
# socket's number stays taken.
cpbody() { sed -n -E "/^(static )?[a-z ]+\*?$1\(/,/^}/p" $P; }
check "the system call filter is the drop's last step, after the parent-death signal and its check, and fails closed" \
    "$(hbody drop_privileges | grep -n 'capture_drop(&p)\|prctl(PR_SET_PDEATHSIG, SIGTERM\|getppid() != h->parent\|capture_confine(sfd, h->hread != 0, &p)\|return 0;' |
       cut -d: -f2 | tr '\n' ' ' |
       grep -q 'capture_drop(&p).*prctl(PR_SET_PDEATHSIG, SIGTERM.*getppid() != h->parent.*capture_confine(sfd, h->hread != 0, &p).*return 0;' &&
       [ "$(code $H | grep -c 'capture_confine(')" = "1" ] && echo 1 || echo 0)"
check "the filter checks the architecture, ends whatever it does not list, and has no log, trace, trap or notify action" \
    "$(cpbody build_filter | grep -q 'offsetof(struct seccomp_data, arch)' &&
       cpbody build_filter | code /dev/stdin | tail -3 | tr -d '\n ' | grep -q 'EMIT(F_RET(SECCOMP_RET_KILL_PROCESS));returnn;}' &&
       ! code $P | grep -qE 'SECCOMP_RET_(LOG|TRACE|TRAP|USER_NOTIF)' && code $P | grep -q 'SECCOMP_FILTER_FLAG_TSYNC' &&
       echo 1 || echo 0)"
SY=platforms/k230/rootfs_overlay/etc/sysctl.d/60-doors-links.conf
check "the image protects hard and symbolic links (fs.protected_hardlinks and fs.protected_symlinks = 1, nothing else)" \
    "$([ "$(grep -vE '^[[:space:]]*(#|$)' $SY | tr -d ' ')" = "$(printf 'fs.protected_hardlinks=1\nfs.protected_symlinks=1')" ] &&
       echo 1 || echo 0)"
check "the leak-scan opt-out exists only in sanitizer builds, and only once the filter is on" \
    "$([ "$(code $P | grep -c '__lsan_is_turned_off\|confined')" = "$(sed -n '/^#if defined(__SANITIZE_ADDRESS__)$/,/^#endif$/p' $P | code /dev/stdin | grep -c '__lsan_is_turned_off\|confined')" ] &&
       sed -n '/^#if defined(__SANITIZE_ADDRESS__)$/,/^#endif$/p' $P | grep -q 'confined = 1;' && echo 1 || echo 0)"
plain=$(sed -n '/^static const int allow_plain\[\] = {$/,/^};$/p' $P | code /dev/stdin)
check "the plain allow list never names the network side, a descriptor copy, execution, prctl, ptrace or memory protection" \
    "$([ -n "$plain" ] &&
       ! echo "$plain" | grep -qwE 'SYS_(socket|socketpair|bind|connect|listen|accept|accept4|setsockopt|sendto|sendmsg|sendmmsg|write|writev|pwrite64|pwritev|pwritev2|ioctl|dup|dup2|dup3|fcntl|execve|execveat|prctl|ptrace|mmap|mprotect|seccomp|process_vm_writev|splice|vmsplice|tee|sendfile|copy_file_range|io_uring_setup|io_submit|pidfd_getfd|pidfd_open|clone|clone3|fork|vfork|kill|tgkill|tkill|linkat|symlinkat|mknodat|mkdirat)' &&
       echo 1 || echo 0)"
check "the filter is built only through EMIT, which never writes past its array; tgkill goes to the helper itself alone" \
    "$(! cpbody build_filter | code /dev/stdin | grep -q 'f\[n++\]' && code $P | grep -q 'if (n >= max) {' &&
       cpbody build_filter | grep -q 'SYS_tgkill, 0, 4' && cpbody build_filter | grep -q '(uint32_t)self, 0, 1' &&
       code $P | grep -q 'build_filter(f, PROG_MAX, capture_fd, opens_recording, getpid())' && echo 1 || echo 0)"
check "writes and sendto are refused on the capture socket, sendto to any address; after STOP its number stays taken" \
    "$(cpbody build_filter | grep -q 'SYS_write, 1, 0' && cpbody build_filter | grep -q 'SYS_sendto, 0, 8' &&
       cpbody build_filter | grep -q 'F_LD(ARG_LO(4))' &&
       hbody stop_capture | grep -n 'ppc_source_close(&h->src);\|capture_reserve_fd(h->conf_fd)' | cut -d: -f2 | tr '\n' ' ' |
       grep -q 'ppc_source_close(&h->src);.*capture_reserve_fd(h->conf_fd)' && echo 1 || echo 0)"
check "renameat2 is in neither plain list: both filters let it through by its flags alone, none or RENAME_NOREPLACE" \
    "$(! grep -q 'SYS_renameat2' <<< "$plain" && ! sed -n '/^static const int writer_plain\[\] = {$/,/^};$/p' $P | code /dev/stdin | grep -q 'SYS_renameat2' &&
       [ "$(code $P | grep -c 'SYS_renameat2')" = "1" ] && [ "$(code $P | grep -c 'n = emit_renameat2(f, n, max);')" = "2" ] &&
       cpbody emit_renameat2 | grep -q 'BPF_JSET | BPF_K, ~(uint32_t)RENAME_NOREPLACE, 0, 1' && echo 1 || echo 0)"
check "the drop looks at what every prctl answers (PR_CAP_AMBIENT, PR_SET_DUMPABLE) and reads dumpable back" \
    "$(cpbody capture_drop | code /dev/stdin | grep -q 'if (prctl(PR_CAP_AMBIENT, .* != 0 && errno != EINVAL) {' &&
       cpbody capture_drop | grep -q 'if (prctl(PR_SET_DUMPABLE, 0, 0, 0, 0) != 0) {' &&
       cpbody capture_drop | grep -q 'if (prctl(PR_GET_DUMPABLE, 0, 0, 0, 0) != 0) {' &&
       ! cpbody capture_drop | code /dev/stdin | grep -qE '^ *prctl\(' && echo 1 || echo 0)"
hits=$(code $H | grep -nE '\b(open|unlink|rename|lstat|statvfs)\(h->save_' )
hits2=$(code $H | grep -nE '\b(open|unlink|rename|lstat|statvfs)\(h->rec_')
check "SAVE writes, renames and removes only through the captures folder's descriptor" \
    "$([ -z "$hits" ] && [ -z "$hits2" ] && code $H | grep -q 'openat(h->cap_dirfd, part,' &&
       code $H | grep -q 'save_publish(h->cap_dirfd, h->save_part, h->save_path)' &&
       code $H | grep -q 'save_publish(h->cap_dirfd, h->rec_part, h->rec_name)' &&
       hbody save_publish | grep -q 'renameat2(dirfd, part, dirfd, name, RENAME_NOREPLACE)' &&
       hbody save_publish | grep -q 'renameat(dirfd, part, dirfd, name)' && echo 1 || echo 0)"
# R3: the names are made durable, a failed sync is a failed save, and the
# switches that fail a sync or fill the disk exist in the test build alone.
check "SAVE syncs the capture, the record and then the folder, and only through save_sync (R3)" \
    "$(code $H | grep -q 'save_sync(h->save_fd, \"capture\")' && code $H | grep -q 'save_sync(fd, \"record\")' &&
       code $H | grep -q 'save_sync(h->cap_dirfd, \"folder\")' && ! code $H | grep -qE '\bfsync\(h->save_fd\)' &&
       code $H | grep -q 'save_sync(h->xp_fd, \"export\")' && ! code $H | grep -qE '\bfsync\(h->xp_fd\)' &&
       echo 1 || echo 0)"
check "the sync and disk-full switches are in the test build alone (R3; the exports' too)" \
    "$(for v in POS_CAPTURE_TEST_SYNC_FAIL POS_CAPTURE_TEST_CAPTURE_FAIL POS_CAPTURE_TEST_EXPORT_FAIL POS_CAPTURE_TEST_EXPORT_BATCH; do
           [ "$(code $H | grep -c "$v")" = "$(sed -n '/^#if POS_CAPTURE_TEST_HOOKS$/,/^#endif$/p' $H | code /dev/stdin | grep -c "$v")" ] || exit 0
       done; echo 1)"
check "abandoned parts are removed through the folder's descriptor, never through a link (R3)" \
    "$(hbody parts_sweep | grep -q 'fstatat(dirfd, e->d_name, &a, AT_SYMLINK_NOFOLLOW)' &&
       hbody parts_sweep | grep -q 'unlinkat(dirfd, e->d_name, 0)' && ! hbody parts_sweep | grep -qE '\b(unlink|remove|stat|lstat)\(' &&
       hbody part_abandoned | grep -q 'S_ISREG(sb->st_mode) || sb->st_nlink != 1' &&
       hbody part_name_ok | grep -q 'ppc_save_name_ok(inner) || ppc_record_name_ok(inner)' && echo 1 || echo 0)"
check "the privilege-failure switch is in the test build alone" \
    "$([ "$(code $H | grep -c 'POS_CAPTURE_TEST_DROP_FAIL')" = "1" ] &&
       sed -n '/^#if POS_CAPTURE_TEST_HOOKS$/,/^#endif$/p' $H | grep -q 'POS_CAPTURE_TEST_DROP_FAIL' &&
       sed -n '/^#if POS_CAPTURE_TEST_HOOKS$/,/^#endif$/p' $P | grep -q 'test_fail' &&
       [ "$(code $P | grep -c 'test_fail')" = "$(sed -n '/^#if POS_CAPTURE_TEST_HOOKS$/,/^#endif$/p' $P | code /dev/stdin | grep -c 'test_fail')" ] &&
       echo 1 || echo 0)"
check "a session closes every inherited descriptor, however high, before it opens its own" \
    "$(sed -n '/strcmp(argv\[1\], \"session\")/,/run_session(spec)/p' $H | grep -n 'close_inherited();\|pocketlog_init(' | cut -d: -f2 | tr '\n' ' ' |
       grep -q 'close_inherited();.*pocketlog_init(' && hbody close_inherited | grep -q 'SYS_close_range, 3u, ~0u' &&
       hbody close_inherited | grep -q '_SC_OPEN_MAX' && echo 1 || echo 0)"
check "a captures folder is handed to the identity only if just made, already its own, or a root-only Captures" \
    "$(code $P | grep -q 'int may = ours || (sb.st_uid == 0 && (created || captures_by_name(fd, dir)));' &&
       code $P | grep -q 'strcmp(base, \"Captures\") == 0' && code $P | grep -q '(psb.st_mode & 022) == 0' && echo 1 || echo 0)"
check "the saved captures list only single-name regular files: no link, no second name of a file elsewhere" \
    "$(code $A/psk_saves.c | grep -q '!S_ISREG(sb.st_mode) || sb.st_nlink != 1' && echo 1 || echo 0)"
check "the counter-failure switch is in the test build alone: read once, inside #if POS_CAPTURE_TEST_HOOKS" \
    "$([ "$(code $H | grep -c 'getenv("POS_CAPTURE_TEST_STATS_FAIL")')" = "1" ] &&
       sed -n '/^#if POS_CAPTURE_TEST_HOOKS$/,/^#endif$/p' $H | grep -q 'getenv("POS_CAPTURE_TEST_STATS_FAIL")' &&
       [ "$(code $H | grep -c 'h->test_fail')" = "$(sed -n '/^#if POS_CAPTURE_TEST_HOOKS$/,/^#endif$/p' $H | code /dev/stdin | grep -c 'h->test_fail')" ] &&
       echo 1 || echo 0)"
# The window after's count of lost frames closes with a reading, not with a
# tick (the closure check of PR #188): final only after a reading at or past
# its end, or STOP; a reading past it closes the count before it is booked.
cbody() { sed -n -E "/^(static )?[a-z ]+\*?$1\(/,/^}/p" $C/ppc_evid.c; }
check "a window's count of lost frames is final only after a reading at or past its end, or STOP; a reading past it closes the count before it is booked" \
    "$([ "$(code $C/ppc_evid.c | grep -c 'loss_done = 1;')" = "2" ] &&
       cbody after_refresh | grep -q 'if (ev->stopped || ev->read_ms >= end) {' &&
       cbody ppc_evid_counters | grep -n 'after_refresh(ev, m, end);\|m->side\[1\].lost_near += lost;\|second(ev, now_ms / 1000u)' |
       cut -d: -f2- | tr '\n' ' ' | grep -q 'after_refresh(ev, m, end);.*lost_near += lost;.*second(ev, now_ms / 1000u)' &&
       echo 1 || echo 0)"
# And it is counted as each reading is told, never again from the 64-second
# ring of seconds, which a spell of failed readings can outlast.
check "the window after's count of lost frames is kept as readings are told, never taken again from the ring of seconds" \
    "$(! cbody after_refresh | code /dev/stdin | grep -q 'lost_in(\|s->lost = ' &&
       cbody ppc_evid_counters | grep -q 'm->side\[1\].lost += lost;' &&
       cbody spell_to_mark | grep -q 'm->side\[1\].lost += sp->lost;' && echo 1 || echo 0)"
check "the analysis-off switch is in the test build alone: read once, inside #if POS_CAPTURE_TEST_HOOKS, which is 0 unless the test object sets it"     "$([ "$(code $H | grep -c 'getenv("POS_CAPTURE_TEST_NO_ANALYZER")')" = "1" ] &&
       sed -n '/^#if POS_CAPTURE_TEST_HOOKS$/,/^#endif$/p' $H | grep -q 'getenv("POS_CAPTURE_TEST_NO_ANALYZER")' &&
       grep -q '^#define POS_CAPTURE_TEST_HOOKS 0$' $H && grep -q '^#define POS_CAPTURE_TEST_HOOKS 0$' tools/capture/capture_priv.h &&
       [ "$(grep -c 'DPOS_CAPTURE_TEST_HOOKS=1' Makefile)" = "10" ] &&
       grep -q '^tests/capture_tune_hooks.o: tools/capture/capture_tune.c' Makefile &&
       grep -q '^tests/capture_rec_hooks.o: tools/capture/capture_rec.c' Makefile &&
       grep -q '^tests/capture_rec_test.o tests/capture_rec_bench.o: ' Makefile &&
       grep -q '^tests/pos_capture_hooks.o: tools/capture/pos_capture.c$' Makefile &&
       grep -q '^tests/capture_priv_hooks.o: tools/capture/capture_priv.c' Makefile &&
       ! grep -rq 'POS_CAPTURE_TEST_HOOKS' platforms ui/shell/CMakeLists.txt && echo 1 || echo 0)"
# A window whose losses are not known never says no loss was counted, and no
# window says every frame was seen (R3); the
# page names its capture filter every time it is painted.
check "a window says its losses are not known before it may say no loss was counted, never every frame" \
    "$(sed -n -E '/^unsigned psk_ev_window\(/,/^}/p' $A/psk_ev.c | grep -n '"LOSSES UNKNOWN"\|"NO LOSS COUNTED"' | cut -d: -f2- |
       tr '\n' ' ' | grep -q '"LOSSES UNKNOWN".*"NO LOSS COUNTED"' &&
       ! grep -rq 'EVERY FRAME SEEN\|EVERY CAPTURED FRAME\|WATCHED WHOLE' $A/*.c $A/ui/*.c core/pocketpcap/*.c &&
       sed -n -E '/^unsigned psk_ev_window\(/,/^}/p' $A/psk_ev.c | grep -q 'sev = w->shed_s || loss_limited(ev, side)' &&
       echo 1 || echo 0)"
check "the evidence page names its capture filter on every paint, never hidden" \
    "$(sed -n -E '/^void psk_evp_paint\(/,/^}/p' $A/ui/psk_evidence.c | grep -q 'psk_text(a->ev_filter, psk_ev_filter(ev, b, sizeof(b)));' &&
       ! grep -q 'psk_set_hidden(a->ev_filter' $A/ui/psk_evidence.c && echo 1 || echo 0)"
# The page never calls a protocol it could not see quiet.
check "a protocol the capture could not see is said as NOT CAPTURED or NOT ANALYZED, never as NONE SEEN" \
    "$(sed -n -E '/^unsigned psk_ev_counts\(/,/^}/p' $A/psk_ev.c | grep -q '"NOT CAPTURED" : "NOT ANALYZED"' &&
       sed -n -E '/^unsigned psk_ev_counts\(/,/^}/p' $A/psk_ev.c | grep -B12 'NOT CAPTURED' | grep -q 'continue;\|if ((excluded | unanalyzed) & bit)' &&
       echo 1 || echo 0)"
# The page's objects are off the active screen while it does not show: a
# layout pass walks every object of the active screen, hidden or not.
hits=$(code $A/*.c $A/ui/*.c | grep -cE 'lv_obj_set_parent\(a->ev_page,')
check "the evidence page is put on and taken off the active screen in one function, and its own screen goes with the app" \
    "$([ "$hits" = "1" ] && sed -n -E '/^void psk_evp_place\(/,/^}/p' $A/ui/psk_evidence.c | grep -q 'lv_obj_t \*home = shown ? a->content : a->ev_park;' &&
       code $A/ui/psk_live.c | grep -q 'psk_evp_place(a);' &&
       sed -n -E '/^static void psk_destroy\(/,/^}/p' $A/psk_app.c | grep -q 'psk_evp_destroy(a);' && echo 1 || echo 0)"
# What the page says is made in one file, and that file scores nothing.
hits=$(code $A/psk_ev.c | grep -oE '"[^"]*"' | grep -niE 'missing|unanswered|not answered|no reply|no answer|fault|score|confidence|health|likely|probably|diagnos|%%')
check "the evidence's words name no missing reply, no fault, no score and no percentage" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $A/ui/psk_evidence.c | grep -oE '"[^"]*"' | grep -vE '^"(psk_app\.h|psk_ev\.h|psk_in\.h|%s|%u|! %s|%s" DOT "PACKET %s|)"$' |
       grep -viE '^"(Mark|BACK|BEFORE|AFTER|WHAT WAS WATCHED|OBSERVED|MESSAGES COUNTED|OBSERVATIONS|TAP FOR THE PACKET|THE MARK|PACKET %s|WHEN|BEFORE AND AFTER THE MARK|DHCP, ARP AND DNS IN PACKETS|WHAT THIS CAN AND CANNOT TELL|Reading what the capture has seen\.| \\xc2\\xb7 |%s)"$')
check "the page itself adds headings and no sentence of its own to them" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -8
# PORT (protocol 11; ADR-016 amendment 7, rule 45): what PORT says is made in
# one file, and no word of it calls an absence - or anything - a fault, a
# failure, missing or misconfigured (a word's start: RFC 4861's "default
# router" is no fault; EAP-Failure is a protocol message's name).
hits=$(code $A/psk_port.c | grep -oE '"[^"]*"' |
       grep -niE '\b(missing|unanswered|not answered|no reply|no answer|fault|broken|failed|score|confidence|health|likely|probably|diagnos|misconfig)|%%|\bfailure' |
       grep -viE 'EAP-FAILURE' )
check "PORT's words name no fault, failure, missing or misconfigured thing, and no score (rule 45)" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $A/ui/psk_portview.c | grep -oE '"[^"]*"' | grep -iE '[a-z]{3,}' |
       grep -vxE '"(psk_app\.h|psk_port\.h|CONNECTED TO|TO CHECK|TAP FOR EVIDENCE|NEIGHBOURS|AS THEY ADVERTISE|IPV6|ROUTERS AND PREFIXES|WHAT THIS CAN AND CANNOT TELL|AND %u MORE|THE TILES. SHEETS NAME THEM|appear here\.)"' |
       grep -vxF '"No capture. Start one on LIVE: what the switch says of this port, and what the link shows, "')
check "the PORT page adds headings and no sentence of its own: its words are psk_port.c's" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
# Its page is off the active screen while it does not show, as the
# evidence page is; its lists are asked for in one place, the poll's.
check "the PORT page is put on and taken off the active screen in one function, and its own screen goes with the app" \
    "$([ "$(code $A/*.c $A/ui/*.c | grep -cE 'lv_obj_set_parent\(page, (home|a->pt_park)\)')" = "2" ] &&
       sed -n -E '/^void psk_port_place\(/,/^}/p' $A/ui/psk_portview.c | grep -q 'lv_obj_t \*home = shown ? a->content : a->pt_park;' &&
       code $A/ui/psk_live.c | grep -q 'psk_port_place(a);' &&
       sed -n -E '/^static void psk_destroy\(/,/^}/p' $A/psk_app.c | grep -q 'psk_port_destroy(a);' && echo 1 || echo 0)"
check "PORT's lists are asked for by the poll alone, while PORT or one of its sheets shows" \
    "$([ "$(code $A/*.c $A/ui/*.c | grep -cE 'psk_session_port\(a->')" = "1" ] &&
       sed -n -E '/^static void port_poll\(/,/^}/p' $A/psk_app.c | grep -q 'psk_session_port(a->session, a->model)' &&
       sed -n -E '/^static void port_poll\(/,/^}/p' $A/psk_app.c |
           grep -q 'bool wanted = psk_port_shown(a) || (psk_dsheet_shown(a) && a->ds_kind == PSK_DIAG_PORT);' &&
       echo 1 || echo 0)"
# FLOW (protocol 12; docs/apps/packetshark/FLOW.md §1, DS §59.15): what FLOWS
# says is made in one file, and it calls nothing missing, failed or broken,
# and scores nothing; the page adds headings; the page waits off the active
# screen while hidden, as PORT's; its lists are asked for by the poll alone.
hits=$(code $A/psk_flow.c | grep -oE '"[^"]*"' |
       grep -niE '\b(missing|unanswered|not answered|no reply|no answer|fault|broken|failed|failure|score|confidence|health|likely|probably|diagnos|misconfig)|%%')
check "FLOW's words name no fault, failure or missing thing, and no score or percentage" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $A/ui/psk_flowview.c $A/ui/psk_flowmap.c | grep -oE '"[^"]*"' | grep -iE '[a-z]{3,}' |
       grep -vxE '"(psk_app\.h|psk_flow\.h|TRAFFIC MAP|Traffic map|EXPAND|ACTIVE FLOWS|NOW|CONVERSATIONS|TALKERS|SERVICES|SORT|SHOW|BYTES OUT AND IN|INFERRED FROM PORTS|WHAT THIS CAN AND CANNOT TELL|EACH WAY|THE LAST MINUTE|TCP TIMELINE|EVIDENCE|FIRST PACKET|LAST PACKET|ALL ITS PACKETS|SERVICE|NAME|ASKED FOR|RETRANSMISSIONS AND RESETS|CLOSE)"' |
       grep -vxF '"No capture. Start one on LIVE: who talks to whom, how much and over what appear here."')
check "the FLOWS page and its sheet add headings and no sentence of their own: their words are psk_flow.c's" \
    "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
check "the FLOWS page is put on and taken off the active screen in one function, and its own screen goes with the app" \
    "$([ "$(code $A/*.c $A/ui/*.c | grep -cE 'lv_obj_set_parent\(fpage, home\)|lv_obj_set_parent\(page, f->park\)')" = "2" ] &&
       sed -n -E '/^void psk_flows_place\(/,/^}/p' $A/ui/psk_flowview.c | grep -q 'lv_obj_t \*home = shown ? a->content : a->fl.park;' &&
       code $A/ui/psk_live.c | grep -q 'psk_flows_place(a);' &&
       sed -n -E '/^static void psk_destroy\(/,/^}/p' $A/psk_app.c | grep -q 'psk_flows_destroy(a);' && echo 1 || echo 0)"
check "FLOW's lists are asked for by the poll alone, while FLOWS or a flow's sheet shows" \
    "$([ "$(code $A/*.c $A/ui/*.c | grep -cE 'psk_session_(flows|talkers|services)\(a->')" = "4" ] &&
       [ "$(code $A/*.c $A/ui/*.c | grep -cE 'psk_session_flow\(a->')" = "1" ] &&
       sed -n -E '/^static int flows_ask\(/,/^}/p' $A/psk_app.c | grep -q 'psk_session_flows(a->session, a->model, &q, false)' &&
       sed -n -E '/^static void flow_poll\(/,/^}/p' $A/psk_app.c | grep -q 'bool wanted = psk_flows_shown(a) || sheet;' &&
       sed -n -E '/^static void flow_poll\(/,/^}/p' $A/psk_app.c | grep -q 'psk_session_flow(a->session, a->model, a->fw_id)' &&
       sed -n -E '/^static void flow_poll\(/,/^}/p' $A/psk_app.c | grep -q 'if (flows_ask(a) == 0) {' && echo 1 || echo 0)"
check "LIVE's FLOWS line and the summary's ask the helper for nothing: from the totals alone" \
    "$(! sed -n -E '/^static void paint_counters\(/,/^}/p' $A/ui/psk_live.c | grep -q 'psk_session_' &&
       sed -n -E '/^static void paint_counters\(/,/^}/p' $A/ui/psk_live.c | grep -q 'psk_flow_live(m, t, sizeof(t))' &&
       ! grep -q 'psk_session_' $A/psk_summary.c $A/psk_flow.c && echo 1 || echo 0)"
# The one mention of /tmp is the refusal to save there (ppc_captures_dir).
hits=$(code $H $C/*.c $A/*.c | grep -nE '"/tmp' | grep -vF 'strncmp(buf, "/tmp", 4) == 0')
check "nothing goes to /tmp, and a captures folder there is refused" "$([ -z "$hits" ] && echo 1 || echo 0)"
hits=$(code $H | grep -E 'LOG_(INFO|WARN|ERROR|DEBUG)' | grep -E '\b(t|row|rec|r)\.(src|dst|info)|bytes|ppc_format' )
check "no log line is built from a packet's text (S7)" "$([ -z "$hits" ] && echo 1 || echo 0)"

# ---- what may be read from outside the app (psk_remote.h, capture.status) -----------
R=$A/psk_remote.c
hits=$(grep -hE '^#include' $R $A/psk_remote.h | LC_ALL=C sort -u | tr '\n' ' ')
want='#include "psk_model.h" #include "psk_remote.h" #include <cjson/cJSON.h> #include <stdbool.h> #include <stdint.h> #include <string.h> '
check "the status is built from the model's header, cJSON and the C library alone" "$([ "$hits" = "$want" ] && echo 1 || echo 0)"
[ "$hits" = "$want" ] || echo "     $hits"
# Every member of the model it reads, by name: counters, the state, the
# interface, how the helper ended, and whether the capture is AIR (its
# classes are not sent then: audit M17). A row, the inspected packet, a saved
# file's name or the helper's own words are not among them.
hits=$(code $R | grep -oE '\bm->[a-z_]+(\.[a-z_]+)?' | LC_ALL=C sort -u | tr '\n' ' ')
want='m->air m->c.bps m->c.bytes m->c.cls m->c.elapsed_ms m->c.fill_permille m->c.held m->c.ifdrop m->c.kdrop m->c.pps m->c.seen m->c.shed m->c.sig m->c.stored m->d.dns_answered m->d.dns_late m->d.dns_noreply m->d.dns_nxdomain m->d.dns_queries m->d.dns_refused m->d.dns_retries m->d.dns_rtt_max_us m->d.dns_rtt_sum_us m->d.dns_servfail m->d.dns_waiting m->d.tcp_aborted m->d.tcp_attempts m->d.tcp_connected m->d.tcp_hs_max_us m->d.tcp_hs_sum_us m->d.tcp_refused m->d.tcp_timed m->exit m->have_diag m->have_stats m->iface m->reason m->state '
check "it reads the model's counters, state, interface, exit and medium, and no other member" "$([ "$hits" = "$want" ] && echo 1 || echo 0)"
[ "$hits" = "$want" ] || echo "     $hits"
hits=$(code $R | grep -nE '[(,] *m *[,)]|\*m\b|&m\b|&m->|m->(c|d) *[^.]|= *m *[;,)]' | grep -vE '^[0-9]+:void psk_remote_take\(const struct psk_model \*m,')
check "and never the model, or a block of its counters, as a whole or by another name" \
    "$([ -z "$hits" ] && [ "$(code $R | grep -c 'psk_model')" = "1" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $R | grep -nE 'rows|pkt|_seq|err_|save_|version|caps|backend|host|addr|port|hex|field|layer|info|src|dst|ssid|ipv4|psk_fmt|printf|psk_app')
check "nothing of a row, a packet, an address, a file or a formatted text is named in it" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
# The JSON is made from the figures alone: the function that writes it never
# sees the model.
hits=$(sed -n '/^struct cJSON \*psk_remote_json/,$p' $R | grep -cE 'psk_model|m->')
check "the JSON, the state event and the events' timing are made from the figures, which the model is not in" \
    "$([ "$hits" = "0" ] && echo 1 || echo 0)"
hits=$(sed -n '/^struct psk_remote_emit {/,/^};/p' $A/psk_remote.h | grep -E ';' |
       grep -vE '^[[:space:]]*(uint8_t|uint32_t|int64_t|bool) [a-z_]+;[[:space:]]*(/\*.*\*/)?$|^[[:space:]]*char iface\[PPC_IFACE_MAX\];[[:space:]]*(/\*.*\*/)?$|^};$')
check "what is remembered of the events is a state, times and one interface name" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(sed -n '/^struct psk_remote_figures {/,/^};/p' $A/psk_remote.h | grep -E ';' |
       grep -vE '^[[:space:]]*(uint8_t|uint32_t|uint64_t|bool) [a-z_]+;[[:space:]]*(/\*.*\*/)?$|^[[:space:]]*uint64_t [a-z_]+\[[A-Z_]+\];[[:space:]]*(/\*.*\*/)?$|^[[:space:]]*char iface\[PPC_IFACE_MAX\];[[:space:]]*(/\*.*\*/)?$|^};$')
check "the figures are numbers, a flag and one interface name" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
# Every text that can reach the answer: the keys and the enumerated words.
hits=$(code $R | grep -vE '^#include' | grep -oE '"[^"]*"' | LC_ALL=C sort -u | tr '\n' ' ')
want='"arp" "available" "bps" "bytes" "capturing" "classes" "dhcp" "diag" "dns" "dns_answered" "dns_late" "dns_noreply" "dns_nxdomain" "dns_queries" "dns_refused" "dns_retries" "dns_rtt_max_us" "dns_rtt_sum_us" "dns_servfail" "dns_waiting" "elapsed_ms" "end" "ended" "error" "eth" "fill_permille" "findings" "full" "headers" "held" "helper_crashed" "helper_hung" "hold" "icmp" "idle" "iface" "iface_drops" "ipv6" "keep" "kernel_drops" "left" "limit" "limit_s" "link" "none" "other" "pps" "reason" "refused" "request" "requested_by_companion" "saving" "seen" "shed" "shown" "state" "stopped" "stored" "synth" "tcp" "tcp_aborted" "tcp_attempts" "tcp_connected" "tcp_hs_max_us" "tcp_hs_sum_us" "tcp_refused" "tcp_timed" "timeout" "udp" "usb" "user" "wlan" '
check "its keys and words are the contract's list, to the letter" "$([ "$hits" = "$want" ] && echo 1 || echo 0)"
[ "$hits" = "$want" ] || echo "     $hits"
hits=$(grep -lE 'psk_remote_(take|json|state_json)\(' $A/*.c $A/ui/*.c ui/shell/*.c 2>/dev/null | LC_ALL=C sort | tr '\n' ' ')
# (psk_bg.c, for a capture behind another screen, takes them for the word of
# its state and writes that word alone.)
check "the figures are taken and written in the app's own file and nowhere else ($hits)" \
    "$([ "$hits" = "$A/psk_app.c $A/psk_bg.c $A/psk_remote.c " ] &&
       [ "$(code $A/psk_bg.c | grep -cE 'psk_remote_(take|json|state_json)\(')" = "1" ] &&
       [ "$(code $A/psk_bg.c | grep -cE '[^a-z_]f\.[a-z_]+')" = "1" ] && code $A/psk_bg.c | grep -q 'psk_remote_state_name(f.state)' &&
       echo 1 || echo 0)"
hits=$(code $A/psk_app.c | grep -cE 'psk_remote_take\(')
check "and taken in one place, for what the screen shows" "$([ "$hits" = "1" ] && echo 1 || echo 0)"
# Reading reads: it sends the helper nothing and touches no part of the screen.
body() { sed -n -E "/^(static )?[a-z]+ +$1\(/,/^}/p" $A/psk_app.c; }
hits=$( { body psk_ipc_read; body remote_figures; } |
       grep -nE 'psk_session_|psk_do\(|capture_command|psk_sheet|psk_select|psk_set_|psk_open|lv_|psk_text|LOG_|a->[a-z_]+ *=[^=]')
check "capture.status sends the helper nothing, changes nothing and logs nothing" \
    "$([ -z "$hits" ] && [ -n "$(body psk_ipc_read)" ] && [ -n "$(body remote_figures)" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
check "it takes the app as const" \
    "$(body psk_ipc_read | grep -q '^static int psk_ipc_read(const struct psk_app \*a,' &&
       body remote_figures | grep -q '^static void remote_figures(const struct psk_app \*a,' && echo 1 || echo 0)"
# HOLD, RESUME and STOP have one way to the helper, the buttons' own; the
# request cannot reach it in a state whose bar does not offer the button.
hits=$(code $A/*.c $A/ui/*.c | grep -cE 'psk_session_(hold|stop)\(')
check "the helper is told to hold or stop in one function only (3 calls, psk_session.c's own definitions aside), and to stop from the shell's mark" \
    "$([ "$hits" = "6" ] && sed -n -E '/^static void stop\(void\)$/,/^}/p' $A/psk_bg.c | grep -q 'psk_session_stop(bg.session);' && [ "$(body capture_command | grep -cE 'psk_session_(hold|stop)\(')" = "3" ] && echo 1 || echo 0)"
# A start request (capture.request_start; ADR-016 rules 1 and 1a): asking
# raises a sheet and starts nothing; a capture starts in one function, which
# only START on the setup screen and START on that sheet reach.
hits=$(code $A/*.c $A/ui/*.c | grep -cE '\bstart_capture\(a\)')
check "a capture is started in five places: START on setup, START on a request's sheet, LISTEN on AIR's sheet (rule 22), START MIRROR on its own (rule 46), START on a live request's (rule 92)" \
    "$([ "$hits" = "5" ] && body live_answer | grep -q 'start_capture(a);' && body psk_do | grep -q 'start_capture(a);' && body request_answer | grep -q 'start_capture(a);' &&
       body psk_sheet_answer | grep -A3 'case PSK_SHEET_AIR:' | grep -q 'start_capture(a);' &&
       body psk_do | grep -B6 'psk_sheet_show(a, PSK_SHEET_AIR);' | grep -q 'a->ifs\[a->sel\].air' &&
       body psk_sheet_answer | grep -A3 'case PSK_SHEET_MIRROR:' | grep -q 'start_capture(a);' &&
       body psk_do | grep -B3 'psk_sheet_show(a, PSK_SHEET_MIRROR);' | grep -q 'if (a->mirror && psk_mirror_can(a)) {' &&
       echo 1 || echo 0)"
hits=$(code $A/*.c $A/ui/*.c | grep -cE '\brequest_answer\(')
check "the sheet's answer is reached only from a tap on one of its buttons, Back as REFUSE, or a start from a phone with Remote start (amendment 15)" \
    "$([ "$hits" = "3" ] && body psk_sheet_answer | grep -q 'request_answer(a, go);' && body remote_go | grep -q 'request_answer(a, true);' &&
       [ "$(code $A/*.c $A/ui/*.c | grep -cE 'psk_sheet_answer\(')" = "4" ] &&
       code $A/ui/psk_sheets.c | grep -A3 '^static void on_go' | grep -q 'psk_sheet_answer(lv_event_get_user_data(e), true);' &&
       body psk_back | grep -q 'psk_sheet_answer(a, false); /\* Back is REFUSE \*/' && echo 1 || echo 0)"
hits=$( { body psk_ipc_ask; body psk_ipc_unask; body request_watch; body request_over; body client_text; } |
       grep -nE 'start_capture|psk_session_|psk_do\(|psk_sheet_answer|request_answer|a->(keep|limit_idx|sel|cfilter|chosen) *=|LOG_')
check "asking, cancelling and timing out start nothing, choose nothing on the setup screen and log nothing" \
    "$([ -z "$hits" ] && [ -n "$(body psk_ipc_ask)" ] && [ -n "$(body request_watch)" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
check "a request's START is HEADERS with a time limit of the list, whatever was asked" \
    "$(body request_answer | grep -q 'a->keep = PPC_KEEP_HEADERS;' &&
       body request_answer | grep -q 'if (psk_limit_min\[i\] && psk_limit_min\[i\] \* 60u == a->req_limit_s) {' &&
       body psk_ipc_ask | grep -q 'offered |= psk_limit_min\[i\] != 0 &&' &&
       ! body request_answer | grep -q 'PPC_KEEP_FULL' && ! body psk_ipc_ask | grep -qE 'keep|promisc|cfilter' && echo 1 || echo 0)"
hits=$(body psk_ipc_unask | grep -nE 'capture_command|psk_session_|psk_do\(|start_capture|back_to_setup|PSK_ACT_|LOG_')
check "a cancel takes down a sheet and nothing else: it cannot reach a capture that was started" \
    "$([ -z "$hits" ] && body psk_ipc_unask | grep -q 'a->sheet_kind != PSK_SHEET_REQUEST' && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
check "and only the request it names: a late cancel leaves a newer request alone" \
    "$(body psk_ipc_unask | grep -q 'if (strcmp(a->req_token, token ? token->valuestring : "") != 0) {' &&
       body request_over | grep -q "a->req_token\[0\] = '\\\\0';" && echo 1 || echo 0)"
check "the request's sheet goes after 60 s, and at once when the unit is locked or an alarm shows" \
    "$(grep -q '^#define PSK_REQUEST_MS 60000$' $A/psk_app.h &&
       body request_watch | grep -q 'if (!pocketos_shell_app_in_front()) {' &&
       body request_watch | grep -q 'request_over(a, PSK_RR_TIMEOUT);' &&
       code $A/psk_app.c | grep -A3 '^    react(a, changed);' | grep -q 'request_watch(a);' && echo 1 || echo 0)"
check "START on a request's sheet is not taken in the sheet's first moment" \
    "$(grep -q '^#define PSK_REQUEST_SETTLE_MS 1500$' $A/psk_app.h &&
       body psk_sheet_answer | grep -q 'if (kind == PSK_SHEET_REQUEST && go && !request_settled(a)) {' &&
       code $A/ui/psk_sheets.c | grep -q 'psk_button_look(a->sheet_go, false, kind != PSK_SHEET_REQUEST && kind != PSK_SHEET_LIVE);' && echo 1 || echo 0)"
check "a requested capture borrows the interface and the limit, and gives them back" \
    "$(body request_answer | grep -q 'a->req_saved_limit = a->limit_idx;' &&
       body back_to_setup | grep -q 'request_restore(a);' && body start_failed | grep -q 'request_restore(a);' && echo 1 || echo 0)"
check "START on the setup screen ends a request that is still asking" \
    "$(body psk_do | grep -A6 'case PSK_ACT_START:' | grep -q 'request_over(a, 0);' &&
       body request_watch | grep -q 'if (a->starting || psk_capture_present(a)) {' && echo 1 || echo 0)"
check "figures are raised only while the header says a companion is reading" \
    "$(body announce | grep -q 'if (!due || (due == PSK_REMOTE_DUE_STATS && !a->reading)) {' && echo 1 || echo 0)"
check "what a request names is held only for its sheet: cleared with every outcome" \
    "$(body request_over | grep -q "a->req_client\[0\] = '\\\\0';" && body request_over | grep -q "a->req_iface\[0\] = '\\\\0';" &&
       body request_answer | grep -q 'request_over(a, 0); /\* nothing of the request is kept past its sheet \*/' &&
       code $A/ui/psk_sheets.c | grep -q 'psk_text(a->sheet_text, "");' && echo 1 || echo 0)"
# ADR-016 rule 20: the header says that a companion is reading.
check "reading (capture.status, and no other request) marks a reader, and the header and the wide top row say so" \
    "$(body psk_ipc_request | grep -q 'if (a && strcmp(method, "capture.status") == 0) {' &&
       body psk_ipc_request | grep -q 'a->reader_ms = psk_now();' &&
       code $A/ui/psk_live.c | grep -q 'snprintf(h + at, sizeof(h) - at, " · COMPANION");' &&
       code $A/ui/psk_live.c | grep -q 'static const char mark\[\] = "COMPANION · ";' &&
       grep -q '^#define PSK_READER_MS 5000$' $A/psk_app.h && echo 1 || echo 0)"
hits=$(code $A/psk_app.c | grep -cE '\bcapture_command\(a, act\)')
check "which the capture bar and capture.hold / capture.stop both call" \
    "$([ "$hits" = "2" ] && body psk_do | grep -q 'capture_command(a, act);' &&
       body psk_ipc_command | grep -q 'told && capture_command(a, act) != 0' && echo 1 || echo 0)"
check "a request is refused unless the bar offers STOP, and does only what the bar offers" \
    "$(body psk_ipc_command | grep -q 'if (!psk_action_offered(a, PSK_ACT_STOP))' &&
       body psk_ipc_command | grep -q 'told = psk_action_offered(a, act);' && echo 1 || echo 0)"
hits=$(body psk_ipc_command | grep -nE 'psk_session_|psk_sheet|psk_do\(|psk_back|pocketos_shell_go_home|start_capture|back_to_setup|PSK_ACT_(START|DISCARD|NEW|SAVE)|LOG_')
check "a request cannot start, discard, save or leave a capture, and logs nothing" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
check "and is refused under a sheet, by the rule the keys are" \
    "$(body psk_ipc_command | grep -q 'if (sheet_up(a)) {' &&
       body sheet_up | grep -qF 'a->sheet_kind != PSK_SHEET_NONE || psk_fsheet_shown(a) || psk_ssheet_shown(a) || psk_dsheet_shown(a)' &&
       echo 1 || echo 0)"
check "from START on, no setup row takes a tap: the interface, the options, a sheet answered late" \
    "$([ "$(body psk_select_iface | grep -c 'if (a->starting) {')" = "1" ] &&
       [ "$(body psk_option | grep -c 'if (a->starting) {')" = "1" ] &&
       [ "$(body psk_sheet_answer | grep -c 'if (!a->starting) {')" = "3" ] &&
       [ "$(body psk_sheet_answer | grep -c 'if (!a->starting && psk_mirror_can(a)) {')" = "1" ] && echo 1 || echo 0)"
check "nothing is made to be raised while the app is not in front" \
    "$(body announce | grep -q 'if (!pocketos_shell_app_in_front()) {' && echo 1 || echo 0)"
hits=$(grep -ohE '"capture\.[a-z_]+"' $A/*.c $A/ui/*.c | LC_ALL=C sort -u | tr '\n' ' ')
check "the app knows ten methods and two events, and no other capture.* name ($hits)" \
    "$([ "$hits" = '"capture.hold" "capture.live_cancel" "capture.live_status" "capture.open" "capture.request_cancel" "capture.request_live" "capture.request_start" "capture.start" "capture.state" "capture.stats" "capture.status" "capture.stop" ' ] && echo 1 || echo 0)"
hits=$(code $A/*.c $A/ui/*.c | grep -cE 'pocketos_shell_app_event\(')
check "events are raised in three places: the poll's one a turn, and leaving a capture or a request" \
    "$([ "$hits" = "3" ] && [ "$(body announce | grep -c 'pocketos_shell_app_event(')" = "1" ] &&
       [ "$(body psk_destroy | grep -c 'pocketos_shell_app_event(')" = "2" ] && echo 1 || echo 0)"
check "every event is made by psk_remote, from the figures" \
    "$(body announce | grep -q 'data = due == PSK_REMOTE_DUE_STATE ? psk_remote_state_json(&f) : psk_remote_json(&f);' &&
       [ "$(body psk_destroy | grep -c 'data = psk_remote_state_json(&f);')" = "2" ] && echo 1 || echo 0)"
check "four methods open PacketShark, two of them through the lock (Remote start's), and only capture.status is answered for a closed app" \
    "$(code $A/psk_app.c | grep -A1 'psk_ipc_opens\[\] = {' | tr -d '\n' | tr -s ' ' | grep -q '{ "capture.request_start", "capture.request_live", "capture.start", "capture.open", NULL };' &&
       code $A/psk_app.c | grep -q 'psk_ipc_unlocks\[\] = { "capture.start", "capture.open", NULL };' &&
       [ "$(code $A/*.c $A/ui/*.c | grep -c 'psk_ipc_opens')" = "2" ] &&
       code $A/psk_app.c | grep -q 'psk_ipc_status\[\] = { "capture.status", NULL };' && echo 1 || echo 0)"

# ---- a start from a phone with Remote start (ADR-016 amendment 15) -----------------
hits=$({ body psk_ipc_start; body remote_go; } | grep -nE 'PPC_KEEP_FULL|run_rec *=|rec\.on *= *true|stay *= *true|mirror *= *true|capture_command')
check "it asks for no FULL, no recording, no mirror and nothing that stays" \
    "$([ -z "$hits" ] && [ -n "$(body psk_ipc_start)" ] && [ -n "$(body remote_go)" ] && echo 1 || echo 0)"
check "it never takes the place of a capture a person here began" \
    "$(body psk_ipc_start | grep -A1 'if (psk_capture_present(a) && !psk_reopened(a) &&' | grep -q 'a->model->state != PPC_STATE_STOPPED || !a->by_companion' && echo 1 || echo 0)"
check "and the unit says who started it" "$(body remote_go | grep -q 'pocketos_shell_notify(&n);' && echo 1 || echo 0)"

# ---- EVIDENCE OUT's filter expressions (protocol 13, EVIDENCE.md §2) --------------
# The compiler and matcher allocate nothing, read no clock, open nothing and
# loop only within the text and the program; the helper compiles, the shell
# only sends the text (it links ppc_proto.c alone, checked above).
X=$C/ppc_expr.c
hits=$(code $X | grep -nE '\b(malloc|calloc|realloc|free|fopen|open|openat|socket|clock_gettime|gettimeofday|time)\(|\bwhile *\(1\)|\bfor *\(;;\)|goto|#include <(sys/socket|netinet|unistd|time|fcntl|stdlib)')
check "the filter expressions allocate nothing, read no clock, open nothing, and have no unbounded loop or goto" \
    "$([ -f $X ] && [ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(grep -lE 'ppc_expr_(compile|match)\(' $A/*.c $A/*.h $A/ui/*.c $A/ui/*.h ui/shell/*.c 2>/dev/null | tr '\n' ' ')
check "expressions are compiled and matched in the helper alone: the app sends the text ($hits)" \
    "$([ -z "$hits" ] && code $H | grep -q 'ppc_expr_compile(c->expr, &f.expr, &pos, why, sizeof(why))' && echo 1 || echo 0)"
check "the record is 96 bytes: the filter's MACs, outer VLAN and direction (EVIDENCE OUT)" \
    "$(grep -q 'sizeof(struct ppc_record) == 96' $C/ppc_record.h && echo 1 || echo 0)"

# ---- EVIDENCE OUT's exports (EVIDENCE.md §3; ADR-016 amendment 9) -------------
# The engine allocates nothing, opens, renames, syncs and removes nothing,
# reads no clock and writes only to the descriptor it is given, in one
# place; it reads no name a DNS answer gave (a flow's, a talker's), no DHCP
# host name and nothing of EAP but counts, a PORT neighbour's names only
# where rule 44 lets them be written, a network name only for its pseudonym
# or as a FULL file has it; only the helper runs it. The helper makes an
# export only as SAVE makes its files: of a stopped capture, through the
# folder's descriptor, synced, renamed without replacing, the folder synced,
# removed when cut short, its part swept as SAVE's are.
XE=$C/ppc_export.c
hits=$(code $XE | grep -nE '\b(malloc|calloc|realloc|free|fopen|open|openat|creat|rename|renameat2?|unlink|unlinkat|fsync|fdatasync|mkdir|socket|clock_gettime|gettimeofday|time|localtime|gmtime|getenv|system)\(|\bwhile *\(1\)|\bfor *\(;;\)|goto|#include <(sys/socket|netinet|time|fcntl|stdlib)')
check "exports: the engine allocates nothing, makes, renames, syncs and removes no file, reads no clock, has no unbounded loop" \
    "$([ -f $XE ] && [ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
check "exports: bytes leave the engine in one place, a write to its descriptor (classic pcap through ppc_pcapfile)" \
    "$([ "$(code $XE | grep -cE '\bwrite\(')" = "1" ] && code $XE | grep -q 'w = write(x->out.fd, b, n);' &&
       [ "$(code $XE | grep -cE 'ppc_pcap_write_(record|header_linktype)\(x->out\.fd, ')" = "2" ] && echo 1 || echo 0)"
hits=$(code $XE | grep -nE '(->|\.)name\b|qname|ppc_dns_name|ppc_dissect|ppc_format_row|->data\b' | grep -vF 'named ? nb.name : ""' |
       grep -vF 'ifc.name = d.live == 1 && plain(d.iface, 15) ? d.iface : NULL;')
check "exports: no DNS name, no DHCP host name, no packet text but a neighbour's names where rule 44 lets them" \
    "$([ -z "$hits" ] && sed -n -E '/^static int row_port\(/,/^}/p' $XE |
         grep -q 'named = (nb.caps & PPC_CAP_INFRA) != 0 || level_full(x->v);' &&
       sed -n -E '/^static void port_event_ab\(/,/^}/p' $XE |
         grep -qF 'ppc_port_event_names(x->v->port, level_full(x->v), e, a, b);' &&
       sed -n -E '/^static int mac_named\(/,/^}/p' $C/ppc_port.c | grep -qF 'if (!(nbr_caps(n) & PPC_CAP_INFRA)) {' &&
       echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
# Audit H1: how a reopened file was read (view keep, FULL) decides nothing an
# export writes. It is read where a live capture is described and in
# level_full(), which asks the record instead when the capture is a reopened
# one, and takes HEADERS where no record says.
check "exports: the privacy level is the capture's own, HEADERS where nothing says it, never the replay's (H1)" \
    "$([ "$(code $XE | grep -cE 'v->keep\b')" = "2" ] &&
       sed -n -E '/^static int level_full\(/,/^}/p' $XE | grep -qF 'return level_known(v) && (v->reopened ? v->orig->keep : v->keep) == PPC_KEEP_FULL;' &&
       sed -n -E '/^static int level_known\(/,/^}/p' $XE | tr -d '\n' | grep -q '!v->reopened || (v->orig && v->orig->known &&' &&
       sed -n -E '/^static uint32_t take_bytes\(/,/^}/p' $XE | grep -q 'if (n && !level_known(x->v)) {' && echo 1 || echo 0)"
# The session record writes a PORT neighbour event's a and b as the exports
# do: through ppc_port_event_names (rule 44), never as the event holds them.
check "the record: a neighbour event's port ids and names only where rule 44 lets them" \
    "$(code $C/ppc_report.c | grep -qF '(void)ppc_port_event_names(in->port, in->keep == PPC_KEEP_FULL, &ev, &ea, &eb);' &&
       ! code $C/ppc_report.c | grep -qE 'k_text\(w, "(a|b)", ev\.(a|b)\)' && echo 1 || echo 0)"
hits=$(code $XE | grep -nE -- '->ssid\b' | grep -vF 'ppc_air_ssid_pseudonym(x->v->airt->key, (const uint8_t *)b->ssid, b->ssid_len, (uint8_t *)name);' |
       grep -vF 'snprintf(name, sizeof(name), "%s", b->ssid);')
check "exports: a network name read only for its pseudonym, or written as a FULL file has it (amendment 5, rule 33)" \
    "$([ -z "$hits" ] && sed -n -E '/^static void ap_cells\(/,/^}/p' $XE | grep -q 'if (air_pseudonymise(x->v)) {' &&
       sed -n -E '/^static void dev_build\(/,/^}/p' $XE | grep -q 'if (!ppc_air_is_pseudo(v->airt->sta\[i\].mac)) {' &&
       echo 1 || echo 0)"
hits=$(grep -lE 'ppc_export_(begin|step|count|finish)\(' $A/*.c $A/*.h $A/ui/*.c $A/ui/*.h ui/shell/*.c 2>/dev/null | tr '\n' ' ')
check "exports are made in the helper alone: the app asks with protocol 13's lines ($hits)" \
    "$([ -z "$hits" ] && [ "$(code $H | grep -cE 'case PPC_CMD_EXPORT:')" = "1" ] && [ "$(code $H | grep -cE '\bcmd_export\(h, &c\)')" = "1" ] &&
       echo 1 || echo 0)"
check "exports: of a stopped capture only, never during SAVE, one at a time; no SAVE during one" \
    "$(hbody export_state_ok | grep -q 'return h->state == PPC_STATE_STOPPED && h->store_ready && h->save_fd < 0 && !h->xp_active;' &&
       hbody cmd_export | grep -q 'if (!export_state_ok(h)) {' && hbody cmd_xcount | grep -q 'if (!export_state_ok(h)) {' &&
       hbody cmd_save | grep -q 'h->save_fd >= 0 || h->xp_active' && echo 1 || echo 0)"
check "exports: SAVE's durability - synced, renamed without replacing, the folder synced - and cut short, removed" \
    "$(hbody export_step | grep -n 'save_sync(h->xp_fd, \"export\")\|save_publish(h->cap_dirfd, h->xp_part, h->xp_name)\|save_sync(h->cap_dirfd, \"folder\")' |
         cut -d: -f2- | tr '\n' ' ' |
         grep -q 'save_sync(h->xp_fd, "export").*save_publish(h->cap_dirfd, h->xp_part, h->xp_name).*save_sync(h->cap_dirfd, "folder")' &&
       hbody export_abort | grep -q 'unlinkat(h->cap_dirfd, h->xp_part, 0);' &&
       hbody run_session | grep -q 'export_abort(&h, NULL);' && hbody part_name_ok | grep -q '|| ppc_export_name_ok(inner)' &&
       hbody export_pick_name | grep -q 'return ppc_export_name_ok(h->xp_name) ? 0 : -1;' && echo 1 || echo 0)"

# ---- RECORDER app (protocol 14, RECORDER.md §6; ADR-016 amendment 10) -----------
# A recording is the person's choice for one START on setup's own screen
# (rules 1 and 58), HEADERS only and never AIR (rule 59), never a companion's
# (rule 71); Back, CLOSE and TURN NOW say what they end; a recording is
# deleted whole, by the names the recorder makes, never through a link; what
# the timeline says is made in one file, names its states by word and calls
# nothing missing, at fault or scored; the pages wait off the active screen;
# the timeline is asked for by its own poll alone.
TL=$A/psk_tl.c
tl_body() { sed -n -E "/^(static )?[a-z0-9_]+ +\\*?$1\\(/,/^}/p" $TL; }
hits=$(code $A/*.c $A/ui/*.c | grep -cE 'psk_session_record\(')
check "RECORDER: start ... rec is sent in one place, for a START that setup's own choice turned on" \
    "$([ "$hits" = "2" ] && body react | grep -q 'if (f && a->run_rec) {' &&
       [ "$(code $A/*.c $A/ui/*.c | grep -vE '(^|:) *(u\.run_rec = a->run_rec|a->run_rec = u\.run_rec);' | grep -cE 'run_rec = [^f]')" = "1" ] &&
       body start_capture | grep -q 'a->run_rec = a->rec.on && !psk_rec_air(a);' && echo 1 || echo 0)"
hits=$(code $A/*.c $A/ui/*.c | grep -E 'rec\.on = ' | grep -vE 'rec\.on = false;')
check "RECORDER: it is turned on by its sheet's TURN ON alone, and never for AIR" \
    "$([ "$(echo "$hits" | grep -c .)" = "1" ] && tl_body psk_rec_turn | grep -q 'a->rec.on = on && !psk_rec_air(a);' &&
       [ "$(code $A/*.c $A/ui/*.c | grep -cE 'psk_rec_turn\(lv_event_get_user_data\(e\), true\);')" = "1" ] && echo 1 || echo 0)"
check "RECORDER: no companion holds or stops a recording (rule 71)" \
    "$(body psk_ipc_command | grep -A5 'if (a->run_rec || psk_model_rec_alive(a->model)) {' | grep -q 'return POCKETIPC_ERR_POLICY;' && echo 1 || echo 0)"
check "RECORDER: chosen for one START: off again with setup, with FULL, with AIR, and for a companion's request" \
    "$(body back_to_setup | grep -q 'psk_rec_setup_init(&a->rec);' && body request_answer | grep -q 'a->rec.on = false;' &&
       body psk_sheet_answer | grep -A4 'case PSK_SHEET_FULL:' | grep -q 'a->rec.on = false;' &&
       body psk_select_iface | grep -q 'a->rec.on = false;' && tl_body psk_rec_turn | grep -q 'a->keep = PPC_KEEP_HEADERS;' &&
       ! body psk_ipc_ask | grep -q 'rec' && echo 1 || echo 0)"
hits=$(code $A/*.c $A/ui/*.c | grep -cE '\bpsk_rec_delete\(')
check "RECORDER: a recording is deleted from its confirmation alone, never the one being written, by the recorder's own names" \
    "$([ "$hits" = "2" ] && body psk_sheet_answer | grep -q 'psk_rec_delete(a->del_file.name, psk_model_rec_alive(a->model) ? a->model->rc.name : ""' &&
       sed -n -E '/^static enum rec_entry rec_entry_of\(/,/^}/p' $A/psk_saves.c | grep -q 'AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(sb->st_mode) || sb->st_nlink != 1' &&
       sed -n -E '/^static enum rec_entry rec_entry_of\(/,/^}/p' $A/psk_saves.c | grep -q 'ppc_rec_seg_of(name, part) ? REC_SEG : REC_FOREIGN' &&
       sed -n -E '/^static DIR \*open_recording\(/,/^}/p' $A/psk_saves.c | grep -q 'opened.st_ino != as_named.st_ino' && echo 1 || echo 0)"
check "RECORDER: the shell opens a recording by its folder's name through the helper, never a path or a file of it" \
    "$(code $A/psk_session.c | grep -q 'ppc_cmd_format_hopen(line, sizeof(line), name)' &&
       code $A/psk_session.c | grep -q 'ppc_cmd_format_hwindow(line, sizeof(line), name, from_ms, to_ms, seq)' &&
       ! code $TL $A/psk_rec.c $A/ui/psk_recview.c $A/ui/psk_timeline.c $A/ui/psk_tlgraph.c |
           grep -qE '\b(fopen|open|openat|opendir|read|unlink|unlinkat|rename|mkdir|fork|stat|statvfs)\(' && echo 1 || echo 0)"
hits=$(code $A/psk_rec.c | grep -oE '"[^"]*"' |
       grep -niE '\b(missing|unanswered|not answered|no reply|no answer|fault|broken|failed|failure|score|confidence|health|likely|probably|diagnos|misconfig)|%%')
check "RECORDER's words name no fault, failure or missing thing, and no score or percentage" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $A/ui/psk_timeline.c $A/ui/psk_recview.c $A/ui/psk_tlgraph.c $TL | grep -vE 'LOG_(INFO|WARN|DEBUG)' | grep -oE '"[^"]*"' |
       grep -iE '[a-z]{3,}' | grep -vxE '"(psk_app\.h|psk_graph\.h|pos_styles\.h|pocketlog/pocketlog\.h|100M|THE CAPTURE HELPER IS NOT INSTALLED|THE RECORDING WAS CLOSED: THE CAPTURE HELPER STOPPED|NOT OPENED: THE RECORDING COULD NOT BE READ|! NO PACKET OF THIS STRETCH IS ON THE CARD)"')
check "RECORDER's screens add no sentence of their own: their words are psk_rec.c's" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -8
check "RECORDER: the four states of rule 66 by word, beside whatever the chart draws of them" \
    "$(sed -n -E '/^const char \*psk_rec_state_word\(/,/^}/p' $A/psk_rec.c | grep -c 'return "\(KEPT\|SUMMARY ONLY\|NOT RECORDED\|PARTLY\)";' | grep -qx 4 &&
       code $A/ui/psk_timeline.c | grep -q 'psk_text(t->state, psk_rec_state_word(s.state));' && echo 1 || echo 0)"
check "RECORDER: the timeline and the sheet are put on and taken off the active screen, and their screens go with the app" \
    "$(sed -n -E '/^void psk_tlp_place\(/,/^}/p' $A/ui/psk_timeline.c | grep -q 'lv_obj_t \*home = shown ? a->content : a->tl.park;' &&
       code $A/ui/psk_live.c | grep -q 'psk_tlp_place(a);' && body psk_destroy | grep -q 'psk_tlp_destroy(a);' &&
       body psk_destroy | grep -q 'psk_recsheet_destroy(a);' && echo 1 || echo 0)"
hits=$(code $A/*.c $A/ui/*.c | grep -cE 'psk_session_(hist|hevents|hflows)\(a->')
check "RECORDER: the timeline is asked for by its poll alone, while it shows, and not while a finger is on it" \
    "$([ "$hits" = "3" ] && [ "$(tl_body psk_tl_poll | grep -cE 'psk_session_(hist|hevents|hflows)\(a->')" = "3" ] &&
       tl_body psk_tl_poll | grep -q 'if (!psk_tlp_shown(a) || !t->ready || t->dragging || !m->running) {' &&
       grep -q '^#define PSK_TL_REFRESH_MS 10000$' $A/psk_app.h && echo 1 || echo 0)"
check "RECORDER: a capture in memory is let go for a stretch only by the answer to its question" \
    "$(tl_body ask_stretch | grep -q 'psk_sheet_show(a, PSK_SHEET_STRETCH);' && body psk_sheet_answer | grep -q 'psk_tl_stretch(a); /\* RECORDER \*/' &&
       [ "$(code $TL | grep -cE '\bread_stretch\(a\)')" = "2" ] && echo 1 || echo 0)"

# ---- RECORDER engine (RECORDER.md §1, §3; ADR-016 amendment 10) ---------
# The recorder decides and counts: one allocation, no file, no clock, no
# process, nothing of a socket, every loop with a bound; a PORT event's a
# and b only as rule 44 lets them, no name a packet gave. The helper alone
# runs it: started with HEADERS, not AIR and with a limit,
# its writer made before the privilege drop, fed what the buffer took and
# after it took it, ended wherever a capture ends; the card is never waited
# for while one runs; a recording is opened through its folder's descriptor
# and read after the drop; its folder is never named in the log.
RC=$C/ppc_rec.c
hits=$(code $RC | grep -nE '\b(malloc|calloc|realloc|fopen|open|openat|write|read|unlink|unlinkat|rename|fork|pipe|poll|socket|time|clock_gettime|gettimeofday|localtime|gmtime|getenv)\(|\bwhile *\(1\)|\bfor *\(;;\)|goto|#include <(sys/|netinet|arpa|unistd|time|fcntl|poll)' |
       grep -vE 'sink\.open\(')
check "recorder: one allocation, no file, clock, process or socket, no unbounded loop" \
    "$([ -f $RC ] && [ "$(echo "$hits" | grep -c .)" = "1" ] && echo "$hits" | grep -q 'return calloc(1, sizeof(struct ppc_rec));' &&
       echo 1 || echo 0)"
[ "$(echo "$hits" | grep -c .)" = "1" ] || echo "$hits" | head -5
rcbody() { sed -n -E "/^(static )?[a-z ]+\*?$1\(/,/^}/p" $RC; }
check "recorder: a PORT event's a and b only through ppc_port_event_names (rule 44), no name a packet gave" \
    "$(rcbody events | grep -qF 'ppc_port_event_names(now->port, now->keep_full, &x, &e.say_a, &e.say_b);' &&
       rcbody event | grep -qF 'sizeof(r.u.event.a), "%s", e->say_a);' && rcbody event | grep -qF 'sizeof(r.u.event.b), "%s", e->say_b);' &&
       ! code $RC | grep -qE 'qname|ppc_dns_name|ppc_dissect|ppc_format_row|->ssid' && echo 1 || echo 0)"
check "recorder: a file's removal is journaled before it is asked for, its close right behind its last blocks, only a named one goes" \
    "$(rcbody drop_oldest | grep -n 'PPC_RJ_SEG_GONE\|sink.drop(' | cut -d: -f2- | tr '\n' ' ' | grep -q 'PPC_RJ_SEG_GONE.*sink.drop(' &&
       [ "$(code $RC | grep -c 'sink\.drop(')" = "1" ] && [ "$(code $RC | grep -c 'PPC_RJ_SEG_CLOSE')" = "2" ] &&
       rcbody seg_close | grep -n 'sink\.close(\|PPC_RJ_SEG_CLOSE' | cut -d: -f2- | tr '\n' ' ' | grep -q 'sink\.close(.*PPC_RJ_SEG_CLOSE' &&
       rcbody drop_oldest | grep -q 'rc->segs\[i\].state == SEG_KEPT &&' && rcbody ppc_rec_mark | grep -q 'PPC_RJ_SEG_CLOSE' &&
       echo 1 || echo 0)"
hits=$(grep -lE 'ppc_rec_(new|begin|packet|mark|note|tick|end|settle|status)\(|ppc_hist_(new|feed|load)\(|capture_rec_' \
       $A/*.c $A/*.h $A/ui/*.c $A/ui/*.h ui/shell/*.c 2>/dev/null | tr '\n' ' ')
check "recorder: in the helper alone, the app asks with protocol 14's lines ($hits)" "$([ -z "$hits" ] && echo 1 || echo 0)"
check "a recording starts by a START that asks for it, HEADERS, not AIR, with a limit" \
    "$(hbody cmd_start | grep -qF 'if (c->rec && (c->keep != PPC_KEEP_HEADERS || c->air || !c->limit_s)) {' &&
       hbody cmd_start | grep -qF 'if (h->air && c->rec) {' && [ "$(code $H | grep -cE '\brcd_begin\(h, c\)')" = "1" ] && echo 1 || echo 0)"
check "its folder and its writer are made first, before a table or the source and before the drop; its first record after it" \
    "$([ "$(code $H | grep -c 'capture_rec_start(')" = "1" ] && hbody rcd_prepare | grep -q 'capture_rec_start(h->cap_dirfd, h->rcd_name,' &&
       hbody cmd_start | grep -n 'ppc_store_init(\|h->src_open = 1;\|rcd_prepare(h) != 0\|drop_privileges(h, why, sizeof(why))\|rcd_begin(h, c)' |
       cut -d: -f2- | tr '\n' ' ' |
       grep -q 'rcd_prepare(h) != 0.*ppc_store_init(.*h->src_open = 1;.*drop_privileges(h, why, sizeof(why)).*rcd_begin(h, c)' &&
       hbody start_undo | grep -q 'rcd_undo(h);' && echo 1 || echo 0)"
check "it is fed what the buffer took, after it took it and the counters counted it" \
    "$([ "$(code $H | grep -c 'ppc_rec_packet(')" = "1" ] &&
       hbody on_frame | grep -n 'ppc_store_add(&h->store, &r, f->data\|PPC_FATE_STORED\|ppc_rec_packet(h->rcd, &r, f->data, r.cap_len' | cut -d: -f2- |
       tail -3 | tr '\n' ' ' | grep -q 'ppc_store_add(.*PPC_FATE_STORED.*ppc_rec_packet(' && echo 1 || echo 0)"
check "it ends where its capture ends, before the source closes, and when the helper leaves" \
    "$(hbody stop_capture | grep -n 'rcd_stop(h, why);\|ppc_source_close(&h->src);' | cut -d: -f2- | tr '\n' ' ' |
       grep -q 'rcd_stop(h, why);.*ppc_source_close(&h->src);' && hbody run_session | grep -q 'rcd_leave(&h);' && echo 1 || echo 0)"
hits=$(code $H | grep -nE '\brcd_wait\(' | grep -v 'static void rcd_wait(' | grep -c .)
check "the card is waited for in one place, a helper that leaves, 200 ms at most; a test's clock aside" \
    "$([ "$hits" = "2" ] && hbody rcd_leave | grep -q 't0 < REC_LEAVE_MS) {' && hbody rcd_leave | grep -q 'rcd_wait(h, 10);' &&
       hbody test_clock_wait | grep -q 'rcd_wait(h, 10);' && grep -q '^#define REC_LEAVE_MS 200 ' $H && echo 1 || echo 0)"
check "a recording is opened through its folder's descriptor, checked before the drop and read after it" \
    "$([ "$(code $H | grep -c 'capture_rec_open_dir(')" = "2" ] && [ "$(code $H | grep -c 'capture_rec_load(')" = "1" ] &&
       hbody rcd_as_written | grep -q 'capture_rec_open_dir(h->cap_dirfd, h->rcd_name, &code)' &&
       hbody rcd_as_written | grep -q 'open_saved(h->hr_dirfd, PPC_REC_JOURNAL_FILE, PPC_REC_JOURNAL_MAX, &size, &code)' &&
       hbody cmd_hread | grep -q 'capture_rec_open_dir(h->cap_dirfd, c->rec_name, &code)' &&
       hbody cmd_start | grep -n 'drop_privileges(h, why, sizeof(why))\|hread_load(h) != 0' | cut -d: -f2- | tr '\n' ' ' |
       grep -q 'drop_privileges(h, why, sizeof(why)).*hread_load(h) != 0' && echo 1 || echo 0)"
hits=$(code $H | awk '/LOG_[A-Z]+\(/ { on = 1 } on { print } on && /;$/ { on = 0 }' | grep -E 'rcd_name|rec_name|reopen_name|save_name|xp_name')
check "no log line names a recording, a capture or its folder" "$([ -z "$hits" ] && echo 1 || echo 0)"
check "the recorder's test switches are in the test build alone" \
    "$(for v in POS_CAPTURE_TEST_CLOCK POS_CAPTURE_TEST_REC_FAULT capture_rec_test_fault POS_CAPTURE_TEST_REC_BEHIND POS_CAPTURE_TEST_REC_SEG POS_CAPTURE_TEST_REC_SHARE test_clock.src; do
           [ "$(code $H | grep -c "$v")" = "$(sed -n '/^#if POS_CAPTURE_TEST_HOOKS$/,/^#\(else\|endif\)$/p' $H | code /dev/stdin | grep -c "$v")" ] || exit 0
       done; echo 1)"
# ---- RECORDER store (docs/apps/packetshark/RECORDER.md §2, §4; ADR-016 amendment 10) ---
# The journal's bytes: no file, no allocation, no clock. The writer: a
# process of its own that names only a recording's own files, through its
# folder's descriptor; that lets go of everything of the helper's, drops and
# confines itself before it writes; that makes no socket, reads no packet
# and logs nothing; whose faults exist in the test build alone.
hits=$(code $C/ppc_rjournal.c | grep -nE '\b(malloc|calloc|realloc|free|fopen|open|openat|read|write|v?s?n?printf|fprintf|puts|clock_gettime|gettimeofday|time)\(|goto|#include <(stdio|stdlib|unistd|fcntl|time|sys/)')
check "the journal's reader and writer allocate nothing, open nothing, format no text and read no clock" \
    "$([ -f $C/ppc_rjournal.c ] && [ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
W=tools/capture/capture_rec.c
wbody() { sed -n -E "/^(static )?[a-z_ ]+\*?$1\([^;]*$/,/^}/p" $W; }
hits=$(code $W | grep -nE '\b(openat|unlinkat|renameat2?|fstatat|mkdirat|linkat|symlinkat)\(' |
       grep -vE '(openat|unlinkat|fstatat|renameat2?)\((w->)?dirfd, (part|name|PPC_REC_JOURNAL_FILE),' |
       grep -vE '(mkdirat|openat|unlinkat)\((cr->)?cap_dirfd, (cr->)?name,' |
       grep -vE 'fstatat\(fd, "", &held, AT_EMPTY_PATH\)' |
       grep -vE ': *: openat\((w->)?dirfd,( part, O_RDWR \| O_CREAT \| O_EXCL)?')
check "the writer and recovery reach a file only through its folder's descriptor, and the folder through the captures folder's" \
    "$([ -f $W ] && [ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
hits=$(code $W | grep -nE '\b(open|creat|fopen|unlink|rename|mkdir|rmdir|opendir|fdopendir|truncate|stat|lstat|chmod|chown|link|symlink|remove)\(' |
       grep -vE 'open\("/proc/self/maps", O_RDONLY \| O_CLOEXEC\)|open\("/", O_RDONLY \| O_DIRECTORY \| O_CLOEXEC\)')
check "it opens nothing by a path but its own map and the root folder, read only, and lists no folder" \
    "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
check "a segment's two names come from ppc_rec_seg_name() alone; two files are made, the journal and a part, new and never followed" \
    "$([ "$(code $W | grep -c '\.part')" = "1" ] && wbody seg_names | grep -q 'ppc_rec_seg_name(n, name, PPC_REC_SEG_NAME);' &&
       [ "$(code $W | grep -c 'O_CREAT')" = "2" ] && [ "$(code $W | grep -c 'O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600')" = "2" ] &&
       ! code $W | grep -E '"(seg|capture|export)-' | grep -q . && echo 1 || echo 0)"
hits=$(code $W | grep -nE '\b(socket|socketpair|connect|bind|listen|accept|send|sendto|sendmsg|recv|recvfrom|recvmsg|getsockopt|setsockopt|execl|execv|execve|system|popen)\(|\bLOG_|ppc_(decode|dissect|format|store|capfile|pcap_|flow|net_|signals)|PR_SET_PDEATHSIG|#include <(sys/socket|netinet|net/|linux/if|pcap)')
check "the writer makes no socket, starts no program, reads no packet, logs nothing, and outlives the helper to close its file" \
    "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
check "it lets go of every descriptor and shared mapping, then drops, then confines itself, then says it is ready" \
    "$(wbody writer_main | grep -n 'close_others(fds, 4);\|unmap_shared()\|capture_drop(&p) != 0 || capture_confine_writer(&p) != 0\|_exit(write_on(w));' |
       cut -d: -f2- | tr '\n' ' ' |
       grep -q 'close_others(fds, 4);.*unmap_shared().*capture_drop(&p) != 0 || capture_confine_writer(&p) != 0.*_exit(write_on(w));' &&
       wbody write_on | code /dev/stdin | grep -m1 -E '^    [a-z_]+\(' | grep -q 'tell_state(w);' &&
       [ "$(code $W | grep -cE '\bfork\(')" = "1" ] && wbody capture_rec_start | grep -q 'cr->pid = fork();' &&
       [ "$(code $W | grep -cE '\bwriter_main\(cr->dirfd, jfd, to\[0\], from\[1\]\);')" = "1" ] && echo 1 || echo 0)"
wplain=$(sed -n '/^static const int writer_plain\[\] = {$/,/^};$/p' tools/capture/capture_priv.c | code /dev/stdin)
check "its own system call list never names the network, a new process, a copied descriptor, memory, a listing or an identity" \
    "$([ -n "$wplain" ] &&
       ! echo "$wplain" | grep -qwE 'SYS_(socket|socketpair|bind|connect|listen|accept|accept4|getsockopt|setsockopt|getsockname|sendto|sendmsg|sendmmsg|recvfrom|recvmsg|recvmmsg|shutdown|pwrite64|writev|ioctl|dup|dup2|dup3|fcntl|flock|execve|execveat|prctl|ptrace|brk|mmap|mprotect|mremap|seccomp|process_vm_writev|splice|vmsplice|tee|sendfile|copy_file_range|io_uring_setup|io_submit|pidfd_getfd|pidfd_open|clone|clone3|fork|vfork|kill|tgkill|tkill|linkat|symlinkat|mknodat|mkdirat|fchmodat|fchownat|getdents64|setresuid|unshare|mount)' &&
       sed -n -E '/^static unsigned build_writer_filter\(/,/^}/p' tools/capture/capture_priv.c | code /dev/stdin | tail -3 | tr -d '\n ' |
         grep -q 'EMIT(F_RET(SECCOMP_RET_KILL_PROCESS));returnn;}' && echo 1 || echo 0)"
# Rule 68's one call more: a file is made shorter in one place, which asks
# what it is; and only the helper that opens a recording has the call.
check "a file is made shorter in rec_cut() alone, which checks its name, its kind, its one name, the folder and that it gets no longer" \
    "$([ "$(cat $W $H tools/capture/capture_tune.c $C/*.c | code /dev/stdin | grep -cE '\b(f?truncate|fallocate)\(')" = "1" ] &&
       wbody rec_cut | tr -d '\n' | tr -s ' ' |
         grep -q 'strcmp(name, PPC_REC_JOURNAL_FILE) != 0 && (ppc_rec_seg_of(name, &part) == 0 || !part).*!S_ISREG(held.st_mode) || held.st_nlink != 1 || named.st_dev != held.st_dev || named.st_ino != held.st_ino ||.*len > (uint64_t)held.st_size.*return -1;.*ftruncate(fd, (off_t)len);' &&
       [ "$(code $W | grep -cE '\brec_cut\(((w->)?dirfd, (part|PPC_REC_JOURNAL_FILE)|dirfd, name), ')" = "$(code $W | grep -cE '\brec_cut\((w->)?dirfd')" ] && echo 1 || echo 0)"
check "the helper's filter has ftruncate only when it opens a recording; a capture, a recording and a save do not" \
    "$(! sed -n '/^static const int allow_plain\[\] = {$/,/^};$/p' $P | code /dev/stdin | grep -q 'ftruncate' &&
       cpbody build_filter | code /dev/stdin | tr -d '\n' | tr -s ' ' |
         grep -q 'if (opens_recording) { EMIT(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_ftruncate, 0, 1)); EMIT(F_RET(SECCOMP_RET_ALLOW)); }' && echo 1 || echo 0)"
check "a segment is synced, named without replacing, its folder synced, and only then said to be closed" \
    "$(wbody do_close | tr -d '\n' | grep -q 'rec_sync(w->fd, "segment").*rec_publish(w->dirfd, part, name).*rec_sync(w->dirfd, "folder").*w->closed = n;' &&
       wbody rec_publish | grep -q 'renameat2(dirfd, part, dirfd, name, RENAME_NOREPLACE)' && echo 1 || echo 0)"
check "a file is made after its SEG_OPEN, and removed after its SEG_GONE, is on the card" \
    "$(wbody do_open | tr -d '\n' | grep -q 'if (journal_sync(w) != 0) {.*return;.*openat(w->dirfd, part,' &&
       wbody do_drop | tr -d '\n' | grep -q 'w->gone\[i\] != n.*if (journal_sync(w) != 0) {.*return;.*rec_remove(w->dirfd, name)' &&
       [ "$(code $W | grep -cE '\brec_remove\(')" = "3" ] && echo 1 || echo 0)"
check "a recording's faults are in the test build alone: the shipped steps are the calls themselves" \
    "$([ "$(code $W | grep -cE 'test_(fault|seen|counts|hit|nosync)|CAPTURE_REC_TEST')" = \
         "$(sed -n '/^#if POS_CAPTURE_TEST_HOOKS$/,/^#\(else\|endif\)/p' $W | code /dev/stdin | grep -cE 'test_(fault|seen|counts|hit|nosync)|CAPTURE_REC_TEST')" ] &&
       ! code $W | grep -q 'getenv(' && grep -q '^#define POS_CAPTURE_TEST_HOOKS 0$' tools/capture/capture_rec.h &&
       sed -n '/^#else$/,/^#endif$/p' $W | tr -d '\n' | grep -q 'static int step_fails(const char \*what){    (void)what;    return 0;}' &&
       echo 1 || echo 0)"
hits=$(grep -lE 'capture_rec|ppc_rjournal' $A/*.c $A/*.h $A/ui/*.c ui/shell/*.c ui/shell/CMakeLists.txt 2>/dev/null | tr '\n' ' ')
check "the writer, recovery and the journal are the helper's alone: the app reads protocol 14 ($hits)" \
    "$([ -z "$hits" ] && echo 1 || echo 0)"

# ---- a capture behind another screen (ADR-016 amendment 11) ----------------------
BG=$A/psk_bg.c
LV=ui/shell/shell_live.c
check "KEEP RUNNING: turned on by the person's own tap alone; off with setup, for AIR and for a companion's request (rules 72, 73)" \
    "$([ "$(code $A/*.c $A/ui/*.c | grep -cE '[>]stay = ')" = "6" ] && body live_answer | grep -q 'a->stay = false;' && body psk_stay_toggle | grep -q 'a->stay = !a->stay;' &&
       body stay_back | grep -q 'a->stay = true;' && body back_to_setup | grep -q 'a->stay = false;' &&
       body request_answer | grep -q 'a->stay = false;' && body react | grep -q 'a->stay = a->stay && !(f && f->air);' &&
       ! { body psk_ipc_request; body psk_ipc_ask; body psk_ipc_command; body psk_ipc_unask; } | grep -q 'stay' && echo 1 || echo 0)"
hits=$(code $BG | grep -nE 'psk_session_(start|capture|record|reopen|hold|save|view|window|inspect|net|port|flows?|export)|fork\(|exec[lv]|settings_|fopen|[^a-z_]open\(')
check "behind another screen nothing is started, asked for, kept on the card or remembered (rules 80, 81, 84)" "$([ -z "$hits" ] && echo 1 || echo 0)"
[ -n "$hits" ] && echo "$hits" | head -5
check "no mark, no capture (rule 76): whenever it cannot be shown the capture ends, and the shell ends one whose mark went" \
    "$([ "$(code $BG | grep -c '[^d]mark()')" = "4" ] && [ "$(code $BG | grep -c 'if (!mark()) {')" = "3" ] &&
       code $BG | grep -q 'if (!bg.timer || !mark()) {' && body psk_destroy | grep -q 'stays = psk_stays(a) && stay_behind(a);' &&
       sed -n -E '/^void shell_live_tick\(/,/^}/p' $LV | tr -d '\n' | grep -q 'if (!shell_live_mark_visible()) {.*end();' && echo 1 || echo 0)"
hits=$(grep -lE '(^|[^_])shell_live_[a-z]+\(' apps/*/*.c apps/*/*/*.c 2>/dev/null | tr '\n' ' ')
check "no app reaches the mark: PacketShark alone sets it, and nothing hides it ($hits)" \
    "$([ -z "$hits" ] && [ "$(grep -lE 'pocketos_shell_set_live\(' apps/*/*.c apps/*/*/*.c 2>/dev/null | tr '\n' ' ')" = "$BG " ] &&
       ! code $LV | grep -qE 'lw\.mark, LV_OBJ_FLAG_HIDDEN\);$' && echo 1 || echo 0)"
check "the shell ends it before it exits, restarts or turns (rule 80)" \
    "$(code $A/psk_app.c | grep -q '\.shutdown = psk_bg_end,' && echo 1 || echo 0)"
check "the helper is the first to go when memory runs out: set before a session begins, so before the drop (rule 84)" \
    "$(grep -q '^#define HELPER_OOM_SCORE "500"$' $H && [ "$(code $H | grep -c 'oom_score_adj"')" = "1" ] &&
       hbody run_session | grep -q 'oom_score_adj' && echo 1 || echo 0)"

# ---- MIRROR on the screen (ADR-016 amendment 12) -----------------------------------
check "MIRROR: this START's only by its own sheet's answer, never remembered, never a companion's or a key's (rules 46, 47)" \
    "$([ "$(code $A/*.c $A/ui/*.c | grep -cE '[>]run_mirror = ')" = "3" ] && body psk_sheet_answer | grep -A3 'case PSK_SHEET_MIRROR:' | grep -q 'psk_mirror_can(a)' &&
       body psk_sheet_answer | grep -q 'a->run_mirror = a->starting;' && body start_capture | grep -q 'a->run_mirror = false;' &&
       body back_to_setup | grep -q 'a->mirror = false;' && [ "$(code $A/*.c $A/ui/*.c | grep -cE '[>]mirror = !a->mirror')" = "1" ] &&
       ! { body psk_ipc_request; body psk_ipc_ask; body psk_ipc_command; body request_answer; } | grep -q 'mirror' && echo 1 || echo 0)"
check "MIRROR: what a capture leaves of the interface is read, never set, and looked at after every end (rule 87)" \
    "$(! code $A/psk_promisc.c | grep -qE 'ioctl|socket\(|system\(|exec[lv]|fopen\([^)]*"[wa]' && [ "$(code $A/psk_app.c | grep -c 'psk_promisc_ended();')" = "2" ] &&
       [ "$(code $A/psk_bg.c | grep -c 'psk_promisc_ended();')" = "2" ] && body react | grep -q 'psk_promisc_begin(f->name);' && echo 1 || echo 0)"

# ---- LIVE TO WIRESHARK (ADR-016 amendment 13) ----------------------------------------
# Packets leave the unit in one way: from the confined helper into a pipe that
# a command in an SSH session made, for a START that was tapped on its sheet.
# The shell carries the pipe's name and no byte; the gateway knows none of it.
hits=$(grep -lE 'request_live|live_status|live_cancel|ppc_live|/live-' services -r android -r 2>/dev/null | tr '\n' ' ')
check "live: no service and no companion knows of it ($hits)" "$([ -z "$hits" ] && echo 1 || echo 0)"
hits=$(grep -lE 'ppc_live_(init|begin|packet|peek|took|end|held)\(|mkfifo\(' $A/*.[ch] $A/ui/*.[ch] ui/shell/*.[ch] core/pocketpcap/*.c tools/capture/*.c tools/pos/*.c | tr '\n' ' ')
check "live: the queue is the helper's and the pipe the command's; the shell has neither ($hits)" \
    "$([ "$hits" = "$C/ppc_live.c $H tools/pos/pos_live.c " ] && echo 1 || echo 0)"
check "live: START on its sheet alone, a finger's and not in the first moment, never for a capture that runs (rule 92)" \
    "$(body psk_sheet_answer | grep -A5 'if (kind == PSK_SHEET_LIVE) {' | grep -q 'if (!go || live_settled(a)) {' &&
       [ "$(code $A/*.c $A/ui/*.c | grep -cE '\blive_answer\(')" = "2" ] && [ "$(code $A/*.c $A/ui/*.c | grep -cE '[>]run_live = true')" = "1" ] &&
       body live_answer | grep -q 'a->run_live = true;' && body start_capture | grep -q 'a->run_live = false;' &&
       body psk_ipc_live | grep -q 'if (a->starting || psk_capture_present(a)) {' &&
       ! { body psk_ipc_live; body psk_ipc_live_of; } | grep -qE 'start_capture|live_answer|psk_session_|LOG_' && echo 1 || echo 0)"
check "live: the pipe is opened before the drop, without waiting or following a link, and checked to be the command's own" \
    "$(hbody live_open | grep -q 'O_WRONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC' && hbody live_open | grep -q 'S_ISFIFO(sb.st_mode)' &&
       hbody live_open | grep -q 'sb.st_uid != geteuid()' && hbody live_open | grep -q '!= 0600' && hbody live_open | grep -q 'sb.st_nlink != 1' &&
       hbody cmd_start | grep -n 'live_open(\|drop_privileges(h, why, sizeof(why))\|live_begin(h) != 0' | cut -d: -f2- | tr '\n' ' ' |
       grep -q 'live_open(.*drop_privileges(h, why, sizeof(why)).*live_begin(h) != 0' && echo 1 || echo 0)"
hits=$(code tools/pos/pos_live.c | grep -nE '\b(socket|connect|bind|listen|sendto|system|popen|exec[lv][a-z]*)\(')
check "live: the command opens no socket of its own and runs nothing" "$([ -f tools/pos/pos_live.c ] && [ -z "$hits" ] && echo 1 || echo 0)"

# ---- lifecycle ------------------------------------------------------------------
check "the helper is spawned with PR_SET_PDEATHSIG and a parent check" \
    "$(grep -q 'PR_SET_PDEATHSIG' $A/psk_session.c && grep -q 'getppid() != parent' $A/psk_session.c && echo 1 || echo 0)"
check "the helper leaves root for its own identity, drops its capabilities and sets no_new_privs (F1 hardening)" \
    "$(P=tools/capture/capture_priv.c; grep -q 'PR_SET_NO_NEW_PRIVS' $P && grep -q 'SYS_capset' $P && grep -q 'PR_CAPBSET_DROP' $P &&
       grep -q 'setresuid(id, id, id)' $P && grep -q 'define POS_CAPTURE_ID 65532' tools/capture/capture_priv.h &&
       grep -q 'capture_drop(&p)' $H && echo 1 || echo 0)"
check "the helper runs at nice 5 (DESIGN_DECISIONS D5)" "$(grep -q 'define HELPER_NICE 5' $H && echo 1 || echo 0)"
if [ -f ui/shell/shell.c ] && grep -q app_packetshark ui/shell/shell.c; then
    check "the screen stays on while PacketShark is in front (awake_apps)" \
        "$(grep -E 'awake_apps\[\] *=' ui/shell/shell.c | grep -q '"packetshark"' && echo 1 || echo 0)"
fi

echo "packetshark_lint: $failed failure(s)"
exit $((failed > 0))
