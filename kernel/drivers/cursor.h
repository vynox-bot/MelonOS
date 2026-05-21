#pragma once
#include <stdint.h>

#define CURSOR_W  11
#define CURSOR_H  16

/* Initialise cursor at screen position (x, y). Does NOT draw yet. */
void cursor_init(uint32_t x, uint32_t y);

/*
 * Restore the pixels saved by the last cursor_draw().
 * Call this BEFORE drawing anything that would be obscured by the cursor.
 */
void cursor_erase(void);

/*
 * Save the pixels under the cursor hotspot, then paint the arrow sprite.
 * Call this AFTER all other scene drawing is done for this frame.
 */
void cursor_draw(void);

/* Move cursor by (dx, dy), clamping to screen bounds. */
void cursor_move(int16_t dx, int16_t dy);

uint32_t cursor_x(void);
uint32_t cursor_y(void);
