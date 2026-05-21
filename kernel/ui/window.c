#include "window.h"
#include "desktop.h"
#include "startmenu.h"
#include "cursor.h"
#include "fb.h"
#include "font.h"
#include "taskbar.h"
#include "mouse.h"
#include "timer.h"
#include "notify.h"

/* ── Window pool ─────────────────────────────────────────────────────────── */
static window_t s_pool[WIN_MAX_WINDOWS];
static window_t *s_focus = NULL;

/* ── Drag state ──────────────────────────────────────────────────────────── */
static window_t *s_drag    = NULL;
static uint32_t  s_drag_px = 0;
static uint32_t  s_drag_py = 0;
/* ── Resize state ─────────────────────────────────────────────────────────── */
static window_t *s_resize      = NULL;
static int       s_resize_edge = 0;
static uint32_t  s_resize_px   = 0;
static uint32_t  s_resize_py   = 0;
static uint32_t  s_resize_ow   = 0;   /* window w/h at resize start */
static uint32_t  s_resize_oh   = 0;

/* ── Double-click state ────────────────────────────────────────────────── */
#define DBLCLICK_TICKS  40u   /* 400 ms at 100 Hz */
static window_t *s_dbl_win   = NULL;
static uint64_t  s_dbl_ticks = 0;

/* ── Repaint throttle ──────────────────────────────────────────────────── */
static uint64_t  s_last_repaint_tick = 0;
/* ── String helpers (no libc in freestanding) ────────────────────────────── */
static uint32_t wm_slen(const char *s)
{
    uint32_t n = 0;
    while (*s++) n++;
    return n;
}
static void wm_scopy(char *dst, const char *src, uint32_t maxlen)
{
    uint32_t i = 0;
    while (i < maxlen - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

/* ── Internal chrome draw ────────────────────────────────────────────────── */
static void chrome_draw(window_t *win)
{
    uint32_t wx = (uint32_t)win->x;
    uint32_t wy = (uint32_t)win->y;
    uint32_t ww = win->w;
    uint32_t wh = win->h;

    /* Outer 1-px border */
    fb_draw_rect(wx, wy, ww, wh, WIN_C_BORDER);

    /* Titlebar */
    uint32_t tb_x = wx + WIN_BORDER;
    uint32_t tb_y = wy + WIN_BORDER;
    uint32_t tb_w = ww > 2u * WIN_BORDER ? ww - 2u * WIN_BORDER : 0u;

    fb_fill_rect(tb_x, tb_y, tb_w, WIN_TITLEBAR_H, WIN_C_TITLE_BG);
    /* Subtle top-highlight */
    if (tb_w > 2)
        fb_hline(tb_x + 1, tb_y + 1, tb_w - 2, RGB(0x60, 0x90, 0xFF));

    /* Title text — vertically centred, padded 6 px from left */
    uint32_t txt_y = tb_y + (WIN_TITLEBAR_H > FONT_H ?
                             (WIN_TITLEBAR_H - FONT_H) / 2 : 0);
    /* Reserve space for 3 buttons on the right before drawing title */
    uint32_t btns_w = 3u * (WIN_BTN_W + WIN_BTN_GAP) + WIN_BTN_GAP;
    uint32_t max_title_chars = (tb_w > btns_w + 12) ?
                               (tb_w - btns_w - 12) / FONT_W : 0;
    /* Truncated draw: copy at most max_title_chars */
    char ttl[48]; wm_scopy(ttl, win->title, sizeof(ttl));
    if (max_title_chars < wm_slen(ttl)) ttl[max_title_chars] = '\0';
    font_puts_at(tb_x + 6, txt_y, ttl, WIN_C_TITLE_FG);

    /* Separator between titlebar and content */
    fb_hline(tb_x, tb_y + WIN_TITLEBAR_H, tb_w, WIN_C_BORDER);

    /* ── Title buttons (right-aligned): [ - ][ O ][ X ] ─────────────────── */
    uint32_t btn_y = tb_y + (WIN_TITLEBAR_H > WIN_BTN_W ?
                             (WIN_TITLEBAR_H - WIN_BTN_W) / 2 : 0);

    /* Close (X) — rightmost */
    uint32_t bx = tb_x + tb_w - WIN_BTN_GAP - WIN_BTN_W;
    fb_fill_rect(bx, btn_y, WIN_BTN_W, WIN_BTN_W, WIN_C_BTN_CLOSE);
    fb_draw_rect(bx, btn_y, WIN_BTN_W, WIN_BTN_W, RGB(0xFF, 0x66, 0x66));
    font_puts_at(bx + (WIN_BTN_W - FONT_W) / 2,
                 btn_y + (WIN_BTN_W - FONT_H) / 2, "X", RGB(0xFF, 0xFF, 0xFF));

    /* Maximize (O / #) */
    bx -= WIN_BTN_W + WIN_BTN_GAP;
    fb_fill_rect(bx, btn_y, WIN_BTN_W, WIN_BTN_W, WIN_C_BTN_MAX);
    fb_draw_rect(bx, btn_y, WIN_BTN_W, WIN_BTN_W, RGB(0x66, 0xFF, 0x66));
    font_puts_at(bx + (WIN_BTN_W - FONT_W) / 2,
                 btn_y + (WIN_BTN_W - FONT_H) / 2,
                 win->maximized ? "#" : "O", RGB(0xFF, 0xFF, 0xFF));

    /* Minimize (-) */
    bx -= WIN_BTN_W + WIN_BTN_GAP;
    fb_fill_rect(bx, btn_y, WIN_BTN_W, WIN_BTN_W, WIN_C_BTN_MIN);
    fb_draw_rect(bx, btn_y, WIN_BTN_W, WIN_BTN_W, RGB(0xFF, 0xCC, 0x66));
    font_puts_at(bx + (WIN_BTN_W - FONT_W) / 2,
                 btn_y + (WIN_BTN_W - FONT_H) / 2, "-", RGB(0xFF, 0xFF, 0xFF));

    /* ── Content area ───────────────────────────────────────────────────── */
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);
    fb_fill_rect(cx, cy, cw, ch, WIN_C_CONTENT);

    if (win->paint && cw && ch) {
        fb_set_clip_rect(cx, cy, cw, ch);
        win->paint(win, win->userdata);
        fb_reset_clip();
    }

    /* ── Resize grip — staircase dots at bottom-right corner ───────────── */
    if (!win->maximized && !win->shaded && ww >= 16u && wh >= 16u) {
        uint32_t grip_clr = RGB(0x55, 0x55, 0x77);
        uint32_t rx = wx + ww - 3u;
        uint32_t ry = wy + wh - 3u;
        /* Three diagonal dot pairs */
        fb_fill_rect(rx,     ry,     2, 2, grip_clr);
        fb_fill_rect(rx - 4, ry,     2, 2, grip_clr);
        fb_fill_rect(rx,     ry - 4, 2, 2, grip_clr);
        fb_fill_rect(rx - 8, ry,     2, 2, grip_clr);
        fb_fill_rect(rx - 4, ry - 4, 2, 2, grip_clr);
        fb_fill_rect(rx,     ry - 8, 2, 2, grip_clr);
    }
}

/* ── Public API ──────────────────────────────────────────────────────────── */

void wm_init(void)
{
    for (int i = 0; i < WIN_MAX_WINDOWS; i++)
        s_pool[i].active = 0;
    s_drag = NULL;
    s_focus = NULL;
}

void scene_repaint(void)
{
    /* Invalidate the cursor's stale save-buffer before repainting.
     * Without this, cursor_erase() later would restore old pixels
     * (e.g. a closed window's chrome) onto the freshly painted scene. */
    cursor_erase();

    /* 1. Wallpaper + taskbar */
    desktop_draw();

    /* 2. All open windows */
    for (int i = 0; i < WIN_MAX_WINDOWS; i++)
        if (s_pool[i].active)
            chrome_draw(&s_pool[i]);

    /* 3. Start menu overlay (if open) — re-draw without re-saving pixels,
     *    since the desktop was just freshly painted below it. */
    startmenu_redraw();

    /* 4. Notification popups — always on top of everything */
    notify_draw();
}

window_t *win_create(int32_t x, int32_t y, uint32_t w, uint32_t h,
                     const char *title, win_paint_fn paint, void *userdata)
{
    window_t *win = NULL;
    for (int i = 0; i < WIN_MAX_WINDOWS; i++) {
        if (!s_pool[i].active) { win = &s_pool[i]; break; }
    }
    if (!win) return NULL;

    win->active    = 1;
    win->x         = x;
    win->y         = y;
    win->w         = w;
    win->h         = h;
    win->maximized      = 0;
    win->shaded         = 0;   /* reset: pool slot may have been shaded before */
    win->saved_h_shade  = 0;
    win->saved_x   = x;
    win->saved_y   = y;
    win->saved_w   = w;
    win->saved_h   = h;
    win->paint     = paint;
    win->userdata  = userdata;
    win->on_click  = NULL;
    win->on_close  = NULL;
    win->on_scroll = NULL;
    wm_scopy(win->title, title, sizeof(win->title));

    s_focus = win;

    scene_repaint();
    return win;
}

void win_destroy(window_t *win)
{
    if (!win || !win->active) return;
    if (s_drag == win) s_drag = NULL;
    if (s_focus == win) s_focus = NULL;
    win->active = 0;
    scene_repaint();
}

void win_draw(window_t *win)
{
    if (!win || !win->active) return;
    chrome_draw(win);
}

void win_focus(window_t *win)
{
    if (!win || !win->active) return;
    s_focus = win;
}

void wm_iter_windows(wm_win_iter_fn fn, void *ud)
{
    for (int i = 0; i < WIN_MAX_WINDOWS; i++)
        if (s_pool[i].active)
            fn(&s_pool[i], ud);
}

window_t *wm_focused_window(void)
{
    return s_focus;
}

void wm_scroll_event(int8_t delta)
{
    if (s_focus && s_focus->active && s_focus->on_scroll)
        s_focus->on_scroll(s_focus, delta, s_focus->userdata);
}

int win_is_focused(const window_t *win)
{
    return win != NULL && win == s_focus;
}

void win_content_rect(const window_t *win,
                      uint32_t *xo, uint32_t *yo,
                      uint32_t *wo, uint32_t *ho)
{
    /* Content starts below the titlebar separator, inside the border */
    uint32_t chrome_h = (uint32_t)WIN_BORDER + WIN_TITLEBAR_H + 1u + WIN_BORDER;
    uint32_t side     = (uint32_t)WIN_BORDER;
    *xo = (uint32_t)win->x + side;
    *yo = (uint32_t)win->y + (uint32_t)WIN_BORDER + WIN_TITLEBAR_H + 1u;
    *wo = win->w > 2u * side   ? win->w - 2u * side   : 0u;
    *ho = win->h > chrome_h    ? win->h - chrome_h    : 0u;
}

void win_fill(window_t *win, uint32_t rgb)
{
    if (!win || !win->active) return;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);
    fb_fill_rect(cx, cy, cw, ch, rgb);
}

