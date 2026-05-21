#include "ac97.h"
#include "../core/port.h"
#include <stdint.h>

/* ── PCI config space helpers ──────────────────────────────────────────── */
#define PCI_ADDR_PORT  0xCF8u
#define PCI_DATA_PORT  0xCFCu

static uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off)
{
    outl(PCI_ADDR_PORT,
         (1u << 31) | ((uint32_t)bus << 16) |
         ((uint32_t)dev << 11) | ((uint32_t)func << 8) | (off & 0xFCu));
    return inl(PCI_DATA_PORT);
}

static void pci_write32(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off,
                        uint32_t val)
{
    outl(PCI_ADDR_PORT,
         (1u << 31) | ((uint32_t)bus << 16) |
         ((uint32_t)dev << 11) | ((uint32_t)func << 8) | (off & 0xFCu));
    outl(PCI_DATA_PORT, val);
}

/* ── AC'97 register offsets ────────────────────────────────────────────── */

/* Intel 82801AA (ICH) — PCI IDs */
#define AC97_VENDOR  0x8086u
#define AC97_DEVICE  0x2415u

/* NAM (Native Audio Mixer) — I/O space mapped via BAR0 */
#define NAM_RESET       0x00u   /* codec reset (write any value) */
#define NAM_MASTER_VOL  0x02u   /* master output volume          */
#define NAM_PCM_VOL     0x18u   /* PCM output volume             */
#define NAM_RATE_FRONT  0x2Cu   /* front DAC sample rate         */

/* NABM (Native Audio Bus Master) — I/O space mapped via BAR1.
 * PCM Output (PO) channel lives at NABM_BASE + 0x10.              */
#define PO_BASE   0x10u
#define NABM_BDBAR  (PO_BASE + 0x00u)  /* 32-bit: BD List Base Address     */
#define NABM_CIV    (PO_BASE + 0x04u)  /*  8-bit: Current Index Value (RO) */
#define NABM_LVI    (PO_BASE + 0x05u)  /*  8-bit: Last Valid Index         */
#define NABM_SR     (PO_BASE + 0x06u)  /* 16-bit: Status                   */
#define NABM_PICB   (PO_BASE + 0x08u)  /* 16-bit: Position in Cur Buffer   */
#define NABM_CR     (PO_BASE + 0x0Bu)  /*  8-bit: Control                  */

/* Control register bits */
#define CR_RPBM  (1u << 0)   /* Run/Pause Bus Master  */
#define CR_RR    (1u << 1)   /* Reset Registers       */

/* Status register bits */
#define SR_DCH   (1u << 0)   /* DMA Controller Halted */
#define SR_LVBCI (1u << 2)   /* Last Valid Buffer CI  */
#define SR_BCIS  (1u << 3)   /* Buffer Completion IS  */
#define SR_FIFOE (1u << 4)   /* FIFO Error            */
#define SR_CLEAR (SR_LVBCI | SR_BCIS | SR_FIFOE)

/* Buffer Descriptor entry flags */
#define BD_IOC   (1u << 15)  /* Interrupt On Completion */
#define BD_BUP   (1u << 14)  /* Buffer Underrun Policy  */

/* ── Constants ─────────────────────────────────────────────────────────── */
#define AC97_RATE       48000u
#define BD_MAX          32u

/*
 * Static PCM buffer — 250 ms of stereo 16-bit audio at 48 kHz.
 * 48000 * 0.25 * 2 channels * 2 bytes = 48000 bytes ≈ 47 KiB in BSS.
 */
#define AC97_MAX_BUF_MS  250u
#define AC97_BUF_FRAMES  (AC97_RATE * AC97_MAX_BUF_MS / 1000u)   /* 12000 */

/* ── Driver state ───────────────────────────────────────────────────────── */
static int      s_present   = 0;
static uint16_t s_nam_base  = 0;
static uint16_t s_nabm_base = 0;

