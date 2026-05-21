#pragma once
#include <stdint.h>

/*
 * window.h — Simple window manager
 *
 * ── Quick-start for new C files ──────────────────────────────────────────
 *
 *  #include "window.h"
 *  #include "fb.h"
 *  #include "font.h"
 *
 *  static void my_paint(window_t *w, void *ud)
 *  {
 *      uint32_t cx, cy, cw, ch;
 *      win_content_rect(w, &cx, &cy, &cw, &ch);
 *
 *      // draw shapes inside the window content area:
 *      fb_fill_rect(cx + 8, cy + 8, 80, 30, COLOR_RED);
 *      fb_draw_rect(cx + 8, cy + 8, 80, 30, COLOR_WHITE);
 *      font_puts_at(cx + 8, cy + 48, "Hello!", RGB(0xFF,0xFF,0xFF));
 *  }
 *
 *  // Call this once from kernel_main (or from another paint callback):
 *  win_create(100, 50, 320, 200, "My Window", my_paint, NULL);
 *
 *  After that, close / maximize / drag are handled automatically.
 * ──────────────────────────────────────────────────────────────────────────
 */

/* ── Chrome dimensions ───────────────────────────────────────────────────── */
#define WIN_TITLEBAR_H  20    /* height of the titlebar stripe        */
#define WIN_BORDER       1    /* 1-px border on all four sides        */
#define WIN_BTN_W       16    /* width AND height of a titlebar button */
#define WIN_BTN_GAP      2    /* gap between buttons                  */
#define WIN_RESIZE_HANDLE 8   /* px wide hit zone at right/bottom edge */
#define WIN_MIN_W       120   /* minimum window width when resizing    */
#define WIN_MIN_H        60   /* minimum window height when resizing   */
#define SNAP_THRESHOLD   20   /* px from screen edge to trigger snap   */

/* ── Pool size ───────────────────────────────────────────────────────────── */
#define WIN_MAX_WINDOWS  8

/* ── Hit-test return values ──────────────────────────────────────────────── */
#define WIN_HIT_NONE      0
#define WIN_HIT_TITLEBAR  1
#define WIN_HIT_CLOSE     2
#define WIN_HIT_MAXIMIZE  3
#define WIN_HIT_MINIMIZE  4
#define WIN_HIT_CONTENT   5
#define WIN_HIT_RESIZE_R  6   /* right edge  */
#define WIN_HIT_RESIZE_B  7   /* bottom edge */
#define WIN_HIT_RESIZE_BR 8   /* bottom-right corner */

/* ── Chrome colours ──────────────────────────────────────────────────────── */
#define WIN_C_TITLE_BG    RGB(0x38, 0x5B, 0xC8)
#define WIN_C_TITLE_FG    RGB(0xE0, 0xE0, 0xFF)
#define WIN_C_BORDER      RGB(0x44, 0x44, 0x66)
#define WIN_C_CONTENT     RGB(0x1A, 0x1A, 0x2E)
#define WIN_C_BTN_CLOSE   RGB(0xBB, 0x30, 0x30)
#define WIN_C_BTN_MAX     RGB(0x22, 0x88, 0x33)
#define WIN_C_BTN_MIN     RGB(0x99, 0x77, 0x22)

/* ── Window descriptor ───────────────────────────────────────────────────── */
typedef struct window_s window_t;

/*
 * Paint callback — invoked whenever the window content area needs redrawing.
 * Use win_content_rect() to get the drawable rect, then call fb_* / font_* freely.
 */
typedef void (*win_paint_fn)(window_t *win, void *userdata);

/*
 * Click callback — invoked when the user left-clicks inside the content area.
 * mx/my are absolute screen coordinates of the click.
 */
typedef void (*win_click_fn)(window_t *win, uint32_t mx, uint32_t my,
                             void *userdata);

/*
 * Close callback — return non-zero to allow closing, zero to veto it.
 * Useful for unsaved-change warnings.
 */
typedef int (*win_close_fn)(window_t *win, void *userdata);

/*
 * Scroll callback — invoked when the mouse wheel moves while this window is
 * focused.  delta < 0 = wheel up (scroll content up), delta > 0 = wheel down.
 */
