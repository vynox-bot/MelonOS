#include "fb.h"
#include "../core/port.h"
#include <stdint.h>

/* ── Bochs/QEMU VBE port interface ───────────────────────────────────────── */
#define VBE_PORT_IDX   0x01CE
#define VBE_PORT_DATA  0x01CF
#define VBE_IDX_ENABLE     4
#define VBE_IDX_XRES       1
#define VBE_IDX_YRES       2
#define VBE_IDX_BPP        3
#define VBE_IDX_VIRT_WIDTH 6   /* read back actual stride after enable */
#define VBE_ENABLE_LFB     0x41   /* enabled | linear-framebuffer */

/* ── Driver state ────────────────────────────────────────────────────────── */
static volatile uint8_t *s_fb    = (void *)0;
static uint32_t          s_w     = 0;
static uint32_t          s_h     = 0;
static uint32_t          s_pitch = 0;
static uint32_t          s_Bpp   = 0;   /* bytes per pixel */
static uint32_t          s_clip_x0 = 0;
static uint32_t          s_clip_y0 = 0;
static uint32_t          s_clip_x1 = 0;
static uint32_t          s_clip_y1 = 0;

/* ── State access ────────────────────────────────────────────────────────── */
uint32_t fb_width(void)  { return s_w; }
uint32_t fb_height(void) { return s_h; }
volatile uint8_t *fb_raw(void)   { return s_fb; }
uint32_t fb_pitch(void) { return s_pitch; }
uint32_t fb_bpp(void)   { return s_Bpp; }

void fb_set_clip_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t x1 = x + w;
    uint32_t y1 = y + h;

    if (x > s_w) x = s_w;
    if (y > s_h) y = s_h;
    if (x1 > s_w || x1 < x) x1 = s_w;
    if (y1 > s_h || y1 < y) y1 = s_h;

    s_clip_x0 = x;
    s_clip_y0 = y;
    s_clip_x1 = x1;
    s_clip_y1 = y1;
}

void fb_reset_clip(void)
{
    s_clip_x0 = 0;
    s_clip_y0 = 0;
    s_clip_x1 = s_w;
    s_clip_y1 = s_h;
}

/* ── Initialisation ──────────────────────────────────────────────────────── */
void fb_init(const boot_info_t *info)
{
    s_fb    = (volatile uint8_t *)(uintptr_t)info->fb_phys;
    s_w     = info->fb_width;
    s_h     = info->fb_height;
    s_pitch = info->fb_pitch;
    s_Bpp   = info->fb_bpp / 8;
    fb_reset_clip();
    fb_clear(0);    /* clear VRAM noise left by the VBE mode switch */
}

int fb_set_resolution(uint32_t w, uint32_t h)
{
    /* Verify Bochs VBE is present by checking the ID register */
    outw(VBE_PORT_IDX, 0);
    uint16_t id = inw(VBE_PORT_DATA);
    if ((id & 0xFF00) != 0xB000) return 0;   /* not Bochs VBE */

    /* Disable display while changing mode */
    outw(VBE_PORT_IDX, VBE_IDX_ENABLE);
    outw(VBE_PORT_DATA, 0);

    outw(VBE_PORT_IDX, VBE_IDX_XRES);
    outw(VBE_PORT_DATA, (uint16_t)w);

    outw(VBE_PORT_IDX, VBE_IDX_YRES);
    outw(VBE_PORT_DATA, (uint16_t)h);

    outw(VBE_PORT_IDX, VBE_IDX_BPP);
    outw(VBE_PORT_DATA, (uint16_t)(s_Bpp * 8));

    /* Re-enable with linear framebuffer */
    outw(VBE_PORT_IDX, VBE_IDX_ENABLE);
    outw(VBE_PORT_DATA, VBE_ENABLE_LFB);

    /* Read actual virtual width (= pitch in pixels) from hardware */
    outw(VBE_PORT_IDX, VBE_IDX_VIRT_WIDTH);
    uint16_t virt_w = inw(VBE_PORT_DATA);
    if (virt_w == 0) virt_w = (uint16_t)w;   /* fallback if unreadable */

    /* Update driver state */
    s_w     = w;
    s_h     = h;
    s_pitch = (uint32_t)virt_w * s_Bpp;
    fb_reset_clip();
    fb_clear(0);
    return 1;
}

