#pragma once
#include <stdint.h>

/*
 * alttab.h — Alt+Tab window switcher overlay
 *
 * Usage:
 *   - Call alttab_trigger() when Ctrl+Tab is detected in the key handler.
 *     Each call cycles the selection to the next window.
 *   - Call alttab_tick() every iteration of the main event loop.
 *     When Ctrl is released it commits focus and clears the overlay.
 *   - Use alttab_active() to suppress normal key dispatch while the
 *     switcher is visible.
 */

/* Show or cycle the switcher overlay.  Call when Ctrl+Tab is pressed. */
void alttab_trigger(void);

/*
 * Tick: detects Alt key release.  When Alt is no longer held it commits
 * focus to the selected window and closes the overlay.
 * Call unconditionally every main-loop iteration after keyboard_update().
 */
void alttab_tick(void);

/* Returns non-zero while the switcher overlay is visible. */
int alttab_active(void);
