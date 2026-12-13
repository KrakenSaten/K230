# RIFT

The mesh client for Doors: what this node is, what state its radio service is
in, which nodes it has heard, and how a packet would get to one of them.

**Status:** on master: phase 1 (ACTIVITY, NODES — unit A bench gate PASS
2026-09-19, `docs/hardware/RIFT_PHASE1_BENCH_GATE.md`), phase 2 (COMMS —
unit A re-gate PASS 2026-09-20) and channels (on-air gate A–D PASS
2026-09-21, `docs/hardware/RIFT_CHANNELS_GATE.md`).

Also on master: the RIFT improvements - the ADVERT buttons, forgetting a node
or its route, the per-message ACK deadlines in meshcored and the screen-space
changes described below (unit A gate PASS 2026-09-22,
`docs/hardware/RIFT_IMPROVEMENTS_GATE.md`); 256 retained nodes, newest first
(unit A gate PASS 2026-09-22, `docs/hardware/MESH_NODE_CAPACITY_256_GATE.md`);
and, host-tested only (2026-09-23), channel conversations keyed by the
channel rather than the slot, so a reused slot does not inherit an old
channel's history and a reply from a left channel is refused. Every gate
above ran bench-deployed builds; none ran from a flashed v0.0.11 image.
Known limits are in docs/KNOWN_ISSUES.md ("RIFT, the mesh client").

On `feat/rift-ui-next` (merged, in the image since 0.2.0), **host-tested only**
when written (2026-09-26, no hardware yet):
the whole node table (256) in a virtual NODES list, denser COMMS and threads,
an activity measure on every node and conversation, and a DM sound behind a
setting - which in this build is silent, because Doors has no notification
sound for an app to ask for ("The DM sound", below).

On `feat/rift-management` (merged, in the image since 0.3.0), **host-tested
only** when written (2026-10-01, no hardware): a
channel's sender before its message, a search over NODES and its ZERO-HOP
repeater view, the NET section drawn (the hop rings), channels joined and left
from ACTIVITY, the node renamed, and the path hash size of its floods
(1/2/3 bytes) chosen - see "Managing the node" below and
`docs/hardware/RIFT_MANAGEMENT_GATE.md` for what is left to prove on a unit.

RIFT puts a packet on the air in two places, both at a reader's press, and
the whole of "What it is not" below is about where that is allowed to happen
and what it is not allowed to claim.

The design is `docs/design/rift/HANDOFF.md`, approved 2026-09-19; that
package is the contract and this phase implements part of it.

## Two engines: MeshCore and UMSHNO (Dual Mesh M1, ADR-020)

RIFT runs on one of two mesh engines, chosen in **SYSTEM → MESH PROTOCOL**:
MeshCore (meshcored, as always) or UMSHNO (umshnod, the UMSH protocol, as on
RIFT's T-Deck). The choice is sysd's (`mesh_engine.*`, docs/api/system.md)
and survives a reboot; switching restarts only the two mesh services, never
Doors, and transmits nothing. On Unit A since 2026-12-13; the owner has
exchanged UMSH Public-channel messages with a T-Deck (docs/services/UMSHNOD.md).

- **Which service RIFT reads** is the one sysd says is chosen
  (`rift_engine.c`: asynchronous, a bounded connect, asked every 5 s and every
  0.5 s while a switch runs; MeshCore until sysd answers). When the engine
  changes, RIFT closes its connection and lets go of everything it learnt -
  nodes, channels, messages, read marks, the receive log, the selection -
  before reading the other: one engine's mesh is never shown as the other's.
  Each engine keeps its own identity, contacts, channels and messages in its
  own service; RIFT's own preferences (sounds, favourites) are shared.
- **MESH PROTOCOL** heads SYSTEM's right column (in portrait it follows
  DEVICE and ADDRESSING), so DEVICE's ADVERT buttons stay in view as SYSTEM
  opens in landscape. It shows the engine in force and its service, MESHCORE and
  UMSHNO (the one in force drawn chosen), and asks before switching: "Switch
  to UMSHNO?" with **STAY** first and accented. Then sysd's progress
  ("Switching to UMSHNO: stopping MeshCore, starting UMSHNO…") and its
  outcome, a failure in sysd's own words and whether the previous engine is
  back. MESHCORE is not offered where MeshCore is not enabled (set up the
  radio in Controls first), UMSHNO where umshnod is not installed.
- **UMSHNO RADIO** (UMSHNO only): the profile in force (name, frequency,
  bandwidth, SF, CR, power); CHANGE PROFILE lists UMSHNO's vetted profiles
  that radiod's region allows, one chosen behind a confirmation
  (`mesh.set_radio`). MeshCore's radio settings are not changed here.
- **On UMSHNO, MeshCore-only parts are not shown** rather than approximated:
  ADDRESSING (path hash), ADVERT NEAR (one ADVERT instead), RX LOG and TROPO
  (MeshCore's receive log), REPEATERS 0-HOP, NODES' ZERO-HOP and NET,
  RE-ROUTE, MAP's TRAFFIC, the explicit route (the service says
  `explicit_direct_send: false`), and channels by key: UMSHNO joins a channel
  by its name (HASHTAG), and a private UMSH channel comes as a UMSH link,
  which this milestone does not take in the UI. The name goes **as typed**,
  with no `#` added: UMSH keys a channel by the exact name with letters folded
  to lower case, so `Test` is `test`, and `#test` is another channel. 1-31
  ASCII bytes, no `:`. Eight channels at a time; a ninth is refused by umshnod
  until one is left.
- **Direct conversations are by whole key** on both engines; UMSHNO refuses a
  prefix. UMSHNO's message history is persistent and its ids survive a
  restart; RIFT reads it on every connect.
- A direct message on UMSHNO shows SENT (the route is UMSH's own choice),
  then DELIVERED or NO ACK; a channel message stays SENT.

Tests: `tests/rift_engine_test.c` (the sysd client), `tests/rift_umsh_ui_test.sh`
(the real umshnod behind a stand-in radiod and a scripted sysd, rift_app_test's
`umsh` session in both orientations, screenshots with `RIFT_SHOTS_DIR`).

## What it is

Five tabs: **ACTIVITY · NODES · COMMS · MAP · SYSTEM**. NET, the design's
fourth section, is a view under NODES (its tab stays lit; LIST, Esc or Back
return to the node list), opened from NET in NODES' find bar. ACTIVITY is
status and traffic only; every setting is on SYSTEM. The strip fits its tabs
to the row: their padding gives way first, then ACTIVITY and SYSTEM shorten
to ACT and SYS (portrait at a larger text size).

- **ACTIVITY** — over everything, **TROPO**: a warning sign and one line
  that say whether packets are arriving over far more relays than this mesh
  ordinarily has (below, "TROPO"). Then **MESH ACTIVITY**, the live picture
  of what this node hears (below, "Heard on air, live"): six figures, the
  live graph by packet type, the mix and its legend; then the **LIVE FEED**
  frame by frame.
  Under them the radio service's state and the reason for it in the
  service's own words; on one line, whether radiod is connected and what
  state it reported, whether the lease is held and whether the node can
  transmit; how many nodes the service holds, which build of meshcored is
  answering, and the service's own traffic count (`RX 2627 · TX 6 OK`, with
  failed, unknown and no-receive-after transmits named only when there were
  any), and this node's name and hash, read only. Then the nodes heard most
  recently, and the raw frame feed. A full node table is said here in words,
  with what to do about it. Nothing on ACTIVITY changes a setting.
- **SYSTEM** — **DEVICE**: this node's name, hash and key, the two **ADVERT**
  buttons (below) and RENAME; **ADDRESSING**: the 1/2/3-byte path hash;
  **SOUND**: the DM and channel sound switches; **CHANNELS**: join, leave and
  mute; **SESSION**: CLOSE RIFT ("Managing the node", "The message sounds").
- **MAP** — the nodes whose adverts carry a location, on a dark graticule
  or, with BASEMAP on, over OpenStreetMap's map ("MAP").
- **NODES** — every node the service holds (all 1000 its table can), as
  36 px rows: link glyph, name, role, hop strip, hop count, RSSI, SNR
  (landscape), last heard and the activity pulse (below). Grouped into
  heard within 12 h, not heard for longer, and never heard. The list is
  virtual: a pool of rows is placed over whatever part of it is on screen,
  so 1000 nodes cost what a screenful does. A row selects and
  does nothing else; the selection expands in place into the state line, the
  path written out, the signal, and a 56 px action bar: **MESSAGE** and
  **DETAIL ›** (no MESSAGE for a repeater or sensor, "Repeaters"). **DETAIL** pushes a screen that opens with its actions —
  **MESSAGE**, **RE-ROUTE**, **FORGET** — then the link state, the hop
  ladder, the path changes RIFT has seen, and the identity. In landscape the
  same detail is the pane beside the list.
- **NODES' find bar** — over the list: typing narrows it as it goes, by part
  of a name (case-insensitive, Æ Ø Å included) or two or more hex characters
  of the key (the node hash); Esc or CLEAR gives the whole list back, and an
  empty result is said in the footer. **ZERO-HOP** narrows it to the
  repeaters heard with no relay in between - last advert with
  `advert_hops: 0`, or a direct learned route - and asks the service for a
  fresh node list as it turns on. Nothing is transmitted to find them: a
  repeater appears when its own advert reaches this device. Neither changes
  the cache or the service.
- **COMMS** — the conversations as 36 px rows: link glyph, name, the newest
  message as a preview, the unread pill, when the other side was last heard
  from with its activity pulse, and how that peer is reached. **MeshCore's Public
  channel is always the first row**: it is known by the service's word about
  its key (`mesh.channels`, `well_known: "public"` - the service compares
  the key it holds with `8b3387e9c5cdea6ac9e5edbaa115cd72`), never by its
  local name or its one-byte hash, and every other row keeps the order it
  had - newest talk first, then joined channels nothing was said on. A node
  that does not hold the Public key has no such row; none is invented.
  **Opening a conversation gives its composer the keys**: the thread's
  field in portrait, the command line's in landscape, so typing on the
  keyboard base needs no tap first (the touch keyboard still comes up only
  on a tap). Up and Down in the composer step through the conversations,
  Esc clears what was typed and, with nothing typed, goes back to ACTIVITY
  as it did from the list. A dialog or a form that holds the keys keeps
  them. In portrait
  the list is as tall as its rows - up to five while a thread is open, and
  all but the composer's room while none is - rather than a fixed 268 px.
  Choosing one opens its thread: the messages oldest first, each a body in
  the label type (sans 20 / 24 / 28 at Small / Medium / Large; it was body
  type, 16 / 19 / 22) - on a channel with the claimed sender before it in
  the same size and its identity accent (it was a 14 px caption) - a
  2 px rule on the side that says which of you said it, and **one** caption
  — on the body's own line when both fit, which for a short message is one
  line in all — how long ago, then the service's own word for its state:
  `4m · DELIVERED · ACK 41 s`, `1m · RECEIVED · −88 dBm · SNR 6.5`,
  `SENT · FLOOD`, `NO ACK`, `FAILED`. Under it the composer. The unread count
  rides on the COMMS tab, so it is visible from the other sections. A
  conversation that does not exist yet is started from **NODES**: select a
  node and press **MESSAGE**, from the row's action bar or the detail's, and
  COMMS opens on that peer with the composer live and the thread honestly
  empty — no placeholder message is invented to make it look begun.
  **Turned, COMMS is a console** (DS §37.2): the shell builds no header for
  RIFT in landscape, so the section strip is the top row - a data row with
  a back slab at its left - the list is 260 px of glyph, name, pill and
  age, the thread has the rest of the width under a one-line header that
  carries the route compressed and `DETAILS ›`, and the command line is a
  data row with a short field. The route pane the handoff kept on screen is
  a details pane a tap on the thread's header opens and closes. The list is
  virtual either way: rows for the screen, not for the peers.
- **NET** - the hop rings of handoff §7 (`rift_net.c`, `ui/rift_netview.c`).
  Every node the service holds is placed on a ring of **observed** hop count:
  ring 1 DIRECT, ring *k* is *k*-1 relays, ring 9+ eight relays and more, and
  NO PATH for a node nothing has been observed of. What placed it is said: its
  learned route (the path a message would take), or, where no route is
  learned, the relay count of its last advert (`mesh.nodes` `advert_hops`) -
  a count with no chain behind it, and the ring's caption counts those apart
  (`3 · 1 ADV`). Ring 0 is this device. A PATH panel at the top writes out the
  selected node's route as the inline chain (or says no route is learned and
  how far its advert came), with MESSAGE and DETAIL ›; the nodes that route
  runs through carry the focus outline and the selected node is filled. A
  ring shows 24 pills and counts the rest. Portrait stacks the rings as rows
  (68 px with nodes, a header row without); landscape lays them out as
  columns under the panel. No link between two nodes is drawn: the service
  reports none. A pill selects and does nothing else, as a NODES row.

### Advert, forget, re-route

- **ADVERT NEAR / ADVERT MESH** (ACTIVITY, THIS DEVICE) send one signed
  self-advert, zero-hop or flooded (`mesh.advert`, `zero_hop`). Zero-hop is
  heard in direct range and repeated by nobody, at the airtime of one packet.
  Nothing in RIFT or meshcored adverts on its own. The caption under the
  buttons says `ZERO-HOP ADVERT · ACCEPTED 12s AGO` — **accepted**, because
  that is what the service's answer means; how the transmit went is the
  activity feed's, in the service's own words. The buttons are there only
  while the service says its radio can send, and one advert at a time.
- **FORGET** (the node's detail) asks the service to drop the node
  (`mesh.node_remove`): its contact, its learned route, its last advert. It
  asks first — a DS §17.5 confirmation, Cancel first and accented, saying
  what it costs — and nothing is sent until the confirmation is pressed. A
  confirmation belongs to the node it was asked about and is dropped if the
  selection moves; any other way out — another section, closing the detail,
  turning the panel — is Cancel, so nobody comes back to a FORGET left armed.
  The node comes back when it next adverts; until then no
  message can be sent to it. MeshCore's contact table holds 1000 and evicts
  nothing on its own, so this is what makes room when a new node's adverts
  are being turned away — which on unit A blocked a direct message to a new
  peer until the state file was moved aside by hand
  (`docs/hardware/RIFT_CHANNELS_GATE.md`). The warning that the table is
  full counts adverts turned away **since the last node this app saw
  forgotten** (by this app or, through the `mesh.node` event, another client):
  the service's `nodes_unretained` only grows, and once room has been made the
  earlier refusals no longer say the table is full.
- **RE-ROUTE** asks the service to forget only the learned route
  (`mesh.node_reset_path`), so the next message floods and the reply teaches
  a new one: the remedy for a node that has moved and whose direct messages
  go unacknowledged. One press; it transmits nothing, and is offered only
  when there is a route to forget.

Each says what became of it where it was pressed, in the service's words when
it refuses (`FORGET · NOT DONE: …`), and a request whose connection went
before it was answered says there was no answer and that it may or may not
have happened (`FORGET · NO ANSWER: …`). A message is the same: `Not sent`
only when the service said no, `No answer` when the connection went first.

### What the screen gives the data

The command line is there only when it holds something: the landscape
composer (landscape COMMS with a conversation open), or the line that says
the service is not answering. Elsewhere its 56 px go to the section: of the
378 px a landscape body has under its strip, that is 15 % more list. The
landscape key hints moved to the strip's right caption beside the counts —
`↑↓ SELECT · ENTER MESSAGE · 5 KNOWN · 3 FRESH · MAX 8 HOPS` — and Enter in
landscape NODES opens the selected node's conversation (it used to be named
`ENTER DETAIL` and do nothing, the detail being already on screen).

Footers are shown only for what the rows cannot say themselves: no nodes,
cached data, a forgotten node, a full table, a channel fault. The counts they
used to repeat are in the group labels. A thread's note likewise: a failed or
pending send, why the composer cannot send, or an empty thread — which is
where the history's one caveat, that it does not survive the service's
restart, is said. The landscape route pane keeps the delivery tally and that
caveat.

A list keeps its place: a rebuild — a new node, a re-ordering by last heard, a
selection — used to put the list back at its top (`lv_obj_clean` does), which
on a live mesh happened every few seconds under whoever was reading. Neither
list rebuilds on a re-ordering any more: NODES rebinds its pool of rows,
COMMS rebinds its rows in place, and a thread appends the new message's row
and drops the oldest - a reader scrolled back into a thread is left there
when a message arrives, and only a reader at its end is taken to it. The
selected row is scrolled into view when the selection moves, so the arrows
never walk it off the pane. A thread is read at its end again whenever its
pane changes height — the landscape composer appearing, the portrait
keyboard — so the newest message is not the one a height change hides.

Panel captions are drawn whole. They are centred on the panel's top rule, so
half of each lies above the panel, and LVGL clipped every one of them at the
rule — on unit A as well (`docs/hardware/shots/rift-phase1-unitA-activity-
2055.png`).

**COMMS holds direct conversations and channels in one list**, as the design
asks, with the `#` glyph on a channel row. A channel is a conversation like
any other here — one list, one thread, one read mark, one unread count, one
composer — and the places it is *not* are the places the protocol differs:

