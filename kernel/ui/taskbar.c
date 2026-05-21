#include "taskbar.h"
#include "window.h"
#include "fb.h"
#include "font.h"
#include "rtc.h"
#include "../apps/timezone.h"
#include "../net/net.h"

/* Build "UTC", "UTC+2", "UTC-5", "UTC+5:30" etc. into buf (min 12 bytes). */
static void build_tz_label(char *buf)
{
    int off = timezone_offset_minutes();
    int i = 0;
    buf[i++] = 'U'; buf[i++] = 'T'; buf[i++] = 'C';
    if (off == 0) { buf[i] = '\0'; return; }
    if (off < 0) { buf[i++] = '-'; off = -off; }
    else         { buf[i++] = '+'; }
    int h = off / 60, m = off % 60;
    if (h >= 10) { buf[i++] = (char)('0' + h / 10); }
    buf[i++] = (char)('0' + h % 10);
    if (m) { buf[i++] = ':'; buf[i++] = (char)('0' + m / 10); buf[i++] = (char)('0' + m % 10); }
    buf[i] = '\0';
}

#define RUNNING_BTN_W  96u   /* max width per running-app button */
#define RUNNING_BTN_MIN 48u  /* minimum width when many windows  */
#define RUNNING_MAX     8u   /* same as WIN_MAX_WINDOWS          */

/* State filled during taskbar_draw, used by hit-testing */
static window_t *s_run_wins[RUNNING_MAX];
static uint32_t  s_run_x[RUNNING_MAX];
static uint32_t  s_run_w[RUNNING_MAX];
static uint32_t  s_run_count = 0;
static uint32_t  s_run_btn_y = 0;
static uint32_t  s_run_btn_h = 0;

typedef struct { uint32_t strip_x; uint32_t strip_w; } iter_state_t;

static void count_win_cb(window_t *w, void *ud)
{
    (void)w;
    uint32_t *n = (uint32_t *)ud;
    (*n)++;
}

/* Check if any active window title starts with `name` (for pin indicators). */
typedef struct { const char *name; int found; } find_win_ud_t;
static void find_win_cb(window_t *w, void *ud)
{
    find_win_ud_t *f = (find_win_ud_t *)ud;
    if (f->found) return;
    const char *t = w->title, *n = f->name;
    while (*n && *t == *n) { t++; n++; }
    if (*n == '\0') f->found = 1;  /* prefix match */
}

typedef struct {
    uint32_t  px;        /* current x cursor */
    uint32_t  btn_w;     /* width per button */
    uint32_t  btn_y;
    uint32_t  btn_h;
    uint32_t  idx;
    window_t *focused;
} draw_run_state_t;

static void draw_run_cb(window_t *w, void *ud)
{
    draw_run_state_t *st = (draw_run_state_t *)ud;
    if (st->idx >= RUNNING_MAX) return;

    int is_focused = (w == st->focused);

    uint32_t bg     = is_focused ? RGB(0x3A, 0x5A, 0x9A) : RGB(0x22, 0x22, 0x3A);
    uint32_t border = is_focused ? RGB(0x66, 0xAA, 0xFF) : RGB(0x44, 0x44, 0x66);

    /* Button background + border */
    fb_fill_rect(st->px, st->btn_y, st->btn_w, st->btn_h, bg);
    fb_draw_rect(st->px, st->btn_y, st->btn_w, st->btn_h, border);

    /* Active indicator dot at the bottom */
    uint32_t dot_col = is_focused ? RGB(0x44, 0xCC, 0xFF) : RGB(0x55, 0x77, 0xAA);
    fb_fill_rect(st->px + st->btn_w / 2 - 2, st->btn_y + st->btn_h - 4, 4, 3, dot_col);

    /* Truncated title */
    char lbl[16];
    int i = 0;
    int max_chars = (int)(st->btn_w / FONT_W) - 1;
    if (max_chars < 1) max_chars = 1;
    if (max_chars > 15) max_chars = 15;
    while (w->title[i] && i < max_chars) { lbl[i] = w->title[i]; i++; }
    lbl[i] = '\0';
    /* If truncated, add ellipsis */
    if (w->title[i] && i > 1) lbl[i - 1] = '\xB7'; /* middle dot */

    uint32_t tx = st->px + (st->btn_w > (uint32_t)(i * FONT_W)
                            ? (st->btn_w - (uint32_t)(i * FONT_W)) / 2 : 2);
    font_puts_at(tx, st->btn_y + 2, lbl, is_focused ? RGB(0xFF,0xFF,0xFF) : TASKBAR_FG);

    /* Record for hit-test */
    s_run_wins[st->idx] = w;
    s_run_x[st->idx]    = st->px;
    s_run_w[st->idx]    = st->btn_w;
    st->idx++;

    st->px += st->btn_w + 3u;
}

