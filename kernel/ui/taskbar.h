#pragma once
#include <stdint.h>

/*
 * taskbar.h — Bottom taskbar
 *
 * Layout (left → right):
 *   [ Start ]  |  [ pinned app buttons ... ]  |  [ clock area ]
 *
 *  ┌────────────────────────────────────────────────────────────┐
 *  │ ▪ MelonOS │  Terminal   Files   Settings   Diag │  00:00:00 UTC  │
 *  └────────────────────────────────────────────────────────────┘
 */

#define TASKBAR_H        28     /* total height in pixels          */
#define TASKBAR_BTN_W    88     /* width of each pinned-app button */
#define TASKBAR_PADDING   6     /* left/right inner padding        */
#define TASKBAR_START_W  72     /* width of the start button       */

/* Colours */
#define TASKBAR_BG       RGB(0x12, 0x12, 0x20)
#define TASKBAR_BORDER   RGB(0x44, 0x44, 0x66)
#define TASKBAR_START_BG RGB(0x38, 0x5B, 0xC8)
#define TASKBAR_BTN_BG   RGB(0x28, 0x28, 0x3E)
#define TASKBAR_BTN_HOV  RGB(0x3A, 0x3A, 0x55)
#define TASKBAR_FG       RGB(0xE0, 0xE0, 0xFF)
#define TASKBAR_FG_DIM   RGB(0x88, 0x88, 0xAA)
#define TASKBAR_CLOCK_FG RGB(0xCC, 0xFF, 0xCC)

/* Draw the full taskbar at the bottom of the screen. */
void taskbar_draw(void);

/*
 * Returns non-zero if screen position (x, y) falls within the start button.
 * Used by the main event loop for click detection.
 */
int taskbar_hit_start(uint32_t x, uint32_t y);

/*
 * Returns non-zero if (x, y) falls within the Terminal pinned-app button.
 */
int taskbar_hit_terminal(uint32_t x, uint32_t y);

/*
 * Returns non-zero if (x, y) falls within the Files pinned-app button.
 */
int taskbar_hit_files(uint32_t x, uint32_t y);

/*
 * Returns non-zero if (x, y) falls within the Settings pinned-app button.
 */
int taskbar_hit_settings(uint32_t x, uint32_t y);

/*
 * Returns non-zero if (x, y) falls within the Diagnostics pinned-app button.
 */
int taskbar_hit_diag(uint32_t x, uint32_t y);

/*
 * Returns non-zero if (x, y) falls within the Task Manager pinned-app button.
 */
int taskbar_hit_taskman(uint32_t x, uint32_t y);

/*
 * Returns non-zero if (x, y) falls within the network tray zone.
 * Clicking this area opens the network info popup.
 */
int taskbar_hit_net(uint32_t x, uint32_t y);

/*
 * Returns non-zero if (x, y) falls within the clock zone (right side of tray).
 */
int taskbar_hit_clock(uint32_t x, uint32_t y);

/*
 * Redraw only the clock zone (right side of the tray).
 * Call this every second from the main event loop for a live clock.
 */
void taskbar_draw_clock(void);

/*
 * Hit-test the running-apps strip (between pinned buttons and tray).
 * Returns the window_t* that was clicked, or NULL.
 * Also handles focus — call win_focus() on the returned window.
 */
struct window_s *taskbar_hit_running_app(uint32_t x, uint32_t y);