- **Nothing acknowledges a channel message.** A MeshCore group frame is
  flooded and unacknowledged, so an outgoing one reaches `sent_flood` and
  stays there. Its caption says `SENT · FLOOD · NO ACK ON CHANNELS` rather
  than leaving a permanent `SENT` to be read as a delivery that has not turned
  up, and the tally counts channel sends apart from delivered and no-ack
  instead of reporting `0 DELIVERED`, which would read as a failure.
- **A sender's name on a channel is a claim.** It comes out of the message
  payload and nothing signs it; anyone holding the key can send any name,
  unlike a `peer_name`, which arrived with a public key behind it. Because
  that is true of every line on every channel, the thread says it once, in
  words, above the composer (`Names on a channel are not verified: anyone
  with its key can use any name.`), and the name is drawn as it was typed,
  **before** the body (`HYTTA strøm tilbake`), the way a conversation is
  read. (Until fix/rift-usability-round2 each name carried a trailing `?`,
  which read as a name that would not decode.) a body too long
  for the line goes under the name whole. A line with no name it could parse
  says `UNNAMED`; this node's own lines name nobody (the rule's side does). The body is printed
  without the `<name>: ` MeshCore writes into the payload - taken off only
  when it is exactly the name the service parsed - so the name is said once,
  as a claim, and a reader's own line on a channel is what they typed.
- **A channel has no route.** The route column says `FLOOD`, and the landscape
  route pane says a channel is a shared key rather than drawing a hop chain
  that does not exist.
