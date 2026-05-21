#pragma once
#include <stdint.h>

/*
 * font.h — 8×16 bitmap font renderer
 *
 * Renders text directly onto the framebuffer using fb_put_pixel().
 * Must call fb_init() before using any function here.
 *
 * Font:   8 pixels wide, 16 pixels tall.
 * Cursor: a simple (col, row) in character cells that advances
 *         automatically on fb_putchar() / fb_puts().
 */

#define FONT_W  8
#define FONT_H  16

/* Set the foreground text colour (default: white). */
void font_set_color(uint32_t rgb);

/* Set background colour drawn behind each glyph (default: transparent = 0). *
 * Pass transparent = 1 to skip drawing background pixels.                    */
void font_set_bg(uint32_t rgb, int transparent);

/* Place the text cursor at a pixel position. */
void font_move(uint32_t px_x, uint32_t px_y);

/* Draw one character at the current cursor position and advance it. */
void font_putchar(char c);

/* Draw a null-terminated string, honouring '\n'. */
void font_puts(const char *s);

/* Draw a string at an explicit pixel position (does not move main cursor). */
void font_puts_at(uint32_t x, uint32_t y, const char *s, uint32_t fg);

/* Draw a string centred horizontally at pixel row y. */
void font_puts_centered(uint32_t y, const char *s, uint32_t fg);
