# ADR-016 amendment 17: AIR W2, what the air says about itself

Status: **Accepted**, 2026-12-28 (choice A: W2.1 and W2.2 built; W2.3 waits for test 4). Amends rules 26 and 29.
Deciders: product owner (final), AI engineering partner (author)

## Why

W1 lists what is heard: access points, stations, channels. It does not answer the question a person
stands there with: *why is the Wi-Fi bad here?* Rule 29 left suspicious behaviour to W2, with its own
review. This is that review's proposal. It puts health first and suspicion second, because the
measurements support the first much better.

## What was measured

Unit B, 2026-12-28, passive, counts only ([gate results](../hardware/PACKETSHARK_R2_GATE.md#results-unit-b-2026-12-28)).
VERIFIED for that unit, place and hour.

| Finding | What it means for W2 |
| --- | --- |
| Reception of beacons is 98-99 % on 5 GHz, and from 3 % to 93 % on 2.4 GHz | A missing frame says nothing on 2.4 GHz. No finding may rest on absence |
| Two access points alike in signal, rate and length read 62 % and 3 % in one run | Signal strength does not tell how well something is heard. How well must be measured, per access point |
| 147 of 167 access points send BSS Load: how busy their channel is, as they measure it, and how many stations they have | The best health figure available needs no counting by us: one beacon is enough |
| Their median: CH 1 73 %, CH 6 65 %, CH 11 49 %, CH 36 7 %, CH 149 2 % | The figure separates channels as reception did |
| 167 access points in 55 s; NEARBY shows 48 | Findings must be made in the helper's table (256), not from the list shown |
| The owner's access points changed channel by themselves during the day | A channel change is ordinary, and worth showing as a fact |
| 46 names: none with two kinds of security, no access point answering for two names | Both are rare enough here to be worth saying. One place, one minute |
| 3 leave frames in one minute, all three marked as retries | Counting frames counts one leave several times. Leaves need telling apart by sequence number |
| 1.8 % of beacons were labelled with the wrong channel after a hop | Corrected in pull request 288, which W2 needs first |

## The rules

- **111. Only what was heard.** A W2 finding rests on frames received. Silence, a low count and a falling
  rate are never a finding, and never support one.
- **112. How well, beside what.** Each access point shows how much of it was heard: beacons received
  against its beacon interval, over the time the radio listened there. Under ten
  expected beacons it says `TOO SHORT TO TELL`. The time listened is said wherever a rate is shown.
- **113. The access point's word is marked as its word.** Channel use and station count from BSS Load are
  shown as `SAYS`, never merged with PacketShark's own estimate. An access point can be wrong, and a
  forged beacon can lie.
- **114. Facts, not verdicts.** The words are what was seen: `SAME NAME, OTHER SECURITY`, `CHANGED CHANNEL`,
  `CHANGED SECURITY`, `ANSWERS FOR SEVERAL NAMES`, and with W2.3 `MANY LEAVES HEARD`. Not `attack`, `rogue`, `evil twin` or `fake`;
  a check in `tests/packetshark_lint.sh` holds that. The finding itself gives the ordinary explanations.
- **115. A leave frame proves no sender.** Without management frame protection anyone can send one in an
  access point's name. The finding says `IN THE NAME OF`, and never who sent it.
- **116. Nobody is singled out.** Findings are about access points and channels. None is about a station; a
  count of stations is the most that is said. Rules 24 to 26 are unchanged: nothing links two captures.
- **117. Names stay where they are.** A finding that turns on a network name shows it on the screen. In a
  HEADERS record or export it carries the BSSIDs and the session's pseudonym of the name (rule 26).
- **118. PacketShark still never acts.** No frame is sent, no channel is changed on a finding, no notice is
  raised outside the app.

## What it would show

**W2.1, health.** On NEARBY, per channel and per access point:

```
CH 1 · 34 ACCESS POINTS · SAYS 73% BUSY · 12.4 S LISTENED
CH 36 · 10 ACCESS POINTS · SAYS 7% BUSY · 12.4 S LISTENED

EXAMPLE-NET · CH 1 · WPA2
-50 dBm · HEARD 61% · SAYS 73% BUSY, 9 STATIONS
```

- A channel's `SAYS` is the median of its access points' last figures, with how many said one.
- The share of data frames sent again (retries), only with at least 100 data frames heard, and with that count.

**W2.2, facts about access points.** Each is shown once, with its time, its frames and a way to INSPECT:

| Fact | Rests on | Ordinary explanations, said beside it |
| --- | --- | --- |
| Same name, other security | two BSSIDs, one name, different kinds of security: none, WEP, a password, enterprise. WPA2 beside WPA3 is one kind | an old access point; a guest network; a change under way |
| Changed channel | the beacon's own channel, in two beacons running; never the radio's label | automatic channel choice; radar on 5 GHz |
| Changed security | the same BSSID, another class, in two beacons each | someone changed the setting |
| Answers for several names | one BSSID, probe responses with three names or more | none common; a test tool |

**W2.3, many leaves.** Ten different leave frames or more in ten seconds in one access point's name, a
retry not counted again (transmitter and sequence number). Group-addressed ones are counted apart. The
thresholds are ASSUMED until the evidence below exists.

## Not in it

- Beacon-rate anomalies, named in WIFI_MONITOR.md §4. Today's figures refute them: the rate mostly measures our own reception.
- NEURAL on AIR. The engine is not started in an AIR session, its G0 was passed on Ethernet series, and
  hopping gives each channel a few seconds a minute. It needs rule 112's figure first, then its own validation.
- Any station finding, probe names, positioning, history between captures, active tests, a KPU model.

## How it would work

- `ppc_air.c` reads element 11, which HEADERS stores already. Channel-switch elements (37, 60) are not read: they
  announce a change, and the beacons after it show it. `struct ppc_air_bss`
  gains the counts for HEARD and the last BSS Load. 256 entries, one
  allocation, no new store. The expected growth is under 32 KiB, inside the 32 MiB bound.
- The facts are a ring of 64 in the helper, counted when it overflows. One protocol version, 22: fields on
  `air.bss` and `air.ch`, and an `air.fact` line. The session record gains them, with a schema version.
- MARK keeps facts as evidence, as it does joins and leaves (rule 29).
- No change to privileges, filter, tuner, driver, kernel or dependencies.

### As built

- HEARD counts whole visits of the radio to a channel: beacons heard, against dwell time over the beacon interval. The
  first visit is left out, since hearing the access point chose it. So is a visit with frames unread (HOLD, shedding),
  and an access point unheard for a minute. That last one makes a figure of a few percent on a hopping plan read slightly high.
  The access point's TSF is not used, so its restart changes nothing.
- A visit lasts from one channel change to the next: the radio hears the old channel while the change is made.
- A plan of one channel never moves, so the helper books its listening time once a second. LIVE and NEARBY now say
  `BUSY` and `LISTENED` there too, which they did not before.
- A frame cut short, or whose elements do not end where it ends, supports no fact: a lost element would read as
  another security.
- A name with two securities is one fact, however many access points carry it.
- The record has schema version 6. The CSV and HTML exports are unchanged: they carry no fact yet.

## Evidence required

**On the host:** synthetic air with each fact, and with each near miss that must stay silent: a retry storm, two
names in one beacon set, a hop label, a truncated element, a full table, a TSF that restarts. HEARD within one
point of the truth at 100, 60, 10 and 3 %. No name in a HEADERS record, no station in any fact. The fuzzer, and the
three PacketShark targets.

**On Unit B, receive only:**

1. HEARD against a second counter on CH 1 and CH 36, 60 s: within two points. **Passed 2026-12-28**, CH 6 too ([results](../hardware/PACKETSHARK_R2_GATE.md)).
2. The owner changes the channel of one own access point: one fact, right channel.
3. The owner sets up a second own network with the same name and other security: one fact.
4. The owner disconnects ten own clients from the access point's own administration: W2.3 says so, and the count is held against
   the access point's log. The unit never sends such a frame.
5. An hour in ordinary use: every fact is looked at by hand. More than one unexplained is a failure of that fact, which is
   then left out.
6. Cost: under 1 % more of the hart, no new loss.

## The owner's decisions

Decided 2026-12-28: **A**. The third follows rule 117 as written.

1. **How much:** the author recommends **A**.
   - **A.** W2.1 and W2.2 now; W2.3 after test 4 has been run on a build that only counts.
   - B. W2.1 alone.
   - C. All three at once.
2. **Order:** pull request 288 first. W2 rests on its channel correction.
3. **A place's name in the record:** rule 117 as written, or no name-based fact in a record at all.