/* Buffer Descriptor List — 8-byte entries, 8-byte aligned */
typedef struct {
    uint32_t addr;     /* physical address of audio data            */
    uint16_t samples;  /* number of 16-bit samples in this entry    */
    uint16_t flags;    /* BD_IOC | BD_BUP                           */
} __attribute__((packed, aligned(8))) ac97_bd_t;

static ac97_bd_t s_bdl[BD_MAX] __attribute__((aligned(8)));

/* PCM sample buffer — stereo interleaved, reused for every tone */
static int16_t s_pcm_buf[AC97_BUF_FRAMES * 2u];

/* ── Small delay (busy-wait) ────────────────────────────────────────────── */
static void delay_us(uint32_t us)
{
    for (volatile uint64_t i = 0; i < (uint64_t)us * 100u; i++) {}
}

/* ── Initialisation ─────────────────────────────────────────────────────── */
int ac97_init(void)
{
    s_present = 0;

    /* Scan PCI bus 0, all 32 devices × 8 functions.
     * QEMU standalone -device AC97 lands at function 0 of an auto-assigned
     * slot, but the PIIX3 integrated codec lives at device 1, function 5. */
    for (uint8_t d = 0; d < 32u && !s_present; d++) {
        for (uint8_t f = 0; f < 8u; f++) {
            uint32_t id = pci_read32(0, d, f, 0x00u);
            if (id == 0xFFFFFFFFu)          continue;   /* no device */
            if ((id & 0xFFFFu) != AC97_VENDOR) continue;
            if ((id >> 16)     != AC97_DEVICE) continue;

            /* Enable I/O space (bit 0) and bus-mastering (bit 2) */
            uint32_t cmd = pci_read32(0, d, f, 0x04u);
            pci_write32(0, d, f, 0x04u, cmd | 0x05u);

            /* BAR0 = NAM (mixer), BAR1 = NABM (DMA engine) — strip I/O flag bit */
            s_nam_base  = (uint16_t)(pci_read32(0, d, f, 0x10u) & ~0x3u);
            s_nabm_base = (uint16_t)(pci_read32(0, d, f, 0x14u) & ~0x3u);
            s_present = 1;
            break;
        }
    }
    if (!s_present) return 0;

    /* Codec reset — write any value to NAM+0x00, then wait */
    outw(s_nam_base + NAM_RESET, 0xFFFFu);
    delay_us(20000u);   /* 20 ms */
    (void)inw(s_nam_base + NAM_RESET);

    /* Reset PCM Out DMA channel */
    outb(s_nabm_base + NABM_CR, CR_RR);
    delay_us(1000u);
    outb(s_nabm_base + NABM_CR, 0);
    outw(s_nabm_base + NABM_SR, SR_CLEAR);

    /* Set PCM output sample rate to 48000 Hz */
    outw(s_nam_base + NAM_RATE_FRONT, (uint16_t)AC97_RATE);
    delay_us(1000u);

    /* Master at hardware maximum; amplitude controlled via PCM Out Volume */
    outw(s_nam_base + NAM_MASTER_VOL, 0x0000u);
    outw(s_nam_base + NAM_PCM_VOL,    0x0000u);   /* will be set by ac97_set_volume() */

    return 1;
}

int ac97_available(void) { return s_present; }

/* ── Volume ─────────────────────────────────────────────────────────────── */
void ac97_set_volume(uint8_t pct)
{
    if (!s_present) return;
    /* Master volume stays at hardware max (0 dB) always.
     * We only touch PCM Out Volume for the full 6-bit range:
     *   0  = 0 dB (max)  →  100%
     *   63 = -94.5 dB    →  0% / mute
     * Each step is 1.5 dB, giving ~94.5 dB of usable range. */
    outw(s_nam_base + NAM_MASTER_VOL, 0x0000u);
    if (pct == 0) {
        outw(s_nam_base + NAM_PCM_VOL, 0x8080u);   /* mute bit */
        return;
    }
    if (pct > 100u) pct = 100u;
    uint8_t  atten = (uint8_t)((100u - (uint32_t)pct) * 63u / 99u);
    uint16_t reg   = ((uint16_t)atten << 8) | atten;
    outw(s_nam_base + NAM_PCM_VOL, reg);
}

