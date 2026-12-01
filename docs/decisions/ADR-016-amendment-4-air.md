# ADR-016 amendment 4: PacketShark AIR, passive Wi-Fi monitoring

Status: **Proposed**, 2026-11-30. Not in force until the product owner accepts
it. ADR-016 says a change to its rules "is a change to this ADR and needs the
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
- Broadcast and group addresses and BSSIDs stay as sent. BSSIDs are
  infrastructure identifiers that access points broadcast. An address is a
  BSSID when the frame's own header says so (the BSSID field of a
  management frame, or the access point's side of a data frame by its
  To-DS/From-DS bits), or when it has beaconed.
- An access point heard before its first beacon, in a control frame only,
  is pseudonymised until then. That is the cost of the rule.

**25. Data minimisation in what is kept.**

| Keep mode | What is stored |
| --- | --- |
| HEADERS (the default) | radiotap and the 802.11 header of every frame. Management frame bodies are kept, except the body of a probe request: the names a device searches for are cut. Control frames are kept whole. Data frame bodies are never kept. |
| FULL | the frame, its 802.11 header pseudonymised as in rule 24. A data body that travels unencrypted (rare; open networks) can carry addresses as sent, because the pseudonyms are written into the header only. Needs its own confirmation, which states that it keeps probed network names and encrypted data. Never remembered. |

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
- A saved AIR capture is a radiotap pcap (link type 127) of the stored,
  pseudonymised bytes. It contains no real station address.
- The save sheet says it contains nearby networks' names and addresses.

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
- A tuner killed outright cannot put the adapter back. Until the driver is
  reloaded (`S42doors-usbwifi restart`), the adapter is replugged or the
  unit restarts, the adapter stays a monitor interface and AIR is not
  offered.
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
    access point's SSID and BSSID are kept as sent.
  - **Some access points are pseudonymised.** One heard only in control
    frames is pseudonymised until it beacons.
  - **Lawfulness is the deployer's question.** Whether passive reception
    of third parties' management frames is lawful in a given country and
    setting is for the owner and legal counsel. The confirmation (rule 22)
    makes the person state their authorisation; it does not make the
    capture lawful.

## Open decisions for the owner (2026-12-01)

Raised by the Unit B gate and the merge-readiness review. W1's code does
what the rules above say, except where noted.

1. **Acceptance.** This amendment is proposed. The code it governs should
   not reach master, or a release, before it is accepted (or accepted with
   changes).
2. **Personal names in SSIDs.** Rule 26 shows SSIDs as sent. Phone
   hotspots often carry a person's name, so NEARBY and a saved file name
   third parties. Keep as sent, or mask SSIDs that are not the owner's?
3. **Station addresses in management bodies.** Rule 25 keeps management
   bodies under HEADERS; rule 26 says a saved file holds no real station
   address. Some elements carry station addresses (Wi-Fi 7 Multi-Link,
   Wi-Fi Direct Group Info, Wi-Fi Direct and NAN action frames), and W1
   rewrites 802.11 headers only. Choose one: cut or rewrite those elements,
   cut management bodies other than beacons and probe responses, or word
   rule 26 as "no real station address in any 802.11 header".
4. **BSSID by assertion.** Rule 24 trusts a frame's own BSSID field and any
   address that has beaconed. A transmitter that forges a beacon with a
   station's address as BSSID makes that station's frames keep its real
   address for the rest of the capture. Accept as a cost of the rule, or
   require more than one beacon?
5. **The tuner killed outright** leaves the adapter in monitor mode until a
   driver reload, replug or restart (rule 27). Accept, or ask for recovery
   in `S42doors-usbwifi` or sysd?
6. **The firmware licence.** `LICENCE.rtlwifi_firmware.txt` must be in the
   image's notices before an image ships with `doors-rtw88`
   (`THIRD_PARTY_LICENSES.md` §5).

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
