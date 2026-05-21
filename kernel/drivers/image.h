#pragma once
#include <stdint.h>

/*
 * image.h — PPM / BMP image renderer
 *
 * Both functions decode their respective formats from a raw byte buffer
 * and blit the image to the framebuffer centred on screen.
 *
 * Supported formats:
 *   PPM — P6 (binary RGB, maxval ≤ 255)
 *   BMP — 24-bit uncompressed (BITMAPINFOHEADER, top-down or bottom-up)
 *
 * Returns 0 on success, -1 if the data is malformed or the format is
 * unsupported.
 */

/* Draw a PPM image (P3 ASCII or P6 binary) centred on screen. */
int image_draw_ppm(const uint8_t *data, uint32_t size);

/* Same, but each source pixel is drawn as a scale×scale block. */
int image_draw_ppm_scaled(const uint8_t *data, uint32_t size, uint32_t scale);

/* Draw an uncompressed 24-bit BMP image centred on screen. */
int image_draw_bmp(const uint8_t *data, uint32_t size);

/*
 * Boot sequence — call in order:
 *   image_boot_init()         — black screen + title header (after fb_init)
 *   image_boot_log(msg)       — print one "[  OK  ] msg" line
 *   image_boot_log_fail(msg)  — print one "[FAILED] msg" line
 *   image_boot_finish()       — melon logo + jingle
 *
 * Legacy alias still available:
 */
void image_boot_splash(void);      /* legacy: init+finish in one call */
void image_boot_init(void);
void image_boot_set_steps(int total);   /* call after init, before first log */
void image_boot_log(const char *msg);
void image_boot_log_fail(const char *msg);
void image_boot_finish(void);
