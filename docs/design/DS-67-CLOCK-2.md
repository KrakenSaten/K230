# DS §67. Amendment AX — Clock 2.0 [ACCEPTED — final]


**Accepted 2026-12-04, and final the same day.** The product owner accepted every decision in this section, first with visual quality, motion timing and audible alarm behaviour provisional pending Unit A. The combined build 62eb9531 (this section's pull request with its two companions, on master d85e058f) was installed on Unit A, and the owner then accepted the practical evaluation of Calendar, Calculator and Clock, which makes the provisional points final. What that evaluation did and did not cover is 67.9.

Section 67 of the Doors Design System, kept in a file of its own with §65
(Calendar 2.0) and §66 (Calculator 2.0) so the three pull requests can merge
in any order; §26 points here. Folding them into the main document after
merge is mechanical.

**Proposed 2026-12-04** with the Clock 2.0 pull request. It amends §26
(Clock in landscape) and §18 (the alert): their rules stand - the shape from
the body, one set of objects, the shell's one alert and its focus group. The
app is described in `docs/apps/POCKETCLOCK.md`, "Clock 2.0". Validation is
67.7.

**Why.** Clock's four tabs were cards with a number in each, and its alert
could not make a sound on a device whose audio service plays the games'
cues. This makes the time an instrument and the alert audible, without
moving any rule about when an alarm rings.

## 67.1 Faces

Six faces (Minimal, Precision, Chrono, Retro, Instrument, Bedside), each its
own composition, drawn procedurally by one object in theme tokens by name.
Chosen by a tap (next) or a swipe; kept. Every face shows the same dashes
and no hand while the time is not set. Display numerals do not follow the
text size (§46.4). No change to sleep, screen-off or always-on behaviour.

## 67.2 Alarms

Rows of 88 px: the time in HERO_40, repeat and label in CAPTION, a switch
(shape) beside On/Off (word), a 64 px pencil. Editing reuses the form, with
Delete behind §17.5's confirmation. A "Next" line from the engine's rules,
absent while the time is unset. A sound key cycles four sounds and plays the
choice once.

## 67.3 The alert

Unchanged in ownership (§18). New look: a pulse of rings (a still picture
under reduced motion, §12), what rang in the 96 px numerals, a one-line sound
status, Stop (primary, twice Snooze's width) and Snooze at 96 px; in a short
body the rings are hidden and the keys are 72 px.

## 67.4 Sound

- Through `pos-audio-effects` and `fx_client` only (ADR-014). Six notes
  appended to the bank (37-42); 0-36 unchanged; `AUDIO_EFFECT_KINDS` 43. A
  unit needs the matching `pos-audio-effects` with the shell.
- `fx_client` gains `retry_busy_ms` (0 = the 8 s default) and
  `fx_client_available()`; existing clients are unchanged.
- A managed lifecycle owned by the shell: begin on show, end on Stop, Snooze
  or switch-off; repeats until acknowledged on one session; nothing while
  muted; no preemption; reports "Sounding" only after READY.
- Audible alarms are **ASSUMED** on a unit until heard (67.7).

## 67.5 Stopwatch and timer

A chronograph dial with lap marks over the digits; laps with split and total,
quickest and slowest emphasised beside their numbers. A countdown ring,
presets of 1-30 minutes, Resume after Pause. Both from the engine's
monotonic times; nothing is derived from animation.

## 67.6 Storage and shared code

`prefs.conf` beside `clock.conf` for the face and the sound; `clock.conf`,
the handoff and their tests unchanged. `clock_alarm_update()` added to the
engine. Shared changes: the effects bank (appended), `fx_client` (two
additive fields), `clock_alert` (preview and status hooks). No style role,
token or font.

## 67.7 Validation

Host and simulator: `clock_engine_test` 210, `clock_time_test` 39,
`clock_store_test` 76, `clock_runtime_test` 103, `clock_handoff_test` 212,
`clock_restart_test` 98 (all unchanged); `clock_face_test` 87;
`clock_chime_test` 57; `clock_alert_sound_test` 73 against the real service
on ALSA null; `clock_app_test` 778; `shell_alarm_test` 61;
`clock_shell_test.sh`, `alert_shell_test.sh`, `clock_lint.sh` 58,
`style_lint.sh`; the existing `fx-client`, `fleet-sound`, `rotorterror` and
`relay-nine` audio tests with the larger bank; the layout audit at three
text sizes in both orientations. Not run: the full `make test`; anything on a
unit; any speaker.

## 67.8 Decided by the owner (2026-12-04: all accepted)

1. Audible alerts on by default, following the system volume and mute.
2. The six faces, and Minimal as the default.
3. Deleting moved from the row into the edit form (still confirmed).
4. Busy audio is not preempted: an alarm is silent while another app plays.
5. The sounds are new notes in the shared bank (a kit needs both binaries).

## 67.9 Unit A (2026-12-04)

Installed on Unit A as part of the combined build 62eb9531 (doors-shell
9fd2cd11..., pos-audio-effects a461d264..., Doors 0.5.0 SDK sysroot), replacing
889665cb, with a rollback in /root/rollback-utilities2 (not run). Unit B was not
changed.

- **Done by this project, recorded:** installation with checksums verified;
  a startup smoke test in which Calendar, Calculator and Clock - and Radar,
  Fleet, RetroAmp, WAVE, Terminal, RIFT and PacketShark - opened with no new
  shell errors and no helper left running; the effects service starting;
  captures of the three apps on the panel matching the simulator.
- **Done by the owner:** a practical evaluation of Calendar, Calculator and
  Clock on the unit, accepted. Its individual checks were not recorded item by
  item, so none of the hardware checks listed in the app document is claimed
  here as passed on its own.

**Audible alarms are a separate matter, and are not verified.** The sound
design and its lifecycle are accepted as decisions (67.4), but there is no
record that an alarm or a countdown was rung on Unit A, or that any of its
notes was heard from the speaker. Until that is done and recorded, that a
Clock alert is audible on the hardware stays ASSUMED (docs/apps/POCKETCLOCK.md,
The alert hardware), and the alert says only what it can observe
("Sounding" once the service has answered, or why there is no sound).
- **Not done:** the full `make test`; frame rate, CPU and redraw-cost
  measurements; Unit B.
