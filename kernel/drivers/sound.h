#pragma once
#include <stdint.h>

/*
 * sound.h — PC speaker driver
 *
 * Uses PIT channel 2 to generate square waves through the PC speaker.
 * Works in QEMU when launched with an audio device:
 *   -audiodev dsound,id=snd0 -machine pcspk-audiodev=snd0  (Windows)
 *   -audiodev pa,id=snd0 -machine pcspk-audiodev=snd0      (Linux)
 *
 * Note frequencies (Hz):
 *   C4=262  D4=294  E4=330  F4=349  G4=392  A4=440  B4=494  C5=523
 *   D5=587  E5=659  F5=698  G5=784  A5=880  B5=988  C6=1047
 */

/* Detect and initialise the AC'97 audio controller (if present).
 * Must be called once, before any other sound_* function.         */
void sound_init(void);

/* Start a continuous square-wave tone at freq_hz. 0 = stop. */
void sound_beep(uint32_t freq_hz);

/* Immediately stop any playing tone. */
void sound_stop(void);

/*
 * Play freq_hz for ms milliseconds (busy-wait), then stop.
 * Volume is applied as note-duration scaling: at V% volume the speaker
 * is on for the first V% of ms, then silent for the remainder.
 * Only 2 outb calls total — no tight I/O loop.
 * Pass freq_hz=0 for a silent pause of the given duration.
 */
void sound_play_ms(uint32_t freq_hz, uint32_t ms);

/*
 * Volume control — 1 (quietest) to 100 (loudest, default 80).
 * Implemented as PWM duty cycle: the speaker is toggled on/off at
 * ~100 kHz; QEMU's audio backend averages the pulses into amplitude.
 */
void    sound_set_volume(uint8_t vol);
uint8_t sound_get_volume(void);

/* Play the MelonOS startup jingle (C major arpeggio). */
void sound_startup_jingle(void);