typedef void (*win_scroll_fn)(window_t *win, int8_t delta, void *userdata);

struct window_s {
    int          active;
    int32_t      x, y;
    uint32_t     w, h;
    char         title[48];
    int          maximized;
    int          shaded;          /* collapsed to title bar only          */
    /* saved geometry for restore after maximize */
    int32_t      saved_x, saved_y;
    uint32_t     saved_w, saved_h;
    uint32_t     saved_h_shade;   /* full height saved while shaded       */
    win_paint_fn paint;
    void        *userdata;
    win_click_fn on_click;        /* optional: called on content-area click   */
    win_close_fn on_close;        /* optional: called before close destroys  */
    win_scroll_fn on_scroll;      /* optional: called on mouse-wheel event   */
};

/* ── Window manager lifecycle ────────────────────────────────────────────── */

/* Initialise the window manager (call once after fb_init). */
void wm_init(void);

/*
 * Create and immediately display a new window.
 * Returns a pointer to the slot, or NULL if WIN_MAX_WINDOWS is reached.
 * 'paint' may be NULL (content area will just be filled with WIN_C_CONTENT).
 */
window_t *win_create(int32_t x, int32_t y, uint32_t w, uint32_t h,
                     const char *title, win_paint_fn paint, void *userdata);

/* Close a window and repaint the scene behind it. */
void win_destroy(window_t *win);

/* ── Per-window drawing helpers ──────────────────────────────────────────── */

/* Redraw chrome + call paint callback. */
void win_draw(window_t *win);

/* Mark a window as focused for keyboard input routing. */
void win_focus(window_t *win);

/* Return non-zero if this window currently owns keyboard focus. */
int win_is_focused(const window_t *win);

/*
 * Get the pixel-space content rectangle inside the window
 * (below titlebar, inside border).  Use this in paint callbacks.
 */
void win_content_rect(const window_t *win,
                      uint32_t *x_out, uint32_t *y_out,
                      uint32_t *w_out, uint32_t *h_out);

/* Fill the entire content area with a solid colour. */
void win_fill(window_t *win, uint32_t rgb);

/* ── Layout operations ───────────────────────────────────────────────────── */

/* Toggle between maximized (full desktop) and restored state. */
void win_toggle_max(window_t *win);

/* Collapse the window to its title bar (shade) or restore it. */
void win_toggle_shade(window_t *win);

/* Translate window position by (dx, dy), clamping to keep titlebar visible. */
void win_move(window_t *win, int32_t dx, int32_t dy);

/* ── Scene management ────────────────────────────────────────────────────── */

/*
 * Repaint everything: desktop wallpaper → taskbar → all windows (callbacks)
 * → start menu overlay (if open).
 * Called automatically on close / maximize / drag; call manually when needed.
 */
void scene_repaint(void);

/* ── Window enumeration ─────────────────────────────────────────────────── */

/*
 * Call fn(win, userdata) for every currently active window, in paint order
 * (back to front).  Return value of fn is ignored.
 */
typedef void (*wm_win_iter_fn)(window_t *win, void *ud);
void wm_iter_windows(wm_win_iter_fn fn, void *ud);

/* Return the currently focused window, or NULL. */
window_t *wm_focused_window(void);

/* ── Mouse event dispatcher ──────────────────────────────────────────────── */

/*
 * Feed a raw mouse state into the window manager.
 *   mx, my    — current cursor screen position
 *   btn       — current button bitmask (MOUSE_BTN_*)
 *   prev_btn  — bitmask from the previous frame (for edge detection)
 *
 * Returns non-zero when the event was consumed by a window (close / drag /
 * maximize / click in content).  Returns 0 when nothing was hit, so the
 * caller can handle taskbar clicks etc.
 */
int wm_mouse_event(uint32_t mx, uint32_t my, uint8_t btn, uint8_t prev_btn);

/*
 * Dispatch a scroll-wheel tick to the currently focused window's on_scroll
 * callback (if registered).  delta < 0 = wheel up, delta > 0 = wheel down.
 */
void wm_scroll_event(int8_t delta);