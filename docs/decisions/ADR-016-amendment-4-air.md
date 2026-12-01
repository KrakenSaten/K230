# ADR-016 amendment 4: PacketShark AIR, passive Wi-Fi monitoring

Status: **Proposed**, 2026-11-30; final text for the owner's approval,
2026-12-01. Not in force until the product owner accepts it. ADR-016 says a change to its rules "is a change to this ADR and needs the
owner again"; this is that change, kept in its own file so the accepted text
stays as it was accepted (as amendment 1 did).
Date: 2026-11-30
Deciders: product owner (final), AI engineering partner (author)
Depends on: ADR-016 with amendments 1–3; the hardware gate
`docs/hardware/USB_WIFI_MONITOR_GATE.md`; the design
`docs/apps/packetshark/WIFI_MONITOR.md`.

## Why

ADR-016 was written for a capture that sees this device's own network:
Ethernet, or Wi-Fi in managed mode, where the driver hands up decrypted
frames of the network the unit joined. A USB adapter in **monitor mode**
(an RTL8822BU on U1, VERIFIED 2026-11-30) sees every 802.11 frame on a
channel within radio range:

- the beacons of networks that are not the owner's;
- the management frames of devices that never joined the owner's network,
  including their hardware addresses;
- the names of networks those devices search for (probe requests);
- the length and timing of everyone's encrypted traffic.

ADR-016's rules do not cover that. It is a different privacy class, so it
needs its own rules. Changing the channel also needs a privilege that the
capture helper gives up before it reads a frame (`CAP_NET_ADMIN` over
nl80211), which needs a second process. ADR-016 has no rule for one.

## What does not change

- Rules 1 to 18 of ADR-016, as amended by amendments 1 to 3, stand for every
  capture, AIR included. These include:
  - START only on the unit;
  - one capture at a time;
  - a capture ends when the app is left;
  - the 15-minute default limit;
  - memory-bounded storage;
  - SAVE only on request, into `/root/Captures`;
  - nothing uploaded, nothing logged;
  - the state on every screen, and the screen kept awake;
  - parsing only in `pos-capture`, after the identity change, the empty
    capability sets, the own network namespace and the system call filter.
- The onboard Wi-Fi stays `netd`'s. AIR never touches `wlan0` or `wlan1`.

## The added rules

**22. AIR is a separate, explicit choice.**
- An AIR capture is offered only for an interface whose driver is on the
  helper's list of drivers verified for monitor mode (W1: `rtw_8822bu`).
- It is chosen on the setup screen as its own medium, never by default.
- Every AIR START shows a confirmation that states:
  - that the capture sees nearby networks and devices, not only the
    owner's;
  - what is kept (rule 25);
  - that it is for networks the person administers or is authorised to
    analyse.
- A paired companion cannot request an AIR capture (amendment 1, rule 1a:
  a request can ask only for what a tap without a further confirmation
  could).

**23. Receive only, enforced in three places.**
- The monitor interface is never given a frame to send. `pos-capture`'s
  socket stays receive-only under the amendment 3 filter.
- The tuner (rule 27) sends nl80211 messages of four kinds and no other:
  - looking up the nl80211 family;
  - adding the monitor interface, or putting back the adapter's own
    managed interface;
  - deleting an interface;
  - setting the channel.
- It never sends a frame, never scans, probes, authenticates, associates,
  joins, starts an AP or injects. `tests/packetshark_lint.sh` refuses the
  nl80211 commands for those actions in the tuner's source.
- Deauthentication, jamming and any other attack are excluded now and as
  options.

**24. Station pseudonyms, made at decode, never undone.**
- A random 128-bit key is drawn when an AIR capture starts. It lives only
  in the helper's memory and is never sent, shown, saved or logged.
- Before a frame is analysed, stored, shown or saved, every unicast address
  in its 802.11 header that is not an access point's BSSID is replaced in
  place. The replacement is a pseudonym: `0e:` followed by 40 bits of a
  SipHash-2-4 of the address under that key.
