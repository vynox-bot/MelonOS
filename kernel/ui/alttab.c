#include "alttab.h"
#include "window.h"
#include "fb.h"
#include "font.h"
#include "cursor.h"
#include "taskbar.h"
#include "keyboard.h"

/* ── Constants ────────────────────────────────────────────────────────────── */
#define AT_PANEL_W    380u
#define AT_ENTRY_H     22u   /* height of each window row                    */
#define AT_HEADER_H    26u   /* title bar area at the top of the panel       */
#define AT_FOOTER_H    20u   /* hint bar at the bottom                       */
#define AT_PAD_X       12u   /* horizontal inner padding                     */
#define AT_MAX         WIN_MAX_WINDOWS

/* ── Colours ──────────────────────────────────────────────────────────────── */
#define AT_BG         RGB(0x16, 0x16, 0x28)
#define AT_BORDER     RGB(0x55, 0x77, 0xCC)
#define AT_HDR_FG     RGB(0x80, 0xC0, 0xFF)
#define AT_ENTRY_SEL  RGB(0x2A, 0x4A, 0x9A)   /* selected entry highlight    */
#define AT_SEL_BORDER RGB(0x55, 0x99, 0xFF)
#define AT_FG         RGB(0xE0, 0xE0, 0xFF)
#define AT_FG_DIM     RGB(0x88, 0x88, 0xAA)
#define AT_DOT_SEL    RGB(0x44, 0xCC, 0xFF)
#define AT_DOT_NORM   RGB(0x44, 0x55, 0x88)

/* ── State ────────────────────────────────────────────────────────────────── */
static int       s_active = 0;
static window_t *s_wins[AT_MAX];
static int       s_nwins  = 0;
static int       s_sel    = 0;

/* ── Window collection ────────────────────────────────────────────────────── */
typedef struct { window_t **arr; int n; } at_collect_t;

static void at_collect_cb(window_t *w, void *ud)
{
    at_collect_t *c = (at_collect_t *)ud;
    if (c->n < AT_MAX)
        c->arr[c->n++] = w;
}

