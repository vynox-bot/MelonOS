#pragma once
#include <stdint.h>

/* ── Notification types ──────────────────────────────────────────────────── */
#define NOTIFY_INFO  0   /* blue dot  — general information */
#define NOTIFY_OK    1   /* green dot — success             */
#define NOTIFY_WARN  2   /* yellow dot — warning            */
#define NOTIFY_ERR   3   /* red dot  — error                */

/*
 * Push a notification popup.  It appears in the bottom-right corner, above
 * the taskbar, and auto-dismisses after ~4 seconds.  Up to NOTIFY_MAX
 * notifications are stacked; the oldest is dropped when the queue is full.
 *
 *   type  — one of NOTIFY_INFO / NOTIFY_OK / NOTIFY_WARN / NOTIFY_ERR
 *   title — short bold label  (e.g. "Package installed")
 *   body  — optional one-line detail  (pass "" or NULL for none)
 */
void notify_push(int type, const char *title, const char *body);

/*
 * Advance notification timers.  Call once per timer tick from the main loop.
 * When a notification expires it is automatically discarded; if any expired
 * this frame, notify_tick() triggers a scene_repaint() to clean up the popup.
 */
void notify_tick(uint32_t elapsed_ticks);

/*
 * Paint all active notifications onto the screen.  Call at the very end of
 * scene_repaint(), after all windows have been drawn, so popups appear on top.
 */
void notify_draw(void);