- A pseudonym is stable within the capture and unlinkable across captures.
- The real address is never stored, shown, saved or logged. The tables
  hold the pseudonym and one bit: whether the real address was locally
  administered (a randomised MAC).
- A control frame's transmitter address with the group bit set is a
  bandwidth signalling TA (VHT and later): a station's own address with
  that one bit set. It is judged without the bit, pseudonymised like any
  other, and the bit is set again on the pseudonym. The carried frame of a
  control wrapper is treated as that frame would be.
- Broadcast and group addresses, and a frame's own BSSID, stay as sent.
  BSSIDs are infrastructure identifiers that access points broadcast. An
  address is kept as a BSSID only where the frame's own header names it so:
  the BSSID field of a management frame, or the access point's side of a
  data frame by its To-DS/From-DS bits.
- Having beaconed exempts no address. A beacon is anyone's to send: one
  forged with a station's address as its BSSID names that address in its
  own frame, but every frame the station itself sends still carries its
  pseudonym.
- The cost: an access point's address in a control frame (RTS, CTS, ACK,
  block ack), which has no BSSID field, is always pseudonymised, and so is
  every address of a four-address (WDS, mesh) data frame.

**25. Data minimisation in what is kept.**

| Keep mode | What is stored |
| --- | --- |
| HEADERS (the default) | radiotap and the 802.11 header of every frame. Of a management body only what carries no station address: a beacon's or probe response's fixed fields and the elements on a fixed list (SSID, rates, channel, TIM, country, BSS load, ERP, RSN, mobility domain, HT, VHT, HE and EHT capabilities and operation, extended capabilities, power and channel-switch elements, and the WPA and WMM vendor elements); of every other management frame its fixed fields alone (capability, listen interval, status and reason codes, association id, algorithm and sequence, an action's category and code). So no probe request names, no Wi-Fi Direct, WPS, Multi-Link, neighbour report or other vendor element, no previous access point of a reassociation. Control frames whole (header only, by their nature). Of an extension frame its header. Never a data body. |
| FULL | the frame, its 802.11 header pseudonymised as in rule 24. Bodies are kept whole: an unencrypted data body (rare; open networks) and management elements (Wi-Fi Direct, WPS, Multi-Link) can carry station addresses and device names as sent, because the pseudonyms are written into the header only. Needs its own confirmation, which says so. Never remembered. |

- The minimisation is done in the stored copy at decode, before anything
  reads it; the facts the analysis needs (security, channel, reason and
  status codes) are read from the frame first.
- The frame check sequence is removed in both modes.
- The station tables keep counts, signal strength, channel and the
  associated BSSID: no names, no payload.

**26. What is shown and saved.**
- The app shows:
  - access points by SSID and BSSID;
  - stations only by pseudonym;
  - probe requests as counts, never their requested names. INSPECT says
    the names are there and not shown. Under FULL they stay in the stored
    bytes, so the hex view and a saved file hold them.
- Network names stay visible during the capture (NEARBY, the rows,
  INSPECT, the hex view), as they were sent, phone hotspots carrying
  personal names included: that is what the analysis is for.
- A saved AIR capture is a radiotap pcap (link type 127) of the stored,
  pseudonymised bytes.
  - Under HEADERS it holds no real station address, and no network name:
    the export writes each SSID as the session's pseudonym of it (the same
    length, letters a-z and digits 2-7, SipHash-2-4 of the name under the
    session key), so the file keeps which frames share a network but not
    its name. A hidden network's empty name stays empty. BSSIDs stay as
    sent.
  - Under FULL it holds the names and whole bodies (rule 25).
- The save sheet says which: under HEADERS that network names are replaced
  by pseudonyms, access points keep their addresses and devices appear
  only by pseudonym; under FULL that the file holds names, addresses and
  whole frames that can name devices.

