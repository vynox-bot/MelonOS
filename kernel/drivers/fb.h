#pragma once
#include <stdint.h>
#include <stddef.h>
#include "boot_info.h"

/*
 * fb.h — Framebuffer driver
 *
 * Provides a clean drawing API over the VBE linear framebuffer.
 * Colours are always passed as packed 32-bit RGB: 0x00RRGGBB.
 */

/* ── Colour helpers ──────────────────────────────────────────────────────── */
#define RGB(r, g, b)   ((uint32_t)(((r) << 16) | ((g) << 8) | (b)))

#define COLOR_BLACK    RGB(0x00, 0x00, 0x00)
#define COLOR_WHITE    RGB(0xFF, 0xFF, 0xFF)
#define COLOR_RED      RGB(0xFF, 0x00, 0x00)
#define COLOR_GREEN    RGB(0x00, 0xFF, 0x00)
#define COLOR_BLUE     RGB(0x00, 0x00, 0xFF)
#define COLOR_CYAN     RGB(0x00, 0xFF, 0xFF)
#define COLOR_MAGENTA  RGB(0xFF, 0x00, 0xFF)
#define COLOR_YELLOW   RGB(0xFF, 0xFF, 0x00)
#define COLOR_LGRAY    RGB(0xC0, 0xC0, 0xC0)
#define COLOR_DGRAY    RGB(0x40, 0x40, 0x40)

/* ── State access ────────────────────────────────────────────────────────── */
uint32_t fb_width(void);
uint32_t fb_height(void);
volatile uint8_t *fb_raw(void);    /* direct pointer to start of framebuffer */
uint32_t fb_pitch(void);           /* bytes per scanline                      */
uint32_t fb_bpp(void);             /* bytes per pixel (3 or 4)               */

/* ── Clip region control ─────────────────────────────────────────────────── */

/* Restrict subsequent drawing to the given screen-space rectangle. */
void fb_set_clip_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h);

/* Reset clipping so drawing covers the entire screen again. */
void fb_reset_clip(void);

/* ── Initialisation — must be called before any drawing ─────────────────── */
void fb_init(const boot_info_t *info);

/* ── Primitives ──────────────────────────────────────────────────────────── */

/* Write a single pixel at (x, y). Out-of-bounds writes are silently ignored. */
void fb_put_pixel(uint32_t x, uint32_t y, uint32_t rgb);

/* Read a pixel colour back from the framebuffer (returns 0 for out-of-bounds). */
uint32_t fb_get_pixel(uint32_t x, uint32_t y);

/* Fill a filled axis-aligned rectangle. Clipped to screen bounds. */
void fb_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb);

/* Draw a 1-pixel-wide rectangle outline. */
void fb_draw_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb);

/* Horizontal and vertical lines (inclusive endpoints). */
void fb_hline(uint32_t x, uint32_t y, uint32_t len, uint32_t rgb);
void fb_vline(uint32_t x, uint32_t y, uint32_t len, uint32_t rgb);

/* Clear the entire screen to a solid colour. */
void fb_clear(uint32_t rgb);

/*
 * Switch the display to a new resolution using the Bochs/QEMU VBE interface
 * (I/O ports 0x1CE / 0x1CF).  Works from long mode without BIOS trampoline.
 * Updates internal width/height/pitch.  Clears the framebuffer.
 * Returns 1 on success, 0 if the hardware didn't ack the mode.
 */
int fb_set_resolution(uint32_t w, uint32_t h);
