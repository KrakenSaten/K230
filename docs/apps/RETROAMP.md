# RetroAmp

Local music on the device, as a piece of hi-fi: the Doors edition of the
RetroAmp players for Windows and Android. It is the MP3 app grown up - the
app id (`mp3`), the helper (`pos-mp3`), the state folder and every `mp3_*`
identifier keep their names; what a person sees is called RetroAmp.

The playback back end (FFmpeg, the helper, the formats, the audio rules,
the errors) is unchanged and is described in `docs/apps/MP3.md`. This page
is the screen and what was added to it.

Status: **built and tested on the host; cross-built; not on a unit.** The
design amendment is DS §62 (ACCEPTED by the owner 2026-12-02, on host
evidence). What still needs hardware is at the
end.

## Where the look comes from

RetroAmp for Android (`C:\Android\RetroAmp`, v0.2.1) was the reference: its
`ui/Theme.kt` colours, `ui/LcdDisplay.kt` (bezel, glass, seven-segment
clock, title strip, vinyl), `ui/Controls.kt` (buttons, LED toggles,
sliders), `ui/PlaylistView.kt` and `ui/vis/Analyzer.kt` + `Visualizer.kt`
(spectrum, oscilloscope, Iris, the meters, and their ballistics). The
Windows edition's source was not on the build machine; what is known of it
is the description in the Android README (the same chassis, green LCD,
"R E T R O A M P" between grooves), which the Android edition carries on.

Kept from the family: the gun-metal chassis with its brushed lines; the
wordmark between three grooves with the power LED; the sunken bezel and
scan-lined glass; the slanted seven-segment clock with ghost segments and a
sign cell; the turning record where there is no cover; green for playing and
amber for paused, lit toggles, the seek fill and the current track; LED
pills on toggles; LED-ticked slider fills with a milled thumb; the playlist
(number, title, length; the current row's amber bar and arrow, white bold
title); the LED spectrum with peak caps; the oscilloscope with afterglow;
**Iris**, the family's own picture; the expanded visualiser with its bar
(previous, name, next, AUTO, close).

Changed for this device, on purpose:

- **English labels** (the repository's rule); the family's are Norwegian.
- **One channel.** The speaker path is 48 kHz mono, so there is no left and
  right to meter: Iris's two dials and the eye's two shadows are the level
  and the peak, and the display says what the *file* is (`STEREO`/`MONO`).
- **No bitrate.** The helper does not report one; the display shows the
  codec in its place.
- **The playlist is the folder browser.** There is no library and no saved
  playlist: one folder at a time, as before, with UP in the list's head.
- **Skins** (CLASSIC, AMBER, ICE, RUBY) are new here: the family has one
  look, which is CLASSIC.
- **No projectM.** The family's MilkDrop mode is libprojectM on OpenGL ES 3;
  the shell draws with LVGL's software renderer on DRM and has no GL
  context. NEBULA, TUNNEL and KALEIDO are native stand-ins (below).
- **Targets are 64 px** (DS C1), so rows and buttons are taller than the
  family's 40 dp.

## The screen

Portrait, top to bottom: title strip; display; visualiser; seek bar;
PREV, PLAY/PAUSE (the wide one), STOP, NEXT; volume and the four toggles
SHUF, REP, VIS, SKIN; the playlist. Landscape: three columns - the deck
(display, seek, transport, volume and toggles), the visualiser, the
playlist. The room decides, not the orientation (as before).

- **Display.** Status mark, clock, `TRACK 3/7  VOL 70%`, codec / sample
  rate / channels, `SHUF` and `REP` badges, and the line under it:
  `3. Artist - Title (4:00)`, or what happened (errors in red, warnings in
  amber), or what to do. A line too long for its window waits 1.5 s and then
  passes by as a loop. A tap on the clock switches between elapsed and
  remaining. A paused clock blinks. The record turns while it plays.
- **Seek.** Tap or drag; lifting the finger seeks (unchanged).
- **PREV / NEXT.** A tap steps; holding winds 5 s per repeat. PREV more
  than 3 s into a track starts it again (unchanged).
- **Volume.** The system volume in its ten steps, as a slider; touching it
  unmutes.
- **SHUF.** The queue in a drawn order, every track once, the current one
  first; a new order when REP ALL takes it round.
- **REP.** Off, ALL (the queue again; NEXT and PREV wrap), ONE (`REP 1`).
- **VIS** steps through the visualisations; **SKIN** through the skins.
- **Playlist.** Places, folders, tracks. A track shows its length once it
  has played in this visit, else its size. The current track is kept in
  sight.
- **Fullscreen.** A tap on the visualiser gives it the whole screen
  (`pocketos_shell_set_fullscreen`), edge to edge, over a bar: previous
  picture, its name, next, AUTO (a new picture every 20 s while playing),
  PLAY/PAUSE, close. A tap on the picture, the close button or Back leaves.

### Remembered (`$POCKETOS_STATE_DIR/mp3/`)

`prefs`: skin, visualisation, AUTO, shuffle, repeat, elapsed/remaining.
`resume`: the current track and the place in it, written when a track
starts, is paused or stopped, and when the app is left. The next visit
opens that track's folder with the track chosen; PLAY carries on from
where it was (a position under 3 s, or within 3 s of the end, is the
start). STOP keeps the track and forgets the place. With no track to carry
on with, the folder last shown comes back, as before. Leaving the app still
stops the music (ADR-010); nothing plays in the background.

## Visualisations

All seven draw **the decoded music**: never the microphone, never a
made-up signal. `pos-mp3 play --vis` feeds every block it is about to play
(before the volume, so the picture does not shrink with it) to a small
analyser (`tools/mp3/mp3_vis.c`) and prints a `vis` line about thirty times
a second: RMS, peak, 32 bands (Hann-windowed 1024-point FFT, 50 Hz - 16 kHz
evenly in pitch, tilted 3 dB an octave about 1 kHz), and 96 points of waveform starting at a
rising zero crossing. The frame is taken 80 ms behind the newest sample -
the device buffer - so it is of what is being heard.

The audio cannot be held up by a picture: the frame is sent with
`MSG_DONTWAIT` and dropped if the app has not kept up; in the app a frame
is not an event - the newest replaces the last (`mp3_session.c`), so the
event queue never sees one. The helper is a separate process from the shell
that draws.

In the shell, `mp3_viz.c` gives the frames inertia (the family's
constants: attack 38/s, fall 1.35/s, peak hold 0.45 s, needle 0.11 s, a
beat from the bass) and lets everything fall to rest when there is no
frame; the animation timer then stops redrawing. It runs at 25 frames a
second and slows itself to as little as 8 when the unit cannot keep up.

| Name | What it is |
| --- | --- |
| SPECTRUM | LED bars, green to amber to red, with peak-hold caps |
| SCOPE | the waveform on a graticule, with two older traces behind it |
| IRIS | a magic eye in a ring of LED spokes, the waveform bent round it, a VU and a PEAK dial beside it |
| METERS | two analogue dials (VU, PEAK) and an LED level strip |
| NEBULA | feedback field: the waveform as a ring, blown outwards |
| TUNNEL | feedback field: the spectrum on a rim, drawn into a turning tunnel |
| KALEIDO | feedback field: a turning waveform, swirled and mirrored four ways |

The three fields are the MilkDrop-like ones: an 8-bit picture fed back
into itself through a fixed warp, blurred and faded each frame, lit by the
waveform or the spectrum, coloured through a palette of the skin and drawn
scaled up (x2 in the panel, x3 fullscreen). One pass over 30-70 thousand
bytes a frame; no new dependency.

## Code

```
apps/mp3/
  mp3_app.c     objects, layout, events, the two timers
  mp3_draw.c    everything drawn (LVGL draw callbacks)
  mp3_viz.c     what the visualisations move by; the feedback field (no LVGL)
  mp3_view.c    every word and state on screen (no LVGL)
  mp3_ctl.c     queue, order (shuffle, repeat), resume, volume
  mp3_prefs.c   prefs and resume files
  mp3_player.c, mp3_session.c, mp3_library.c   as before (+ the vis frame)
tools/mp3/
  mp3_vis.c     the analyser, in the helper
ui/pocketui/pos_styles.c   the skins: pos_amp_ink() (DS §62)
```

## Tests (host)

- `make mp3-test`: decoder 59, library 64, session 55 (with the `vis`
  parser), controller 82 (with resume), and `tests/mp3_lint.sh` (with: the
  analyser is fed in the helper before the volume, nothing opens a capture
  stream, frames are sent without waiting).
- `tests/mp3_app_test.c` (86 checks), the real app under a real pointer
  with the real helper over the file-backed sound card, both orientations:
  targets (64 px, safe area, no overlap), play, pause, the picture moving
  with the music and at rest when paused, the clock toggle, NEXT/PREV,
  STOP, the volume slider, repeat and shuffle, the end of a folder, seek by
  tap and drag, resume across a close, VIS, fullscreen and its bar, Back,
  skins, what is remembered, rotation, no helper left behind, and sixty
  opens and closes that leak nothing.
- Pictures: `MP3_SHOTS=<dir> MP3_HELPER=tests/pos-mp3-testhooks
  mp3_app_test` plays a synthesised song (kick, bass, chord, hi-hat - real
  audio through the real helper) and saves every visualisation, fullscreen
  and skin in both orientations.

## Not checked: needs a unit

1. **Frame rate and touch latency** of each visualisation on the K230,
   above all the three fields fullscreen (a scaled image the size of the
   screen every frame). The pacing adapts, but its floor has not been seen.
2. **CPU of `pos-mp3` with `--vis`** (one 1024-point FFT thirty times a
   second) against the 3.5 % measured without it, and that playback does
   not underrun while the shell is busy drawing.
3. **Lip-sync of the picture**: the 80 ms delay is the buffer's length on
   paper, not measured by ear and eye.
4. **AMOLED look**: the chassis gradient and hairlines, the glass, banding
   in the fields' palettes; Night and Outdoor.
5. **Fingers**: the volume slider's short travel, the clock target, holding
   PREV/NEXT to wind.
6. **Real MP3/FLAC/Ogg/Opus/AAC files** with tags (artist - title in the
   display) and hour-long files (the clock's `h:mm:ss` form); the tests
   decode WAV only.
7. Everything `docs/hardware/MP3_GATE.md` proved for v0.1 once more on this
   build (route recovery, Wave/Recorder taking the device).