**27. The tuner: the one process that may change the channel.**
- `pos-capture` starts it as `pos-capture tune` before its own privilege
  drop. The tuner never reads a frame.
- As root, it does only these things:
  - checks that the interface's driver is on the list (rule 22) and that
    the adapter's own interface is down (not in use);
  - deletes that interface;
  - adds the monitor interface `psk-mon0` and brings it up.
- It then drops to `CAP_NET_ADMIN` alone, sets `no_new_privs`, and installs
  its own seccomp filter. From then on it can do only these things:
  - receive and send on its netlink socket;
  - read its command pipe and write its status pipe;
  - wait and keep time;
  - end.
- It runs the channel plan of rule 28.
- When the capture stops, when its pipe closes or when its parent dies, it
  deletes `psk-mon0`, puts back the adapter's own interface (down, under
  its old name) and ends. A capture that cannot get the tuner ready is
  refused; the helper waits (up to 3 s) for the tuner to put back anything
  it changed before it says so.
- When the adapter is unplugged (the kernel answers ENODEV), the tuner puts
  nothing back: the kernel removes the adapter's interfaces itself, and a
  station made while it unregisters the adapter would be orphaned. The
  replugged adapter gets its own interface. The capture ends as LINK LOST.
- A tuner killed outright (`kill -9`, the out-of-memory killer, its own
  filter) cannot put the adapter back: `psk-mon0` stays and the adapter's
  own interface is gone. Recovery goes through the same path as any
  capture, with no new privileged code:
  - setup offers a `psk-mon0` on a verified driver as the AIR adapter
    (LEFT LISTENING · START RESTORES IT). Setup shows only while no
    capture runs, and one capture runs at a time, so such a `psk-mon0` is
    nobody's;
  - the tuner accepts `psk-mon0` as its interface only when it is a
    monitor interface (type 803) on a verified driver, makes it again, and
    at the end puts the station back under the next free `wlanN` (the
    kernel resolves `wlan%d`), since the old name is not known.
  The driver reload (`S42doors-usbwifi restart`), a replug or a restart
  also recover it.
- A channel the driver refuses is skipped for one dwell. A whole round of
  refusals, or the adapter gone, ends the capture.

**28. The channel plan is fixed at START.**
- The plan is either one channel, or a list of at most 16 channels hopped
  in order, with a dwell time of 100 ms to 5 s.
- It cannot be changed during the capture.
- Every frame's own radiotap frequency is what the analysis uses. The plan
  only decides where the radio listens.

**29. AIR evidence is observation, not accusation.**
- A MARK in an AIR capture keeps what was observed around it:
  - access points heard for the first time;
  - joins (authentication and (re)association);
  - leaves (deauthentication and disassociation, with their reason code);
  - stations heard for the first time.
- Stations appear by pseudonym.
- W1 draws no conclusions: there are no "attack" or "rogue" verdicts.
  Detection of suspicious behaviour is W2, and needs its own review.

**30. Logs.** The helper and the tuner log lifecycle lines only: the plan's
size, channel changes as counts, errors. No SSID, BSSID, pseudonym or
address is logged.

## Consequences

- Needed for W1:
  - `core/pocketpcap/ppc_air.[ch]`: radiotap, 802.11, pseudonyms, tables;
  - the tuner in `tools/capture`;
  - protocol 8;
  - the AIR setup, confirmation and NEARBY view in the app;
  - the image's `doors-rtw88` package;
  - tests and lint for rules 22 to 30.