/* ── PCM generation ─────────────────────────────────────────────────────── */
/*
 * Fill buf with a square wave at freq_hz (stereo interleaved, 48 kHz, 16-bit).
 * n_frames = number of stereo frames (buf must have room for n_frames * 2
 * int16_t values).  freq_hz = 0 → silence.
 */
static void gen_square(int16_t *buf, uint32_t n_frames, uint32_t freq_hz)
{
    if (freq_hz == 0u) {
        for (uint32_t i = 0; i < n_frames * 2u; i++)
            buf[i] = 0;
        return;
    }
    uint32_t period = AC97_RATE / freq_hz;
    if (period < 2u) period = 2u;
    const int16_t amp = 16000;
    for (uint32_t f = 0; f < n_frames; f++) {
        int16_t s = ((f % period) < (period / 2u)) ? amp : (int16_t)-amp;
        buf[f * 2u]     = s;   /* left  */
        buf[f * 2u + 1u] = s;  /* right */
    }
}

/* ── Blocking playback ──────────────────────────────────────────────────── */
static void play_blocking(int16_t *buf, uint32_t n_samples)
{
    if (!s_present || n_samples == 0u) return;
    if (n_samples > 0xFFFEu) n_samples = 0xFFFEu;

    /* Program one Buffer Descriptor entry */
    s_bdl[0].addr    = (uint32_t)(uintptr_t)buf;
    s_bdl[0].samples = (uint16_t)n_samples;
    s_bdl[0].flags   = BD_IOC | BD_BUP;

    /* Reset PCM Out channel */
    outb(s_nabm_base + NABM_CR, 0);
    outb(s_nabm_base + NABM_CR, CR_RR);
    delay_us(500u);
    outb(s_nabm_base + NABM_CR, 0);
    outw(s_nabm_base + NABM_SR, SR_CLEAR);

    /* Point DMA engine to our BD list; LVI = 0 (one entry, index 0) */
    outl(s_nabm_base + NABM_BDBAR, (uint32_t)(uintptr_t)s_bdl);
    outb(s_nabm_base + NABM_LVI,   0u);

    /* Start DMA */
    outb(s_nabm_base + NABM_CR, CR_RPBM);

    /*
     * Busy-poll until SR_DCH (DMA halted) — set when the last buffer
     * descriptor is consumed.  1 000 000 iterations is a safe ceiling
     * for any reasonable note length.
     */
    for (uint32_t i = 0; i < 1000000u; i++) {
        if (inw(s_nabm_base + NABM_SR) & SR_DCH)
            break;
    }

    /* Stop and clear interrupt flags */
    outb(s_nabm_base + NABM_CR, 0);
    outw(s_nabm_base + NABM_SR, SR_CLEAR);
}

/* ── Public API ─────────────────────────────────────────────────────────── */
void ac97_play_tone_ms(uint32_t freq_hz, uint32_t ms)
{
    if (!s_present || ms == 0u) return;

    while (ms > 0u) {
        uint32_t chunk    = (ms > AC97_MAX_BUF_MS) ? AC97_MAX_BUF_MS : ms;
        uint32_t n_frames = AC97_RATE * chunk / 1000u;
        if (n_frames == 0u) break;

        gen_square(s_pcm_buf, n_frames, freq_hz);
        play_blocking(s_pcm_buf, n_frames * 2u);
        ms -= chunk;
    }
}

void ac97_play_pcm(const int16_t *samples, uint32_t n_samples)
{
    if (!s_present || !samples || n_samples == 0u) return;

    while (n_samples > 0u) {
        uint32_t chunk = n_samples;
        if (chunk > AC97_BUF_FRAMES * 2u) chunk = AC97_BUF_FRAMES * 2u;

        /* Copy chunk into the static DMA-safe buffer */
        for (uint32_t i = 0; i < chunk; i++)
            s_pcm_buf[i] = samples[i];

        play_blocking(s_pcm_buf, chunk);
        samples   += chunk;
        n_samples -= chunk;
    }
}