/* Draw the running-app strip; call from taskbar_draw after pinned buttons.
 * strip_x = start x of the strip, strip_end = end x (exclusive). */
static void draw_running_strip(uint32_t strip_x, uint32_t strip_end,
                               uint32_t btn_y, uint32_t btn_h)
{
    /* Count active windows */
    uint32_t n = 0;
    wm_iter_windows(count_win_cb, &n);
    s_run_count = 0;
    if (n == 0) return;

    uint32_t avail = strip_end > strip_x ? strip_end - strip_x : 0u;
    /* If there is not enough room for even one button, skip the strip entirely */
    if (avail < RUNNING_BTN_MIN) return;
    uint32_t bw = avail / n;
    if (bw > RUNNING_BTN_W)  bw = RUNNING_BTN_W;
    if (bw < RUNNING_BTN_MIN) bw = RUNNING_BTN_MIN;

    /* Separator line */
    if (strip_x + 2 < strip_end)
        fb_vline(strip_x, btn_y, btn_h, TASKBAR_BORDER);

    draw_run_state_t st;
    st.px      = strip_x + 4;
    st.btn_w   = bw;
    st.btn_y   = btn_y;
    st.btn_h   = btn_h;
    st.idx     = 0;
    st.focused = wm_focused_window();

    wm_iter_windows(draw_run_cb, &st);
    s_run_count  = st.idx;
    s_run_btn_y  = btn_y;
    s_run_btn_h  = btn_h;
}

/* ── Internal helpers ────────────────────────────────────────────────────── */

/* Draw a raised button-like rectangle at (x, y) with given w and label. */
static void draw_btn(uint32_t x, uint32_t y, uint32_t bw, uint32_t bh,
                     uint32_t bg, uint32_t border, const char *label, uint32_t fg)
{
    /* Fill */
    fb_fill_rect(x, y, bw, bh, bg);
    /* 1-px border */
    fb_draw_rect(x, y, bw, bh, border);
    /* Top highlight — gives a slight raised look */
    fb_hline(x + 1, y + 1, bw - 2, RGB(0xFF, 0xFF, 0xFF) /* alpha ~10% */ );
    /* Actually draw a subtle lighter top edge */
    uint32_t top_hi = RGB(
        (uint8_t)(((bg >> 16) & 0xFF) + 0x28),
        (uint8_t)(((bg >>  8) & 0xFF) + 0x28),
        (uint8_t)(((bg      ) & 0xFF) + 0x28)
    );
    fb_hline(x + 1, y + 1, bw - 2, top_hi);

    /* Centre text vertically and horizontally */
    uint32_t len = 0;
    for (const char *p = label; *p; p++) len++;
    uint32_t tx = x + (bw > len * FONT_W ? (bw - len * FONT_W) / 2 : 2);
    uint32_t ty = y + (bh > FONT_H       ? (bh - FONT_H)       / 2 : 0);
    font_puts_at(tx, ty, label, fg);
}

/* ── Public API ──────────────────────────────────────────────────────────── */