/* ── String helpers (freestanding — no libc) ──────────────────────────────── */
static uint32_t at_slen(const char *s)
{
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

/* ── Overlay draw ─────────────────────────────────────────────────────────── */
static void at_draw(void)
{
    if (!s_active || s_nwins == 0) return;

    uint32_t sw = fb_width();
    uint32_t sh = fb_height();

    uint32_t panel_h = AT_HEADER_H
                     + (uint32_t)s_nwins * AT_ENTRY_H
                     + AT_FOOTER_H;

    /* Centre the panel */
    uint32_t px = (sw > AT_PANEL_W) ? (sw - AT_PANEL_W) / 2u : 0u;
    uint32_t py = (sh > panel_h + (uint32_t)TASKBAR_H)
                ? (sh - (uint32_t)TASKBAR_H - panel_h) / 2u
                : 8u;

    /* Panel background + border */
    fb_fill_rect(px, py, AT_PANEL_W, panel_h, AT_BG);
    fb_draw_rect(px, py, AT_PANEL_W, panel_h, AT_BORDER);
    /* Subtle inner top highlight */
    fb_hline(px + 1u, py + 1u, AT_PANEL_W - 2u, RGB(0x44, 0x66, 0xCC));

    /* Header */
    uint32_t hdr_txt_y = py + (AT_HEADER_H > (uint32_t)FONT_H
                                ? (AT_HEADER_H - (uint32_t)FONT_H) / 2u : 0u);
    font_puts_at(px + AT_PAD_X, hdr_txt_y, "Switch Window", AT_HDR_FG);
    /* Separator under header */
    fb_hline(px + 1u, py + AT_HEADER_H - 1u, AT_PANEL_W - 2u,
             RGB(0x33, 0x44, 0x77));

    /* Entries */
    uint32_t ey = py + AT_HEADER_H;
    for (int i = 0; i < s_nwins; i++) {
        int is_sel = (i == s_sel);

        if (is_sel) {
            fb_fill_rect(px + 1u, ey, AT_PANEL_W - 2u, AT_ENTRY_H, AT_ENTRY_SEL);
            fb_hline(px + 1u, ey,                 AT_PANEL_W - 2u, AT_SEL_BORDER);
            fb_hline(px + 1u, ey + AT_ENTRY_H - 1u, AT_PANEL_W - 2u, AT_SEL_BORDER);
        }

        /* Indicator dot */
        uint32_t dot_x = px + AT_PAD_X;
        uint32_t dot_y = ey + AT_ENTRY_H / 2u - 3u;
        fb_fill_rect(dot_x, dot_y, 6u, 6u,
                     is_sel ? AT_DOT_SEL : AT_DOT_NORM);

        /* Title (truncate to fit) */
        const char *title = s_wins[i] ? s_wins[i]->title : "?";
        char buf[40];
        uint32_t max_chars = (AT_PANEL_W - AT_PAD_X * 2u - 12u) / (uint32_t)FONT_W;
        if (max_chars > 38u) max_chars = 38u;
        uint32_t tlen = at_slen(title);
        uint32_t copy = tlen < max_chars ? tlen : max_chars;
        uint32_t bi = 0;
        while (bi < copy) { buf[bi] = title[bi]; bi++; }
        if (tlen > max_chars && bi > 0) buf[bi - 1] = '\xB7';  /* ellipsis */
        buf[bi] = '\0';

        uint32_t txt_y = ey + (AT_ENTRY_H > (uint32_t)FONT_H
                               ? (AT_ENTRY_H - (uint32_t)FONT_H) / 2u : 0u);
        font_puts_at(dot_x + 10u, txt_y, buf,
                     is_sel ? AT_FG : AT_FG_DIM);

        ey += AT_ENTRY_H;
    }

    /* Footer hint */
    uint32_t footer_y = ey + (AT_FOOTER_H > (uint32_t)FONT_H
                              ? (AT_FOOTER_H - (uint32_t)FONT_H) / 2u : 0u);
    font_puts_at(px + AT_PAD_X, footer_y,
                 "Tab = cycle   release Ctrl = confirm",
                 AT_FG_DIM);
}

/* ── Public API ───────────────────────────────────────────────────────────── */

void alttab_trigger(void)
{
    /* (Re-)collect the window list every trigger so newly opened/closed
     * windows are reflected immediately. */
    at_collect_t ud;
    ud.arr = s_wins;
    ud.n   = 0;
    wm_iter_windows(at_collect_cb, &ud);
    s_nwins = ud.n;

    if (s_nwins < 2) {
        /* Nothing to switch to — do nothing. */
        s_active = 0;
        return;
    }

    if (!s_active) {
        /* First trigger this Alt press: start at the second window
         * (index 1), which is the most recently opened non-focused one). */
        s_active = 1;
        s_sel    = 1;
    } else {
        /* Subsequent Tab presses: cycle forward. */
        s_sel = (s_sel + 1) % s_nwins;
    }

    cursor_erase();
    at_draw();
    cursor_draw();
}

void alttab_tick(void)
{
    if (!s_active) return;

    /* Detect Ctrl key release */
    if (keyboard_is_down(KBD_RAW_LEFTCTRL) ||
        keyboard_is_down(KBD_RAW_RIGHTCTRL))
        return;   /* still held — keep overlay visible */

    /* Alt was released — commit the selected window */
    if (s_sel >= 0 && s_sel < s_nwins && s_wins[s_sel]) {
        win_focus(s_wins[s_sel]);
    }

    s_active = 0;
    s_nwins  = 0;

    /* Repaint the full scene to erase the overlay */
    cursor_erase();
    scene_repaint();
    taskbar_draw();
    cursor_draw();
}

int alttab_active(void)
{
    return s_active;
}