/* ── Internal fast pixel write (no bounds check) ────────────────────────── */
static inline void _put(uint32_t x, uint32_t y, uint32_t rgb)
{
    volatile uint8_t *px = s_fb + y * s_pitch + x * s_Bpp;
    px[0] = (uint8_t)(rgb);          /* B */
    px[1] = (uint8_t)(rgb >> 8);     /* G */
    px[2] = (uint8_t)(rgb >> 16);    /* R */
    if (s_Bpp == 4)
        px[3] = 0xFF;
}

/* ── Public API ──────────────────────────────────────────────────────────── */

void fb_put_pixel(uint32_t x, uint32_t y, uint32_t rgb)
{
    if (x < s_w && y < s_h
        && x >= s_clip_x0 && x < s_clip_x1
        && y >= s_clip_y0 && y < s_clip_y1)
        _put(x, y, rgb);
}

uint32_t fb_get_pixel(uint32_t x, uint32_t y)
{
    if (x >= s_w || y >= s_h) return 0;
    const volatile uint8_t *px = s_fb + y * s_pitch + x * s_Bpp;
    return RGB(px[2], px[1], px[0]);
}

void fb_hline(uint32_t x, uint32_t y, uint32_t len, uint32_t rgb)
{
    if (y >= s_h || y < s_clip_y0 || y >= s_clip_y1) return;
    uint32_t end = x + len;
    if (end < x || end > s_w) end = s_w;
    if (x < s_clip_x0) x = s_clip_x0;
    if (end > s_clip_x1) end = s_clip_x1;
    if (x >= end) return;
    if (s_Bpp == 4) {
        /* Fast path: single 32-bit store per pixel (B|G<<8|R<<16|FF<<24) */
        uint32_t packed = (rgb & 0xFFFFFFu) | 0xFF000000u;
        volatile uint32_t *p = (volatile uint32_t *)(s_fb + y * s_pitch + x * 4u);
        for (uint32_t i = end - x; i; i--)
            *p++ = packed;
    } else {
        for (uint32_t i = x; i < end; i++)
            _put(i, y, rgb);
    }
}

void fb_vline(uint32_t x, uint32_t y, uint32_t len, uint32_t rgb)
{
    if (x >= s_w || x < s_clip_x0 || x >= s_clip_x1) return;
    uint32_t end = y + len;
    if (end < y || end > s_h) end = s_h;
    if (y < s_clip_y0) y = s_clip_y0;
    if (end > s_clip_y1) end = s_clip_y1;
    if (y >= end) return;
    for (uint32_t j = y; j < end; j++)
        _put(x, j, rgb);
}

void fb_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb)
{
    uint32_t x1 = x + w; if (x1 < x || x1 > s_w) x1 = s_w;
    uint32_t y1 = y + h; if (y1 < y || y1 > s_h) y1 = s_h;
    if (x >= s_w || y >= s_h) return;
    if (x < s_clip_x0) x = s_clip_x0;
    if (y < s_clip_y0) y = s_clip_y0;
    if (x1 > s_clip_x1) x1 = s_clip_x1;
    if (y1 > s_clip_y1) y1 = s_clip_y1;
    if (x >= x1 || y >= y1) return;

    uint32_t run = x1 - x;
    if (s_Bpp == 4) {
        /* Fast path: write one uint32_t per pixel, row by row (sequential). */
        uint32_t packed = (rgb & 0xFFFFFFu) | 0xFF000000u;
        for (uint32_t row = y; row < y1; row++) {
            volatile uint32_t *p = (volatile uint32_t *)(s_fb + row * s_pitch + x * 4u);
            for (uint32_t i = run; i; i--)
                *p++ = packed;
        }
    } else {
        for (uint32_t row = y; row < y1; row++)
            for (uint32_t col = x; col < x1; col++)
                _put(col, row, rgb);
    }
}

void fb_draw_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb)
{
    if (w == 0 || h == 0) return;
    fb_hline(x,         y,         w, rgb);   /* top    */
    fb_hline(x,         y + h - 1, w, rgb);   /* bottom */
    fb_vline(x,         y,         h, rgb);   /* left   */
    fb_vline(x + w - 1, y,         h, rgb);   /* right  */
}

void fb_clear(uint32_t rgb)
{
    fb_fill_rect(0, 0, s_w, s_h, rgb);
}
