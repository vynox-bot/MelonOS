#include "notify.h"
#include "fb.h"
#include "font.h"
#include "timer.h"
#include "window.h"   /* for scene_repaint() */
#include "taskbar.h"  /* for TASKBAR_H */

/* ── Layout ──────────────────────────────────────────────────────────────── */
#define NOTIFY_MAX       5      /* max simultaneous notifications            */
#define NOTIFY_W       260u     /* popup width in pixels                     */
#define NOTIFY_H        42u     /* popup height                              */
#define NOTIFY_PAD       8u     /* inner padding                             */
#define NOTIFY_GAP       4u     /* vertical gap between stacked popups       */
#define NOTIFY_MARGIN   10u     /* gap from screen right & above taskbar     */
#define NOTIFY_LIFE    400u     /* lifetime in ticks (4 s at 100 Hz)         */

/* ── Colours ─────────────────────────────────────────────────────────────── */
#define NOTIFY_BG      RGB(0x14, 0x14, 0x24)
#define NOTIFY_BORDER  RGB(0x44, 0x44, 0x66)
#define NOTIFY_FG      RGB(0xE0, 0xE0, 0xFF)
#define NOTIFY_FG_DIM  RGB(0x88, 0x88, 0xAA)

static const uint32_t s_dot_col[4] = {
    RGB(0x44, 0x88, 0xFF),   /* INFO  — blue   */
    RGB(0x22, 0xDD, 0x44),   /* OK    — green  */
    RGB(0xFF, 0xDD, 0x22),   /* WARN  — yellow */
    RGB(0xFF, 0x44, 0x33),   /* ERR   — red    */
};

/* ── Notification slot ───────────────────────────────────────────────────── */
typedef struct {
    int      active;
    int      type;
    uint32_t ticks_left;
    char     title[40];
    char     body[60];
} notif_t;

static notif_t s_queue[NOTIFY_MAX];

/* ── Helpers ─────────────────────────────────────────────────────────────── */
static void nf_copy(char *dst, const char *src, int max)
{
    if (!src) { dst[0] = '\0'; return; }
    int i = 0;
    while (i < max - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

/* ── Public API ──────────────────────────────────────────────────────────── */

void notify_push(int type, const char *title, const char *body)
{
    /* Find a free slot; if none, evict the one with the least time left */
    int slot = -1;
    uint32_t min_left = (uint32_t)-1u;
    int min_idx = 0;

    for (int i = 0; i < NOTIFY_MAX; i++) {
        if (!s_queue[i].active) { slot = i; break; }
        if (s_queue[i].ticks_left < min_left) {
            min_left = s_queue[i].ticks_left;
            min_idx  = i;
        }
    }
    if (slot < 0) slot = min_idx;

    s_queue[slot].active     = 1;
    s_queue[slot].type       = (type >= 0 && type <= 3) ? type : NOTIFY_INFO;
    s_queue[slot].ticks_left = NOTIFY_LIFE;
    nf_copy(s_queue[slot].title, title, (int)sizeof(s_queue[slot].title));
    nf_copy(s_queue[slot].body,  body,  (int)sizeof(s_queue[slot].body));

    /* Draw immediately so the user sees it without waiting for the next repaint */
    notify_draw();
}

void notify_tick(uint32_t elapsed_ticks)
{
    int any_expired = 0;
    for (int i = 0; i < NOTIFY_MAX; i++) {
        if (!s_queue[i].active) continue;
        if (elapsed_ticks >= s_queue[i].ticks_left) {
            s_queue[i].active = 0;
            any_expired = 1;
        } else {
            s_queue[i].ticks_left -= elapsed_ticks;
        }
    }
    if (any_expired)
        scene_repaint();
}

void notify_draw(void)
{
    uint32_t sw = fb_width();
    uint32_t sh = fb_height();

    /* Stack popups bottom-up, starting just above the taskbar */
    uint32_t nx = sw - NOTIFY_W - NOTIFY_MARGIN;
    uint32_t ny = sh - (uint32_t)TASKBAR_H - NOTIFY_MARGIN - NOTIFY_H;

    int drawn = 0;
    for (int i = NOTIFY_MAX - 1; i >= 0; i--) {
        if (!s_queue[i].active) continue;
        if (drawn >= NOTIFY_MAX) break;

        /* Box */
        fb_fill_rect(nx, ny, NOTIFY_W, NOTIFY_H, NOTIFY_BG);
        fb_draw_rect(nx, ny, NOTIFY_W, NOTIFY_H, NOTIFY_BORDER);

        /* Coloured left stripe */
        fb_fill_rect(nx, ny, 4u, NOTIFY_H, s_dot_col[s_queue[i].type]);

        /* Dot icon */
        fb_fill_rect(nx + NOTIFY_PAD + 4u, ny + NOTIFY_H / 2u - 4u,
                     8u, 8u, s_dot_col[s_queue[i].type]);

        /* Title text */
        font_puts_at(nx + NOTIFY_PAD + 16u, ny + 6u,
                     s_queue[i].title, NOTIFY_FG);

        /* Body text (if any) */
        if (s_queue[i].body[0])
            font_puts_at(nx + NOTIFY_PAD + 16u, ny + 22u,
                         s_queue[i].body, NOTIFY_FG_DIM);

        /* Thin progress bar at the bottom showing remaining time */
        uint32_t bar_w = NOTIFY_W - 2u;
        uint32_t remaining = (uint32_t)((uint64_t)s_queue[i].ticks_left
                             * (uint64_t)bar_w / (uint64_t)NOTIFY_LIFE);
        if (remaining > bar_w) remaining = bar_w;
        fb_fill_rect(nx + 1u, ny + NOTIFY_H - 3u, bar_w,         2u,
                     RGB(0x22, 0x22, 0x38));
        if (remaining > 0)
            fb_fill_rect(nx + 1u, ny + NOTIFY_H - 3u, remaining, 2u,
                         s_dot_col[s_queue[i].type]);

        drawn++;
        ny -= NOTIFY_H + NOTIFY_GAP;
    }
}
