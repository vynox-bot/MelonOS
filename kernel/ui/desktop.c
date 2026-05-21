#include "desktop.h"
#include "fb.h"
#include "font.h"
#include "taskbar.h"
#include "vfs.h"
#include "terminal.h"
#include "files.h"
#include "browser.h"
#include "doom.h"
#include "regedit.h"

/*
 * Theme table: each row is { r0, g0, b0, dr, dg, db } where the gradient
 * colour at column x is: r = r0 + (x * dr) / W  (same for g, b).
 */
static const uint8_t s_themes[5][6] = {
    {0x0A, 0x10, 0x28, 0x08, 0x14, 0x1A},  /* 0: Navy/Teal (default) */
    {0x18, 0x08, 0x30, 0x10, 0x04, 0x10},  /* 1: Indigo              */
    {0x08, 0x18, 0x10, 0x04, 0x14, 0x06},  /* 2: Forest              */
    {0x28, 0x08, 0x10, 0x14, 0x04, 0x06},  /* 3: Crimson             */
    {0x10, 0x10, 0x18, 0x08, 0x08, 0x0C},  /* 4: Charcoal            */
};

static const char *s_theme_names[5] = {
    "Navy", "Indigo", "Forest", "Crimson", "Charcoal"
};

static int s_theme = 0;  /* current theme index */

/* ── Gradient row cache ──────────────────────────────────────────────────── */
#define GRAD_MAX_W  2048u
static uint32_t s_grad_row[GRAD_MAX_W];   /* packed 0xFFRRGGBB per column  */
static uint32_t s_grad_W     = 0;         /* width the cache was built for  */
static int      s_grad_theme = -1;        /* theme when cache was last built */

static void grad_cache_build(uint32_t W)
{
    if (W > GRAD_MAX_W) W = GRAD_MAX_W;
    const uint8_t *t = s_themes[s_theme];
    for (uint32_t x = 0; x < W; x++) {
        uint8_t r = t[0] + (uint8_t)((x * t[3]) / W);
        uint8_t g = t[1] + (uint8_t)((x * t[4]) / W);
        uint8_t b = t[2] + (uint8_t)((x * t[5]) / W);
        /* Pack as BGRX (little-endian) matching the 32bpp framebuffer layout */
        s_grad_row[x] = (uint32_t)b | ((uint32_t)g << 8) | ((uint32_t)r << 16) | 0xFF000000u;
    }
    s_grad_W     = W;
    s_grad_theme = s_theme;
}

