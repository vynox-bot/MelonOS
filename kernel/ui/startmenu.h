#pragma once
#include <stdint.h>

/* ── Layout constants ─────────────────────────────────────────────────────── */
#define SM_W          180        /* panel width                       */
#define SM_HEADER_H    26        /* header row height                 */
#define SM_SEARCH_H    22        /* search input row height           */
#define SM_ITEM_H      22        /* height of each menu item row      */
#define SM_DIVIDER_H    4        /* height of a separator stripe      */
#define SM_NUM_ITEMS    7        /* terminal, files, settings, diagnostics, registry, browser, doom */
#define SM_TOTAL_H  (SM_HEADER_H + SM_SEARCH_H + SM_DIVIDER_H + \
                     SM_NUM_ITEMS * SM_ITEM_H + SM_DIVIDER_H + 2 * SM_ITEM_H)

/* ── Colours ──────────────────────────────────────────────────────────────── */
#define SM_BG          RGB(0x16, 0x16, 0x28)
#define SM_HEADER_BG   RGB(0x38, 0x5B, 0xC8)
#define SM_DIVIDER_CLR RGB(0x2A, 0x2A, 0x44)
#define SM_BORDER      RGB(0x44, 0x44, 0x66)
#define SM_ITEM_HOV    RGB(0x28, 0x38, 0x70)
#define SM_FG          RGB(0xE0, 0xE0, 0xFF)
#define SM_FG_DIM      RGB(0x88, 0x88, 0xAA)
#define SM_FG_POWER    RGB(0xFF, 0x88, 0x88)
#define SM_FG_RESTART  RGB(0xFF, 0xCC, 0x66)

/*
 * Open the start menu: saves pixels underneath and draws the panel.
 * If already open, re-draws only (no double-save).
 */
void startmenu_open(void);

/*
 * Close the start menu: restores the pixels that were saved when opening.
 */
void startmenu_close(void);

/* Returns non-zero when the menu is visible. */
int startmenu_is_open(void);

/*
 * Hit-test a screen coordinate against the menu panel.
 * Returns non-zero if (x, y) is inside the menu rectangle.
 */
int startmenu_hit(uint32_t x, uint32_t y);

/*
 * Handle a left-click at (x, y) while the menu is open.
 * Closes the menu and executes the associated action.
 */
void startmenu_click(uint32_t x, uint32_t y);

/*
 * Re-draw the menu panel onto whatever is currently on screen
 * WITHOUT saving the pixels underneath.  Used by scene_repaint()
 * after the desktop and windows have already been redrawn.
 */
void startmenu_redraw(void);

/*
 * Feed a key character to the start menu search box.
 * Printable characters are appended; backspace removes the last char;
 * Enter launches the first matching item; Escape closes the menu.
 * Returns non-zero if the key was consumed.
 */
int startmenu_key(char c);
