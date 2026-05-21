#include "editor.h"
#include "window.h"
#include "fb.h"
#include "font.h"
#include "keyboard.h"
#include "vfs.h"

#define EDITOR_W               680
#define EDITOR_H               430
#define EDITOR_X                70
#define EDITOR_Y                30
#define EDITOR_TOOL_H           32
#define EDITOR_STATUS_H         18
#define EDITOR_PAD               8
#define EDITOR_BTN_H            20
#define EDITOR_SAVE_W           52
#define EDITOR_EXIT_W           52
#define EDITOR_WARN_W          420
#define EDITOR_WARN_H          116
#define EDITOR_WARN_BTN_H       22
#define EDITOR_WARN_CANCEL_W    60
#define EDITOR_WARN_SAVE_W     116
#define EDITOR_WARN_DROP_W     156

#define EDITOR_BG             RGB(0x10, 0x10, 0x1C)
#define EDITOR_PANEL_BG       RGB(0x18, 0x18, 0x2A)
#define EDITOR_TEXT_BG        RGB(0x0A, 0x0A, 0x12)
#define EDITOR_TEXT_FG        RGB(0xF0, 0xF0, 0xFF)
#define EDITOR_DIM_FG         RGB(0x88, 0x88, 0xAA)
#define EDITOR_OK_FG          RGB(0xA0, 0xFF, 0xA0)
#define EDITOR_ERR_FG         RGB(0xFF, 0xA0, 0x88)
#define EDITOR_BORDER         RGB(0x44, 0x44, 0x66)
#define EDITOR_BTN_BG         RGB(0x26, 0x26, 0x3C)
#define EDITOR_BTN_WARN       RGB(0x5A, 0x2A, 0x2A)
#define EDITOR_CURSOR         RGB(0x60, 0xA0, 0xFF)
#define EDITOR_OVERLAY        RGB(0x00, 0x00, 0x00)

typedef struct {
    int      node_idx;
    int      dirty;
    int      show_confirm;
    int      text_len;
    char     text[EDITOR_TEXT_MAX];
    char     title[48];
    char     status[96];
    uint32_t status_fg;
} editor_state_t;

static window_t       *s_win = NULL;
static editor_state_t  s_state;
static int             s_view_top = 0;  /* first visible line (scroll offset) */