void taskbar_draw(void)
{
    uint32_t sw = fb_width();
    uint32_t sh = fb_height();
    uint32_t ty = sh - TASKBAR_H;   /* top y of taskbar */

    /* ── Background ─────────────────────────────────────────────────────── */
    fb_fill_rect(0, ty, sw, TASKBAR_H, TASKBAR_BG);

    /* ── Top separator line ──────────────────────────────────────────────── */
    fb_hline(0, ty, sw, TASKBAR_BORDER);
    /* Subtle 2nd highlight line just below */
    fb_hline(0, ty + 1, sw, RGB(0x22, 0x22, 0x38));

    /* ────────────────────────────────────────────────────────────────────── *
     *  LEFT: Start button                                                    *
     * ────────────────────────────────────────────────────────────────────── */
    uint32_t btn_h  = TASKBAR_H - 6;   /* 3 px margin top & bottom */
    uint32_t btn_y  = ty + 3;
    uint32_t start_w = TASKBAR_START_W;

    draw_btn(TASKBAR_PADDING, btn_y, start_w, btn_h,
             TASKBAR_START_BG, RGB(0x55, 0x88, 0xFF),
             "@ MelonOS", TASKBAR_FG);

    /* Thin right separator after start button */
    uint32_t sep1 = TASKBAR_PADDING + start_w + 4;
    fb_vline(sep1, ty + 4, TASKBAR_H - 8, TASKBAR_BORDER);

    /* ────────────────────────────────────────────────────────────────────── *
     *  CENTRE: Pinned app buttons                                            *
     * ────────────────────────────────────────────────────────────────────── */
    struct { const char *label; uint32_t fg; } pins[] = {
        { "Terminal", TASKBAR_FG      },
        { "Files",    TASKBAR_FG      },
        { "Settings", TASKBAR_FG_DIM  },
        { "Diag",     TASKBAR_FG_DIM  },
        { "Tasks",    TASKBAR_FG      },
    };
    uint32_t npins = 5;
    uint32_t pin_bw = TASKBAR_BTN_W;
    uint32_t px = sep1 + 6;

    for (uint32_t i = 0; i < npins; i++) {
        draw_btn(px, btn_y, pin_bw, btn_h,
                 TASKBAR_BTN_BG, RGB(0x44, 0x44, 0x66),
                 pins[i].label, pins[i].fg);
        px += pin_bw + 4;
    }

    /* Activity indicators on pinned buttons — coloured bar when app is running */
    {
        const char *pin_names[] = { "Terminal", "Files", "Settings", "Diag", "Task" };
        uint32_t ipx = sep1 + 6;
        for (uint32_t i = 0; i < npins; i++) {
            find_win_ud_t fw;
            fw.name  = pin_names[i];
            fw.found = 0;
            wm_iter_windows(find_win_cb, &fw);
            if (fw.found) {
                /* 14-px wide cyan bar at the bottom edge of the pin button */
                fb_fill_rect(ipx + pin_bw / 2 - 7, btn_y + btn_h - 3,
                             14, 3, RGB(0x33, 0xCC, 0xFF));
            }
            ipx += pin_bw + 4;
        }
    }

    /* ────────────────────────────────────────────────────────────────────── *
     *  CENTRE-RIGHT: Running-app strip                                       *
     * ────────────────────────────────────────────────────────────────────── */
    uint32_t sep2 = sw - 220;
    draw_running_strip(px, sep2 - 4, btn_y, btn_h);
    fb_vline(sep2, ty + 4, TASKBAR_H - 8, TASKBAR_BORDER);

    /* ────────────────────────────────────────────────────────────────────── *
     *  RIGHT: System tray — network + clock                                 *
     * ────────────────────────────────────────────────────────────────────── */
    /* Tray background */
    fb_fill_rect(sep2 + 1, ty + 1, sw - sep2 - 1, TASKBAR_H - 2,
                 RGB(0x16, 0x16, 0x28));

    /* ── Network indicator ────────────────────────────────────────────── */
    uint32_t net_sep = sep2;
    fb_vline(net_sep, ty + 4, TASKBAR_H - 8, TASKBAR_BORDER);
    {
        uint32_t dot_x = net_sep + 6;
        uint32_t dot_y = ty + 6;
        if (net_ip != 0u) {
            /* Green dot */
            fb_fill_rect(dot_x, dot_y, 8, 8, RGB(0x22, 0xDD, 0x44));
            /* IP string */
            static char ip_str[16];
            net_ip_str(net_ip, ip_str);
            font_puts_at(dot_x + 12u, ty + 4,  ip_str,           RGB(0x88, 0xFF, 0xAA));
            font_puts_at(dot_x + 12u, ty + 14, "Connected",       RGB(0x44, 0xAA, 0x55));
        } else {
            /* Red dot */
            fb_fill_rect(dot_x, dot_y, 8, 8, RGB(0xDD, 0x33, 0x22));
            font_puts_at(dot_x + 12u, ty + 4,  "No network",     RGB(0xFF, 0x66, 0x55));
            font_puts_at(dot_x + 12u, ty + 14, "Disconnected",   RGB(0x88, 0x33, 0x22));
        }
    }

    /* Separator between network and clock */
    uint32_t clk_sep = sw - 114;
    fb_vline(clk_sep, ty + 4, TASKBAR_H - 8, TASKBAR_BORDER);

    /* Clock */
    {
        int rh, rm, rs;
        rtc_read_time(&rh, &rm, &rs);
        static char clk[9];
        clk[0] = (char)('0' + rh / 10); clk[1] = (char)('0' + rh % 10);
        clk[2] = ':';
        clk[3] = (char)('0' + rm / 10); clk[4] = (char)('0' + rm % 10);
        clk[5] = ':';
        clk[6] = (char)('0' + rs / 10); clk[7] = (char)('0' + rs % 10);
        clk[8] = '\0';
        font_puts_at(clk_sep + 8, ty + 4,  clk,  TASKBAR_CLOCK_FG);
        static char tz_lbl[12];
        build_tz_label(tz_lbl);
        font_puts_at(clk_sep + 8, ty + 14, tz_lbl, TASKBAR_FG_DIM);
    }
}

