#include "taskman.h"
#include "sched.h"
#include "console.h"
#include "fb.h"
#include "font.h"
#include "window.h"
#include <stdint.h>

/* ── Window dimensions ────────────────────────────────────────────────────── */
#define TM_W   460
#define TM_H   330
#define TM_X   150
#define TM_Y    90

/* ── Layout ───────────────────────────────────────────────────────────────── */
#define TM_PAD          10
#define TM_ROW_H        20    /* px per task row                              */
#define TM_KILL_BTN_W   30    /* width of the [Kill] button                   */
#define TM_KILL_BTN_H   14    /* height of the [Kill] button                  */
#define TM_REFRESH_TICKS 10u  /* redraw every 10 timer ticks (~100 ms)        */

/* ── Colours ──────────────────────────────────────────────────────────────── */
#define TM_BG         RGB(0x12, 0x12, 0x1E)
#define TM_PANEL_BG   RGB(0x1A, 0x1A, 0x2A)
#define TM_HDR_BG     RGB(0x22, 0x22, 0x40)
#define TM_BORDER     RGB(0x44, 0x44, 0x66)
#define TM_FG         RGB(0xE0, 0xE0, 0xFF)
#define TM_FG_DIM     RGB(0x88, 0x88, 0xAA)
#define TM_FG_ACCENT  RGB(0x60, 0xC8, 0xFF)
#define TM_FG_READY   RGB(0xA0, 0xE0, 0xA0)
#define TM_FG_RUN     RGB(0xFF, 0xE0, 0x60)
#define TM_FG_KERN    RGB(0x88, 0x88, 0xAA)
#define TM_KILL_BG    RGB(0x88, 0x20, 0x20)
#define TM_KILL_BORD  RGB(0xBB, 0x44, 0x44)
#define TM_KILL_FG    RGB(0xFF, 0xFF, 0xFF)

/* ── State ────────────────────────────────────────────────────────────────── */
static window_t  *s_win           = NULL;
static uint32_t   s_refresh_accum = 0;

/* Per-row click targets (filled during paint, read during on_click) */
#define TM_MAX_ROWS  SCHED_MAX_TASKS
static int      s_row_pid[TM_MAX_ROWS];
static uint32_t s_row_top[TM_MAX_ROWS];   /* absolute screen-y of each row  */
static uint32_t s_kill_abs_x = 0;         /* absolute screen-x of kill col  */
static int      s_nrows      = 0;

/* ── Forward declarations ─────────────────────────────────────────────────── */
static void taskman_paint(window_t *win, void *ud);
static void taskman_click(window_t *win, uint32_t mx, uint32_t my, void *ud);
static int  taskman_on_close(window_t *win, void *ud);

/* ── Helper: write integer into buf without stdlib ────────────────────────── */
static void tm_itoa(char *buf, int n)
{
    if (n < 0) { buf[0] = '-'; buf[1] = '?'; buf[2] = '\0'; return; }
    if (n == 0) { buf[0] = '0'; buf[1] = '\0'; return; }
    char tmp[12];
    int  pos = 0;
    while (n > 0 && pos < 11) { tmp[pos++] = (char)('0' + n % 10); n /= 10; }
    int  i = 0;
    while (pos > 0) buf[i++] = tmp[--pos];
    buf[i] = '\0';
}

/* ── taskman_open ─────────────────────────────────────────────────────────── */
void taskman_open(void)
{
    if (s_win) {
        win_focus(s_win);
        win_draw(s_win);
        return;
    }
    s_win = win_create(TM_X, TM_Y, TM_W, TM_H, "Task Manager",
                       taskman_paint, NULL);
    if (!s_win) return;
    s_win->on_click = taskman_click;
    s_win->on_close = taskman_on_close;
    win_focus(s_win);
}

/* ── taskman_tick ─────────────────────────────────────────────────────────── */
void taskman_tick(uint32_t elapsed)
{
    if (!s_win) return;
    s_refresh_accum += elapsed;
    if (s_refresh_accum >= TM_REFRESH_TICKS) {
        s_refresh_accum = 0;
        win_draw(s_win);
    }
}

/* ── Close callback ───────────────────────────────────────────────────────── */
static int taskman_on_close(window_t *win, void *ud)
{
    (void)win; (void)ud;
    s_win = NULL;
    return 1;  /* allow close */
}

