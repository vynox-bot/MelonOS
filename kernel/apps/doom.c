#include "doom.h"

#include "doomgeneric_shim.h"
#include "fb.h"
#include "font.h"
#include "vfs.h"
#include "window.h"

#define DOOM_WIN_W    704u
#define DOOM_WIN_H    500u
#define DOOM_WIN_X     48
#define DOOM_WIN_Y     36

#define DOOM_BG        RGB(0x10, 0x08, 0x08)
#define DOOM_PANEL_BG  RGB(0x1A, 0x10, 0x10)
#define DOOM_BORDER    RGB(0x72, 0x26, 0x1C)
#define DOOM_FG        RGB(0xF0, 0xDE, 0xCF)
#define DOOM_DIM       RGB(0xAE, 0x96, 0x8A)
#define DOOM_WARN      RGB(0xF0, 0x9A, 0x72)
#define DOOM_OK        RGB(0x9A, 0xE0, 0x8C)

static window_t *s_win = (window_t *)0;
static char s_iwad_path[96] = "";
static uint32_t s_last_frame_counter = 0;
static uint8_t s_last_capture = 0;

static void doom_copy(char *dst, const char *src, int maxlen)
{
    int i = 0;
    while (i < maxlen - 1 && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int doom_slen(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

static int doom_streq(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b)
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static void doom_append(char *dst, int *len, int maxlen, const char *src)
{
    while (*src && *len < maxlen - 1)
        dst[(*len)++] = *src++;
    dst[*len] = '\0';
}

static const char *bool_text(int value)
{
    return value ? "yes" : "no";
}

static void draw_status_line(uint32_t x, uint32_t y,
                             const char *label, const char *value,
                             uint32_t value_color)
{
    char line[128];
    int len = 0;

    line[0] = '\0';
    doom_append(line, &len, (int)sizeof(line), label);
    doom_append(line, &len, (int)sizeof(line), ": ");
    doom_append(line, &len, (int)sizeof(line), value);
    font_puts_at(x, y, line, DOOM_DIM);
    font_puts_at(x + (uint32_t)(doom_slen(label) + 2) * FONT_W, y, value, value_color);
}

static void find_first_wad(void)
{
    int dir = vfs_find_dir("/wads");
    int items[16];
    int count;

    s_iwad_path[0] = '\0';
    if (dir < 0)
        return;

    count = vfs_list(dir, items, 16);
    for (int i = 0; i < count; i++) {
        const vfs_node_t *node = vfs_node(items[i]);
        int pos = 0;

        if (!node || node->type != VFS_FILE || node->file_kind != VFS_KIND_WAD)
            continue;

        doom_append(s_iwad_path, &pos, (int)sizeof(s_iwad_path), "/wads/");
        doom_append(s_iwad_path, &pos, (int)sizeof(s_iwad_path), node->name);
        return;
    }
}

static void draw_placeholder(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    fb_fill_rect(x, y, w, h, RGB(0x08, 0x04, 0x04));
    fb_draw_rect(x, y, w, h, DOOM_BORDER);

    if (!s_iwad_path[0]) {
        /* No WAD file found — show instructions. */
        font_puts_at(x + 16, y + 16, "No IWAD found", DOOM_WARN);
        font_puts_at(x + 16, y + 40, "Place a .wad file (e.g. doom1.wad,", DOOM_DIM);
        font_puts_at(x + 16, y + 56, "freedoom1.wad) in assets/wads/ and", DOOM_DIM);
        font_puts_at(x + 16, y + 72, "rebuild with: make clean && make", DOOM_DIM);
        return;
    }

    if (doomgeneric_shim_has_error()) {
        /* Engine reported a fatal error. */
        font_puts_at(x + 16, y + 16, "Doom engine error:", DOOM_WARN);
        font_puts_at(x + 16, y + 40, doomgeneric_shim_error_msg(), DOOM_WARN);
        return;
    }

    font_puts_at(x + 16, y + 16, "Doom surface ready", DOOM_FG);
    font_puts_at(x + 16, y + 40, "Frame output will appear here once the", DOOM_DIM);
    font_puts_at(x + 16, y + 56, "engine is linked and starts drawing.", DOOM_DIM);
}

static void draw_frame(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    const uint32_t *pixels;
    uint32_t src_w, src_h;

    pixels = doomgeneric_shim_framebuffer(&src_w, &src_h);
    if (!pixels || !src_w || !src_h) {
        draw_placeholder(x, y, w, h);
        return;
    }

    /* No fill before the pixel loop — it covers every pixel already.
     * Skipping this prevents the dark flash between frames. */
    for (uint32_t dy = 0; dy < h; dy++) {
        uint32_t sy = (dy * src_h) / h;
        for (uint32_t dx = 0; dx < w; dx++) {
            uint32_t sx = (dx * src_w) / w;
            fb_put_pixel(x + dx, y + dy, pixels[sy * src_w + sx]);
        }
    }
}

static int doom_on_close(window_t *win, void *ud)
{
    (void)win;
    (void)ud;
    doomgeneric_shim_set_capture_input(0);
    s_last_capture = 0;
    s_win = (window_t *)0;
    return 1;
}

static void doom_paint(window_t *win, void *ud)
{
    uint32_t cx, cy, cw, ch;
    uint32_t status_h = 88;
    uint32_t frame_x, frame_y, frame_w, frame_h;
    char title[48];
    char value[96];

    (void)ud;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    if (ch <= status_h + 16) {
        fb_fill_rect(cx, cy, cw, ch, DOOM_BG);
        draw_placeholder(cx + 8, cy + 8, cw > 16 ? cw - 16 : cw, ch > 16 ? ch - 16 : ch);
        return;
    }

    frame_x = cx + 8;
    frame_y = cy + 8;
    frame_w = cw > 16 ? cw - 16 : cw;
    frame_h = ch - status_h - 16;

    /* Only paint the thin margins around the frame (8px) — the frame itself
     * overwrites every pixel, so filling the whole content first would flash. */
    fb_fill_rect(cx, cy, cw, 8, DOOM_BG);                          /* top */
    fb_fill_rect(cx, cy, 8, ch, DOOM_BG);                          /* left */
    fb_fill_rect(cx + cw - 8, cy, 8, ch, DOOM_BG);                 /* right */
    fb_fill_rect(cx, cy + frame_y - cy + frame_h, cw,
                 ch - (frame_y - cy + frame_h), DOOM_BG);           /* bottom gap */

    draw_frame(frame_x, frame_y, frame_w, frame_h);

    fb_fill_rect(cx + 8, cy + ch - status_h, cw > 16 ? cw - 16 : cw, status_h - 8, DOOM_PANEL_BG);
    fb_draw_rect(cx + 8, cy + ch - status_h, cw > 16 ? cw - 16 : cw, status_h - 8, DOOM_BORDER);

    doomgeneric_shim_get_title(title, (int)sizeof(title));
    draw_status_line(cx + 18, cy + ch - status_h + 10, "Title", title, DOOM_FG);
    draw_status_line(cx + 18, cy + ch - status_h + 28, "Engine linked",
                     bool_text(doomgeneric_shim_engine_linked()),
                     doomgeneric_shim_engine_linked() ? DOOM_OK : DOOM_WARN);

    if (doomgeneric_shim_has_error()) {
        draw_status_line(cx + 18, cy + ch - status_h + 46, "Status",
                         "ERROR", DOOM_WARN);
    } else {
        draw_status_line(cx + 18, cy + ch - status_h + 46, "Engine started",
                         bool_text(doomgeneric_shim_started()),
                         doomgeneric_shim_started() ? DOOM_OK : DOOM_WARN);
    }
    draw_status_line(cx + 18, cy + ch - status_h + 64, "Input capture",
                     bool_text(doomgeneric_shim_capture_input()),
                     doomgeneric_shim_capture_input() ? DOOM_OK : DOOM_DIM);

    if (s_iwad_path[0])
        doom_copy(value, s_iwad_path, (int)sizeof(value));
    else
        doom_copy(value, "no WAD in assets/wads/", (int)sizeof(value));
    font_puts_at(cx + 330, cy + ch - status_h + 28, "IWAD", DOOM_DIM);
    font_puts_at(cx + 330, cy + ch - status_h + 46, value, s_iwad_path[0] ? DOOM_FG : DOOM_WARN);
}

void doom_open(void)
{
    find_first_wad();
    doom_open_wad(s_iwad_path);
}

void doom_open_wad(const char *vfs_path)
{
    if (vfs_path && vfs_path[0] && vfs_path != s_iwad_path)
        doom_copy(s_iwad_path, vfs_path, (int)sizeof(s_iwad_path));

    /* If the engine is already running, just focus the window. */
    if (s_win && s_win->active && s_win->paint == doom_paint) {
        win_focus(s_win);
        win_draw(s_win);
        return;
    }

    s_win = win_create(DOOM_WIN_X, DOOM_WIN_Y, DOOM_WIN_W, DOOM_WIN_H,
                       "Doom", doom_paint, (void *)0);
    if (!s_win)
        return;

    s_win->on_close = doom_on_close;
    win_focus(s_win);

    /* Draw a loading screen now — WAD is read from disk before the engine
     * starts, which can take several seconds on slow PIO ATA. */
    if (s_iwad_path[0]) {
        uint32_t cx, cy, cw, ch;
        win_content_rect(s_win, &cx, &cy, &cw, &ch);
        fb_fill_rect(cx, cy, cw, ch, DOOM_BG);
        font_puts_at(cx + 20, cy + 20, "Loading DOOM...", DOOM_FG);
        font_puts_at(cx + 20, cy + 44, "Reading WAD from disk, please wait.", DOOM_DIM);
        font_puts_at(cx + 20, cy + 62, s_iwad_path, DOOM_DIM);
    }

    /* Only start the engine if we have a WAD file.  Without one the engine
     * immediately calls I_Error("Game not found") which previously froze the
     * entire OS event loop. */
    if (s_iwad_path[0])
        doomgeneric_shim_start(s_iwad_path);

    win_draw(s_win);
}

void doom_tick(uint32_t elapsed_ticks)
{
    uint32_t frame_counter;
    char title[48];
    int capture;
    int title_changed;

    (void)elapsed_ticks;

    if (!s_win || !s_win->active || s_win->paint != doom_paint) {
        doomgeneric_shim_set_capture_input(0);
        s_last_capture = 0;
        return;
    }

    capture = win_is_focused(s_win);
    doomgeneric_shim_set_capture_input(capture);
    doomgeneric_shim_tick();
    doomgeneric_shim_run_frame();

    /* If the engine hit a fatal error, release input capture and force a
     * repaint so the error message shows in the placeholder area. */
    if (doomgeneric_shim_has_error()) {
        doomgeneric_shim_set_capture_input(0);
        s_last_capture = 0;
        win_draw(s_win);
        return;
    }

    doomgeneric_shim_get_title(title, (int)sizeof(title));
    title_changed = !doom_streq(s_win->title, title);
    doom_copy(s_win->title, title, (int)sizeof(s_win->title));

    frame_counter = doomgeneric_shim_frame_counter();
    if (frame_counter != s_last_frame_counter
        || capture != (int)s_last_capture
        || title_changed) {
        s_last_frame_counter = frame_counter;
        s_last_capture = (uint8_t)capture;
        win_draw(s_win);
    }
}

int doom_consumes_text_input(void)
{
    return s_win && s_win->active && s_win->paint == doom_paint && win_is_focused(s_win);
}