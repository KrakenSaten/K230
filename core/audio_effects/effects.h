/* Original short effects, four bounded voices, 48 kHz mono S16.
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef AUDIO_EFFECTS_H
#define AUDIO_EFFECTS_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#define AUDIO_EFFECT_KINDS 43
#define AUDIO_EFFECT_ROTOR_GUN 10
#define AUDIO_EFFECT_ROTOR_LAUNCH 11
#define AUDIO_EFFECT_ROTOR_BOOM 12
#define AUDIO_EFFECT_ROTOR_SALVAGE 13
#define AUDIO_EFFECT_ROTOR_SHIELD 14
#define AUDIO_EFFECT_ROTOR_MOTOR 15
#define AUDIO_EFFECT_ROTOR_MUSIC 16
/* Fleet (docs/apps/POCKETFLEET.md, Sound): stable wire IDs, appended. */
#define AUDIO_EFFECT_FLEET_KEY 17
#define AUDIO_EFFECT_FLEET_INVITE 18
#define AUDIO_EFFECT_FLEET_TURN 19
#define AUDIO_EFFECT_FLEET_AIM 20
#define AUDIO_EFFECT_FLEET_GUN 21
#define AUDIO_EFFECT_FLEET_SPLASH 22
#define AUDIO_EFFECT_FLEET_HIT 23
#define AUDIO_EFFECT_FLEET_SUNK 24
#define AUDIO_EFFECT_FLEET_WON 25
#define AUDIO_EFFECT_FLEET_LOST 26
#define AUDIO_EFFECT_FLEET_COUNT 10
/* Radar (docs/apps/POCKETRADAR.md, Sound): stable wire IDs, appended. */
#define AUDIO_EFFECT_RADAR_START 27
#define AUDIO_EFFECT_RADAR_SELECT 28
#define AUDIO_EFFECT_RADAR_LOCK 29
#define AUDIO_EFFECT_RADAR_HIT 30
#define AUDIO_EFFECT_RADAR_FOUL 31
#define AUDIO_EFFECT_RADAR_LOST 32
#define AUDIO_EFFECT_RADAR_LEVEL 33
#define AUDIO_EFFECT_RADAR_CRITICAL 34
#define AUDIO_EFFECT_RADAR_RECORD 35
#define AUDIO_EFFECT_RADAR_OVER 36
#define AUDIO_EFFECT_RADAR_COUNT 10
/* Clock's alerts (docs/apps/POCKETCLOCK.md, Sound): stable wire IDs,
 * appended. Single notes; an alarm's sound is a pattern of them, repeated by
 * the alert's owner until it is acknowledged (apps/clock/clock_chime.h). */
#define AUDIO_EFFECT_ALERT_CHIME_LOW 37
#define AUDIO_EFFECT_ALERT_CHIME_HIGH 38
#define AUDIO_EFFECT_ALERT_BEEP 39
#define AUDIO_EFFECT_ALERT_PULSE 40
#define AUDIO_EFFECT_ALERT_WOOD_LOW 41
#define AUDIO_EFFECT_ALERT_WOOD_HIGH 42
#define AUDIO_EFFECT_ALERT_COUNT 6
#define AUDIO_EFFECT_FRAMES 19200
struct audio_effects { int16_t bank[AUDIO_EFFECT_KINDS][AUDIO_EFFECT_FRAMES]; unsigned length[AUDIO_EFFECT_KINDS]; struct {unsigned kind,at;bool active;} voice[4];unsigned dropped,played; };
void audio_effects_init(struct audio_effects *m);
void audio_effects_play(struct audio_effects *m,unsigned kind);
void audio_effects_mix(struct audio_effects *m,int16_t *out,size_t frames);
#endif