/* ── Paint callback ───────────────────────────────────────────────────────── */
static void taskman_paint(window_t *win, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    /* Background */
    fb_fill_rect(cx, cy, cw, ch, TM_BG);
    fb_fill_rect(cx + 6u, cy + 6u, cw - 12u, ch - 12u, TM_PANEL_BG);
    fb_draw_rect(cx + 6u, cy + 6u, cw - 12u, ch - 12u, TM_BORDER);

    uint32_t x = cx + (uint32_t)TM_PAD;
    uint32_t y = cy + (uint32_t)TM_PAD;
    uint32_t w = cw - 2u * (uint32_t)TM_PAD;

    /* Column x positions (relative to window content) */
    uint32_t col_pid   = x;
    uint32_t col_name  = x + 38u;
    uint32_t col_state = x + 246u;
    /* Kill button right-aligned in the row area */
    uint32_t col_kill  = x + w - (uint32_t)TM_KILL_BTN_W - 2u;
    s_kill_abs_x = col_kill;

    /* ── Header row ── */
    fb_fill_rect(x, y, w, (uint32_t)TM_ROW_H, TM_HDR_BG);
    fb_draw_rect(x, y, w, (uint32_t)TM_ROW_H, TM_BORDER);
    font_puts_at(col_pid,   y + 2u, "PID",   TM_FG_ACCENT);
    font_puts_at(col_name,  y + 2u, "Name",  TM_FG_ACCENT);
    font_puts_at(col_state, y + 2u, "State", TM_FG_ACCENT);
    font_puts_at(col_kill,  y + 2u, "Kill",  TM_FG_ACCENT);
    y += (uint32_t)TM_ROW_H + 4u;

    /* ── Task rows ── */
    task_info_t tasks[SCHED_MAX_TASKS];
    int n = sched_list(tasks, SCHED_MAX_TASKS);
    s_nrows = 0;

    for (int i = 0; i < n; i++) {
        if (s_nrows >= TM_MAX_ROWS) break;

        int is_kernel = (tasks[i].pid == 0);

        /* Alternating row shading */
        uint32_t row_bg = (i & 1) ? RGB(0x18, 0x18, 0x2C) : RGB(0x14, 0x14, 0x24);
        fb_fill_rect(x, y, w, (uint32_t)TM_ROW_H - 1u, row_bg);

        /* PID */
        char pid_str[8];
        tm_itoa(pid_str, tasks[i].pid);
        uint32_t fg = is_kernel ? TM_FG_KERN : TM_FG;
        font_puts_at(col_pid, y + 2u, pid_str, fg);

        /* Name — truncate at 13 chars, add dot if cut */
        char name_buf[15];
        int  ni = 0;
        while (ni < 13 && tasks[i].name[ni]) {
            name_buf[ni] = tasks[i].name[ni];
            ni++;
        }
        if (tasks[i].name[ni] && ni > 0)
            name_buf[ni - 1] = '\xB7';   /* middle-dot ellipsis */
        name_buf[ni] = '\0';
        font_puts_at(col_name, y + 2u, name_buf, fg);

        /* State */
        const char *state_str;
        uint32_t    state_fg;
        if (tasks[i].state == TASK_RUNNING) {
            state_str = "Running"; state_fg = TM_FG_RUN;
        } else {
            state_str = "Ready";   state_fg = TM_FG_READY;
        }
        font_puts_at(col_state, y + 2u, state_str, state_fg);

        /* Kill button — user tasks only */
        if (!is_kernel) {
            uint32_t kby = y + ((uint32_t)TM_ROW_H - (uint32_t)TM_KILL_BTN_H) / 2u;
            fb_fill_rect(col_kill, kby,
                         (uint32_t)TM_KILL_BTN_W, (uint32_t)TM_KILL_BTN_H,
                         TM_KILL_BG);
            fb_draw_rect(col_kill, kby,
                         (uint32_t)TM_KILL_BTN_W, (uint32_t)TM_KILL_BTN_H,
                         TM_KILL_BORD);
            font_puts_at(col_kill + 3u, kby + 2u, "Kill", TM_KILL_FG);
        }

        /* Record row for click handling */
        s_row_pid[s_nrows] = tasks[i].pid;
        s_row_top[s_nrows] = y;
        s_nrows++;

        y += (uint32_t)TM_ROW_H;
    }

    if (n == 0)
        font_puts_at(x + 8u, y + 4u, "No tasks.", TM_FG_DIM);

    /* Footer hint */
    uint32_t footer_y = cy + ch - (uint32_t)TM_PAD - (uint32_t)FONT_H;
    font_puts_at(x, footer_y,
                 "Click [Kill] to terminate a user process.",
                 TM_FG_DIM);
}

/* ── Click callback ───────────────────────────────────────────────────────── */
static void taskman_click(window_t *win, uint32_t mx, uint32_t my, void *ud)
{
    (void)win; (void)ud;

    /* Only handle clicks in the kill-button column */
    if (mx < s_kill_abs_x || mx >= s_kill_abs_x + (uint32_t)TM_KILL_BTN_W)
        return;

    for (int i = 0; i < s_nrows; i++) {
        if (my < s_row_top[i] || my >= s_row_top[i] + (uint32_t)TM_ROW_H)
            continue;

        int pid = s_row_pid[i];
        if (pid == 0) return;   /* cannot kill kernel */

        /* Close the console banner for this process if one is open */
        if (console_is_active())
            console_end(-9);

        sched_kill(pid);

        /* Refresh immediately so the row disappears */
        if (s_win)
            win_draw(s_win);
        return;
    }
}
