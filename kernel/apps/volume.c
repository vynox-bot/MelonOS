#include "volume.h"
#include "sound.h"
#include "window.h"
#include "fb.h"
#include "font.h"
#include "taskbar.h"

/* ── Window dimensions ───────────────────────────────────────────────────── */
#define VOL_WIN_W  260
#define VOL_WIN_H   88

/* Bar geometry (relative to content origin) */
#define BAR_PAD    10
#define BAR_Y_OFF  30
#define BAR_H      18

/* ── State ───────────────────────────────────────────────────────────────── */
static window_t *s_win = NULL;

/* ── Helpers ─────────────────────────────────────────────────────────────── */

/* uint8 (0–100) → decimal string, no libc */
static void vol_u8str(uint8_t v, char *out)
{
    int i = 0;
    if (v >= 100) {
        out[i++] = '1';
        v = (uint8_t)(v - 100);
        out[i++] = (char)('0' + v / 10);
        out[i++] = (char)('0' + v % 10);
    } else if (v >= 10) {
        out[i++] = (char)('0' + v / 10);
        out[i++] = (char)('0' + v % 10);
    } else {
        out[i++] = (char)('0' + v);
    }
    out[i] = '\0';
}

/* Concatenate src onto dst (both NUL-terminated). */
static void vol_strcat(char *dst, const char *src)
{
    while (*dst) dst++;
    while (*src) *dst++ = *src++;
    *dst = '\0';
}

/* ── Paint callback ──────────────────────────────────────────────────────── */
static void vol_paint(window_t *win, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    /* Background */
    fb_fill_rect(cx, cy, cw, ch, RGB(0x18, 0x18, 0x28));

    uint8_t vol = sound_get_volume();

    /* Heading: "Volume: 80" */
    char heading[16] = "Volume: ";
    char num[4];
    vol_u8str(vol, num);
    vol_strcat(heading, num);
    font_puts_at(cx + BAR_PAD, cy + 8, heading, RGB(0xFF, 0xFF, 0xFF));

    /* Percentage label, right-aligned */
    char pct[6];
    vol_u8str(vol, pct);
    vol_strcat(pct, "%");
    uint32_t pct_len = 0;
    for (const char *p = pct; *p; p++) pct_len++;
    font_puts_at(cx + cw - BAR_PAD - pct_len * FONT_W, cy + 8, pct,
                 RGB(0x88, 0xFF, 0xAA));

    /* Bar track */
    uint32_t bw = cw - (uint32_t)BAR_PAD * 2u;
    uint32_t by = cy + BAR_Y_OFF;
    fb_fill_rect(cx + BAR_PAD, by, bw, BAR_H, RGB(0x28, 0x28, 0x40));
    fb_draw_rect(cx + BAR_PAD, by, bw, BAR_H, RGB(0x50, 0x50, 0x70));

    /* Bar fill — bright green proportional to volume */
    uint32_t fill = bw * vol / 100u;
    if (fill > 0) {
        fb_fill_rect(cx + BAR_PAD, by, fill, BAR_H, RGB(0x22, 0xBB, 0x44));
        /* Top highlight */
        fb_hline(cx + BAR_PAD, by + 1, fill, RGB(0x55, 0xFF, 0x88));
    }

    /* Hint */
    font_puts_at(cx + BAR_PAD, cy + 56, "Click bar to set volume (1-100)",
                 RGB(0x44, 0x66, 0x55));
}

/* ── Click callback ──────────────────────────────────────────────────────── */
static void vol_click(window_t *win, uint32_t mx, uint32_t my, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    uint32_t bar_x = cx + BAR_PAD;
    uint32_t bar_y = cy + BAR_Y_OFF;
    uint32_t bw    = cw - (uint32_t)BAR_PAD * 2u;

    if (mx >= bar_x && mx < bar_x + bw &&
        my >= bar_y && my < bar_y + BAR_H)
    {
        uint32_t new_vol = (mx - bar_x) * 100u / bw;
        if (new_vol < 1)   new_vol = 1;
        if (new_vol > 100) new_vol = 100;
        sound_set_volume((uint8_t)new_vol);
        win_draw(win);
    }
}

/* ── Public API ──────────────────────────────────────────────────────────── */
static int vol_on_close(window_t *w, void *ud)
{
    (void)w; (void)ud;
    s_win = NULL;
    return 1;
}

void volume_open(void)
{
    if (s_win && s_win->active && s_win->paint == vol_paint) {
        win_focus(s_win);
        win_draw(s_win);
        return;
    }

    uint32_t W = fb_width();
    uint32_t H = fb_height();
    int32_t wx = (int32_t)(W - VOL_WIN_W - 16);
    int32_t wy = (int32_t)(H - (uint32_t)TASKBAR_H - (uint32_t)WIN_TITLEBAR_H
                             - VOL_WIN_H - 6);

    s_win = win_create(wx, wy, VOL_WIN_W, VOL_WIN_H, "Volume", vol_paint, NULL);
    if (s_win) {
        s_win->on_click = vol_click;
        s_win->on_close = vol_on_close;
    }
}
