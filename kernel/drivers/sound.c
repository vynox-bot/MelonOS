#include "sound.h"
#include "ac97.h"
#include "port.h"

/* ── PIT / speaker registers ─────────────────────────────────────────────── */
#define PIT_BASE_HZ    1193182UL   /* PIT oscillator frequency (Hz)          */
#define PIT_CHANNEL2   0x42        /* PIT channel 2 data port                */
#define PIT_CMD        0x43        /* PIT mode/command register              */
#define PC_SPEAKER     0x61        /* Port B: bit0=PIT gate, bit1=spk enable */

/*
 * Busy-wait calibration.
 * 100 000 volatile iterations ≈ 1 ms at typical QEMU TCG speed.
 * Increase if notes sound too brief; decrease if they drag.
 */
#define SOUND_LOOPS_PER_MS  100000UL

/* ── Volume state ────────────────────────────────────────────────────────── */
static uint8_t s_volume = 80;

/* ── Initialisation ─────────────────────────────────────────────────────── */
void sound_init(void)
{
    /* AC97 is initialized lazily on first use of the play command.
     * Calling ac97_init() here (during boot) disrupts hardware state
     * before the event loop is running and causes a crash. */
}

void sound_set_volume(uint8_t v)
{
    if (v < 1)   v = 1;
    if (v > 100) v = 100;
    s_volume = v;
    ac97_set_volume(v);   /* no-op if AC'97 absent */
}

uint8_t sound_get_volume(void) { return s_volume; }

/* ── Primitives ──────────────────────────────────────────────────────────── */

void sound_beep(uint32_t freq_hz)
{
    if (freq_hz == 0) {
        sound_stop();
        return;
    }

    /* Divisor for PIT channel 2 */
    uint32_t divisor = (uint32_t)(PIT_BASE_HZ / freq_hz);

    /* Command: channel 2, lobyte/hibyte, mode 3 (square wave), binary */
    outb(PIT_CMD, 0xB6);
    outb(PIT_CHANNEL2, (uint8_t)(divisor & 0xFFu));
    outb(PIT_CHANNEL2, (uint8_t)((divisor >> 8) & 0xFFu));

    /* Gate PIT channel 2 (bit 0) and enable speaker output (bit 1) */
    uint8_t tmp = inb(PC_SPEAKER);
    outb(PC_SPEAKER, tmp | 0x03u);
}

void sound_stop(void)
{
    uint8_t tmp = inb(PC_SPEAKER);
    outb(PC_SPEAKER, tmp & (uint8_t)~0x03u);
}

void sound_play_ms(uint32_t freq_hz, uint32_t ms)
{
    /*
     * Short tones (beeps, jingle) always use the PC speaker.
     * AC'97 PCM DMA is reserved for explicit ac97_play_pcm() calls.
     * Routing beeps through AC'97 blocks in a 1M-iteration poll loop
     * per note (several seconds at QEMU TCG speed) and can hang boot.
     */
    if (freq_hz == 0) {
        sound_stop();
        for (volatile uint64_t i = 0; i < (uint64_t)ms * SOUND_LOOPS_PER_MS; i++) {}
        return;
    }

    uint32_t on_ms  = ms * (uint32_t)s_volume / 100u;
    if (on_ms == 0) on_ms = 1;
    uint32_t off_ms = ms - on_ms;

    sound_beep(freq_hz);
    for (volatile uint64_t i = 0; i < (uint64_t)on_ms * SOUND_LOOPS_PER_MS; i++) {}

    if (off_ms > 0) {
        sound_stop();
        for (volatile uint64_t i = 0; i < (uint64_t)off_ms * SOUND_LOOPS_PER_MS; i++) {}
    }

    sound_stop();
}

/* ── Startup jingle — C major arpeggio, staccato ────────────────────────── */
void sound_startup_jingle(void)
{
    sound_play_ms(262,  60);   /* C4 */
    sound_play_ms(  0,  80);   /* rest */
    sound_play_ms(330,  60);   /* E4 */
    sound_play_ms(  0,  80);   /* rest */
    sound_play_ms(392,  60);   /* G4 */
    sound_play_ms(  0,  80);   /* rest */
    sound_play_ms(523, 120);   /* C5 */
    sound_play_ms(  0, 100);   /* rest */
    sound_stop();
}