static int streq(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static int theme_index_from_name(const char *name)
{
    for (int i = 0; i < 5; i++)
        if (streq(name, s_theme_names[i]))
            return i;
    return -1;
}

static void write_theme_config(void)
{
    int idx = vfs_find_file("/system/desktop.cfg");
    if (idx < 0) return;

    char buf[VFS_DATA_MAX];
    int pos = 0;
    const char *p1 = "wallpaper=";
    const char *p2 = "\naccent=Blue\ntaskbar=visible\n";

    while (*p1 && pos < VFS_DATA_MAX - 1)
        buf[pos++] = *p1++;
    for (const char *name = s_theme_names[s_theme]; *name && pos < VFS_DATA_MAX - 1; name++)
        buf[pos++] = *name;
    while (*p2 && pos < VFS_DATA_MAX - 1)
        buf[pos++] = *p2++;
    buf[pos] = '\0';

    vfs_write(idx, buf, pos);
}

void desktop_load_config(void)
{
    int idx = vfs_find_file("/system/desktop.cfg");
    if (idx < 0) return;

    char buf[VFS_DATA_MAX + 1];
    int n = vfs_read(idx, buf, VFS_DATA_MAX);
    if (n <= 0) return;
    if (n >= VFS_DATA_MAX) n = VFS_DATA_MAX - 1;
    buf[n] = '\0';

    const char *key = "wallpaper=";
    int match = 1;
    for (int i = 0; key[i]; i++) {
        if (buf[i] != key[i]) {
            match = 0;
            break;
        }
    }
    if (!match) return;

    char name[16];
    int i = 0;
    int p = 10;
    while (buf[p] && buf[p] != '\n' && i < (int)sizeof(name) - 1)
        name[i++] = buf[p++];
    name[i] = '\0';

    int theme = theme_index_from_name(name);
    if (theme >= 0)
        s_theme = theme;
}

int desktop_get_theme(void)
{
    return s_theme;
}

void desktop_set_theme(int theme)
{
    if (theme >= 0 && theme < 5) {
        s_theme = theme;
        write_theme_config();
    }
}

/* Compute gradient colour for column x in a display of width W.
 * Still used by desktop_draw_region when no 32bpp fast-path is available. */
static uint32_t col_for_x(uint32_t x, uint32_t W)
{
    const uint8_t *t = s_themes[s_theme];
    uint8_t r = t[0] + (uint8_t)((x * t[3]) / W);
    uint8_t g = t[1] + (uint8_t)((x * t[4]) / W);
    uint8_t b = t[2] + (uint8_t)((x * t[5]) / W);
    return RGB(r, g, b);
}

void desktop_draw(void)
{
    uint32_t W  = fb_width();
    uint32_t H  = fb_height();
    uint32_t dh = H - TASKBAR_H;   /* desktop area above taskbar */

    /* Rebuild gradient cache if theme or resolution changed */
    if (s_grad_W != W || s_grad_theme != s_theme)
        grad_cache_build(W);

    /* Draw gradient row-by-row: sequential writes are cache-friendly and
     * avoid W separate fb_vline calls with strided (column-wise) access. */
    uint32_t draw_w = (W < GRAD_MAX_W) ? W : GRAD_MAX_W;
    volatile uint8_t *fb_base = fb_raw();
    uint32_t pitch             = fb_pitch();
    uint32_t bpp               = fb_bpp();
    if (bpp == 4) {
        for (uint32_t row = 0; row < dh; row++) {
            volatile uint32_t *p = (volatile uint32_t *)(fb_base + row * pitch);
            const uint32_t    *src = s_grad_row;
            for (uint32_t x = draw_w; x; x--)
                *p++ = *src++;
        }
    } else {
        /* Fallback for non-32bpp */
        for (uint32_t x = 0; x < W; x++)
            fb_vline(x, 0, dh, col_for_x(x, W));
    }

    /* Subtle 1-px dot grid */
    for (uint32_t y = 16; y < dh; y += 24)
        for (uint32_t x = 16; x < W; x += 24)
            fb_put_pixel(x, y, RGB(0x30, 0x40, 0x60));

    /* Desktop icons */
    desktop_draw_icons();

    taskbar_draw();
}

/*
 * Repaint a sub-rectangle of the wallpaper (gradient + dot grid).
 * Does NOT redraw the taskbar.  Coordinates are clamped to the desktop area.
 */
void desktop_draw_region(int32_t rx, int32_t ry, uint32_t rw, uint32_t rh)
{
    uint32_t W  = fb_width();
    uint32_t H  = fb_height();
    uint32_t dh = H - TASKBAR_H;

    int32_t x0 = rx < 0 ? 0 : rx;
    int32_t y0 = ry < 0 ? 0 : ry;
    int32_t x1 = rx + (int32_t)rw; if (x1 > (int32_t)W)  x1 = (int32_t)W;
    int32_t y1 = ry + (int32_t)rh; if (y1 > (int32_t)dh) y1 = (int32_t)dh;
    if (x0 >= x1 || y0 >= y1) return;

    uint32_t ux0 = (uint32_t)x0, ux1 = (uint32_t)x1;
    uint32_t uy0 = (uint32_t)y0, uy1 = (uint32_t)y1;
    uint32_t run  = ux1 - ux0;

    /* Rebuild cache if stale */
    if (s_grad_W != W || s_grad_theme != s_theme)
        grad_cache_build(W);

    volatile uint8_t *fb_base = fb_raw();
    uint32_t pitch             = fb_pitch();
    uint32_t bpp               = fb_bpp();
    if (bpp == 4 && ux0 < GRAD_MAX_W) {
        uint32_t safe_run = (ux1 <= GRAD_MAX_W) ? run : GRAD_MAX_W - ux0;
        for (uint32_t row = uy0; row < (uint32_t)y1; row++) {
            volatile uint32_t *p   = (volatile uint32_t *)(fb_base + row * pitch + ux0 * 4u);
            const uint32_t    *src = s_grad_row + ux0;
            for (uint32_t i = safe_run; i; i--)
                *p++ = *src++;
        }
    } else {
        /* Fallback: column-by-column */
        for (uint32_t x = ux0; x < ux1; x++)
            fb_vline(x, uy0, uy1 - uy0, col_for_x(x, W));
    }

    /* Dot grid — only dots that fall inside the region */
    for (uint32_t gy = 16; gy < dh; gy += 24) {
        if (gy < uy0 || gy >= (uint32_t)y1) continue;
        for (uint32_t gx = 16; gx < W; gx += 24) {
            if (gx < ux0 || gx >= ux1) continue;
            fb_put_pixel(gx, gy, RGB(0x30, 0x40, 0x60));
        }
    }

    /* Desktop icons — always repaint so they survive dirty-region redraws
     * (e.g. when a window is dragged over them). */
    desktop_draw_icons();
}

/* ── Desktop icons ───────────────────────────────────────────────────────── */
/*
 * Icons are arranged in a single column on the left edge of the desktop,
 * starting at (ICON_MARGIN, ICON_MARGIN), spaced ICON_STRIDE apart.
 * Each icon is ICON_W × ICON_H pixels with a label below.
 */
#define ICON_MARGIN  20
#define ICON_W       64
#define ICON_H       56
#define ICON_LABEL_H 16
#define ICON_STRIDE  (ICON_H + ICON_LABEL_H + 12)

#define ICON_BG      RGB(0x20, 0x30, 0x50)
#define ICON_BORDER  RGB(0x50, 0x70, 0xA0)
#define ICON_HL      RGB(0x60, 0x90, 0xFF)
#define ICON_FG      RGB(0xFF, 0xFF, 0xFF)
#define ICON_FG_DIM  RGB(0xCC, 0xCC, 0xFF)

/* Icon descriptors */
static const struct {
    const char *label;
    /* two-char glyph drawn large in the icon box */
    const char *glyph;
    uint32_t    glyph_color;
} s_icons[] = {
    { "Terminal", ">_",  RGB(0x80, 0xFF, 0x80) },
    { "Files",    "[F]", RGB(0xFF, 0xE0, 0x60) },
    { "Browser",  "(B)", RGB(0x60, 0xC0, 0xFF) },
    { "Doom",     "D!",  RGB(0xFF, 0x50, 0x30) },
};
#define ICON_COUNT  ((int)(sizeof(s_icons) / sizeof(s_icons[0])))

/* Returns the top-left y of icon i */
static int icon_y(int i) { return ICON_MARGIN + i * ICON_STRIDE; }

void desktop_draw_icons(void)
{
    for (int i = 0; i < ICON_COUNT; i++) {
        int x = ICON_MARGIN;
        int y = icon_y(i);

        /* Box background + border */
        fb_fill_rect(x, y, ICON_W, ICON_H, ICON_BG);
        fb_draw_rect(x, y, ICON_W, ICON_H, ICON_BORDER);
        /* Subtle top highlight */
        fb_hline(x + 2, y + 1, ICON_W - 4, ICON_HL);

        /* Large glyph centered in box — glyph is typically 2-3 chars */
        /* Measure label width: FONT_W * strlen */
        int glyph_len = 0;
        for (const char *g = s_icons[i].glyph; *g; g++) glyph_len++;
        int gx = x + (ICON_W - glyph_len * FONT_W) / 2;
        int gy = y + (ICON_H - FONT_H) / 2;
        font_puts_at(gx, gy, s_icons[i].glyph, s_icons[i].glyph_color);

        /* Label centered below box */
        int label_len = 0;
        for (const char *l = s_icons[i].label; *l; l++) label_len++;
        int lx = x + (ICON_W - label_len * FONT_W) / 2;
        int ly = y + ICON_H + 2;
        font_puts_at(lx, ly, s_icons[i].label, ICON_FG);
    }
}

int desktop_icon_hit(uint32_t cx, uint32_t cy)
{
    for (int i = 0; i < ICON_COUNT; i++) {
        uint32_t ix = (uint32_t)ICON_MARGIN;
        uint32_t iy = (uint32_t)icon_y(i);
        if (cx >= ix && cx < ix + ICON_W &&
            cy >= iy && cy < iy + ICON_H + ICON_LABEL_H)
            return i;
    }
    return -1;
}

void desktop_icon_launch(int idx)
{
    if (idx < 0 || idx >= ICON_COUNT) return;
    regedit_maybe_shutdown();
    switch (idx) {
        case 0: terminal_open(); break;
        case 1: files_open();    break;
        case 2: browser_open();  break;
        case 3: doom_open();     break;
    }
}

/* Double-click detection: call on every left-click.
 * Returns 1 if a double-click was detected and an app was launched. */
int desktop_icon_dblclick(uint32_t cx, uint32_t cy, uint32_t tick)
{
    static int      s_last_icon = -1;
    static uint32_t s_last_tick = 0;
    #define DBLCLICK_TICKS 80u   /* ~800 ms at 10 ms/tick */

    int idx = desktop_icon_hit(cx, cy);
    if (idx < 0) {
        s_last_icon = -1;
        return 0;
    }

    if (idx == s_last_icon && (tick - s_last_tick) <= DBLCLICK_TICKS) {
        /* Double-click! */
        s_last_icon = -1;
        s_last_tick = 0;
        desktop_icon_launch(idx);
        return 1;
    }

    /* First click — record and wait */
    s_last_icon = idx;
    s_last_tick = tick;
    return 0;
}