int win_hit(const window_t *win, uint32_t mx, uint32_t my)
{
    if (!win || !win->active) return WIN_HIT_NONE;

    uint32_t wx = (uint32_t)win->x;
    uint32_t wy = (uint32_t)win->y;

    if (mx < wx || mx >= wx + win->w ||
        my < wy || my >= wy + win->h)
        return WIN_HIT_NONE;

    uint32_t tb_x  = wx + WIN_BORDER;
    uint32_t tb_y  = wy + WIN_BORDER;
    uint32_t tb_w  = win->w > 2u * WIN_BORDER ?
                     win->w - 2u * WIN_BORDER : 0u;
    uint32_t btn_y = tb_y + (WIN_TITLEBAR_H > WIN_BTN_W ?
                             (WIN_TITLEBAR_H - WIN_BTN_W) / 2 : 0);

    /* Button hit zone */
    if (my >= btn_y && my < btn_y + WIN_BTN_W && tb_w > 0) {
        uint32_t close_x = tb_x + tb_w - WIN_BTN_GAP - WIN_BTN_W;
        uint32_t max_x   = close_x - WIN_BTN_W - WIN_BTN_GAP;
        uint32_t min_x   = max_x   - WIN_BTN_W - WIN_BTN_GAP;
        if (mx >= close_x && mx < close_x + WIN_BTN_W) return WIN_HIT_CLOSE;
        if (mx >= max_x   && mx < max_x   + WIN_BTN_W) return WIN_HIT_MAXIMIZE;
        if (mx >= min_x   && mx < min_x   + WIN_BTN_W) return WIN_HIT_MINIMIZE;
    }

    /* Titlebar drag zone */
    if (my >= tb_y && my < tb_y + WIN_TITLEBAR_H)
        return WIN_HIT_TITLEBAR;

    /* ── Resize handle zones (not available when maximized or shaded) ──── */
    if (!win->maximized && !win->shaded) {
        uint32_t RH = WIN_RESIZE_HANDLE;
        uint32_t ww = win->w;
        uint32_t wh = win->h;
        /* Only consider area below the titlebar */
        uint32_t chrome_bottom_y = wy + (uint32_t)WIN_BORDER + WIN_TITLEBAR_H + 1u;
        if (my >= chrome_bottom_y) {
            int near_r = (mx >= wx + ww - RH && mx < wx + ww);
            int near_b = (my >= wy + wh - RH && my < wy + wh);
            if (near_r && near_b) return WIN_HIT_RESIZE_BR;
            if (near_r)           return WIN_HIT_RESIZE_R;
            if (near_b)           return WIN_HIT_RESIZE_B;
        }
    }

    /* Content */
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);
    if (mx >= cx && mx < cx + cw && my >= cy && my < cy + ch)
        return WIN_HIT_CONTENT;

    return WIN_HIT_NONE;
}