- **Channels are joined and left on ACTIVITY** (since `feat/rift-management`,
  at the owner's request) - see "Managing the node". The app still keeps no
  key: one is made or checked in `rift_keys.c`, written into the one
  `mesh.channel_add` request and wiped; the service's `channels.v1` is its
  only home. Every channel drawn is one `mesh.channels` reported.
  `tests/rift_lint.sh` checks each of those.

Landscape (1232 × 568) is a recomposition, not a rotation: NODES becomes the
list beside the selected node's detail, ACTIVITY becomes two columns, COMMS
becomes list, thread and route in three panes with the command line as the
composer, and the extra SNR column appears. Nothing exists in landscape that
portrait cannot show. The split is chosen from the room the app is given, not
from the orientation, so a body shrunk by a keyboard sheet keeps the single
column.

## What it is not

- **It transmits in two places, and never on its own.** `mesh.send` and
  `mesh.advert` are the only two methods in the API that put a packet on the
  air. Each is named once, in `rift_ipc.c`, and written by one function.
  `mesh.send` is reached only from the composer, by a reader pressing SEND
  on text a reader typed; `mesh.advert` only from the two ADVERT buttons'
  handler. Opening a screen, a snapshot, a period expiring and a reconnect
  all still put nothing on the air. `tests/rift_lint.sh` checks each link in
  both chains; `tests/rift_ipc_test.c` checks it from the other end, by
  recording every method the service was asked for over a whole run, every
  body it was asked to send and every advert. Forgetting a node or its route
  transmits nothing, and is held to the same rule: named once, reached only
  from the detail's buttons, and forgetting only from the confirmation.
- **It does not decide that a message arrived.** A message's state is copied
  from the service's word and never chosen here: accepted is not transmitted,
  transmitted is not acknowledged, and nothing turns `sent_flood` into
  delivered. While a request is in flight the thread says "Sending", which
  claims only that.
- **Not a contact manager.** It finds a node and forgets a node, or its
  route, when a reader asks, and keeps the reader's favourites in its own
  preferences file (CONTACTS, below); it does not add, import, export or
  rename one, and a favourite changes nothing in MeshCore's contact table.
- NET is rings of observed hop count and nothing more: no relay load, no
  inferred links, no geography.
- No command parser. The approved design makes the command line permanent
  chrome with `/msg`, `/join` and the rest behind it; without a parser it
  held a line of key hints, so it is now drawn only as the landscape composer
  or to say the service is not answering, and the section has the room the
  rest of the time. The commands are a later phase, and would bring the line
  back as what the design meant it to be.
- It stores the reader's own choices and nothing else - the sounds, muted
  channels, the emoji picked lately, the basemap and the favourite contacts
  (`rift_store.h`) - opens no device, links no radio or protocol library,
  plays no sound itself, and owns no colour.

## What it shows, and what it refuses to show

meshcored leaves out what nobody measured (docs/api/mesh.md), and this app
keeps it left out.

| On screen | Means |
| --- | --- |
| `?` in `text_muted` | the service could report this and has not: an RSSI nobody measured, a hop nobody named, an age with no timestamp behind it |
| `—` | the value cannot exist at all: an end-to-end RSSI over relays |
| `DIR` | zero relays. Never `0` |
| `NO PATH` | no route back is known. Not zero hops |
| `NEVER HEARD` | no timestamp at all, which is not the same as heard long ago |
| "cached" | meshcored is not answering and what is on screen is the last thing it said |

A node heard in the future - meshcored's monotonic clock ahead of this app's,
which can only be a fault - is shown as an unknown age and never as a time to
come.

## The path

The full hop list is kept and never truncated; only the drawing compresses.
More than four relays draws the first two, a `+n` cell and the last one, and
the numeric hop count is always printed in its own column beside it.

MeshCore packs a whole number of bytes per hop, so a path divides exactly by
its hop count. When it does not - the path was clipped at `MCD_MAX_PATH`, or
the count and the bytes disagree - the hops are real but none of them can be
named, and they are drawn as unknown rather than sliced into plausible
pieces. The state line then says so: `RELAYED · 3 HOPS · 3 UNKNOWN HOPS`.

A hop hash is named only when exactly one node in the cache matches it. Two
nodes sharing a first byte resolve to nothing, for the same reason
`mesh.node` refuses an ambiguous prefix: a guessed name on a hop is a wrong
route drawn confidently.

The path changes RIFT has seen are its own record, and they now survive the
periodic node snapshot. A snapshot replaces everything the service says
about a node - an absent signal is absent, not the last one an event
carried - and keeps what RIFT observed of it: the last three paths and how
many events named it. It used to replace those too, so the "path changes"
panel was emptied every 20 s and could hardly ever show a change. A route
that changed while no event reached RIFT - across a reconnect - is recorded
from the snapshot that shows it. A reply to RIFT's own `mesh.node` question
updates the node without being counted as an event about it.

## Managing the node

On SYSTEM (`ui/rift_system.c`, with `ui/rift_manage.c`, `ui/rift_device.c`,
`ui/rift_form.c`; ACTIVITY holds no settings), the
service doing each (`docs/api/mesh.md`). **None of it transmits.** Each is one
request on a reader's press, recorded in the model's `manage_op` (one at a
time) and answered, refused in the service's words, or - when the connection
went first - said to have had no answer.

- **CHANNELS** lists every channel the service holds - name, slot, hash, key
  size - under `n OF 8 SLOTS · UNSCOPED FLOOD`. **LEAVE** asks first (DS
  §17.5, as FORGET): the key is forgotten and nothing on the air gives it
  back. The confirmation belongs to the channel it was asked about: if its
  slot is taken by another channel meanwhile, it is dropped. Leaving the
  channel whose thread is open leaves the thread showing its messages and
  `LEFT · NOT JOINED ANY MORE`, with the composer refusing - the existing
  behaviour for a left channel. **The standard Public channel is mandatory**
  (meshcored joins it on start when missing, by its key; docs/api/mesh.md):
  its row reads `STANDARD · SLOT n`, has **MUTE** and no **LEAVE**, and the
  service refuses to remove it. A hashtag `#public` is an ordinary channel.
- **ADD CHANNEL** opens a form in place with three kinds, the three the T-Deck
  RIFT offers: **HASHTAG** (a public topic: the key is the first 16 bytes of
  SHA-256 over the name with its `#`, upstream's `addGroupChannelHashtag`,
  test vector `#test` → `9cd8fcf2…b73f`; a name that only fits without its
  `#` is refused rather than cut), **PRIVATE** (a new random 16-byte key from
  the kernel's `getrandom`, shown once after joining - `KEY TO SHARE` - and
  wiped on DONE, on leaving SYSTEM, on turning the panel or when the app
  closes), and **KEY** (a key somebody shared: strict base64 of 16 or 32
  bytes, refused before asking if it is not, if it is all zero, or if a
  32-byte key has an empty upper half). A name already joined is refused, so
  COMMS never lists two channels nobody can tell apart; a full table is said.
- **MUTE** on each channel's row: that channel's sound off (see "The message
  sounds"). MUTED while it is.
- **Name** (DEVICE): RENAME opens the current name in place. The rule is
  the service's (1 to 31 bytes, one line, not only spaces). Peers learn the new
  name from this node's next advert - the caption says so, and the ADVERT
  buttons are right above. A name set by `MESHCORED_NAME` (`name_source:
  config`) is renamed here like any other: the service keeps the rename over
  that configured name. When the service answers `persisted: false` the name
  is in use but was not written, and RIFT says in a warning line that the
  old name returns when the radio service restarts - never "renamed" alone.
- **Path hash** (ADDRESSING): 1, 2 or 3 bytes of each relay's key in the
  paths of this node's floods (MeshCore's path hash size; `mesh.path_hash`).
  1 is the default and what every MeshCore node reads. A move to 2 or 3 asks
  first, saying that repeaters whose firmware does not read multi-byte paths
  drop such floods; back to 1 needs no confirmation. A service too old to
  have the setting says so and the choices stay disabled.

**Not here: flood scopes.** The T-Deck RIFT has a per-channel flood scope (a
region's transport code); upstream MeshCore leaves it a TODO and this service
writes no transport codes at all, so every flood is unscoped and there is no
scope to choose. The CHANNELS caption says `UNSCOPED FLOOD` rather than
offering a setting the service would ignore. Adding scopes is a change to
what goes on the air and to a persisted store, and needs the owner's decision
and an on-air gate.

## MAP

A tab of its own: the nodes that **said where they are**, on a map that has
the whole of the tab. Under them a dark latitude/longitude graticule and,
over it, a basemap - an **ATLAS map pack** on the card when there is one,
OpenStreetMap over the network only if the reader chose it (`rift_map.c`
for the geometry, `rift_maplay.c` for which markers and names there are,
`ui/rift_mapview.c` and the files beside it for the screen, `rift_mapsrc.c`,
`rift_tiles.c` and `ui/rift_basemap.c` for the basemap).

**The map comes first.** With nothing picked, MAP is the map edge to edge
and, floating on it: **FIND**, **TRAFFIC** and **LAYERS** at its top left;
**+**, **-** and **FIT** down its right edge; the scale, the zoom and whose
map it is along its foot; one line under the bar for what the map has to say
(`OFFLINE MAP`, `PAST THE MAP PACK'S EDGE`, what a filter is hiding).
Everything else comes when asked for and goes again. Before this the map
was 46 % of the tab in landscape and about 60 % in portrait, under a bar of
five buttons and beside a panel that was always there.

- **Where the positions come from.** A MeshCore advert may carry the node's
  latitude and longitude (`ADV_LATLON_MASK`, degrees x 1e6); upstream
  `BaseChatMesh` keeps it in the contact and meshcored has always stored it
  in state.v1. `mesh.nodes` / `mesh.node` report it as `lat` / `lon`
  (docs/api/mesh.md). A position is the node's **claim**, never a
  measurement, and the card and LAYERS say so. MeshCore's 0,0 ("never set")
  and anything out of range are not a position, in the service and again in
  RIFT (`rift_location_valid`).
- **This device has no position**: its adverts carry none and the board has
  no GPS. LAYERS says so; nothing is plotted for it and nothing is guessed.
- **What a marker says.** Its **shape** is the node's advertised type: a
  square repeater, a round companion, a diamond room server, a triangle
  sensor (a node that never said its type is drawn as a companion, not
  guessed to be more). Its **fill** is how lately this device heard it: in
  the type's colour within the hour, grey within twelve hours
  (`RIFT_STALE_MS`, the boundary NODES uses), hollow after that. Neither is
  carried by colour alone, and neither says the node can be reached. The
  picked node is ringed in the accent.
- **Clusters.** Nodes whose markers would overlap are one disc with their
  number (edged in the repeaters' colour when a repeater is among them). A
  tap comes closer until they part; two on one mast never will, and at the
  closest zoom a tap picks the next of them in turn. Cells are fixed to the
  world, not the screen, so a cluster does not change while the map is
  dragged; the picked node, and the nodes a route or an observed path is
  drawn through, are never taken into one.
- **Names.** Placed in order of what matters - the picked node, a route's or
  a path's nodes, favourites, repeaters, then by how lately heard - each on
  the first of four sides where it is clear of every marker, every other
  name and the controls; at most 40 (28 in portrait). A name that fits
  nowhere is left out: the marker is a tap away. The old rule was all the
  names up to twelve markers and none after.
- **The card.** A tap on a marker picks the node (the selection NODES and
  NET share) and brings its card: along the bottom in portrait, at the lower
  right in landscape. Name, type, hash, link state, how lately heard, its
  coordinates **AS ITS ADVERTS SAY**, how many more nodes are at its place,
  and **MESSAGE** (for a node that takes direct messages), **DETAIL ›** (the
  node in NODES) and **CENTRE**. The map moves just enough to keep the
  marker out from under the card. **x**, Esc, or a tap on the bare map puts
  the card away; the selection stays.
- **Touch.** Drag pans (longitude wraps; north and south stop at the
  Mercator limit, 85.05°), and a flick lets the map glide on for under a
  second. A double tap comes one level closer on the place tapped; `+` and
  `-` zoom about the middle of what can be seen (zoom 17, a few hundred
  metres across, at the closest; zoom 1, the world, at the furthest).
  **FIT** puts every located node back in view, clear of the controls. The
  panel reads one finger, so there is no pinch. Keys: arrows pan, `+` / `-`
  zoom, `F` fits, `/` finds, Esc steps back - a sheet, the card, then MAP.
- **LAYERS.** Which basemap (below); which nodes are shown - **ALL**, or any
  of **REPEATERS**, **COMPANIONS**, **ROOMS**, **SENSORS**, **FAVOURITES**,
  and heard **ANY TIME**, within **12 H** or within **1 H**; the key to the
  markers in words; how many of the known nodes have a location at all. A
  filter hides nodes and never adds one, and a map that shows less than the
  mesh says so on the map itself (`SHOWING REPEATERS · HEARD 1 H · 12 OF 87
  PLACED`) and keeps LAYERS lit. The picked node is shown whatever the
  filter says.
- **FIND.** A node by name or hash (the rule NODES' own field uses), among
  the nodes RIFT already holds; with nothing typed, the most lately heard.
  A row tapped picks the node and takes the map to it. A node that never
  said where it is can be found and picked - its card says `NO LOCATION` -
  but the map does not move for it.
- **What it costs.** One custom-drawn object is the whole map: 35 LVGL
  objects for the screen with a thousand nodes on it, the two sheets built
  only when first opened. The layout (24 KB, plus 70 KB of working tables)
  is made again only when the view, a node, the selection or a filter
  changed; the map is drawn again only then. See "Scale".
- **Projection.** Web Mercator (EPSG:3857) at whole zoom levels, the
  slippy-map tiles' own, so a marker sits on the tile pixel of its position
  (`tests/rift_tiles_test.c` checks it to a pixel) whether or not a basemap
  is on. The scale bar is true at the centre's latitude.

### BASEMAP

Three providers, in the order MAP prefers them (`rift_mapsrc.h`, ADR-009
Amendment 2):

1. **An ATLAS map pack on the card** - offline, nothing fetched. See "ATLAS
   map packs" below. With a pack on the device and no choice made, MAP shows
   it by itself.
2. **OpenStreetMap over the network** - only by the reader's own choice,
   as it has been since ADR-009 Amendment 1, and as the rest of this section
   describes.
3. **The graticule** - always there, under either map and alone when there
   is none.

**LAYERS** offers the three as **ATLAS**, **ONLINE** and **GRID**, the one
in use lit; ATLAS only while a pack is on the device. The choice is kept as
`map_source` in prefs.v1 (`grid`, `atlas` or `osm`; absent until a choice
is made, when a pack found is shown and otherwise `basemap` decides as it
did before). Only ONLINE allows the network (`basemap=1`), and choosing
either of the others takes that back. A reader who chose the pack and whose
pack has gone gets the graticule, never the network.

**The online map is off unless the reader turns it on**. Off, MAP is the
graticule and nothing is fetched.
On, MAP draws **OpenStreetMap's standard tiles** (`tile.openstreetmap.org`,
under the OSMF tile usage policy) under the graticule's place and the
markers, with a scrim of the theme's surface over them so the markers and
names - given a rim and a backdrop on a map - stay legible.

- **Who fetches.** The Browser's helper, in a mode of its own:
  `pos-browser tiles` (ADR-009 Amendment 1, core/web/web_tiles.h). The
  network, TLS (always verified) and the PNG decoder are the helper's; the
  shell reads 256 x 256 RGB565 pixels from files it checks
  (`apps/rift/rift_tiles.c`). The helper names itself
  `DOORS-RIFT/<version> (...; +https://github.com/KrakenSaten/K230)`.
- **What is fetched.** Only the tiles that intersect the map area on screen
  - no margin, no prefetch, no bulk download, no offline pack - nearest the
  centre first, one at a time. A view left before its tiles came cancels
  them, and an answer for it is dropped, never drawn. Leaving MAP for another
  section, turning BASEMAP off, leaving RIFT and CLOSE RIFT stop the helper
  and let go of its tiles.
- **The cache.** The server's own Cache-Control / Expires decide how long a
  tile is fresh; an expired one is asked for again with If-None-Match /
  If-Modified-Since, and a 304 renews it; an answer that says nothing is
  kept seven days. 32 MB / 2048 tiles under
  `/var/lib/pocketos/rift/tiles` (0700), the least recently shown removed
  first, nothing written with less than 64 MB free on the disk; 32 decoded
  tiles (4 MB) in the shell, the oldest out of view replaced first. A
  decoded tile lives by the same expiry, which the helper sends with it:
  once it is over, a tile in view is asked for again (from the cache, or
  revalidated) - at most every 30 s, never on every redraw - and drawn
  meanwhile; if that fails it stays on the map, stale.
- **Offline.** Tiles seen before are shown with no network (stale once
  expired) and the graticule where there is none. The map says, at its top
  left: LOADING MAP TILES, OFFLINE · SAVED TILES ONLY, CLOCK NOT SET · SAVED
  TILES ONLY (no RTC: before NTP no certificate can be checked, and nothing
  is asked), TILE ERROR: HTTP 503 (and the like), or BASEMAP UNAVAILABLE
  (no helper, or one that kept stopping); the panel says the same in full.
  After a network failure nothing is asked for 30 s, after a refusal by the
  server or a TLS failure for 60 s.
- **Attribution.** "© OpenStreetMap contributors" at the map's bottom right,
  over everything, whenever BASEMAP is on - tiles drawn yet or not.
- **Not here:** other online providers (Kartverket's terms for caching are
  not stated) and vector maps; each needs the owner's decision and an
  amendment to ADR-009. Offline packs are ATLAS's, below.
- **Hardware (unit B, 2026-10-10, shell e9469ab + pos-browser 3f7e3f2):**
  off fetches nothing; on, real OpenStreetMap tiles under the nodes, the
  attribution, node positions, pan, zoom and FIT confirmed by the owner;
  leaving MAP stops the helper and returning reuses the cache; with the
  tile server blackholed, OFFLINE · SAVED TILES ONLY over the seen tiles and
  the graticule; CLOSE RIFT leaves nothing behind; Browser unaffected. The
  first pan after an idle spell used to kill the helper (watchdog), fixed in
  e9469ab. **Not tested on hardware:** Wi-Fi fully off, and an unset clock
  (host tests only).

### ATLAS map packs

MAP's preferred basemap: a region rendered beforehand by ATLAS
(KrakenSaten/ATLAS, its docs/K230.md) into 256 px Web Mercator tiles - the
grid and projection MAP already draws on - and packed in one indexed file,
`tiles.atp`. ATLAS's **Night** style is the one MAP is drawn for: dark,
low-glare, and legible under the theme's markers with no scrim.

- **Making one.** In ATLAS: the K230 tab, or headless
  `node tools/k230-export-test.ts --theme night --jpeg --pack-only --z 10-14`.
  Oslo & Nordmarka at zoom 10-14 is 760 tiles: 8.4 MiB as JPEG, about 68 MiB
  as PNG, 100 MiB raw. A pack is never in this repository.
- **Where it goes.** The ZIP's `atlas/<pack-id>/` folder, in one of:
  RIFT's state directory (`/var/lib/pocketos/rift/atlas/`),
  `/data/pocketos/maps/atlas/` (DOCUMENTED: docs/STORAGE_PLAN_v0.0.3.md) or
  `/media/usb/atlas/` (DOCUMENTED: where Files shows a USB drive). Up to four
  packs are used together, by root and then by name; where two overlap the
  earlier gives the tile. Only `tiles.atp` is read: `manifest.json` and
  `overlays.json` are not.
- **Who reads it.** The tile helper, in pack mode:
  `pos-browser tiles --out DIR --pack FILE` (core/web/web_atp.h). A pack is
  as untrusted as a tile server's answer, so the shell still gets only
  decoded pixels. Pack mode is given no URL, cache or certificates and
  starts no fetcher: **nothing is fetched and nothing is written** but the
  decoded pictures, which the shell removes as it reads them.
- **Checked before use.** Magic, version, tile size, payload format, tile
  count, the index's place, CRC and order, every entry inside the file and
  its zoom's grid. A pack that fails is not used: MAP says `MAP PACK
  UNREADABLE` over the graticule and goes on working.
- **What it covers.** Past the pack's closest zoom, tiles are cut from it
  and enlarged for three more levels; further in, further out than its
  widest zoom, or past its edge, the graticule shows and MAP says `NO MAP AT
  THIS ZOOM · PACK HAS Z10-14` or `PAST THE MAP PACK'S EDGE`. The panel names
  the pack, its zooms, and that nothing is fetched.
- **Memory.** 32 decoded tiles (4 MB) in the shell, as for the online map;
  in the helper one payload, one tile and at most four decoded ancestors.
  The index is searched on disk, never loaded.
- **Attribution.** "© OpenStreetMap contributors · ATLAS" at the map's
  bottom right whenever a pack is the basemap.
- **Scrim.** None over a pack whose id says it is ATLAS's dark style
  (`...-night-...`); the theme's 40 % over any other, as over OpenStreetMap's.
- **Hardware:** not tested on a unit. See "What needs hardware".

### TRAFFIC

**TRAFFIC**, on MAP's bar, turns MAP into a view of the traffic this
device has heard (MeshScope's analysis, PR #110; rift/TRAFFIC.md). The panel
becomes the TRAFFIC panel: the receptions from RX LOG's ring, a packet's
detail, **SHOW PATH** and **LIVE**, and the observed path of the live or
picked packet drawn over the markers - lines only between adjacent hops that
each resolved to one located node, unknown and colliding prefixes left
unresolved, direct routes and TRACE samples never drawn. A tapped marker is
the ordinary node selection, with **NODE DETAIL ›** into NODES. It reads the
session's ring and node cache and asks the service for nothing; a route
draft open in the builder is kept and hidden under it (**BACK TO ROUTE**), and
an observed path never becomes a route. Off, MAP is unchanged. While it is
on its panel has its share of MAP - beside the map in landscape, under it
in portrait - and the map has the rest; the hops of the path drawn are
never taken into a cluster, and the lines are cased in the surface colour so
they read on any basemap. A path **newly heard** gets one pulse: a dot that
rides its lines once, in 1.4 s, and not again for three seconds however
busy the mesh; a picked packet's path is simply drawn. The pulse is not
started, and stops at once, when a draw of the map takes longer than 45 ms.

## Chosen route: the route builder

A direct message can go on a route the reader chooses - the repeaters it
should be forwarded through, in order - instead of the service's own choice
(the Visual Path Builder proposal, PR #99; the service contract is
`mesh.path_preview` and `mesh.send` `via` in docs/api/mesh.md, PR #100).
`rift_route.c` holds the draft, the staged route and the service's
capabilities; `rift_ipc_path.c` asks; `ui/rift_route_bar.c`,
`ui/rift_route_view.c` and `ui/rift_route_draw.c` draw.

- **Where.** Every direct conversation says how its next message goes:
  `ROUTE AUTO · FLOOD OR LEARNED DIRECT` (what every send did before), or
  `ROUTE EXPLICIT · 2 RELAYS: RPT-NORD › RPT-7` in the accent. Under the
  thread in portrait, with **SET ROUTE** (EDIT ROUTE once one is set) and
  **AUTO**; in landscape the console keeps its height for messages, so the
  thread's header says `CHOSEN ROUTE · 2 RELAYS` and the same line and
  buttons are in **DETAILS**' route pane. The command line's hint says
  `CHOSEN ROUTE` too. A channel has no route and shows none.
- **Only when the service says so.** SET ROUTE is offered only while this
  run of meshcored has said, in `mesh.info` `capabilities`, both
  `manual_path_preview: true` and `explicit_direct_send: true`; otherwise the
  line says it is asking, or that this meshcored cannot take a chosen route.
  An older service would ignore `via` and send on its automatic route, so it
  is never given one.
- **The builder is MAP.** SET ROUTE opens MAP with its node panel replaced
  by the builder's, `TO HYTTA` at the top: the recipient is the
  conversation's and cannot change. A tap on a repeater's marker appends it,
  by its whole public key; a tap on anything else says why it cannot be a
  relay (not a repeater, the recipient, already in the route, this device).
  **RELAYS** lists every repeater the route could still take - including
  the ones that never said where they are, which no map can place and which
  can only be added there. Relays are numbered on their markers and in the
  list, in the same order; a line joins two consecutive waypoints only when
  both are placed, never across an unplaced one, and the leg into the
  recipient is dashed until the service has checked the route. This device
  has no location, so the first leg is never drawn. The map says
  `PLANNED ROUTE, NOT A RADIO LINK`, and under it how long the legs drawn
  are - `2 LEGS DRAWN  7.4 KM BETWEEN CLAIMED POSITIONS`, a length between
  what the nodes say of themselves and nothing more; the panel says that
  the lines are not radio links anyone has seen and not delivery. The
  route's nodes are never taken into a cluster, and its lines are cased so
  they read on a basemap. A tap on a cluster comes closer rather than
  guessing which of its nodes was meant.
- **Editing.** UNDO takes the last relay off, CLEAR all of them; a row
  picked in the list (or its marker tapped) offers `REMOVE 2-3`, which cuts
  the route there. Every edit is checked at once with `mesh.path_preview`,
  which transmits nothing; only the answer for the route as it stands is
  applied. **USE ROUTE** is offered only when the service called the route
  valid (`CHECKED BY MESHCORED · 1-BYTE HASHES · 2 PATH BYTES · NOTHING
  SENT`); its refusal is shown in its words. With no relay the button is
  **USE DIRECT**: explicit DIRECT to the recipient only, never a flood and
  never AUTO. **CANCEL**, Esc, or leaving MAP stages nothing; a route staged
  before stays as it was, and the contact's learned route is never touched.
  Keys: arrows pick and switch list, Enter adds or uses, Backspace undoes.
- **Sending.** SEND on a staged route previews it again, against the node
  list the service holds now, and writes `mesh.send` with exactly the keys
  checked, in order, only when that answer says valid; the service checks
  them once more itself. A refusal, a relay that left the node list, a
  service without the capability or one that went away mid-check ends the
  send with `Not sent: …` and nothing on the air - and the composer keeps
  the text, emptied only once the service accepted the message. Nothing
  falls back to AUTO. The route stays chosen for the next message until
  AUTO.
- **What a message says.** `SENT · CHOSEN ROUTE, 2 RELAYS`, in every state
  (`NO ACK · CHOSEN ROUTE, 2 RELAYS`), from the service's `route:
  "explicit"`. Such a message is never offered RESEND - the service refuses
  it, and an orphan's new send would go without its route; choose the route
  and send again.

What it does not do: discover or rank routes, measure links, persist a
route across RIFT closing, route a channel, or redesign MAP. Two parts of
the PR #99 proposal are not built: its topology view (every node on a
diagram, `TOPOLOGY - POSITIONS NOT GEOGRAPHIC`; a repeater with no location
is reached through RELAYS instead) and replacing a waypoint in place (cut
and add again). Physical
forwarding through repeaters on a route chosen here is not yet seen on the
air (see "What needs hardware").

## Repeaters

**Who can be written to** is decided by the node's advertised type
(MeshCore `ADV_TYPE_*`, `mesh.nodes` `type`), never its name
(`rift_node_can_message`, `rift_order.c`):

| type | upstream behaviour for a plain direct message | RIFT |
|---|---|---|
| 1 chat | accepted and ACKed (`BaseChatMesh::onPeerDataRecv`) | MESSAGE |
| 2 repeater | read only from an ACL client logged in as **admin**, and then run as a CLI command; from anyone else not even decrypted, no ACK (`examples/simple_repeater` `onPeerDataRecv`, `searchPeersByHash` over the ACL) | no MESSAGE, no conversation, composer refuses |
| 3 room server | a post, only from a client logged in with more than guest rights (`examples/simple_room_server`) | MESSAGE; the detail says posts need a login this service does not do |
| 4 sensor | as a repeater: admin only, as a command (`examples/simple_sensor`) | as a repeater |
| unknown | - | not refused on a guess |

Every way into a conversation goes through `rift_app_open_conversation`,
which refuses a repeater or sensor; the row's expansion, the detail and NET's
PATH panel show no MESSAGE for one (DETAIL stays), Enter on one in landscape
opens nothing and its key hint drops ENTER MESSAGE, and a thread that was
open before the type was known refuses in the composer with the reason. A
repeater is still listed, with its telemetry, path, history, RE-ROUTE and
FORGET. Upstream's companion firmware does not refuse text to a repeater; the
restriction is the client's, as the T-Deck RIFT's (`ENTER: control`).

### Repeater control

Branch `feat/rift-repeater-control`. **VERIFIED host** (tests/rift_model_test.c,
tests/rift_ipc_test.c against the scripted service, tests/rift_app_test.c, and
on the service side tests/meshcored_repeater_test.cpp against a test repeater
built from upstream's `simple_repeater` handlers). **Not yet run against a real
repeater** - docs/hardware/RIFT_REPEATER_CONTROL_GATE.md.

**SCAN 0-HOP** (ACTIVITY, panel REPEATERS 0-HOP, `ui/rift_scan.c`) asks
meshcored for one zero-hop discovery round (`mesh.discover`: upstream's
`CTL_TYPE_NODE_DISCOVER_REQ`, the request upstream RIFT's DISCOVER 0-HOP
sends). Every repeater that can hear this node answers, zero-hop; MeshCore
itself refuses a control answer that came through a relay, so **every row is
a repeater heard directly**, with no inference from a name, a route or the
repeater's own neighbour list. A row shows the name (or the key prefix and
NO ADVERT YET when its advert was never heard), RSSI and SNR of its answer,
and its age. The round collects answers for 30 s; SCAN reads SCANNING and
takes no press meanwhile, and the client refuses a second request before the
first is answered. Answers from earlier rounds stay listed under EARLIER
SCANS with the stale glyph and their age, never as heard now.

**A repeater's page** (`RIFT_SEC_REPEATER`, under ACTIVITY; Back or Esc
returns; `ui/rift_repeater_view.c`, `ui/rift_repeater_cmd.c`):

| panel | |
|---|---|
| REPEATER | key prefix, when it answered (latest or earlier scan), both halves of the link (how we heard it, how it heard us), and whether it is in the node list - a login needs its contact |
| LOGIN | password field (masked, not even the last character shown) and LOGIN; LOGOUT while a session exists; the repeater's clock from its login answer |
| READ | STATUS, NEIGHBOURS (the **repeater's** own zero-hop neighbours, named only where the six-byte prefix names one held node) and VERSION (firmware, name, owner); only what the repeater answered, a field it did not send is not shown |
| COMMAND | one CLI line and SEND, VER / CLOCK / NEIGHBORS shortcuts, and the transcript |

**Which commands are sent** is one rule (`rift_rep_cli_class`, applied by the
console and again by the client): read-only commands (`ver`, `clock`,
`board`, `neighbors`, `stats-*`, `get <key>`, `region`, `gps`,
`powersaving`, `sensor list|get`) go at once; anything else upstream accepts
- `reboot`, `set ...` (a radio setting says so), `tempradio`, `clock sync`,
`advert`, `neighbor.remove` ... - only from its confirmation's SEND; and
`erase`, `start ota`, `poweroff`/`shutdown`, `log erase` and any line naming
a password or key (`password`, `*.password`, `*.key`, `*.secret`) are never
sent from RIFT. A guest login gets no console: the repeater answers commands
only for admin.

**Login.** Upstream's repeater does not answer a wrong password at all, so
a wrong password shows as "No answer to the login" after the wait (20 s at
least), with the words "wrong password, or the repeater did not hear this
node". A login OK that arrives late is still taken (upstream RIFT's rule).
The password goes from the field into one request by reference and is wiped
there; the field's own buffer is overwritten and emptied; nothing in RIFT or
meshcored stores or logs it.

**The session ends** on LOGOUT (local, as upstream's logout is: nothing is
transmitted), when RIFT is left (Back/Home) or closed or the shell stops,
when meshcored goes away or restarts (its session is memory only, and RIFT
ends any session it finds on connecting), and when the repeater leaves the
node list. One request at a time: every button is disabled while one waits.

**Keys.** On ACTIVITY Up/Down walk SCAN 0-HOP and the rows and Enter presses
or opens; on the page they walk its controls and Enter presses one or puts
the keys in a field (Enter there sends, Esc comes back). The control the keys
are on carries the DS §9 focus outline.

## Delivery, RESEND and REPLY

**What a message says about its delivery** is the service's word and nothing
else (docs/api/mesh.md, `mesh.messages` / `mesh.send`), set in the caption
under it:

| caption | meaning | upstream |
|---|---|---|
| `Sending…` (the note under the thread) | the `mesh.send` request is written and not answered yet | - |
| `SENT · FLOOD` / `SENT · DIRECT` | accepted on that route and waiting for the recipient's ACK - **not** delivered | `RESP_CODE_SENT` with `expected_ack` and `est_timeout` |
| `DELIVERED · ACK 3 s` | the recipient's ACK matched this message; how long it took | `PUSH_CODE_SEND_CONFIRMED` (`processAck`) |
| `NO ACK` | the deadline passed with no ACK - whether or not it was ever transmitted, and it may still have arrived | the companion's "no ack" |
| `NO ACK · SERVICE RESTARTED` | meshcored restarted under it: nothing can match its ACK any more (an orphan, below) | - |
| `· TRY 2` | sent twice (RESEND); the state is about the newest attempt | `attempt` |
| `SENT · CHOSEN ROUTE, 2 RELAYS` | sent on a route the reader chose ("Chosen route", above); said in every state, and never offered RESEND | `route: "explicit"`, `path_hops` |
| `SENT · FLOOD · NO ACK ON CHANNELS` | a channel message the radio has not reported on yet (or a service that does not report it): accepted, and nothing acknowledges a group frame | `GRP_TXT` has no ACK |
| `TRANSMITTED · NOT HEARD BACK` | a channel message the radio sent; no copy relayed back so far - which proves nothing, companions relay nothing | `logTx` |
| `HEARD BACK ×2 · 1 HOP` | copies of our own channel packet heard relayed back, and the fewest relays: at least one repeater received it. **Not** delivered: no channel member is known to have read it | `Mesh.cpp:651` "rebroadcast back to us"; packet hash excludes the path |
| `NOT TRANSMITTED` | the radio did not send the channel message (warn colour) | `logTxFail` |

meshcored matches each ACK to its own message by the expected ACK MeshCore
computed for it (`sha256(timestamp, attempt, text, sender key)`), watches
each against its own deadline, and - as upstream's companion firmware does -
still takes an ACK that comes after the deadline: a `NO ACK` message whose
ACK arrives late becomes `DELIVERED`. A second ACK for a message, or one for a
message of an earlier run, changes nothing.

**Holding a message** (or LEFT on an empty composer, then UP / DOWN between
messages, LEFT / RIGHT between actions, ENTER, ESC) opens a compact bar under
the thread with the actions that message has, and selects it:

| action | for | what it does |
|---|---|---|
| RESEND | an outgoing direct message that is `NO ACK` or `FAILED`, or an orphan | the message's own text, never the composer's. One the service holds goes as `mesh.send {"resend": id}`: the same text and sender timestamp, MeshCore's attempt one higher, a fresh expected ACK and deadline, **the same message** (one row, `TRY 2`). An orphan goes as a new `mesh.send` of its text and its row is replaced once the service takes it |
| REPLY | an incoming channel message that names its sender | the reply prefix into the composer, to be read and finished there; nothing is sent until SEND |
| COPY | any message | its words (without a channel's `<sender>: `) into the composer at the caret. Doors has no system clipboard |
| CLOSE | - | the bar goes |

A channel message is never offered RESEND: nothing acknowledges one, so
nothing ever says it failed, and a second copy would be a second message.

**Orphans.** meshcored keeps no messages across its restart, so RIFT empties
its window when the run changes (`forget_old_run`, rift_messages.c) - except
the outgoing direct messages that were never acknowledged. The newest 16 are
kept under ids of RIFT's own (below every id the service hands out, in the
order they were written), drawn `NO ACK · SERVICE RESTARTED`, counted as
`NO ACK` in the tally, and can be sent again. They live in RIFT's memory: a
restart of the shell itself loses them, as it loses the window.

**A reply is message text.** MeshCore has no reply or reference field - a
`GRP_TXT` payload is a timestamp, a flags byte and `<sender>: <text>`, and no
client in the pinned tree carries a reference - so RIFT writes one every
client can read:

    @[Anna] "Are you coming up?" Yes, in 10 minutes 👍

`@[name]` is the MeshCore app's mention (its 1.27.0 release notes add
tagging channel members and drop square brackets from node names for it -
DOCUMENTED there, not in the pinned source); the quotation is at most 32
bytes of the message answered, cut at a word when one is near and never
inside a character or an emoji sequence (a cut one ends in `…`), with `"`
turned into `'` and newlines into spaces. The name is the sender's claimed
one with `[` and `]` dropped. RIFT draws such a message - its own replies and
anybody's mentions - with the quotation on a line above, `↳ Anna?: Are you
coming up?`, in the quoted name's identity accent, and the answer as the
body; the stored and sent text is unchanged. A client that knows neither
convention shows the whole line. The prefix costs channel room: at most
73 bytes (a 31-byte name and a cut quotation) of a channel's 140-odd.

## COMMS: three groups

`feature/rift-ux-tropo` (`rift_comms_group.c`, `ui/rift_conv_list.c`): the one
COMMS list, still one virtual list of the same rows, in three runs, each
under a group label with a hairline (`CHANNELS · 3`, `DIRECT MESSAGES · 4 · 1
UNREAD`, `CHAT ROOMS · 1`; the label gives up the unread count, then the
count, where the landscape list is too narrow). A group with no rows has no
label.

- **CHANNELS** — every channel. MeshCore's Public channel first, known by the
  service's word about its key as before; the others in the order they had.
- **DIRECT MESSAGES** — every peer that is not known to be a room server:
  a chat node, and a node whose type the table has not said (never a room on
  a guess). Unread conversations first, then the most recent.
- **CHAT ROOMS** — a peer whose advertised type is a room server
  (`ADV_TYPE_ROOM`, 3), by type and never by name; ordered as the direct
  messages. The room's login, its thread and its composer are what they
  were.

A conversation is one row however it reaches the list (the model's, a joined
channel with nothing said, the one being written to); selection, drafts,
unread, previews, mute and the keys are keyed by conversation as before, and
Up and Down walk the one list across the groups.

## CONTACTS

`‹ COMMS` · `CONTACTS` - reached from COMMS (the header's `CONTACTS ›` in
portrait, a `CONTACTS` button under the list in landscape, or `C` on the
list's keys), with the COMMS tab lit, and Esc or `‹ COMMS` back.

**What a contact is on this build** (VERIFIED in the source): MeshCore has
one table, `BaseChatMesh::contacts[MAX_CONTACTS]`, and it is both the nodes
heard and the contacts stored - every advert from a new node is added
(`isAutoAddEnabled()`, upstream's default, not overridden), and a direct
message can only be encrypted to a node in it. meshcored persists it in
`state.v1` and lists it as `mesh.nodes`; RIFT holds all of it. So NODES and
CONTACTS are two questions asked of the same stored contacts:

| | NODES | CONTACTS |
|---|---|---|
| holds | every stored node | the stored nodes that are not repeaters or sensors (by advertised type) |
| order | heard most recently first | the favourites A to Z, then the rest A to Z (ALL); the favourites alone (FAVORITES); or the latest spoken with first (RECENT: a direct conversation in RIFT's window) |
| a row | glyph, name, hops, hop strip, RSSI, SNR, heard | the favourite star, name, kind (`CHAT`, `ROOM`, `?` when the table has not said), key prefix, heard |
| for | topology: routes, signal, NET, MAP | finding someone and writing to them |
| a tap | selects; DETAIL, MESSAGE | on the star: a favourite or not; anywhere else: opens the conversation |

The search narrows either list by name (case and Æ Ø Å not counted) or by
public key prefix of two hex characters or more (the node hash is the first
two) - `rift_node_matches`, the NODES find bar's rule. It is done in RIFT over
the cache: upstream's own lookups are `lookupContactByPubKey` (a prefix, one
contact) and `searchContactsByPrefix` (a name prefix, the first match), and
neither lists; meshcored's `mesh.node` is the first and answers one node. On
the host, ordering all 1000 and searching them takes well under a
millisecond (`tests/rift_reliability_test.c` prints it). The list is virtual:
a pool of at most 32 rows over a spacer.

**Capacity.** `MAX_CONTACTS` is **1000**, a compile-time constant in
`protocols/meshcore/compat/mc_contacts.h` (a `-D` override is an `#error`),
which `MCD_MAX_NODES`, `mcdstore::MAX_NODES` and `RIFT_MAX_NODES` all follow;
`state.v1` persists all of them (about 148 KB at 1000). Upstream's default is
32. When the table is full MeshCore evicts nothing (`shouldOverwriteWhenFull()`
false): a new node's advert is counted as `nodes_unretained`, it is not a
contact and cannot be written to, and CONTACTS says the table is full until a
node is forgotten in NODES. Nothing is configurable at run time.

**Repeaters and sensors are NODES'.** A node whose advertised type is a
repeater (2) or a sensor (4) is in none of CONTACTS' lists, by name or by key
- it is infrastructure, and everything that administers it (DETAIL, the
repeater session, FORGET) stays in NODES, untouched. A room server (3) is a
contact and says `ROOM`; a node whose type the table has not said is listed,
not left out on a guess. The count beside the title is how many are shown
against how many nodes the service stores, repeaters included.

**Favourites** (`feature/rift-ux-tropo`). A star leads every row: a tap on it
(a 56 px target around the 22 px star) makes the contact a favourite or not,
and a tap anywhere else on the row still opens the conversation; on the keys,
`F` (or `*`) does the same for the selected row. ALL lists the favourites
first, then everyone else, each A to Z; FAVORITES lists them alone; RECENT is
unchanged. The three filters are one row under the search field in portrait
(sharing its width) and beside it in landscape.

A favourite is the reader's, not MeshCore's: one line `favorite=<64 hex>` per
contact in RIFT's preferences file (`rift_store.h`), the **whole public key**,
lowercase - the one identity a node keeps through a rename, a new route, or
being forgotten and heard again, where a name or the one-byte node hash would
not. It is written at once (the file's usual temp-file, fsync, rename), read
back on the next session, and at most 64 are kept (`64 favourites is the most
RIFT keeps` says so). Upstream's `ContactInfo.flags` has a favourite bit and
`state.v1` stores the byte, but meshcored has no method that reads or sets
it, and RIFT does not change the contact table for a reader's bookmark: no
node is deleted, renamed or altered. A favourite whose node the table does
not hold now (forgotten in NODES) stays a favourite, is counted under
FAVORITES ("1 favourite is not in the contact table now"), and is listed
again when its advert is heard.

**No import or export.** Contact import and export are not in this API
(mesh.md, "Not in v0"); adding or removing a contact is an advert heard or a
FORGET in NODES.

## Emoji and other text

What a reader can type is what the Doors keyboards produce - the touch
keyboard and the keyboard base type text, and text smileys like `:)` are
plain ASCII - and the emoji the composer's picker offers (below). Remote text arrives from meshcored as well-formed UTF-8 (it
sanitises on the way out) and RIFT keeps it so: every copy into a fixed field
is cut on a character boundary (`rift_utf8_copy`), and a send is refused - in
bytes, never characters - when it is longer than 160 bytes or a channel's
`text_limit`, or is not well-formed UTF-8. An emoji is four bytes: forty fill
a message.

### Colour emoji

Message bodies, conversation previews and the sender a channel line claims
are drawn with **full-colour emoji** inline in the Plex text. Plex stays the
text font, untouched: each of those labels draws in a RIFT copy of its role's
Plex font descriptor (`ui/rift_emoji_font.h`) whose fallback is a colour
emoji font, so LVGL asks the colour font only for a character Plex lacks. The
two composers' fields draw in the same way, so an emoji in a message being
written is in colour too; there the text is not folded (it is what will be
sent), and the colour font draws a variation selector as nothing. No other app
and no other RIFT label changes.

- **The images** are Noto Color Emoji (googlefonts/noto-emoji `2D/png/72`,
  pinned at e20cbc2) and its region flags, converted at build time by
  `tools/design/gen_rift_emoji.sh` to 18 px **RGB565A8** - the format LVGL's
  software renderer blends straight onto the 16-bit panel - and compiled into
  `doors-shell` (`ui/rift_emoji_px.bin`, embedded by `ui/rift_emoji_px.S`).
  Nothing is decoded at run time, the image cache (off on the device,
  `LV_CACHE_DEF_SIZE 0`) is never needed, and neither FreeType nor LVGL's
  imgfont module (not built on the device) is used: an image glyph
  (`LV_FONT_GLYPH_FORMAT_IMAGE`) is drawn by the core renderer. An image sits
  centred in its line, a pixel of space each side; 18 px fits RIFT's shortest
  line (Mono 14, 18 px).
- **What is in it**, by rule, not by hand: every single-code-point emoji of
  the set (1422) except what Plex already draws and the skin-tone modifiers;
  every sequence (261 ZWJ - families, the heart on fire, the rainbow flag -
  and keycaps) without a skin tone; the 259 two-letter region flags and the
  three tag flags (England, Scotland, Wales). 1945 images, 1,787,528 bytes.
- **Sequences** are folded for display by `rift_emoji_fold` (`rift_emoji.h`):
  the variation selectors and skin-tone modifiers are dropped, then the
  longest sequence with an image at each place becomes one private-use code
  point (U+F0000 + its index) that the colour font draws. Remote text that
  already holds such a code point is shown as U+FFFD. This is table lookup,
  not shaping: nothing is reordered or positioned.
- **Skin tones are not supported, by decision**: the modifier is stripped and
  the base emoji is shown (👍🏻, 👍🏿 → 👍; 👋🏽 → 👋), and no toned artwork is
  made. A toned family folds to the family.
- **What is left** of a sequence with no image is its parts: the joiner, the
  keycap mark and stray tag characters are dropped, a pair of regional
  indicators that is no flag stays two letters. An emoji newer than the
  pinned artwork draws as Plex's box.
- **Not themed**: the images keep their colours in Night and Outdoor mode.
- **Names elsewhere** - node rows, the NET view, details, the thread header -
  are drawn in plain Plex through `rift_text_shown`, which drops what only
  shapes an emoji and writes none as text; an emoji there is still a box.

The proof that one image glyph draws in colour between Plex letters under
the device's LVGL configuration is `tests/rift_emoji_glyph_test.c`, also run
once against LVGL built from the device's own `lv_conf.h`.

Presentation only: what is stored, counted and sent is the text as it
arrived. The text smileys RIFT used to write in place of emoji (`:)`, `<3`,
`(y)`, …) are gone.

### The emoji picker

Each composer - the portrait thread's and the landscape command line's - has
an emoji button at the right of its field (`ui/rift_emoji_picker.h`): 64 px
wide, and in portrait a 64 x 64 square with the artwork at 2x (36 px), as tall
as the field and SEND beside it, with 20 px to SEND where the row's other gaps
are 12. It opens
a panel over RIFT's area, above the composer where it fits there (portrait and
landscape; the composer and its caret stay in sight) and over the whole area
otherwise, no wider than 960 px on HDMI: a header with the group's name and
CLOSE, the three groups' tabs in a row, and the group's emoji in as many
columns as cells of about 104 px fit (portrait 4, landscape and HDMI 8),
scrolling when the rows do not all fit. Every emoji, tab and CLOSE is a touch
target of at least 64 x 64; the 18 px artwork of the colour emoji font is
drawn at a whole multiple (3x in a full cell, 54 px), so no source pixel is
smeared, and no other artwork or dependency is added.

- **What it offers** is a short fixed list (`rift_emoji_pick.h`), not an
  emoji database: RECENT / COMMON (🙂 👍 👋 ❤️ 😂 🔥 ✅ ❌ ⚠️ 📡 📍 🚗 ☕ 🔦 🌲),
  PEOPLE / REACTIONS and RADIO / FIELD, twenty each, every one a single image
  in the artwork, none toned. The last five of each (👎 ❓ ⏳ 🎉 😅; 😄 🤣 😍 😬
  🙈; 🚶 🚲 ⛽ 🌊 🔌) were added by fix/rift-usability-round2 from images the
  artwork already held. Each is inserted fully qualified (with U+FE0F
  where Unicode wants it), so other MeshCore clients draw it as an emoji.
- **Picking** - a tap, or Enter on the selection - puts the emoji's UTF-8 into
  the field at the caret, once, and closes the panel. A drag scrolls the grid
  and picks nothing, as does a finger that slides more than 12 px along an
  emoji. **Nothing is sent**: sending is still SEND, or Enter in the field
  with the panel closed.
- **The keys and the focus**: the panel never takes the focus. The field keeps
  it, with its caret, so the composer's automatic focus and typing work as
  before. While the panel is up the field's keys reach it first: the arrows
  move the selection (down past the last row is the next group, up past the
  first the one before), Home and End go to the first and the last, and the
  selection is drawn filled and scrolled into sight; Enter picks, Esc closes;
  any other key closes it and types. CLOSE, a tap outside, the field losing
  the keys or being disabled, a turn of the panel and leaving RIFT close it,
  with the draft and its caret as they were.
- **Recently picked** emoji, up to five, go first in the first group. They
  are kept in the preferences file as `emoji_recent=` (the emoji, space-
  separated), the only addition to it; an entry not in the list is ignored.

### Automatic capitals

A composer offers a capital where a sentence starts (`rift_autocap.h`,
`rift_focus.c`): at the start of a message, and after `.`, `!` or `?` (any
run of them) followed by a space. It is offered through the touch keyboard's
own one-shot SHIFT - engaged, with the capitals on the keys - so it is a
default and never a rewrite: one tap on SHIFT turns it off for a lower-case
letter, and it stays off until the text, the caret, the conversation or the
field changes. A dot in an address, a URL or a number (`vg.no`,
`ola@example.no`, `3.5`) and an ellipsis (`...`, `…`) end nothing; an emoji,
a number or a quotation mark before the first letter does not use the capital
up; æ, ø and å are letters like any other. The decision is made from the text
before the caret every time, so editing in the middle, Backspace and moving
the caret are followed, and nothing is carried between conversations. Text
that arrives whole - a reply's mention, a kept draft, an emoji - is never
changed.

On the touch keyboard (portrait) the offer is its one-shot SHIFT, as above.
The touch keyboard gained one call for this (`pos_keyboard_offer_shift`,
reached by apps through `pocketos_shell_keyboard_offer_shift`); an offer is
only ever withdrawn while it is still the one offered, never over the user's
own or locked Shift, and it goes when the keyboard is hidden or shown again.

On the keyboard base (fix/rift-usability-round2) the same decision is offered
to the physical keyboard (`pocketos_shell_hw_keyboard_offer_capital`,
`ui/shell/shell_kbd.c`). Until then the base was given no capital at all, on
the reasoning that one it did not ask for would leave no way to type a
lower-case letter; the owner found that a new message on unit A, used in
landscape with the base, therefore never started with a capital
(docs/hardware/RIFT_USABILITY_ROUND2_UNIT_A.md). The base's offer keeps the
lower case one key away:

- the next letter a-z typed with no Shift, Ctrl or Alt held goes in upper
  case, and only that one;
- a tap of Shift on its own takes it back, and it is not offered again until
  the text, the caret, the conversation or the field changes;
- the user's own Shift and Caps are never overridden (on this keyboard
  Shift+H is the comma printed on the keycap, and stays one);
- keys that print nothing (arrows, Backspace, Enter, Esc, Tab) leave it;
- it belongs to the field it was offered for: if the focus moves, or the
  shell closes the app, it is dropped.

The base has no SHIFT to light, so the line beside the landscape composer
says `CAPITAL NEXT · SHIFT: lower · ENTER SEND` while it is pending
(`ESC CLEAR` is left out: an empty message has nothing to clear). Nothing else uses either call, so the keyboards
behave as before in every other app. `tests/shell_kbd_test.c` checks the
base's rules on raw controller bytes; `tests/rift_app_test.c` checks RIFT's
offer, its cue and its withdrawal.
The offer is made in the same event that raises the keyboard
(fix/rift-usability-round2), not on RIFT's next timer pass, so the sheet never
first appears in lower case; a new message after SEND, after the keyboard's
DONE, and in a conversation opened again is covered by `tests/rift_app_test.c`
against the scripted service, on a direct conversation and a channel.

## Activity: how lately it was heard from

Every node row and every conversation row carries its **last heard** age and
the same age as a three-dot **pulse**. The pulse is that age bucketed, and
nothing else - no signal, no hop count, no count of frames, no guess about
a link:

| Pulse | Word | The newest observation is |
| --- | --- | --- |
| three dots, in `radio_rx` | `NOW` | 5 minutes old or less |
| two | `RECENT` | an hour old or less |
| one | `QUIET` | 12 hours old or less (`RIFT_STALE_MS`, the same boundary NODES groups on) |
| none filled | `STALE` | older than 12 hours |
| nothing drawn | `?` | there is none, or its stamp is in the future (a clock fault) |

What counts as an observation is what the API already reports:

- **a node**: `last_heard_mono_ms`, which meshcored stamps on an advert, a
  direct message and peer data from that node (`mesh_runtime.cpp`, `stamp()`
  - DOCUMENTED from the service's source);
- **a direct conversation**: the later of its peer's `last_heard_mono_ms`
  (while the node is held) and the newest *incoming* message;
- **a channel**: the newest incoming message on it.

Nothing this device sent counts: sending proves nothing about who is
listening. Dots in a row and not bars of rising height, placed after the age
and away from RSSI and SNR, so the pulse does not read as a signal meter.
The word is written out in a selected node's expansion (`HEARD 11m · RECENT`).
It is computed when a row is drawn, from stamps already held - there is no
background work and no history kept for it.

The mesh as a whole gets two counts: the landscape strip says how many nodes
are `NOW` (`5 KNOWN · 2 NOW · 3 FRESH · MAX 8 HOPS`), and MESH ACTIVITY says
how many frames the service reported in the last five minutes, by direction
(`LAST 5 MIN · RX 12 · TX 1`). That count is taken from the 48 frames RIFT
holds, and says `48+` when all 48 are that recent and there may have been
more. It is a count of frames and not a measure of the link.

### Heard on air, live

Redesigned 2026-11-16 at the owner's request (the twenty plain bars it
replaces are in git history; DS §37.4). MESH ACTIVITY is the first panel of
ACTIVITY in both orientations and is built to be watched
(`ui/rift_activity.c`, `ui/rift_graph.c`, from `rift_air.c`):

- **Six figures**: frames heard in the last minute (`1 MIN`) and in the span
  shown (`20 MIN` or `5 MIN`), how long since the last frame (`HEARD`), the
  mean RSSI of the last five minutes' frames that carried one (`RSSI`), nodes
  heard within twelve hours (`NODES`) and transmits the service counted as ok
  (`SENT`). A figure the service has not reported is `?`, never 0.
- **The live scope**, the last sixty seconds: one mark per frame, placed
  across by when it was heard and up by the RSSI it was heard at (mid-height
  when none was measured), sized by its bytes, coloured by its type. A frame
  arrives with a ripple and drifts left as it ages. A transmission this
  device made (result `ok`) is an upright bar in `radio_tx`. A sweep crosses
  the scope while the radio is listening and says only that; with the radio
  not ready it stops and the scope says `RADIO NOT LISTENING`.
- **Sixty bars** under it over the last twenty minutes (twenty seconds a
  bar), or five (five seconds a bar): **SHOW 5 MIN / SHOW 20 MIN**, or a tap
  on the graph, turns the span over. Each bar is stacked by payload type.
  The bars scroll with the clock rather than stepping, and grow to a new
  count. The scale is the next of 4, 8, 12, 20, 40, ... at or above the
  tallest bar and is printed (`8 PER 20 S`).
- **The mix**: one bar split by type in proportion to the span's counts, and
  under it the **legend** - each type heard in the span by name, with its
  count (ADVERT, CHANNEL and DIRECT are always named). **A tap on a name
  shows that type alone** in the graph, the others dimmed; the same name
  again shows all.
- The caption keeps the old words: `HEARD ON AIR · 20 MIN · PEAK 4/MIN`,
  the busiest minute of the span.

**Types and colours.** Every `mesh.activity` of `kind: "rx"` that carries a
`mono_ms` is counted - every frame MeshCore parsed, whether or not it was for
this node - under its own `payload_type`. The colours are CoreScope's packet
type colours, value for value (`pos_packet_rgb` in `ui/pocketui/pos_theme.c`),
so a type is the colour here that it is in the analyzer; they follow the
display mode as the identity accents do, and the legend's words carry the
type - the colour only agrees.

| Legend | `payload_type` | CoreScope | Colour |
| --- | --- | --- | --- |
| `ADVERT` | `advert` | ADVERT | `#22c55e` |
| `CHANNEL` | `group_text` | GRP_TXT | `#3b82f6` |
| `DATA` | `group_data` | GRP_DATA | `#8b5cf6` |
| `DIRECT` | `text` | TXT_MSG | `#f59e0b` |
| `ACK` | `ack` | ACK | `#6b7280` |
| `REQ` | `req` | REQ | `#a855f7` |
| `RESP` | `response` | RESPONSE | `#06b6d4` |
| `TRACE` | `trace` | TRACE | `#ec4899` |
| `PATH` | `path` | PATH | `#14b8a6` |
| `ANON` | `anon_req` | ANON_REQ | `#f43f5e` |
| `MULTI` | `multipart` | MULTIPART | `#0d9488` |
| `CTRL` | `control` | CONTROL | `#b45309` |
| `RAW` | `raw_custom` | RAW_CUSTOM | `#c026d3` |
| `OTHER` | `type12`..`type14`, anything unknown | UNKNOWN | `#6b7280` |

Nothing this device sent is in a bar: "heard" is the truth of the graph. The
counts are this session's - there is no history before RIFT opened - kept in
five-second slots for twenty minutes (`rift_air.h`, 3.4 KB) beside the minute
bins the PEAK is read from (`rift_traffic.h`). The scope shows the last 64
frames at most; a busier minute than that still counts in full in the bars.

**Cost and motion.** The graph is one custom-drawn object, animated by an
LVGL animation on it (RIFT still has one timer) at about 15 frames a second
while ACTIVITY is on screen. A frame repaints the 56 px scope only; the bars
are repainted when a count, the scale or their scroll position moved by a
pixel. With the radio not listening and nothing on the scope, nothing is
repainted. With reduced motion on (DS §12) nothing animates: the picture is
brought up to date when a frame is heard and once a second. Its captions are
the caption role at Small whatever the text size (DS §46.4): the graph's
height is fixed.

### TROPO

`feature/rift-ux-tropo`: an indication of unusual mesh propagation, over the
MESH ACTIVITY graph (`rift_tropo.c`, `ui/rift_tropo_view.c`). Ported from
RIFT on the T-Deck (`vendor/RIFT`, `RiftLogic.h` "tropospheric opening
detector", `RiftRxLog.h` `riftTropoState`, its `Tropo` tests), with its three
numbers kept: a flood path of **20 hops or more** is deep; **five** distinct
deep packets within **15 minutes** is an opening; it stays **active for 20
minutes** after the last.

What is counted is decided on the receive log RIFT already subscribes to
(`mesh.rx`, "RX LOG"), in the session's one reader, before an entry is
filed: no other subscription, daemon or timer. A reception counts only when
MeshCore handled it (`new` or `duplicate`, never `rejected` or
`unresolved`); it is a flood or transport flood (a direct packet's path is
the hops it still has to take); its path is hops (never a TRACE's SNRs) and
below 62 (the no-path sentinel reads as 63); it is not this node's own packet
heard back (`own`); and its packet hash has not been counted already - every
copy of one packet, over any route, is one piece of evidence, and a frame
with no hash is not counted at all. A repeat is known two ways, and either
is enough: TROPO's own ring of the last 64 deep hashes, and the service's
word on the frame (`dup` above 1, or verdict `duplicate`). So a copy whose
hash has left the ring is still a repeat while meshcored or MeshCore
remember it, and a deep copy of a packet first heard shallow is not new deep
evidence. What is left of the ring's bound - a service that started again
and forgot, 64 other deep packets in between - is one piece of evidence
more, never an opening on its own. A report older than the window is not
evidence of now. Unlike the original the window slides: any five within
fifteen minutes, not five that land in the same fixed quarter hour.

Everything is on the shared monotonic clock and bounded (64 packet hashes, 5
candidates, one opening). Whether an opening is still active is a function of
its last evidence and now, never of when a timer ran. Evidence during an
opening extends it; once its hold has run out, one deep packet is a candidate
for a new opening and nothing more. CLEAR in RX LOG, the service going away
and coming back, and leaving and reopening RIFT keep what was seen; CLOSE
RIFT ends it with the session.

The line, by the age of the opening's **latest** evidence:

| | sign | headline | when |
|---|---|---|---|
| red, red outline | filled, `status_error` | `TROPO DETECTED` | the first hour (active, or ended) |
| yellow | filled, `status_warn` | `RECENT TROPO` | one to five hours |
| grey | filled, `text_muted` | `LAST TROPO` | after five hours |
| neutral | outline, `text_muted` | `NO TROPO SEEN` | no opening since RIFT's session began |

Under the headline: `ACTIVE`, or `ENDED · LAST DEEP PACKET 2h AGO`; the peak
hop count, how many distinct deep packets and over how long, the usual depth
here (the deepest ordinary flood path this quarter hour and the last), and,
after the first, how many openings since RIFT opened; the age at the right.
With nothing detected it says what it is watching for and how many deep
floods it has so far. A meshcored that keeps no receive log, or none
answering, is said in words (`THIS MESHCORED KEEPS NO RECEIVE LOG: TROPO
CANNOT WATCH`, `NOT LISTENING: MESHCORED IS NOT ANSWERING`) rather than read
as a quiet mesh. While it is news, one more line: *Unusual mesh propagation:
an indication, not proof of weather or distance.* A repeater loop or a
bridged mesh can produce the same deep paths; nothing here measures the
atmosphere or a distance.

### Message banners

A direct message, or a message on a channel this node holds, that has just
arrived raises a **notice** on whatever Doors is showing - RIFT, another app,
Home, the lock (`rift_banner.c`, app.h `pocketos_shell_notify`,
`ui/shell/shell_notice.c`): `RIFT · DIRECT MESSAGE`, the sender and the first
words; or `RIFT · <channel>`, the name the sender claimed and the words. Its
rule is the sender's identity accent. It goes by itself after ten seconds,
or after 4.4 s when another notice is waiting behind it (twice the shell's
5 s and 2.2 s, which every other app keeps: `hold_ms` in app.h);
a tap opens RIFT on that conversation (not while the lock is engaged). Which
conversation travels with the banner itself: the shell copies the notice's
`arg` (app.h) and hands that copy to the tap, so a burst of later banners
cannot change what an earlier one opens (an eight-key ring in RIFT did, once
eight more arrived while one was on screen).

- "Just arrived" is the model's answer, the one the sounds use
  (`rift_arrivals.c`): never history, a snapshot, a replay, a retransmission
  or this device's own message.
- None for the conversation open in front of the reader in COMMS, and none
  for a channel muted under CHANNELS. Several arrivals in one pass are one
  banner for the newest direct message and one for the newest channel
  message; the shell shows them in turn.
- It needs RIFT's session: banners are raised from the moment RIFT is first
  opened until CLOSE RIFT, with or without RIFT on screen (DS §51). RIFT is
  not started for them at boot.
- Sounds are unchanged: still only with RIFT's screen up.

## RX LOG

MESH ACTIVITY ends with an **RX LOG** action (and R on ACTIVITY's keys). It
opens a packet inspector under the ACTIVITY tab, the way NET is a view under
NODES: every frame the radio took off the air, one row per reception,
**duplicates included**, newest first. It is not the feed above it. The feed
is a status summary; the log is what the radio heard (DS §54).

Its source is meshcored's `mesh.rx` (docs/api/mesh.md, "The receive log"),
which RIFT asks for on `mesh.subscribe` and nothing else does. meshcored reads
each frame at the MeshCore dispatcher's own logging hooks - before the
seen-table, before a flood's receive delay, before a relay rewrites the path -
so a copy MeshCore then drops as a duplicate is still a row, with MeshCore's
verdict on it. The log does not reconstruct anything from the deduplicated
message and node events.

### A row

Two or three lines of Mono 14, fixed at that size whatever the text size: the
log is read for its fields, and at Large the first line would not fit a
portrait row.

```
12:43:08.412  RX     MSG   CH:A7 H:3C9A 42B  RSSI:−71 SNR:9
  PATH  6E > 67 > 74 > 73
  #Public Anna?: "Kommer opp om 10 min 👍"
12:43:08.527  DUP #2 MSG   CH:A7 H:3C9A 42B  RSSI:−76 SNR:7
  PATH  6E > 67 > 74 > 73
  #Public Anna?: "Kommer opp om 10 min 👍"
12:43:10.104  RX     REQ   CH:-- H:B2B2 28B  RSSI:−88 SNR:2
  PATH  4D > 73
  [ENCRYPTED · D4 → C3]
```

| Field | Shows | Placeholder |
| --- | --- | --- |
| time | the reception, to the millisecond, as a time of day; the time since boot when the board's clock was never set (the caption then says `TIMES SINCE BOOT`) | |
| state | `RX` a first reception, `DUP #n` the n'th, `DUP` a copy MeshCore's seen-table matched before the log's own count began, `ECHO` this node's own packet repeated back, `REJ` never reached MeshCore, `LOST` the service lost track of it | |
| type | MeshCore's payload type, one to one: `REQ` `RESP` `MSG` (direct and group text) `ACK` `ADV` `DATA` (group datagram) `ANON` `PATH` `TRACE` `MULTI` `CTRL` (`DISC` for node discovery) `RAW`, and `UNK` for reserved types and frames whose header was never read | `UNK` |
| CH | a group frame's channel hash | `CH:--` |
| H | the first two bytes of MeshCore's packet hash, which every copy of one packet shares; the detail has all eight | `H:--` |
| size | the frame on the air, in bytes | |
| RSSI, SNR | as radiod measured them | `RSSI:--`, `SNR:--` |
| path | **whole**, wrapping onto further lines and never shortened: `PATH` on a flood (the relays it came through, first first), `ROUTE` on a direct packet (the hops still to go), `0 HOP` with none, `SNRS` with a TRACE's per-hop SNRs | `PATH  --` |
| third line | what could be read: `#channel sender?:` and the text (the `?` because nothing signs a group frame), `DM sender → recipient:` and the text, `ADV name`; or `[ENCRYPTED · NO KEY FOR THIS CHANNEL]`, `[ENCRYPTED · 6E → 73]` for somebody else's packet, `[REPEAT · NOT DECODED AGAIN]`, `[UNREADABLE]`, `[REJECTED · NOT A VALID FRAME]`, `[DROPPED · RX QUEUE FULL]`. No third line for an ACK, a TRACE or a control packet: there is nothing in them to read. | |

Text is shown only where meshcored decoded it for its own use - a message to
this node, a message on a channel it holds, the node table's name for an
advert key. Nothing is decrypted for the log. A repeat MeshCore did not read
again shows the text of the copy it did read, matched by packet hash (the
same hash is the same bytes), and the detail says so. Emoji are drawn in
colour, folded as a thread folds them; the stored text is untouched.

### Colours

The words carry everything; the colours only agree with them, and only on
the text and a 3 px bar - no row is filled. RX LOG borrows the eight identity
hues as its class colours (DS §54); the theme's status colours grade the
signal.

| What | Colour |
| --- | --- |
| `RX` | teal |
| `DUP #n` | violet |
| `ECHO` | pink |
| `REJ`, `LOST`, rejected text | `status_error` |
| `MSG`, `DATA`, decoded text | `text_primary` |
| `ADV`, an advert's name | gold |
| `ACK` `REQ` `RESP` `PATH` `TRACE` `CTRL` `DISC` `ANON` `MULTI` | sky |
| bar and path: no hop between | green |
| bar and path: one hop or more | orange |
| bar: rejected | coral |
| RSSI from −85 dBm, SNR from +5 dB | `status_ok` |
| RSSI from −105 dBm, SNR from −5 dB | `status_warn` |
| weaker | `status_error` |
| a sender | their identity accent, as in a thread: a channel sender by the name it claims, a contact by its key |
| time, CH, H, size, brackets | `text_secondary` / `text_muted` |

### Controls

- **PAUSE / RESUME.** Pause freezes what is shown: the row at the top stays at
  the top. Capture goes on into the ring underneath - a paused log that
  missed traffic would be the opposite of a packet monitor - and the caption
  counts it (`PAUSED · 12 NEWER ABOVE`). RESUME goes back to the newest.
- **CLEAR** empties the log and nothing else: no node, message, channel or
  mesh state is touched, and meshcored is not asked anything.
- **FILTER** steps through `ALL`, `DUP` (repeats and echoes), `MSG`, `ADV` and
  `CTRL` (everything else, rejected frames by their header).
- A drag moves the window a row per 36 px; scrolled away from the top the log
  holds its place (`HELD`), and dragging back to the top is live again.
- A tap on a row opens its detail: every field, the whole packet hash,
  MeshCore's own verdict beside the log's count, the addressing, the sequence
  number. CLOSE, Esc, Enter or Back closes it.
- Keys: Up/Down select, Left/Right a page, Enter the detail, Esc closes it or
  goes back to ACTIVITY, P (or Space) pause, F filter, C clear, Home back to
  the newest, live.

Landscape shows the same rows, each first line on one line; portrait wraps a
first line only if the fields do not fit, which at Mono 14 they do.

### What it holds, and what it costs

A ring of 1000 entries of about 360 bytes - some 360 KB allocated once with
the session, structured fields rather than strings, nothing allocated per
event - so the oldest goes first and the bound is fixed. It is the session's
(DS §51): it goes on filling while RX LOG is closed and while RIFT runs in the
background, and it is gone when RIFT is closed. The screen is a fixed pool of
24 rows filled from wherever the reader is in the ring, so a full log costs
the screen what twenty-four rows cost; live traffic repaints it at most every
250 ms. A late report (a flood MeshCore held for its receive delay) is put
back where it was received, up to 64 entries back.

A `mesh.rx` that breaks the API - a version other than 1, a length out of
range, a path whose hop count and bytes disagree, a hash that is not 16 hex -
is refused whole and counted (`3 REFUSED` in the caption); it never reaches
the model, which would count an event it does not know as malformed.

When meshcored goes away the log says so in a row of its own (`MESHCORED NOT
ANSWERING · NOTHING HEARD IS LOGGED`), and again when it answers
(`MESHCORED ANSWERING AGAIN`); the subscription asks for the receive log
again on every connection. A meshcored older than the receive log answers
without it, and RX LOG says that this meshcored keeps no receive log.

## Who is who: identity accents

RIFT still owns no colour. What it does now (DS §37.3) is ask the theme
engine for one of eight **identity accents** (`pos_identity_hue`,
`ui/pocketui/pos_theme.c`) for whatever is *somebody*, keyed on what
identifies them, so the same one is the same colour wherever it is shown -
and, because the key is hashed (FNV-1a, `rift_ident_hash`) and not
allotted, the same colour on every Doors that holds the same key.

| Who | Keyed on | Where it shows |
| --- | --- | --- |
| a channel | its on-air hash (`mesh.channels`, `hash`), the name until the hash is known | the 3 px mark at the left of its conversation row |
| a contact (a chat node) | its public key | the mark on its node row and its conversation row |
| a room | its public key | the same |
| a channel sender | the name it claims | the name beside its message, and the 2 px rule beside the body |
| a repeater or a sensor | - | nothing: infrastructure stays neutral, and a state that needs emphasis has its own word and colour already |
| a node whose type was never reported | - | nothing on NODES; a conversation with it still gets a mark, because a conversation is with somebody |

The accent is a mark beside the name, never a fill behind it, and never the
only thing that says who: the name is always printed, and a repeater's row
is told apart by its `RPT` tag, not by the absence of a colour. Own messages
keep the `accent_primary` rule, a direct peer heard direct keeps `radio_rx`:
those say how, and the identity says who. Every hue reads at 4.5:1 or better
on bg, surface and surface_raised in every theme in Normal and Outdoor, and
in Night at least as far apart from black as the theme's own secondary text
(`tests/theme_test.c`). Eight hues over a mesh of hundreds means many share
one; that is what a hash gives, and the name settles it.

## The message sounds

Two short sounds, told apart by ear: a **direct message** is two notes rising
(E6, A6; 222 ms with a 30 ms silent lead-in), a **channel message** one
softer, lower note (B5; 150 ms). Both sit in the 1 - 2 kHz band a small
speaker carries, peak about a quarter of full scale, with a soft attack and
decay so nothing clicks. Behind two switches on **SYSTEM · SOUND** (**Sound
for a new DM**, **Sound for channels**, `ON` / `OFF`, both on by default), and
a **MUTE** per channel on **SYSTEM · CHANNELS**.

Which messages count is decided once, in the model, where the message is
filed (`rift_model_apply_live_message`, `rift_arrivals.c`). All five must hold,
for each kind with its own marks:

1. it arrived as a live `mesh.message` **event** - never from a
   `mesh.messages` snapshot, which is history however recent: the one taken on
   opening, and the one taken after every reconnect;
2. it is **incoming** - never this device's own, of either kind;
3. its id is **new to the window** - an id already held is a state change or
   the same event again;
4. its id is **above every id of its kind this run has shown**, live or in a
   snapshot - anything at or below is history coming round again. The marks
   go with the window when the service restarts, because the ids start again
   from 1;
5. it is **not a repeat of one of the last eight arrivals** of its kind - for
   a direct message its peer, sender timestamp and text (a sender's retry,
   which meshcored records as a new message with a new id, docs/KNOWN_ISSUES.md);
   for a channel message its channel, claimed sender name, timestamp and text
   (a second copy relayed back). Only when the sender's timestamp is known.

Then the policy (`rift_notify.c`): a direct message only while its switch is
on; a channel message only while channel sounds are on **and that channel is
not muted**; nothing while Doors is muted (`pocketos_shell_volume_effective()`
is 0) or there is no sound to play; and at most **one sound of either kind in
10 s** however many arrive - a burst of twenty is one sound, nothing is queued
to play later, and a direct message wins a pass that has both. An arrival a
switch, a mute, the volume or the gap kept quiet is dropped, never replayed
when they change. Only while RIFT's screen is open: the background session
(DS §51) files and counts, and plays nothing.

A **muted channel** still receives, keeps and displays its messages and its
unread count moves as before; only its sound is not played. The mute is per
channel, keyed by the conversation key (`#<slot>:<hash>:<name fingerprint>`),
so a different channel later joined into the same slot is not muted by it.
Muting is the reader's own choice, kept by RIFT and never sent to the
service. **Sound for channels OFF** is a different thing: no channel sound at
all, whatever is muted.

**How it is played: Doors's existing audio path.** RIFT never opens the
sound card (ADR-002). The built-in backend (`rift_sound_helper.c`) writes the
two WAVs into `$POCKETOS_RUNTIME_DIR/rift/` once per boot and starts
`pos-record play --volume-percent <system volume> <file>` - the Recorder's
helper, unchanged, on `core/pocketaudio` - per sound, with the Recorder's
spawn shape (socketpair, PR_SET_PDEATHSIG, bounded stop, `pos-record recover`
after a SIGKILL). One sound at a time, and the shared audio lock means a
sound while Wave, the Recorder or another player holds the card is not heard.
This is **ADR-010 Amendment 1, ACCEPTED** (2026-10-03). Where pos-record is not installed (a host build) the switch says
so: *pos-record, Doors's audio helper, is not installed: a new message is
shown, not heard.* `rift_sound_set_backend(NULL)` installs the silent
backend.

The settings live in `$POCKETOS_STATE_DIR/rift/prefs.v1` (`dm_sound=0|1`,
`channel_sound=0|1`, one `channel_mute=<conversation key>` per muted channel,
at most 16; settings.conf's `key=value` format), the app-owned-store pattern
Fleet, Radar and Timber use; the shell's `settings.conf` is the shell's and no
app writes it. A file that cannot be read leaves the defaults; one that cannot
be written keeps the choice for the session and SOUND says it is not saved.

### Shared requirements left for integration

Not implemented here, because each is a platform API rather than RIFT's:

- **A notification sound an app can ask for**, if more than RIFT needs one
  or a sound is wanted outside an app's screen - for example
  `pocketos_shell_play_sound(POCKETOS_SOUND_MESSAGE)` in `app.h`, with the
  shell or an `audiod` (ADR-004 Option A) owning the card. RIFT's pos-record
  backend would then be replaced by one of about twenty lines.
- **Optionally, an app-preference store** (`pocketos_shell_pref_get/set(app,
  key)` over settings.conf), if the product owner would rather apps did not
  each keep a file. RIFT would move `dm_sound` over and drop `rift_store.c`.
- **The viewport after the chrome work lands.** Every RIFT layout is sized
  from the body it is given (NODES' pool, COMMS' portrait list cap); none
  assumes the header or status bar height. After the chrome refactor, re-run
  `tests/rift_shell_test.sh` in both orientations and look at the shots.

## Scale

What RIFT holds, and what it builds for it:

| | Held | Built |
| --- | --- | --- |
| Nodes | 1000 (`RIFT_MAX_NODES`; was 256, and 64 before that - the same as meshcored's table, see gap 17) | rows for the screen only: 31 in portrait, 35 at most after turning (`rift_nodes_rows_built`), whatever the count |
| Messages | 512 (`RIFT_MAX_MESSAGES`; was 256) | a thread's newest 64 (`RIFT_THREAD_ROWS`), "136 EARLIER" for the rest |
| Conversations | 256 (`RIFT_MAX_CONVERSATIONS`; was 64) | rows for the screen only, as NODES: a pool of at most 40 over a spacer (`ui/rift_conv_list.c`, `rift_comms_rows_built`) |
| Hops on a detail's ladder | all 63 MeshCore allows | a rung each, built when the path changes |
| Minutes of traffic | 20 (`RIFT_TRAFFIC_MINUTES`), three counts each | one bar each, one draw pass |

What the thousand costs, measured on the host by `tests/rift_app_test.c`
(DS §37.5): `struct rift_model` is 1132 KB, of which the nodes are 1000 x
832 B and the messages 512 x 608 B (it was about 365 KB at 256/256/64), and
the test process's maximum resident set went from 11.5 MB at 256 nodes to
11.8 MB at a thousand (the same test, `/usr/bin/time -v`; pages of a cache
that is not written are not resident, so the arithmetic above is the bound
and this is what was seen). A repaint of NODES with a thousand nodes is
0.57 ms per refresh and layout on the host (0.29 ms with 256; the rows
built are the same 31 or 35), and ordering the thousand is 0.17 ms - a merge
sort now, where the insertion sort it replaced was quadratic against a cache
listed oldest first. Whether a held node is still in a snapshot is a binary
search over the snapshot's sorted keys rather than a walk of it per node.
The C908 is slower by a factor nobody has measured; nothing here has been
run on the board.

With more peers in the window than the list has rows, the list keeps the
conversations spoken in most recently. It used to keep the ones held longest
and leave out whoever had just spoken - a defect this work found. A path chain
too long to write whole keeps both ends and says how many hops it left out of
the middle (`… +41 …`) instead of being cut off before its target.

A repaint no longer re-sets text a row already shows or re-fits a name
already fitted to the same width. On the host (not the board), a steady
repaint of NODES with 256 nodes went from 6.2 ms to 0.2 ms, and of COMMS
with a 200-message thread open from 13.5 ms to 1.4 ms; a full-screen redraw
is about 3 ms either way (`tests/rift_app_test.c` prints both on every run).
The C908 is slower by a factor nobody has measured.

## Kept while left

RIFT keeps running when it is left (DS §51). Before, leaving with Back or
Home destroyed everything: the connection to meshcored, the model and with
it the activity feed, the traffic graph, the path history, messages the
service's rings no longer hold and the read marks - and the next open
started from a fresh snapshot. Now leaving takes the screen away and
nothing else.

- **What is kept:** the one meshcored connection and its subscription, the
  model (nodes, activity, traffic, messages, unread counts, requests still
  in flight), the reader's choices, and where the reader was: the section,
  the selected node, the open conversation, the details pane and what the
  NODES find bar held. One block (`struct rift_app`), in two halves: the
  screen's half is cleared on every leave (`rift_bg_forget_screen`), so no
  pointer into a deleted screen survives into the next open.
- **What runs while left:** the session's own timer, every 100 ms, reads the
  socket and files what arrives, and does nothing else - no repaint, no
  focus, no screen touched. Reading on matters: pocketipc disconnects a
  subscriber that stops reading. A direct message that arrives while RIFT is
  left is filed unread and marked on COMMS's pill; **no sound is played for
  it**, because RIFT's sound is for a reader looking at RIFT, as it always
  was. The arrival is consumed all the same, so reopening is not a late chime.
- **What is not kept:** the screen - its LVGL objects, the composer's typed
  text, a form or confirmation that was up (leaving is Cancel for those, as
  turning the panel is).
- **One connection, never two.** Reopening builds a screen over the same
  session and makes no new connection; a session that lost meshcored keeps
  reconnecting on its own backoff whether or not a screen is up. RIFT never
  owned the radio - meshcored does - and still does not.
- **The mark.** While the session runs with no screen, the status cluster
  shows **RIFT** beside the radio chip on every screen that shows the
  cluster (app.h `pocketos_shell_set_background`). RIFT sets it on leaving
  and clears it on opening and when the session ends, so it is RIFT's own
  state - not whether meshcored is running. The cluster takes no touch, so
  the words for it, *RIFT active in background*, are in `doors shell info`
  (`background`).
- **The end.** **CLOSE RIFT** on ACTIVITY's SESSION panel asks first (*Close
  RIFT?*, Cancel first and accented), then ends the session and goes home:
  the subscription given back (`mesh.unsubscribe`), the socket closed, the
  model released, the mark gone. It ends only what is RIFT's: meshcored and
  the radio keep running. The next open is a new session from nothing. The
  session also ends when the Doors shell stops or re-executes (app.h
  `shutdown`), as the Terminal's does.

## How it talks to meshcored

One connection, asynchronous throughout (`apps/rift/rift_ipc.c`).

Requests are written and forgotten; the reply is matched by id when it turns
up. That is not a flourish - it is what keeps two promises at once. Nothing
blocks the LVGL thread, because there is no call to block in: the only
bounded wait in the module is the connect, and it is shorter than one frame.
And nothing is lost, because `pocketipc_call` discards events while it waits
for its reply, so a client that subscribes *and* calls on one connection
drops whatever arrives during a call.

Consumed: `mesh.info`, `mesh.status`, `mesh.identity`, `mesh.nodes`,
`mesh.node`, `mesh.channels`, `mesh.messages`, `mesh.send`, `mesh.advert`,
`mesh.node_remove`, `mesh.node_reset_path`, `mesh.subscribe`,
`mesh.unsubscribe`, and the `mesh.state`, `mesh.node` (including its
`removed` reason, which takes the node off the list rather than applying it),
`mesh.channel`, `mesh.activity` and `mesh.message` events.

`mesh.message` is raised three times over for one message — when it arrives
or is sent, and again whenever its state changes. All three go through one
path keyed on the message id, which is what makes the third arrival an update
to one row rather than a third copy of it, and why a message with no id is
refused outright: there would be nothing to match the next one against. A
`mesh.messages` snapshot merges the same way, so a snapshot taken after
events have already delivered some of the same messages updates them instead
of doubling them.

An id identifies a message **within one run of the service**, and not across
two: meshcored hands them out from 1 on every run and keeps no messages over
one. So the message window is emptied, with the read marks that are ids in
the same space, whenever the run changes — the way the node list has been
replaced outright by every snapshot from the start. The run is told from the
one before it by `mesh.status`'s `uptime_s` read against this app's own
monotonic clock: a smaller uptime than the last is certain, and a run start
that has moved forward by more than two seconds catches the short-lived run a
smaller uptime would miss. Not on every reconnect: a socket can go without
the process behind it going, and this window of 256 can hold more of one kind
than either of the service's two rings of 64, so emptying on a reconnect
would throw away messages the service can no longer supply. Found on unit A
on 2026-09-21, during part D of the channels gate, as four messages on the
panel against the three the service held — and not a channel fault: the id
counter has always been one counter and has always started again.

Sending is two halves that may arrive in either order. `mesh.send` answers
with a `message_id`; `mesh.message` carries the message itself. Nothing is
created from the reply — inventing a local copy and reconciling it later is
how one message becomes two — so whichever arrives first makes the single
row, under the service's id. A submission whose socket goes away before it is
answered says that it does not know whether the message was sent, because
nothing on this side does.

When the service goes away the nodes stay, marked as cached, and the client
reconnects with a backoff doubling from 0.5 s to 5 s - meshcored's own
ceiling is 30 s, which is right for a daemon and wrong for a screen somebody
is looking at. The next connection re-reads the snapshot, so a node the
service has forgotten stops being shown here.

A malformed event is refused whole, counted, and never half-applied, and it
does not drop the connection: one bad event costs one event, and a peer on
the air must not be able to disconnect this app from its own service.

What ACTIVITY reports as `N messages from meshcored could not be read and
were ignored` is that count (`events_malformed`) and nothing else, since
RIFT started. Two things that are not malformed are kept out of it
(fix/rift-usability-round2):

- **A message the window had no room for.** RIFT's message window
  (`RIFT_MAX_MESSAGES`) is shared by direct and channel messages; meshcored
  keeps them in separate rings so that a busy channel cannot push a direct
  conversation out. The window used to evict by id alone, so on a busy
  channel the direct messages fell out of it while meshcored still listed
  them, and every `mesh.messages` snapshot (one each 30 s) refused each of
  them again - counted as malformed, which is how the count reached tens of
  thousands. A full window now drops the oldest message of the kind holding
  more than half of it, and a message refused for room is counted in
  `msgs_dropped`.
- **An event RIFT does not read.** meshcored sends every subscriber every
  event, `mesh.app` (Fleet's datagrams) among them, and a newer service may
  add more. Those are counted in `events_unsupported`, which no screen shows
  as a fault.

## Structure

| File | |
| --- | --- |
| `rift_model.c/.h` | what is known and how sure it is: the bounded node cache, the activity ring, the service state and its counters. No LVGL |
| `rift_map.c/.h` | MAP's geometry: Web Mercator, fitting nodes into what is clear of the controls, zooming on a point, the tiles a view covers, distances. No LVGL |
| `rift_maplay.c/.h` | MAP's markers: a node's role and age, what a filter hides, clusters, where names go. No LVGL |
| `rift_mapsrc.c/.h` | which basemap (ATLAS pack, OpenStreetMap, graticule) and the packs on the device. No LVGL |
| `rift_tiles.c`, `rift_tiles_report.c`, `rift_tiles.h` | the basemap's client: the tile helper's life, what is asked of it, the tiles held, its status. No LVGL |
| `ui/rift_mapview.c/.h`, `ui/rift_mapview_int.h` | MAP: the screen, its floating parts and their places |
| `ui/rift_map_draw.c` | what MAP's one canvas draws |
| `ui/rift_map_touch.c` | a finger on the map, its keys, the glide and TRAFFIC's pulse |
| `ui/rift_map_card.c`, `ui/rift_map_layers.c`, `ui/rift_map_finder.c` | the picked node's card, the LAYERS sheet, the FIND sheet |
| `ui/rift_basemap.c/.h` | the basemap on screen: tiles as images, the scrim, attribution, its words |
| `rift_threads.c` | a conversation's name and its thread in reading order, and a message taken to be sent again (RESEND). No LVGL |
| `rift_reply.c/.h` | a reply as message text: the `@[name] "quotation" ` prefix written, and read back. No LVGL |
| `rift_contacts.c/.h` | CONTACTS' lists: ALL (favourites first) A to Z, FAVORITES, RECENT by conversation, searched; repeaters and sensors left out. No LVGL |
| `rift_comms_group.c/.h` | COMMS' three groups: which a conversation is in, and the list put in group order. No LVGL |
| `rift_tropo.c/.h` | TROPO: deep floods, the sliding window, the hold, repeats, and the lifecycle by age. No LVGL, no clock of its own |
| `rift_messages.c` | the model's second translation unit, over the same struct: the message window, the conversations, how far each has been read, the submission in flight, and which run of the service the ids in all of it came from. No LVGL |
| `rift_channels.c` | the channel table mesh.channels reports and the mesh.channel events that change it. No LVGL |
| `rift_actions.c` | an advert, forgetting a node, forgetting a route: asked, then answered or refused. No LVGL |
| `rift_arrivals.c` | which filed messages are a direct message that has genuinely just arrived: the DM sound's five conditions. No LVGL |
| `rift_notify.c/.h` | the DM sound's policy: the setting, the platform, one sound per 10 s. No LVGL, no clock of its own |
| `rift_sound.c/.h` | the seam the sound goes through, and the built-in backend that has none. No LVGL |
| `rift_store.c/.h` | the reader's preferences file, and nothing about the mesh. No LVGL |
| `rift_dm_sound.c` | the app's side of the DM sound: the setting, whether anything could be heard, the pass after every socket read |
| `rift_order.c` | read-only questions over the node cache: list order (a merge sort, n log n at a thousand nodes), how many are fresh, which name a hop gets. No LVGL |
| `rift_traffic.c/.h` | what was heard on the air by the minute, for the last twenty: a ring of counts by class (message, advert, other), fed from the activity feed. No LVGL |
| `rift_rxlog.c/.h` | RX LOG's ring of 1000 receptions and the mesh.rx reader that fills it: validated, put back in received order, a repeat lent the text of the copy MeshCore decoded. No LVGL |
| `rift_rxlog_fmt.c` | every string an RX LOG row and its detail print, the type labels and the signal grades. No LVGL |
| `rift_scope.c/.h` | MAP's TRAFFIC analysis: path prefixes resolved at the reported width, what is a travelled path, the live path, hop counts and drawn segments. No LVGL, no connection |
| `rift_net.c/.h` | NET's placement: the ring each node is on and what placed it there, and the nodes a route runs through. No LVGL |
| `rift_identity.c` | this node: its identity and where its name came from, and the path hash size. No LVGL |
| `rift_keys.c/.h` | channel keys made or checked and kept nowhere: SHA-256, base64, the hashtag key, a random key from `getrandom`. No LVGL |
| `rift_ipc_manage.c` | the requests that manage the node - a channel joined or left, a rename, a path hash size - through `rift_ipc.c`'s writer |
| `rift_json.h` | the four readers every part parses the API with, so all apply the same rule: absent is not zero |
| `rift_format.c/.h` | every string the screens print about nodes and paths, and the path arithmetic. No LVGL, no cJSON, no I/O |
| `rift_format_msg.c` | the same for messages and requests: states, the one-line caption, the preview, the channel body, what became of an advert or a node change |
| `rift_ipc.c/.h` | the meshcored connection, the framing and the reconnect. No LVGL |
| `rift_app.c/.h` | the frame, the command line and composer, sections, layout and lifecycle: a screen built over the session on every open, let go of on every leave |
| `rift_section.c` | which section is showing, the tab it is reached from, and what leaving one cancels (split from `rift_app.c` for the 900-line guard) |
| `rift_background.c` | the session that outlives the screen (DS §51): the one block, its start, its end, and the screen's half cleared on a leave |
| `rift_strip.c/.h` | the section strip: the tabs and the unread pill, the landscape caption, and in landscape the back slab; a 72 px row of five visible 64 px faces in both orientations (DS §51.3), the tabs sharing the whole row in portrait |
| `ui/rift_widgets.c` | the link glyph, the hop strip, the panel with its caption in the rule, the action bar, the vertical rule in a tone or an identity accent |
| `ui/rift_graph.c/.h` | the live traffic graph: a sixty-second scope over sixty bars stacked by payload type in the packet palette, the mix bar and the legend's swatches; animated from an LVGL animation on the object, no timer |
| `rift_air.c/.h` | what was heard by payload type in five-second slots for twenty minutes, and the last 64 frames one by one, for the graph. No LVGL |
| `rift_banner.c` | the notice raised on any Doors screen for a direct or channel message that has just arrived; a tap opens the conversation |
| `ui/rift_activity.c` | ACTIVITY |
| `ui/rift_rxlog_view.c/.h` | RX LOG: a pool of 24 rows over the ring, filled and coloured; the detail (DS §54) |
| `ui/rift_rxlog_input.c` | RX LOG's PAUSE, CLEAR and FILTER, a tap, the drag, the keys |
| `ui/rift_nodes.c` | the node list - virtual: the layout of every line, and a pool of rows bound to the part on screen - the selection and the landscape split |
| `ui/rift_node_row.c` | one node row: built once, filled from a node, given the selection's look and, in portrait, its expansion |
| `ui/rift_detail.c` | the selected node in full: one builder for the landscape pane and the portrait DETAIL screen, so the two cannot drift |
| `ui/rift_comms.c` | COMMS: which conversations there are, the panes, and the landscape details pane (closed until asked for) |
| `ui/rift_conv_list.c` | the conversation list - virtual like NODES: a pool of rows over a spacer, bound to the part on screen, the open row found by key |
| `ui/rift_thread.c` | the open conversation: the header, the messages and the portrait composer. One builder for both orientations, as `rift_detail.c` is for NODES |
| `ui/rift_thread_note.c` | the words under the thread: why the composer cannot send, what became of the last send |
| `ui/rift_msgact.c/.h` | the actions on one message - RESEND, REPLY, COPY, CLOSE - by touch and by key, and a reply's quotation drawn above its answer |
| `ui/rift_contacts_view.c/.h` | CONTACTS: the search, ALL / FAVORITES / RECENT, the star on each row, the virtual list |
| `ui/rift_tropo_view.c/.h` | ACTIVITY's TROPO line: the sign, the headline, the evidence |
| `ui/rift_marks.c/.h` | the warning sign and the favourite star, drawn in the theme's tokens |
| `ui/rift_find.c` | NODES' find bar: the search field, CLEAR and ZERO-HOP |
| `ui/rift_netview.c` | NET: the PATH panel and the rings |
| `ui/rift_scope_view.c/.h` | MAP's TRAFFIC: its button, its panel (built on first use) and the observed path over MAP's canvas |
| `ui/rift_manage.c` | ACTIVITY's CHANNELS panel: the list, LEAVE and its confirmation, the ADD CHANNEL form, a key shown once |
| `ui/rift_device.c` | THIS DEVICE's RENAME and path hash choice with its confirmation |
| `ui/rift_session.c` | ACTIVITY's SESSION panel: CLOSE RIFT and its confirmation (DS §51.2) |
| `ui/rift_form.c` | the parts the management panels are built from: rows, a wrapping line, a chosen choice, a field with the touch keyboard |

## Tests

| | |
| --- | --- |
| `tests/rift_format_test.c` | 145 checks: well-formed UTF-8, names with no emoji written as text, and the emoji folding - the heart on fire, a family (toned too), flags, a keycap, tag and rainbow flags as one image each, skin tones stripped, leftovers and private code points (never splitting a character); ages, signal, hop columns, state words, path compression, the inline chain, the ladder, UTF-8 names, and who gets an identity accent and that the hash is FNV-1a |
| `tests/rift_emoji_glyph_test.c` (CMake, LVGL; `tests/rift_emoji_shell_test.sh`) | 12 checks, the proof: one RGB565A8 image glyph drawn in colour inline between plain Plex letters, measured, placed and wrapped, with no imgfont and no image cache; every image well-formed. Also run once against LVGL built from the device's `lv_conf.h` |
| `tests/rift_emoji_ui_test.c` (CMake, LVGL) | 24 checks: the sample folded and drawn through the body and preview styles at Small, Medium and Large, each emoji an image glyph, no box, each row with its artwork's colour, the styles following the text size; frame and lookup cost as notes; `EMOJI_SHOTS=<dir>` keeps PNGs |
| `tests/rift_model_test.c` | 322 checks: searching the node list (case, Æ Ø Å, hash prefixes) and the zero-hop filter; NET's rings and what placed each node, ambiguous hops, a bounded ring; channel keys (SHA-256 vectors, the `#test` hashtag key, strict base64, random keys); where the name came from and the path hash size; the management slot and its no-answer; the initial snapshot, duplicate and update events, missing telemetry, malformed input, the bounded cache, the service going away and coming back, which run of the service answered, ordering; the path history and event count surviving a snapshot while the service's values are replaced, a reply that is not an event, a removal that is not an update, the traffic counters, the table-full count since the last forget (and a new run counting from nothing), a route change dated when it was seen, and the advert and node-change state machine with NOT DONE kept apart from NO ANSWER |
| `tests/rift_comms_test.c` | 305 checks: byte-correct limits with 4-byte emoji, direct and on a channel, and malformed text refused; the conversations and their order, duplicate and state-change events, unread and what clears it, the thread window, every state caption, telemetry that was never measured, the bounded message cache, the service restarting under the cache and the reconnect that is not a restart, the send state machine, what `mesh.send` will take, remote text nobody here chose the length of, and the channel body without its sender prefix and the one-line caption |
| `tests/rift_reliability_test.c` | 78 checks: every delivery caption (SENT is never delivered, TRY n, an orphan's NO ACK), what may be resent and what may not, a RESEND by id that stays one message, a late ACK, orphans kept across a restart in order and bounded, an orphan's RESEND replacing it only once accepted, the reply prefix and its parse (names with brackets, quotes and newlines, emoji sequences and flags never cut), and CONTACTS: A to Z, by name, by key prefix, the empty search, RECENT, repeaters, 1000 contacts and the time a search takes |
| `tests/rift_ipc_test.c` | 240 checks against a real socket and a scripted service in a child process: joining a channel (the derived key checked byte for byte in the request, and absent from the model and the client afterwards), a duplicate key refused, leaving, renaming, the path hash size, a pinned name, a service without the setting, a change nobody answered; and connect, snapshot, events, refusals, the service disappearing, reconnect, one whole service replaced by another with an id space that starts again, the proof that nothing the app does on its own transmits or adverts, the send lifecycle, adverts asked for and refused, and forgetting a node or its route - answered, refused in the service's words, and unanswered when the service dies |
| `tests/rift_app_test.c` | 814 checks under a real LVGL pointer device: RIFT kept behind other screens (DS §51) - left, the session, its timer and its connection stay and the screen's half is empty, a message arriving while left is filed unread and unsounded, reopened in the same place with no second timer, Back and Home, twenty leaves and reopens with one timer and less than one screen's memory kept, CLOSE RIFT through its confirmation and a new session after it, the status cluster's mark set and cleared, the navigation row's five faces (size, look, gaps, targets, fit at S/M/L) in both orientations, and against the scripted service one subscription for six opens, a message taken in while left, the subscription given back on CLOSE RIFT and meshcored still running; a channel's sender before its message in both orientations (long, unnamed, own); the NODES search and ZERO-HOP view; NET from no snapshot to a real mesh, advert-placed nodes, MESSAGE and DETAIL, landscape columns; the CHANNELS and THIS DEVICE controls with no service (every refusal said before asking, every confirmation) and, given `RIFT_FAKE_MESHCORED`, live against the scripted service (a private channel joined and its key shown once, left, a rename, a path hash size); the app opened in landscape the way a turned launcher opens it, the traffic graph on ACTIVITY (its bins, ladder, caption and legend, a frame heard now in the newest minute), the sender's identity accent in a channel thread and the mark on its row, the landscape console (no shell header, the strip a 64 px row of 56 px faces with the back slab that goes home, the command line a data row, the details pane closed until a tap on the thread's header opens it and a second closes it, the thread more than half the display, 16 whole messages where there were 11), 256 conversations drawn from a pool of rows bounded by the screen and the oldest reached by scrolling; then the chrome, all three sections, the row that only selects, the pushed detail and its FORGET confirmation (cancelled by leaving the section, closing the detail or turning the panel), Enter on a node that has gone, the table-full warning clearing once room is made, a thread's No answer and Not sent, both landscape splits, the composer, the unread pill, the command line present only when it holds something, a long list keeping its place and its selection in view, the newest message in view above the landscape composer, every panel caption drawn whole, every action's word inside its button, the ADVERT buttons, and open/leave/open again three times over. Then the activity pulse on real rows; the DM sound end to end against a fake backend (history silent, one sound per arrival, none for a repeat, the reader's own, a channel, a retry or a snapshot, one for a burst, the switch on ACTIVITY stored and honoured, muted, no backend, stopped on close, kept across opening, not saved when the store cannot be written); and scale - 256 nodes with the rows built bounded by the screen in both orientations, the selection kept by key across a re-ordering and a removal, 64 conversations re-ordered without a row rebuilt, a 200-message thread moved along without a rebuild and a reader in its history left there, a hundred arrivals in one pass. Prints what a repaint costs. Writes the screenshots |
| `tests/rift_tropo_test.c` | 85 checks: a copy whose hash left the bounded ring still a repeat by the service's `dup` or verdict, a replay after closure opening nothing; what is evidence and what is not (shallow, 62 and 63, direct, rejected, own, no hash, no path), five in fifteen and the sliding window, repeats over one and two routes, the bounded hash ring, the hold to the millisecond, the red / yellow / grey lifecycle by the last evidence's age, a lone deep packet after closure, a second opening, late and future stamps, the baseline; then through the mesh.rx reader: transport floods, TRACE, verdicts, a reconnect and a CLEAR, and a full ring |
| `tests/rift_organize_test.c` | 119 checks: COMMS' groups (Public first, unread then recency, a room by type, an unknown type never a room, a duplicate key one row, a type learned later); CONTACTS' favourites (whole keys either case, refused prefixes, ALL with favourites first, FAVORITES, RECENT, repeaters and sensors out by name and key, a forgotten favourite kept and listed again); the preferences file (written, parsed, a bad line refused, 64 at most with everything else at its most still fitting, saved and loaded by the next session) |
| `tests/rift_app_test.c` (`RIFT_APP_TEST_ONLY=ux`) | 90 checks: the banner's 10 s and 4.4 s and the shell's bounds, none for the open conversation; TROPO from waiting and blind through watching, detected, ended, recent and last, with the service gone and a second opening, over the graph and whole in portrait, landscape and Large; COMMS' three groups in all four shapes, Public first, unread first, the room last, no duplicate, the keys across groups; CONTACTS' star by tap and by `F`, the file, FAVORITES, a row tap still opening, and the favourites read back by a new session in all four shapes. Writes the PR's screenshots |
| `tests/rift_notify_test.c` | 93 checks: which direct messages are arrivals (history on opening, the same event twice, the reader's own, a channel, a reconnect's snapshot, an id below the highest, a sender's retry under a new id, no timestamp, a malformed message, a new run starting its ids again), the sound policy (a burst is one sound, nothing queued, off, muted, the gap from the last sound, a clock stepping back), the sound seam, the preferences file, the activity buckets and what a conversation is heard from, frames in the last five minutes, a 63-hop chain too long to write whole, and a list of more peers than it holds keeping the newest |
| `tests/rift_route_test.c` | 100 checks: the chosen route's draft and stage - what may be a relay and what is refused, whole keys in the order tapped, UNDO / CLEAR / cut, a preview answer applied only for the request and the route it was asked about (stale, edited-since, transmitted, not explicit, wrong count refused), a waypoint leaving the node list counted and never remapped, staging, AUTO, an empty route that is not AUTO, the capabilities taken only when true, and an explicit message never offered RESEND |
| `tests/rift_ipc_test.c` (explicit route) | against the scripted service: a preview writes no `mesh.send`; a SEND on a staged route carries exactly the chosen keys in order, once, after its check; AUTO has no `via`; `via: []`; the service's refusal at preview and at SEND; an older service never asked for a preview nor given `via`; a restart into one; the service going away mid-check |
| `tests/rift_app_test.c` (route builder, `RIFT_APP_TEST_ONLY=route`) | 100 checks live against the scripted service: the whole flow on the panel, the SEND log's exact `via`, every text size in both shapes and HDMI 1280x720 with nothing clipped, the service going away and an older one coming back |
| `tests/rift_scope_test.c` | TRAFFIC's analysis: prefix resolution and collisions at one, two and three bytes, flood / direct / TRACE, the live path never across a service gap, segments never bridging a gap or an unlocated hop, window counts, fitting the map to a path |
| `tests/rift_app_test.c` (TRAFFIC, `RIFT_APP_TEST_ONLY=traffic`) | 68 checks live against the scripted service with its receive log: TRAFFIC as a mode of MAP, RIFT's one subscription, the route draft and composer kept, stable map and panel bounds under long and short packets, a pick surviving arrivals and CLEAR, SHOW PATH, LIVE, tabs, both shapes at Large, Back, service loss and return, close and reopen; the service's method log holds only reads |
| `tests/rift_traffic_shell_test.py` | the real simulator shell and the scripted service, both orientations at Large: MAP, TRAFFIC, a tab trip, the map controls, a theme, service loss and return, reopen; only reads asked for while TRAFFIC was in use |
| `tests/rift_shell_test.sh` | the app test, then the real shell opening RIFT in both orientations with a scripted meshcored on a real socket, then with no service at all, then the same fixtures twice for the same pixels |
| `tests/rift_lint.sh` | the boundaries: what transmits and from where (send and advert), what changes a node and from where, no colour, no device, one store holding nothing about the mesh, a DM arrival decided in one place from live events only, the sound asked for in one place and only when the policy says so, no sound device and no helper process, the sound stopped on close, no monolith, and the gaps this build leaves |

`tests/fake-meshcored` is a scripted stand-in for the service, built by the
root Makefile and never installed. A negative `last_heard_mono_ms` in its
fixtures means "this long ago", so an age on screen does not depend on how
long the host has been up. Its `uptime_s` grows with its own process, the way
the real service's does, and a script says what it started at — so two of
them, one after the other, are two runs of a service and not one.

## Known gaps

1. **No launcher icon.** DS §20 wants an A8 tint mask on every launcher tile.
   The approved design package carries the RIFT mark as a design sheet
   (`docs/design/rift/shots/identity-sheet.png`), not as the png-32 artwork
   `tools/design/gen_app_icons.py` generates masks from, so the launcher
   draws the text icon. `tests/app_icons_test.sh` names RIFT as the one
   allowed exception and fails if a second app joins it or if RIFT quietly
   gains one without the generator being told.
2. **The last hop is not named.** The design's `LAST HOP −88 · RPT-NORD`
   needs to know which hop transmitted the frame that was heard. `mesh.*`
   reports the signal of the frame and not its sender, so the detail says the
   signal belongs to the last hop and does not say which one.
3. **Per-hop uncertainty is coarser than the design's.** The design marks an
   individual hop whose hash is missing from an advert path. The API gives a
   hop count and an opaque byte string, so this build can say that a path
   could not be divided into hops - all of them unknown - but not that one
   hop in the middle is.
4. **The chrome is Doors's.** The design's landscape chrome merges the header
   and the section strip into one 56 px row and shrinks the back slab. The
   status bar and the back slab are Doors-owned and RIFT changes nothing
   there, so the app lays out in the body it is given. RIFT is fullscreen
   (DS §30.8, 2026-09-24): there is no status bar above the header in either
   orientation, and the body takes the height it gave back: 56 px of strip, and
   the command line only while it is the landscape composer or says the
   service is not answering. The counts the design puts in the header's
   right caption are at the end of the section strip in landscape, beside the
   key hints; portrait's group labels carry them.
5. **Path history is only what RIFT saw.** There is no history before the app
   opened, and the panel is headed "PATH CHANGES SEEN BY RIFT" so it is not
   read as the service's record. It holds the last three paths, from events
   and snapshots alike, for as long as the app is open.
6. **A channel row is drawn before anything is said on it.** The model does
   not call a channel with no messages a conversation — it holds no messages,
   and inventing history is what this app must not do — but a joined channel
   that stayed invisible until somebody spoke would be a channel nobody could
   be the first to speak on. So COMMS adds a row per channel the service
   reported, with no preview, no unread and a total of zero, which is exactly
   what it is.
   Channels have been **on a radio**, in both directions, against a real
   MeshCore peer:
   [docs/hardware/RIFT_CHANNELS_GATE.md](../hardware/RIFT_CHANNELS_GATE.md)
   (unit A, 2026-09-21, **PASS**). That gate also read every string on this
   page off the unit's own DRM plane rather than off a description — the `#`
   glyph and `FLOOD` on a channel row, `CHANNEL · HASH 9a · FLOOD` in the
   header, the claim marker on a received sender's name, and
   `SENT · FLOOD · NO ACK ON CHANNELS` under an outgoing one — and confirmed
   that the words `DELIVERED` and `ACKED` appear nowhere on a channel.
7. **A message carries no route.** The design's per-message caption is
   `RECEIVED · PATH 9 · 1 UNKNOWN HOP`. The API carries a path on a *node*
   and not on a message, so the route is drawn in the thread header and the
   landscape route pane, where it is the peer's current path and is true,
   rather than under each line where it would be a guess about the frame that
   carried it. A message's own RSSI and SNR *are* reported, and are shown.
8. **No attempt count and no return path.** The design's
   `NO ACK · 3 ATTEMPTS · LAST 12:47` and `DELIVERED · ACK 41 s · RETURN PATH
   9 HOPS` need how many times MeshCore tried and which way the ACK came
   back. The API reports neither, so the captions stop at `NO ACK` and
   `DELIVERED · ACK 41 s`. The delivery tally in the landscape route pane is
   RIFT's own arithmetic over the messages it still holds, and is worded as
   that rather than as the service's count.
9. **Unread is this session's.** Nothing persists it, and meshcored's message
   store does not survive its own restart (`"persistent": false`), so
   "unread" means "arrived while RIFT was open and has not been drawn". The
   first snapshot of a session is marked read, because it happened before
   this app was watching and it has no way to know what was read then; a
   snapshot after a *reconnect* is not, because what arrived while the
   connection was down is genuinely unread. A read mark is a conversation's
   last read id, so the marks go when the message window does — everything a
   restarted service holds arrived while this app was not watching, and is
   unread by the same rule.
10. **The message window is bounded.** The newest 256 are kept, and a
    conversation's unread count, preview and tally are derived from what is
    still held. A thread longer than the pane says how many are earlier
    rather than implying there are none.
11. **A forgotten node comes back only by its own advert.** There is nothing
    else that can bring it back: the service keeps no copy, and RIFT asks for
    none. That is what the confirmation says. Forgetting is also the only
    way to make room in a full table - there is no favourite to protect a
    node and no automatic eviction - which is upstream's policy, unchanged.
12. **Adverts carry no position.** `mesh.advert` builds the advert with the
    node's name only; MeshCore can add a location, and this service has no
    location to add and no setting for one.
13. **No trace, no path discovery, no repeater login, no node discovery.**
    MeshCore has all four - the T-Deck RIFT discovers nearby repeaters with a
    zero-hop `CTL_TYPE_NODE_DISCOVER_REQ` - and each transmits and needs a
    request/response the service does not yet match. They are not in the API
    (docs/api/mesh.md, "Not in v0"). ZERO-HOP is built on what the service
    already hears - repeaters advert on their own - and asks for nothing on
    the air.
14. **The DM sound is silent in this build.** There is no platform sound
    for an app to ask for, and RIFT does not open the card itself (ADR-002,
    ADR-004). The switch says so. See "The DM sound".
15. **A sender's retry is still shown as a second message.** meshcored
    records one per attempt (docs/KNOWN_ISSUES.md) and RIFT shows what the
    service recorded; only the sound recognises the retry and stays quiet.
16. **The per-node activity measure has no history.** The pulse is the age
    of the newest observation and says nothing about how often *a node* is
    heard. The mesh as a whole now has twenty minutes of history in the
    traffic graph ("Heard on air, live"), counted from when RIFT
    opened and not before; a per-node rate would need per-node timestamps
    RIFT does not keep. RSSI and SNR stay in their own columns and are never
    folded into either.
17. **A table of 1000 has not been reached by a real mesh.** The cache
    (`RIFT_MAX_NODES`) and meshcored's table (`MAX_CONTACTS`,
    `protocols/meshcore/compat/mc_contacts.h`) are both a thousand now, so
    the list stops where the service does and says so in its footer.
    - Unit B outgrew 256 on real adverts.
    - With 1000 loaded (259 real, 741 synthetic), RIFT listed `1000 KNOWN`
      and kept its connection (docs/hardware/MESH_NODE_CAPACITY_1000_GATE.md).
    - A 1000-node `mesh.nodes` reply larger than the socket buffer reaches
      RIFT only if the shell drains it within pocketipc's 200 ms send budget
      (docs/services/MESHCORED.md, "Node capacity"). A stalled shell was not
      provoked.
18. **No flood scopes.** See "Managing the node": the service writes no
    transport codes, so a channel's scope cannot be changed - there is only
    the unscoped flood.
19. **The path hash size is unproven on air.** 2 and 3 bytes are upstream's
    encoding, exercised between two meshcored runtimes and in the service
    test; no repeater has carried one for this node yet, and older repeater
    firmware drops them by design (which the confirmation says).
20. **Colour emoji only in message bodies, previews and claimed senders.**
    Skin tones are stripped by decision, a sequence with no artwork shows its
    parts, the images are not themed, and names elsewhere draw an emoji as a
    box. See "Colour emoji".

## What needs hardware

For `feature/rift-map-2` (the map-first MAP): the simulator and host tests
only. Measured on the build host (x86-64, SDL, software rendering): a whole
draw of a 144-node mesh over ATLAS tiles 1.4 ms, a pan step 1.3-1.5 ms, a
layout of 1000 nodes 0.06 ms. None of that is the C908's. On a unit: how
long a whole draw of MAP takes over a basemap at 1232 x 568 (the glide and
the pulse give themselves up above 45 ms a draw - whether they run at all on
the panel is the first thing to see); a drag following the finger without
lag, and a flick gliding and stopping; a double tap landing as one, by
finger, and not when two single taps were meant; the three bar buttons and
the three on the rail hit first time by thumb in both orientations, and the
card's close; names and the hollow, grey and coloured fills told apart on
the AMOLED at low brightness and in daylight; the card and the sheets clear
of the panel's rounded corners; FIND with the touch keyboard up in portrait
(the sheet is at the top for it); LAYERS' filters on a real mesh; the
`Z` and scale line legible; nothing drawn again while MAP is left alone
(the idle power of the tab).

For `feature/atlas-map-provider` (ATLAS map packs, ADR-009 Amendment 2):
host tests and the simulator only - nothing has run on a unit. Measured on
the build host (x86-64, the helper at -O2 with libjpeg 9f): 0.9 ms to find,
read, decode and hand over one JPEG tile of ATLAS's Oslo Night pack, 0.6 ms
for an enlarged one, 3.3 MB peak in the helper. On a unit: a pack copied to
`/var/lib/pocketos/rift/atlas/<pack-id>/` is found and shown with BASEMAP
never touched and Wi-Fi off; which of `/data/pocketos/maps/atlas` and
`/media/usb/atlas` exist on a unit at all (both DOCUMENTED, neither
VERIFIED); how long a screen of tiles takes to appear from the card on the
C908 (ASSUMED some tens of milliseconds a tile) and whether panning stays
smooth meanwhile; ATLAS Night's contrast and the markers' legibility on the
AMOLED at its lowest and highest brightness; `pos-browser` decoding ATLAS's
JPEG and PNG tiles with the image's libjpeg and libpng; pulling the card or
drive while MAP is on a pack (host-tested as a file cut short); the helper
gone and no directory left after CLOSE RIFT; OpenStreetMap online unchanged
for a unit with no pack (`map_source=osm`).

For `feature/rift-ux-tropo` (banners, TROPO, COMMS groups, favourites):
simulator and host tests only. On a unit: a RIFT banner stays about ten
seconds and a second one queued behind it about four; a real room server
heard on the mesh lands under CHAT ROOMS and its login still works; a star
tapped by finger on the glass toggles without opening the conversation, and
survives a reboot (`/var/lib/pocketos/rift/prefs.v1` holds `favorite=`
lines); TROPO stays `NO TROPO SEEN` on the bench mesh (whose floods are
shallow), and its line is whole at Large in both orientations. A real
opening cannot be staged on the bench; the detector's timing is proven on
the host.

For the route builder (`feat/rift-visual-path-builder`): simulator and
scripted-service validation, and a non-transmitting owner UI check on unit B
from a temporary kit (done 2026-10-21). The two UI fixes found there are
simulator-verified only; the UI-to-M5 send and repeater forwarding remain - see
[docs/validation/RIFT_VISUAL_PATH_BUILDER.md](../validation/RIFT_VISUAL_PATH_BUILDER.md).
The service's zero-relay explicit DIRECT to a stock companion passed on the
air for PR #100; forwarding through repeaters has not been seen yet.

For `feat/rift-ui-next`: the unit A integration gate **passed on
2026-09-26** on build `d512ba9` (rebased onto master 140843e, with the
compact status cluster):
[docs/hardware/RIFT_UI_NEXT_GATE.md](../hardware/RIFT_UI_NEXT_GATE.md).
Both orientations and rotation both ways, a real mesh of 241 nodes scrolled
end to end, selection and detail, COMMS threads, the DM sound switch stored
across a reopen, and one real DM from unit B counted once. Still open: a
multi-hop path on a board (the bench mesh had none beyond 0 hops), 256
nodes, and a finger on the glass. The DM sound cannot be heard until the
platform has a sound for it; when it does, check one sound per arrival, none
for the history on opening or after a reconnect, one for a burst.

For the phases on master:

The unit A gate **passed on 2026-09-22**, with one portrait check inconclusive
and minor follow-ups recorded (the RE-ROUTE and FORGET captions outlive what
they say):
[docs/hardware/RIFT_IMPROVEMENTS_GATE.md](../hardware/RIFT_IMPROVEMENTS_GATE.md),
which also holds the payload's hashes and every command. What it had to see,
on the panel and in the service's counters:

1. **ADVERT NEAR and ADVERT MESH** each put exactly one advert on the air -
   `tx_submitted` up by one, `mesh.activity` `tx` `ok` - and a peer in range
   learns this node from the zero-hop one (a T-Deck's node list, or its
   advert decoded with `tools/meshcore-frame parse`); a peer two hops away
   learns it from the flooded one and not the zero-hop one.
2. **FORGET** on the T-Deck peer: gone from the list, from `mesh.nodes` and
   from `state.v1` after a meshcored restart; a message to it refused; back
   in the list at its next advert; a direct message to it acknowledged again
   after the peer has adverted.
3. **RE-ROUTE** on a peer with a learned route: the next message goes
   `sent_flood`, the ACK returns, and the route is learned again.
4. **Two direct messages in flight**, the first to a peer that is switched off
   and the second to one that answers: the second `acked`, the first `no_ack`
   at its own deadline and not before (about 12 s flood, 6 s direct plus
   airtime) - the case the service used to leave `sent_*` for ever.
5. The **screens** read off the DRM plane with `ffmpeg -f kmsgrab`, both
   orientations: panel captions whole, no command line on NODES and
   ACTIVITY, the landscape composer with the newest message above it, the
   four detail actions' words inside their buttons in portrait, and a list of
   more than a screenful keeping its place while the mesh re-orders it.