/* ── Hit testing ─────────────────────────────────────────────────────────── */

int taskbar_hit_start(uint32_t x, uint32_t y)
{
    uint32_t btn_y = fb_height() - TASKBAR_H + 3;
    uint32_t btn_h = TASKBAR_H - 6;
    return x >= TASKBAR_PADDING
        && x <  TASKBAR_PADDING + TASKBAR_START_W
        && y >= btn_y
        && y <  btn_y + btn_h;
}

int taskbar_hit_terminal(uint32_t x, uint32_t y)
{
    /* Terminal is the first pinned button; compute its x range. */
    uint32_t sep1  = TASKBAR_PADDING + TASKBAR_START_W + 4;  /* separator x */
    uint32_t pin_x = sep1 + 6;                               /* first pin x */
    uint32_t btn_y = fb_height() - TASKBAR_H + 3;
    uint32_t btn_h = TASKBAR_H - 6;
    return x >= pin_x
        && x <  pin_x + TASKBAR_BTN_W
        && y >= btn_y
        && y <  btn_y + btn_h;
}

int taskbar_hit_files(uint32_t x, uint32_t y)
{
    /* Files is the second pinned button (index 1). */
    uint32_t sep1  = TASKBAR_PADDING + TASKBAR_START_W + 4;
    uint32_t pin_x = sep1 + 6 + (TASKBAR_BTN_W + 4u);
    uint32_t btn_y = fb_height() - TASKBAR_H + 3;
    uint32_t btn_h = TASKBAR_H - 6;
    return x >= pin_x
        && x <  pin_x + TASKBAR_BTN_W
        && y >= btn_y
        && y <  btn_y + btn_h;
}

int taskbar_hit_settings(uint32_t x, uint32_t y)
{
    /* Settings is the third pinned button (index 2). */
    uint32_t sep1  = TASKBAR_PADDING + TASKBAR_START_W + 4;
    uint32_t pin_x = sep1 + 6 + 2u * (TASKBAR_BTN_W + 4u); /* third pin x */
    uint32_t btn_y = fb_height() - TASKBAR_H + 3;
    uint32_t btn_h = TASKBAR_H - 6;
    return x >= pin_x
        && x <  pin_x + TASKBAR_BTN_W
        && y >= btn_y
        && y <  btn_y + btn_h;
}

    int taskbar_hit_diag(uint32_t x, uint32_t y)
    {
        /* Diagnostics is the fourth pinned button (index 3). */
        uint32_t sep1  = TASKBAR_PADDING + TASKBAR_START_W + 4;
        uint32_t pin_x = sep1 + 6 + 3u * (TASKBAR_BTN_W + 4u);
        uint32_t btn_y = fb_height() - TASKBAR_H + 3;
        uint32_t btn_h = TASKBAR_H - 6;
        return x >= pin_x
        && x <  pin_x + TASKBAR_BTN_W
        && y >= btn_y
        && y <  btn_y + btn_h;
    }