void win_toggle_max(window_t *win)
{
    if (!win || !win->active) return;

    uint32_t W = fb_width();
    uint32_t H = fb_height();

    if (win->maximized) {
        win->x         = win->saved_x;
        win->y         = win->saved_y;
        win->w         = win->saved_w;
        win->h         = win->saved_h;
        win->maximized = 0;
    } else {
        win->saved_x   = win->x;
        win->saved_y   = win->y;
        win->saved_w   = win->w;
        win->saved_h   = win->h;
        win->x         = 0;
        win->y         = 0;
        win->w         = W;
        win->h         = H - TASKBAR_H;
        win->maximized = 1;
    }
    scene_repaint();
}

void win_toggle_shade(window_t *win)
{
    if (!win || !win->active) return;

    if (win->shaded) {
        /* Restore full height */
        win->h      = win->saved_h_shade;
        win->shaded = 0;
    } else {
        /* Collapse to title bar strip only */
        win->saved_h_shade = win->h;
        win->h      = (uint32_t)(WIN_TITLEBAR_H + 2 * WIN_BORDER + 1);
        win->shaded = 1;
    }
    scene_repaint();
}

void win_move(window_t *win, int32_t dx, int32_t dy)
{
    if (!win || !win->active || win->maximized) return;

    int32_t W = (int32_t)fb_width();
    int32_t H = (int32_t)fb_height();

    int32_t nx = win->x + dx;
    int32_t ny = win->y + dy;

    /* Clamp: keep at least 24 px of titlebar reachable from each edge */
    if (nx < -(int32_t)win->w + 24) nx = -(int32_t)win->w + 24;
    if (nx > W - 24)                nx = W - 24;
    if (ny < 0)                     ny = 0;
    if (ny > H - (int32_t)TASKBAR_H - WIN_TITLEBAR_H)
        ny = H - (int32_t)TASKBAR_H - WIN_TITLEBAR_H;

    if (nx == win->x && ny == win->y) return;

    /* Dirty region = union of old and new window bounding boxes.
     * Width = |dx| + win->w, height = |dy| + win->h.  Only this region
     * of the desktop gradient needs repainting — much faster than a
     * full scene_repaint() which redraws all 800 gradient columns. */
    int32_t  old_x  = win->x, old_y = win->y;
    int32_t  dx_abs = (dx < 0) ? -dx : dx;
    int32_t  dy_abs = (dy < 0) ? -dy : dy;
    int32_t  ux     = (old_x < nx) ? old_x : nx;
    int32_t  uy     = (old_y < ny) ? old_y : ny;
    uint32_t uw     = (uint32_t)dx_abs + win->w;
    uint32_t uh     = (uint32_t)dy_abs + win->h;

    win->x = nx;
    win->y = ny;

    desktop_draw_region(ux, uy, uw, uh);

    /* If the dirty rect clips into the taskbar strip, restore it now.
     * desktop_draw_region only paints above the taskbar, so the taskbar
     * pixels would otherwise stay corrupted by the window chrome. */
    if ((int32_t)(uy + uh) > (int32_t)fb_height() - (int32_t)TASKBAR_H)
        taskbar_draw();

    /* Redraw all active windows (z-order preserved) */
    for (int i = 0; i < WIN_MAX_WINDOWS; i++)
        if (s_pool[i].active)
            chrome_draw(&s_pool[i]);

    startmenu_redraw();
}

