#include "cursor.h"
#include "fb.h"

/*
 * 11×16 arrow cursor bitmap.
 * Each row is an 11-bit mask stored in a uint16_t (MSB = left-most column).
 * Values: 0 = transparent, 1 = white fill, 2 = black outline.
 *
 * Visual (. transparent, W white, B black):
 *   B..........
 *   BB.........
 *   BWB........
 *   BWWB.......
 *   BWWWB......
 *   BWWWWB.....
 *   BWWWWWB....
 *   BWWWWWWB...
 *   BWWWWBBBB..
 *   BWWWB......
 *   BWWBWB.....
 *   BWB..WB....
 *   BB....WB...
 *   B......WB..
 *   ........BB.
 *   ..........B
 */
static const uint8_t cursor_shape[CURSOR_H][CURSOR_W] = {
    { 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 2, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 2, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 2, 1, 1, 2, 0, 0, 0, 0, 0, 0, 0 },
    { 2, 1, 1, 1, 2, 0, 0, 0, 0, 0, 0 },
    { 2, 1, 1, 1, 1, 2, 0, 0, 0, 0, 0 },
    { 2, 1, 1, 1, 1, 1, 2, 0, 0, 0, 0 },
    { 2, 1, 1, 1, 1, 1, 1, 2, 0, 0, 0 },
    { 2, 1, 1, 1, 1, 2, 2, 2, 2, 0, 0 },
    { 2, 1, 1, 1, 2, 0, 0, 0, 0, 0, 0 },
    { 2, 1, 1, 2, 1, 2, 0, 0, 0, 0, 0 },
    { 2, 1, 2, 0, 0, 1, 2, 0, 0, 0, 0 },
    { 2, 2, 0, 0, 0, 0, 1, 2, 0, 0, 0 },
    { 2, 0, 0, 0, 0, 0, 0, 1, 2, 0, 0 },
    { 0, 0, 0, 0, 0, 0, 0, 0, 2, 2, 0 },
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2 },
};

static uint32_t s_x, s_y;
static uint32_t s_saved[CURSOR_H][CURSOR_W];
static int      s_drawn = 0;    /* 1 if save buffer is valid */

/* Sub-pixel accumulators — absorb fractional deltas so the cursor feels
 * smooth even when QEMU scales the SDL/GTK window.  The sensitivity
 * divisor (SENS_DIV) converts PS/2 counts to guest pixels:
 *   1  = 1:1  (right for zoom-to-fit=off, 1 guest px = 1 host px)
 *   2  = halve speed  (if the window is 2× the guest resolution)
 * Adjust SENS_DIV if the cursor still feels too fast or too slow. */
#define SENS_DIV  1

static int32_t s_acc_x = 0;
static int32_t s_acc_y = 0;

void cursor_init(uint32_t x, uint32_t y)
{
    s_x = x;
    s_y = y;
    s_drawn = 0;
}

void cursor_erase(void)
{
    if (!s_drawn) return;
    uint32_t W = fb_width();
    uint32_t H = fb_height();
    for (int row = 0; row < CURSOR_H; row++) {
        uint32_t py = s_y + (uint32_t)row;
        if (py >= H) break;
        for (int col = 0; col < CURSOR_W; col++) {
            uint32_t px = s_x + (uint32_t)col;
            if (px >= W) break;
            fb_put_pixel(px, py, s_saved[row][col]);
        }
    }
    s_drawn = 0;
}

void cursor_draw(void)
{
    uint32_t W = fb_width();
    uint32_t H = fb_height();
    /* Save background pixels */
    for (int row = 0; row < CURSOR_H; row++) {
        uint32_t py = s_y + (uint32_t)row;
        if (py >= H) { for (int c = 0; c < CURSOR_W; c++) s_saved[row][c] = 0; continue; }
        for (int col = 0; col < CURSOR_W; col++) {
            uint32_t px = s_x + (uint32_t)col;
            s_saved[row][col] = (px < W) ? fb_get_pixel(px, py) : 0;
        }
    }
    s_drawn = 1;
    /* Draw sprite */
    for (int row = 0; row < CURSOR_H; row++) {
        uint32_t py = s_y + (uint32_t)row;
        if (py >= H) break;
        for (int col = 0; col < CURSOR_W; col++) {
            uint32_t px = s_x + (uint32_t)col;
            if (px >= W) break;
            uint8_t v = cursor_shape[row][col];
            if (v == 1) fb_put_pixel(px, py, RGB(0xFF, 0xFF, 0xFF));
            else if (v == 2) fb_put_pixel(px, py, RGB(0x00, 0x00, 0x00));
        }
    }
}

void cursor_move(int16_t dx, int16_t dy)
{
    uint32_t W = fb_width();
    uint32_t H = fb_height();

    /* Accumulate deltas and apply sensitivity divisor.
     * The remainder stays in the accumulator so sub-pixel motion
     * is never lost — important for slow/precise movements. */
    s_acc_x += (int32_t)dx;
    s_acc_y -= (int32_t)dy;   /* PS/2 Y axis is inverted */

    int32_t step_x = s_acc_x / SENS_DIV;
    int32_t step_y = s_acc_y / SENS_DIV;
    s_acc_x -= step_x * SENS_DIV;
    s_acc_y -= step_y * SENS_DIV;

    int32_t nx = (int32_t)s_x + step_x;
    int32_t ny = (int32_t)s_y + step_y;
    if (nx < 0) nx = 0;
    if (ny < 0) ny = 0;
    if ((uint32_t)nx >= W) nx = (int32_t)(W - 1);
    if ((uint32_t)ny >= H) ny = (int32_t)(H - 1);
    s_x = (uint32_t)nx;
    s_y = (uint32_t)ny;
}

uint32_t cursor_x(void) { return s_x; }
uint32_t cursor_y(void) { return s_y; }