int taskbar_hit_taskman(uint32_t x, uint32_t y)
{
    /* Task Manager is the fifth pinned button (index 4). */
    uint32_t sep1  = TASKBAR_PADDING + TASKBAR_START_W + 4;
    uint32_t pin_x = sep1 + 6 + 4u * (TASKBAR_BTN_W + 4u);
    uint32_t btn_y = fb_height() - TASKBAR_H + 3;
    uint32_t btn_h = TASKBAR_H - 6;
    return x >= pin_x
        && x <  pin_x + TASKBAR_BTN_W
        && y >= btn_y
        && y <  btn_y + btn_h;
}

int taskbar_hit_net(uint32_t x, uint32_t y)
{
    uint32_t sw    = fb_width();
    uint32_t net_s = sw - 220;   /* left edge of net zone  */
    uint32_t clk_s = sw - 114;  /* right edge of net zone */
    uint32_t ty    = fb_height() - TASKBAR_H;
    return x > net_s && x < clk_s
        && y >= ty  && y < ty + TASKBAR_H;
}

int taskbar_hit_clock(uint32_t x, uint32_t y)
{
    uint32_t sw   = fb_width();
    uint32_t clks = sw - 114;   /* clock separator x */
    uint32_t ty   = fb_height() - TASKBAR_H;
    return x >= clks && x < sw
        && y >= ty  && y < ty + TASKBAR_H;
}

void taskbar_draw_clock(void)
{
    uint32_t sw       = fb_width();
    uint32_t ty       = fb_height() - TASKBAR_H;
    uint32_t clk_sep  = sw - 114;
    uint32_t net_sep  = sw - 220;

    /* Clear and redraw network zone */
    fb_fill_rect(net_sep + 1, ty + 1, clk_sep - net_sep - 1, TASKBAR_H - 2,
                 RGB(0x16, 0x16, 0x28));
    {
        uint32_t dot_x = net_sep + 6;
        uint32_t dot_y = ty + 6;
        if (net_ip != 0u) {
            fb_fill_rect(dot_x, dot_y, 8, 8, RGB(0x22, 0xDD, 0x44));
            static char ip_str2[16];
            net_ip_str(net_ip, ip_str2);
            font_puts_at(dot_x + 12u, ty + 4,  ip_str2,       RGB(0x88, 0xFF, 0xAA));
            font_puts_at(dot_x + 12u, ty + 14, "Connected",   RGB(0x44, 0xAA, 0x55));
        } else {
            fb_fill_rect(dot_x, dot_y, 8, 8, RGB(0xDD, 0x33, 0x22));
            font_puts_at(dot_x + 12u, ty + 4,  "No network",  RGB(0xFF, 0x66, 0x55));
            font_puts_at(dot_x + 12u, ty + 14, "Disconnected",RGB(0x88, 0x33, 0x22));
        }
    }

    /* Clear clock zone */
    fb_fill_rect(clk_sep + 1, ty + 1, sw - clk_sep - 1, TASKBAR_H - 2,
                 RGB(0x16, 0x16, 0x28));

    /* Read and format HH:MM:SS */
    int rh, rm, rs;
    rtc_read_time(&rh, &rm, &rs);
    static char clk[9];
    clk[0] = (char)('0' + rh / 10); clk[1] = (char)('0' + rh % 10);
    clk[2] = ':';
    clk[3] = (char)('0' + rm / 10); clk[4] = (char)('0' + rm % 10);
    clk[5] = ':';
    clk[6] = (char)('0' + rs / 10); clk[7] = (char)('0' + rs % 10);
    clk[8] = '\0';
    font_puts_at(clk_sep + 8, ty + 4,  clk,  TASKBAR_CLOCK_FG);
    static char tz_lbl2[12];
    build_tz_label(tz_lbl2);
    font_puts_at(clk_sep + 8, ty + 14, tz_lbl2, TASKBAR_FG_DIM);
}

struct window_s *taskbar_hit_running_app(uint32_t x, uint32_t y)
{
    if (s_run_count == 0) return 0;
    if (y < s_run_btn_y || y >= s_run_btn_y + s_run_btn_h) return 0;
    for (uint32_t i = 0; i < s_run_count; i++) {
        if (x >= s_run_x[i] && x < s_run_x[i] + s_run_w[i])
            return s_run_wins[i];
    }
    return 0;
}