int wm_mouse_event(uint32_t mx, uint32_t my, uint8_t btn, uint8_t prev_btn)
{
    int32_t W = (int32_t)fb_width();
    int32_t H = (int32_t)fb_height();

    /* ── Release ─────────────────────────────────────────────────────────── */
    if (!(btn & MOUSE_BTN_LEFT)) {
        /* Snap-to-edge on drag release */
        if (s_drag) {
            window_t *w = s_drag;
            s_drag = NULL;
            int snapped = 0;

            /* Top edge → maximize (Aero-style) */
            if (w->y <= (int32_t)SNAP_THRESHOLD && !w->maximized) {
                win_toggle_max(w);
                return 1;
            }
            /* Left edge */
            if (w->x >= 0 && w->x <= (int32_t)SNAP_THRESHOLD) {
                w->x = 0; snapped = 1;
            } else if (w->x + (int32_t)w->w >= W - (int32_t)SNAP_THRESHOLD &&
                       w->x + (int32_t)w->w <= W + (int32_t)SNAP_THRESHOLD) {
                /* Right edge */
                w->x = W - (int32_t)w->w; snapped = 1;
            }
            /* Bottom edge (just above taskbar) */
            int32_t floor_y = H - (int32_t)TASKBAR_H;
            if (w->y + (int32_t)w->h >= floor_y - (int32_t)SNAP_THRESHOLD &&
                w->y + (int32_t)w->h <= floor_y + (int32_t)SNAP_THRESHOLD) {
                w->y = floor_y - (int32_t)w->h; snapped = 1;
            }
            if (snapped) scene_repaint();
        }
        if (s_resize) {
            s_resize = NULL;
        }
        return (s_drag || s_resize) ? 1 : 0;
    }

    /* ── Continue resize ─────────────────────────────────────────────────── */
    if (s_resize && (btn & MOUSE_BTN_LEFT)) {
        int32_t ddx = (int32_t)mx - (int32_t)s_resize_px;
        int32_t ddy = (int32_t)my - (int32_t)s_resize_py;
        int changed = 0;

        if (s_resize_edge == WIN_HIT_RESIZE_R || s_resize_edge == WIN_HIT_RESIZE_BR) {
            int32_t nw = (int32_t)s_resize_ow + ddx;
            if (nw < WIN_MIN_W) nw = WIN_MIN_W;
            if ((uint32_t)nw != s_resize->w) { s_resize->w = (uint32_t)nw; changed = 1; }
        }
        if (s_resize_edge == WIN_HIT_RESIZE_B || s_resize_edge == WIN_HIT_RESIZE_BR) {
            int32_t nh = (int32_t)s_resize_oh + ddy;
            if (nh < WIN_MIN_H) nh = WIN_MIN_H;
            if ((uint32_t)nh != s_resize->h) { s_resize->h = (uint32_t)nh; changed = 1; }
        }
        if (changed) {
            /* Throttle: at most one full repaint per timer tick to avoid
             * flooding scene_repaint() on every PS/2 mouse packet. */
            uint64_t now = timer_ticks();
            if (now != s_last_repaint_tick) {
                s_last_repaint_tick = now;
                scene_repaint();
            }
        }
        return 1;
    }

    /* ── Continue drag ───────────────────────────────────────────────────── */
    if (s_drag && (btn & MOUSE_BTN_LEFT)) {
        int32_t ddx = (int32_t)mx - (int32_t)s_drag_px;
        int32_t ddy = (int32_t)my - (int32_t)s_drag_py;
        s_drag_px   = mx;
        s_drag_py   = my;
        /* If window was maximized and user starts dragging, restore it first */
        if (s_drag->maximized) {
            uint32_t saved_w = s_drag->saved_w;
            win_toggle_max(s_drag);
            /* Re-anchor so cursor is proportionally in the titlebar */
            s_drag->x = (int32_t)mx - (int32_t)(saved_w / 2);
            s_drag->y = 0;
            scene_repaint();
        }
        if (ddx || ddy)
            win_move(s_drag, ddx, ddy);
        return 1;
    }

    /* ── Click (leading edge only) ───────────────────────────────────────── */
    uint8_t clicked = (btn & MOUSE_BTN_LEFT) & ~prev_btn;
    if (!clicked) return 0;

    /* Topmost window first (highest pool index) */
    for (int i = WIN_MAX_WINDOWS - 1; i >= 0; i--) {
        window_t *w = &s_pool[i];
        if (!w->active) continue;

        int hit = win_hit(w, mx, my);
        if (hit == WIN_HIT_NONE) continue;

        s_focus = w;

        switch (hit) {
        case WIN_HIT_CLOSE:
            if (!w->on_close || w->on_close(w, w->userdata))
                win_destroy(w);
            break;
        case WIN_HIT_MAXIMIZE:
            win_toggle_max(w);
            /* Reset double-click state so dblclick doesn't fire twice */
            s_dbl_win = NULL;
            break;
        case WIN_HIT_MINIMIZE:
            win_toggle_shade(w);
            break;
        case WIN_HIT_TITLEBAR: {
            uint64_t now = timer_ticks();
            /* Double-click: same window, within DBLCLICK_TICKS */
            if (s_dbl_win == w && now - s_dbl_ticks <= DBLCLICK_TICKS) {
                win_toggle_max(w);
                s_dbl_win = NULL;
            } else {
                s_dbl_win   = w;
                s_dbl_ticks = now;
                s_drag    = w;
                s_drag_px = mx;
                s_drag_py = my;
            }
            break;
        }
        case WIN_HIT_RESIZE_R:
        case WIN_HIT_RESIZE_B:
        case WIN_HIT_RESIZE_BR:
            s_resize      = w;
            s_resize_edge = hit;
            s_resize_px   = mx;
            s_resize_py   = my;
            s_resize_ow   = w->w;
            s_resize_oh   = w->h;
            break;
        case WIN_HIT_CONTENT:
            if (w->on_click)
                w->on_click(w, mx, my, w->userdata);
            break;
        }
        return 1;
    }
    return 0;
}