- Risks accepted with this amendment, if accepted:
  - **A bounded privileged sibling.** The tuner keeps `CAP_NET_ADMIN` for
    the capture's life. A bug in it, not an exploit through packet data (it
    reads none), could change any network interface of the unit within
    the nl80211 calls its filter allows. Its input is the plan from argv
    and a pipe from the helper that carries no packet bytes.
  - **Pseudonyms are not anonymity.** Within one capture a station can
    still be followed by pseudonym, by signal strength and timing. An
    access point's SSID (live) and BSSID are kept as sent, and a BSSID can
    be looked up in public databases, which also tells the network's name
    a HEADERS export hides.
  - **Access points pseudonymised where a frame does not name them.** In
    control frames and four-address frames an access point's address is a
    pseudonym (rule 24).
  - **What the live view shows is not minimised.** Personal names in
    SSIDs are shown during the capture; only exports replace them.
  - **FULL keeps what HEADERS cuts**, by its own confirmation.
  - **Elements not on the list are cut even when harmless.** A HEADERS
    capture loses, for instance, neighbour reports and vendor elements;
    the list can grow only by amending rule 25.
  - **Lawfulness is the deployer's question.** Whether passive reception
    of third parties' management frames is lawful in a given country and
    setting is for the owner and legal counsel. The confirmation (rule 22)
    makes the person state their authorisation; it does not make the
    capture lawful.
- The helper's filter (amendment 3) allows `getsockname`: libpcap calls it
  after ENETDOWN to tell an interface gone from one down. It reads only
  the socket's own address. Without it an unplugged adapter, or an
  Ethernet interface that went away, ended the helper by SIGSYS (G11).
- The rtw88 firmware's licence (`LICENCE.rtlwifi_firmware.txt`) ships in
  the image with the firmware, installed by `doors-rtw88`
  (`THIRD_PARTY_LICENSES.md` §5).

## The owner's product decisions (2026-12-01), as applied

The open questions of the merge-readiness review were decided by the owner
on 2026-12-01; the rules above are written to them:

1. **SSIDs.** Network names stay visible during active analysis; exports
   do not keep them unnecessarily: a HEADERS export replaces them by
   session pseudonyms (rule 26). FULL, with its own confirmation, keeps
   them.
2. **Station addresses in management payloads.** Under HEADERS, no
   management body element that can carry a station's address or name is
   kept (rule 25, a fixed list of what is kept, conservative by design).
3. **An untrusted beacon alone exempts nothing.** Only a frame's own
   header names its BSSID (rule 24).
4. **Per-session pseudonyms and the existing minimisation** are unchanged.
5. **The tuner killed outright** is recovered through a normal capture
   (rule 27), with no new privileged process and the tuner's privileges
   unchanged.
6. **Conservative over incomplete.** Where an element's contents are not
   known to be free of station data, it is cut.

What stays for the owner: accepting this amendment (it is still proposed
and binds nothing until accepted), or accepting it with changes.

## Evidence

- Monitor mode, radiotap, channel switching, coexistence with the onboard
  Wi-Fi, an 8-minute hopping soak with no host-side loss: VERIFIED on Unit
  B, 2026-11-30 (`docs/hardware/USB_WIFI_MONITOR_GATE.md`).
- `CAP_NET_ADMIN` is checked when nl80211 commands are sent, against both
  the socket's opener and the caller (`netlink_ns_capable`): DOCUMENTED
  (kernel source, `net/netlink/af_netlink.c`, `net/netlink/genetlink.c`).
  This is why the confined helper cannot tune, and why the tuner keeps that
  capability.
- The rest is recorded with the W1 validation.

## Decision record

| Date | Event | By |
| --- | --- | --- |
| 2026-11-30 | Proposed with PacketShark AIR W1 (pull request KrakenSaten/K230#198) | AI engineering partner |
| 2026-12-01 | Revised in review: bandwidth signalling TA and control wrapper (rule 24), the tuner's refusal, kill and refused-channel behaviour (rule 27), open decisions listed. Still proposed | AI engineering partner |
| 2026-12-01 | Owner's product decisions on SSIDs, management payloads, beacon trust and tuner recovery applied (rules 24 to 27); final text prepared for approval. Still proposed | product owner (decisions), AI engineering partner (text) |