static void ed_copy(char *dst, const char *src, int maxlen)
{
    int i = 0;
    while (i < maxlen - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void ed_set_status(const char *text, uint32_t fg)
{
    ed_copy(s_state.status, text, (int)sizeof(s_state.status));
    s_state.status_fg = fg;
}

static void ed_refresh_title(void)
{
    const vfs_node_t *node = vfs_node(s_state.node_idx);
    const char *name = node ? node->name : "Editor";
    int pos = 0;
    const char *prefix = "Editor: ";

    while (*prefix && pos < (int)sizeof(s_state.title) - 1)
        s_state.title[pos++] = *prefix++;
    while (*name && pos < (int)sizeof(s_state.title) - 1)
        s_state.title[pos++] = *name++;
    if (s_state.dirty && pos < (int)sizeof(s_state.title) - 2) {
        s_state.title[pos++] = ' ';
        s_state.title[pos++] = '*';
    }
    s_state.title[pos] = '\0';

    if (s_win)
        ed_copy(s_win->title, s_state.title, (int)sizeof(s_win->title));
}

static void ed_reset(void)
{
    s_state.node_idx = -1;
    s_state.dirty = 0;
    s_state.show_confirm = 0;
    s_state.text_len = 0;
    s_state.text[0] = '\0';
    s_state.title[0] = '\0';
    ed_set_status("", EDITOR_DIM_FG);
    s_view_top = 0;
    s_win = NULL;
}

static int ed_is_file(void)
{
    const vfs_node_t *node = vfs_node(s_state.node_idx);
    return node && node->type == VFS_FILE;
}

static int ed_is_text_node(const vfs_node_t *node)
{
    if (!node || node->type != VFS_FILE) return 0;
    return node->file_kind == VFS_KIND_TEXT
        || node->file_kind == VFS_KIND_CONFIG;
}

int editor_can_open(int node_idx)
{
    const vfs_node_t *node = vfs_node(node_idx);
    if (!ed_is_text_node(node)) return 0;
    return node->size < EDITOR_TEXT_MAX;
}

static void draw_button(uint32_t x, uint32_t y, uint32_t w,
                        const char *label, int warn)
{
    fb_fill_rect(x, y, w, (uint32_t)EDITOR_BTN_H,
                 warn ? EDITOR_BTN_WARN : EDITOR_BTN_BG);
    fb_draw_rect(x, y, w, (uint32_t)EDITOR_BTN_H, EDITOR_BORDER);
    font_puts_at(x + 8u, y + 2u, label, EDITOR_TEXT_FG);
}

static void draw_text_region(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    fb_fill_rect(x, y, w, h, EDITOR_TEXT_BG);
    fb_draw_rect(x, y, w, h, EDITOR_BORDER);

    uint32_t cols = w > 2u * EDITOR_PAD ? (w - 2u * EDITOR_PAD) / (uint32_t)FONT_W : 0u;
    uint32_t rows = h > 2u * EDITOR_PAD ? (h - 2u * EDITOR_PAD) / (uint32_t)FONT_H : 0u;
    if (!cols || !rows) return;

    uint32_t line = 0;   /* logical line in the file */
    uint32_t col  = 0;
    uint32_t px   = x + (uint32_t)EDITOR_PAD;
    uint32_t py   = y + (uint32_t)EDITOR_PAD;

    for (int i = 0; i < s_state.text_len; i++) {
        /* Compute visible row for current logical line */
        uint32_t vis = (line >= (uint32_t)s_view_top)
                       ? line - (uint32_t)s_view_top : ~0u;
        if (vis >= rows) break;

        char c = s_state.text[i];
        if (c == '\n') {
            line++;
            col = 0;
            continue;
        }
        if (col >= cols) {
            line++;
            col = 0;
            vis = (line >= (uint32_t)s_view_top)
                  ? line - (uint32_t)s_view_top : ~0u;
            if (vis >= rows) break;
        }
        if (line >= (uint32_t)s_view_top) {
            char glyph[2] = { c, '\0' };
            font_puts_at(px + col * (uint32_t)FONT_W,
                         py + vis * (uint32_t)FONT_H,
                         glyph, EDITOR_TEXT_FG);
        }
        col++;
    }

    /* Draw cursor at end of text */
    if (win_is_focused(s_win) && !s_state.show_confirm) {
        if (col >= cols) { line++; col = 0; }
        uint32_t vis = (line >= (uint32_t)s_view_top)
                       ? line - (uint32_t)s_view_top : ~0u;
        if (vis < rows)
            fb_fill_rect(px + col * (uint32_t)FONT_W,
                         py + vis * (uint32_t)FONT_H,
                         FONT_W, FONT_H, EDITOR_CURSOR);
    }
}

static void draw_confirm_overlay(window_t *win)
{
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);
    uint32_t ox = cx + (cw - (uint32_t)EDITOR_WARN_W) / 2u;
    uint32_t oy = cy + (ch - (uint32_t)EDITOR_WARN_H) / 2u;

    fb_fill_rect(cx, cy, cw, ch, EDITOR_OVERLAY);
    fb_fill_rect(ox, oy, (uint32_t)EDITOR_WARN_W, (uint32_t)EDITOR_WARN_H, EDITOR_PANEL_BG);
    fb_draw_rect(ox, oy, (uint32_t)EDITOR_WARN_W, (uint32_t)EDITOR_WARN_H, EDITOR_BORDER);

    font_puts_at(ox + 12u, oy + 12u, "Unsaved changes", EDITOR_TEXT_FG);
    font_puts_at(ox + 12u, oy + 34u,
                 "This file has unsaved changes.", EDITOR_DIM_FG);
    font_puts_at(ox + 12u, oy + 52u,
                 "Save before exiting the editor?", EDITOR_DIM_FG);

    uint32_t by = oy + (uint32_t)EDITOR_WARN_H - 32u;
    uint32_t bx = ox + 12u;
    draw_button(bx, by, (uint32_t)EDITOR_WARN_CANCEL_W, "Cancel", 0);
    bx += (uint32_t)EDITOR_WARN_CANCEL_W + 8u;
    draw_button(bx, by, (uint32_t)EDITOR_WARN_SAVE_W, "Save and Exit", 0);
    bx += (uint32_t)EDITOR_WARN_SAVE_W + 8u;
    draw_button(bx, by, (uint32_t)EDITOR_WARN_DROP_W, "Exit without saving", 1);
}

static int ed_save(void)
{
    if (!ed_is_file()) {
        ed_set_status("Save failed: no file is loaded.", EDITOR_ERR_FG);
        return 0;
    }

    if (vfs_write(s_state.node_idx, s_state.text, s_state.text_len) < 0) {
        ed_set_status("Save failed.", EDITOR_ERR_FG);
        return 0;
    }

    s_state.dirty = 0;
    ed_refresh_title();
    ed_set_status("Saved.", EDITOR_OK_FG);
    return 1;
}

static void ed_close_now(void)
{
    window_t *win = s_win;
    ed_reset();
    if (win)
        win_destroy(win);
}

static void ed_request_close(void)
{
    if (s_state.dirty) {
        s_state.show_confirm = 1;
        ed_set_status("Choose how to close the editor.", EDITOR_DIM_FG);
        if (s_win) win_draw(s_win);
        return;
    }
    ed_close_now();
}

static int ed_on_close(window_t *win, void *ud)
{
    (void)win;
    (void)ud;
    if (s_state.dirty) {
        s_state.show_confirm = 1;
        ed_set_status("Choose how to close the editor.", EDITOR_DIM_FG);
        if (s_win) win_draw(s_win);
        return 0;
    }
    ed_reset();
    return 1;
}

static void ed_scroll_cb(window_t *win, int8_t delta, void *ud)
{
    (void)win; (void)ud;
    s_view_top += (int)delta;
    if (s_view_top < 0) s_view_top = 0;
    win_draw(s_win);
}

static void editor_paint(window_t *win, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    fb_fill_rect(cx, cy, cw, ch, EDITOR_BG);
    fb_fill_rect(cx, cy, cw, (uint32_t)EDITOR_TOOL_H, EDITOR_PANEL_BG);
    fb_hline(cx, cy + (uint32_t)EDITOR_TOOL_H, cw, EDITOR_BORDER);

    draw_button(cx + 8u, cy + 6u, (uint32_t)EDITOR_SAVE_W, "Save", 0);
    draw_button(cx + 8u + (uint32_t)EDITOR_SAVE_W + 8u, cy + 6u,
                (uint32_t)EDITOR_EXIT_W, "Exit", 0);

    uint32_t text_x = cx + 8u;
    uint32_t text_y = cy + (uint32_t)EDITOR_TOOL_H + 8u;
    uint32_t text_w = cw - 16u;
    uint32_t text_h = ch - (uint32_t)EDITOR_TOOL_H - (uint32_t)EDITOR_STATUS_H - 16u;
    draw_text_region(text_x, text_y, text_w, text_h);

    fb_hline(cx + 1u, cy + ch - (uint32_t)EDITOR_STATUS_H - 4u, cw - 2u, EDITOR_BORDER);
    font_puts_at(cx + 8u, cy + ch - (uint32_t)EDITOR_STATUS_H,
                 s_state.status, s_state.status_fg);

    if (s_state.show_confirm)
        draw_confirm_overlay(win);
}

static int point_in(uint32_t x, uint32_t y, uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh)
{
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void editor_click(window_t *win, uint32_t mx, uint32_t my, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);
    if (mx < cx || my < cy || mx >= cx + cw || my >= cy + ch) return;

    uint32_t rx = mx - cx;
    uint32_t ry = my - cy;

    if (s_state.show_confirm) {
        uint32_t ox = (cw - (uint32_t)EDITOR_WARN_W) / 2u;
        uint32_t oy = (ch - (uint32_t)EDITOR_WARN_H) / 2u;
        uint32_t by = oy + (uint32_t)EDITOR_WARN_H - 32u;
        uint32_t bx = ox + 12u;

        if (point_in(rx, ry, bx, by, (uint32_t)EDITOR_WARN_CANCEL_W, (uint32_t)EDITOR_WARN_BTN_H)) {
            s_state.show_confirm = 0;
            ed_set_status("Exit cancelled.", EDITOR_DIM_FG);
        } else if (point_in(rx, ry, bx + (uint32_t)EDITOR_WARN_CANCEL_W + 8u, by,
                            (uint32_t)EDITOR_WARN_SAVE_W, (uint32_t)EDITOR_WARN_BTN_H)) {
            if (ed_save())
                ed_close_now();
        } else if (point_in(rx, ry,
                            bx + (uint32_t)EDITOR_WARN_CANCEL_W + 8u + (uint32_t)EDITOR_WARN_SAVE_W + 8u,
                            by, (uint32_t)EDITOR_WARN_DROP_W, (uint32_t)EDITOR_WARN_BTN_H)) {
            ed_close_now();
            return;
        }
        if (s_win) win_draw(s_win);
        return;
    }

    if (point_in(rx, ry, 8u, 6u, (uint32_t)EDITOR_SAVE_W, (uint32_t)EDITOR_BTN_H)) {
        ed_save();
        if (s_win) win_draw(s_win);
        return;
    }

    if (point_in(rx, ry, 8u + (uint32_t)EDITOR_SAVE_W + 8u, 6u,
                 (uint32_t)EDITOR_EXIT_W, (uint32_t)EDITOR_BTN_H)) {
        ed_request_close();
        return;
    }
}

static void ed_load_node(int node_idx)
{
    const vfs_node_t *node = vfs_node(node_idx);
    int n = node ? (int)node->size : 0;
    if (n >= EDITOR_TEXT_MAX) n = EDITOR_TEXT_MAX - 1;

    for (int i = 0; i < n; i++)
        s_state.text[i] = (char)node->data[i];
    s_state.text[n] = '\0';
    s_state.text_len = n;
    s_state.node_idx = node_idx;
    s_state.dirty = 0;
    s_state.show_confirm = 0;
    ed_refresh_title();
    ed_set_status("Editing file. Save to persist changes.", EDITOR_DIM_FG);
}

void editor_open(int node_idx)
{
    if (!editor_can_open(node_idx))
        return;

    if (s_win && s_win->active) {
        if (s_state.node_idx == node_idx) {
            win_focus(s_win);
            win_draw(s_win);
            return;
        }
        if (s_state.dirty) {
            win_focus(s_win);
            ed_set_status("Save or exit the current file first.", EDITOR_ERR_FG);
            win_draw(s_win);
            return;
        }
        ed_load_node(node_idx);
        win_focus(s_win);
        win_draw(s_win);
        return;
    }

    s_win = win_create(EDITOR_X, EDITOR_Y, EDITOR_W, EDITOR_H,
                       "Editor", editor_paint, NULL);
    if (!s_win) return;

    s_view_top = 0;
    s_win->on_click  = editor_click;
    s_win->on_close  = ed_on_close;
    s_win->on_scroll = ed_scroll_cb;
    ed_load_node(node_idx);
    win_focus(s_win);
    win_draw(s_win);
}

int editor_key(char c)
{
    if (!s_win || !s_win->active || !win_is_focused(s_win)) return 0;

    if (s_state.show_confirm) {
        if (c == KEY_ESCAPE) {
            s_state.show_confirm = 0;
            ed_set_status("Exit cancelled.", EDITOR_DIM_FG);
            win_draw(s_win);
        }
        return 1;
    }

    if (c == KEY_BACKSPACE) {
        if (s_state.text_len > 0) {
            s_state.text[--s_state.text_len] = '\0';
            s_state.dirty = 1;
            ed_refresh_title();
            ed_set_status("Modified.", EDITOR_DIM_FG);
        }
        win_draw(s_win);
        return 1;
    }

    if (c == KEY_ENTER) {
        if (s_state.text_len < EDITOR_TEXT_MAX - 1) {
            s_state.text[s_state.text_len++] = '\n';
            s_state.text[s_state.text_len] = '\0';
            s_state.dirty = 1;
            ed_refresh_title();
            ed_set_status("Modified.", EDITOR_DIM_FG);
        }
        win_draw(s_win);
        return 1;
    }

    if (c == KEY_TAB) {
        for (int i = 0; i < 4 && s_state.text_len < EDITOR_TEXT_MAX - 1; i++)
            s_state.text[s_state.text_len++] = ' ';
        s_state.text[s_state.text_len] = '\0';
        s_state.dirty = 1;
        ed_refresh_title();
        ed_set_status("Modified.", EDITOR_DIM_FG);
        win_draw(s_win);
        return 1;
    }

    if ((unsigned char)c >= 0x20 && (unsigned char)c <= 0x7E) {
        if (s_state.text_len < EDITOR_TEXT_MAX - 1) {
            s_state.text[s_state.text_len++] = c;
            s_state.text[s_state.text_len] = '\0';
            s_state.dirty = 1;
            ed_refresh_title();
            ed_set_status("Modified.", EDITOR_DIM_FG);
        }
        win_draw(s_win);
        return 1;
    }

    return 1;
}
