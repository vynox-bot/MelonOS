#pragma once
#include <stdint.h>

/*
 * ac97.h — Intel ICH AC'97 audio driver
 *
 * Scans PCI bus 0 for an Intel 82801AA AC'97 controller (vendor 0x8086,
 * device 0x2415), which is what QEMU emulates with -device AC97.
 *
 * QEMU launch flags required:
 *   -audiodev dsound,id=snd0 -device AC97,audiodev=snd0   (Windows)
 *   -audiodev pa,id=snd0     -device AC97,audiodev=snd0   (Linux)
 *
 * Volume is written directly to the AC'97 codec mixer registers — this is
 * real hardware attenuation, not a software approximation.
 *
 * Playback is blocking (busy-polls the DMA status register).
 */

/* Initialize AC'97 controller.  Scans PCI, resets codec, sets max volume.
 * Returns 1 if device found and ready, 0 if absent. */
int  ac97_init(void);

/* Returns 1 if ac97_init() succeeded. */
int  ac97_available(void);

/* Set output volume, 0 (mute) to 100 (maximum, default). */
void ac97_set_volume(uint8_t vol_pct);

/* Play a square wave at freq_hz for ms milliseconds, then return.
 * Pass freq_hz = 0 for a silent pause.
 * Handles arbitrarily long durations internally by chunking. */
void ac97_play_tone_ms(uint32_t freq_hz, uint32_t ms);

/* Play a raw PCM buffer (stereo interleaved, 16-bit signed, 48 kHz).
 * n_samples = total number of int16_t samples (frames * 2).
 * Streams through the hardware in AC97_BUF_FRAMES-sized chunks. */
void ac97_play_pcm(const int16_t *samples, uint32_t n_samples);
