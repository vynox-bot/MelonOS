#include "files.h"
#include "window.h"
#include "fb.h"
#include "font.h"
#include "keyboard.h"
#include "editor.h"
#include "browser.h"
#include "terminal.h"
#include "vfs.h"
#include "wad.h"
#include "doom.h"
#include "process.h"
#include "console.h"

#define FILES_W           620
#define FILES_H           380
#define FILES_X            90
#define FILES_Y            40
#define FILES_SIDE_W      250
#define FILES_ROW_H        20
#define FILES_HEAD_H       24
#define FILES_MAX_ITEMS    24
#define FILES_PREVIEW_CH   15
#define FILES_PREVIEW_CW   40
#define FILES_BTN_W        76
#define FILES_BTN_H        20
#define FILES_BTN_GAP       8
#define FILES_TOOLBAR_H    34
#define FILES_INPUT_H      36
#define FILES_STATUS_H     18
#define FILES_INPUT_MAX   (VFS_NAME_MAX - 1)

#define FILES_BG          RGB(0x12, 0x12, 0x20)
#define FILES_SIDE_BG     RGB(0x17, 0x17, 0x2A)
#define FILES_HDR_BG      RGB(0x20, 0x20, 0x36)
#define FILES_SEL_BG      RGB(0x2A, 0x42, 0x78)
#define FILES_BORDER      RGB(0x44, 0x44, 0x66)
#define FILES_FG          RGB(0xE0, 0xE0, 0xFF)
#define FILES_FG_DIM      RGB(0x88, 0x88, 0xAA)
#define FILES_DIR_FG      RGB(0x8C, 0xC8, 0xFF)
#define FILES_TEXT_FG     RGB(0xE0, 0xE0, 0xFF)
#define FILES_CFG_FG      RGB(0xFF, 0xD0, 0x7A)
#define FILES_APP_FG      RGB(0x9E, 0xF0, 0xA8)
#define FILES_DATA_FG     RGB(0xD0, 0xA8, 0xFF)
#define FILES_WAD_FG      RGB(0xFF, 0x8C, 0x5A)
#define FILES_OK_FG       RGB(0xA0, 0xFF, 0xA0)
#define FILES_ERR_FG      RGB(0xFF, 0xA0, 0x88)
#define FILES_BTN_BG      RGB(0x24, 0x24, 0x3A)
#define FILES_BTN_DIS     RGB(0x18, 0x18, 0x24)
#define FILES_INPUT_BG    RGB(0x0B, 0x0B, 0x12)
#define FILES_INPUT_BR    RGB(0x5A, 0x72, 0xB0)

typedef enum {
    FILES_INPUT_NONE = 0,
    FILES_INPUT_NEW_FILE,
    FILES_INPUT_RENAME,
} files_input_mode_t;

typedef struct {
    int                dir_idx;
    int                selected_idx;
    int                items[FILES_MAX_ITEMS];
    int                item_count;
    files_input_mode_t input_mode;
    char               input[FILES_INPUT_MAX + 1];
    int                input_len;
    char               status[96];
    uint32_t           status_fg;
} files_state_t;

static window_t      *s_win = NULL;
static files_state_t  s_state;

static void fs_copy(char *dst, const char *src, int maxlen)
{
    int i = 0;
    while (i < maxlen - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static int fs_len(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static void fs_append(char *dst, int *len, int maxlen, const char *src)
{
    while (*len < maxlen - 1 && *src)
        dst[(*len)++] = *src++;
    dst[*len] = '\0';
}

static void fs_append_u32(char *dst, int *len, int maxlen, uint32_t value)
{
    char tmp[11];
    int pos = 0;

    if (value == 0) {
        if (*len < maxlen - 1) {
            dst[(*len)++] = '0';
            dst[*len] = '\0';
        }
        return;
    }

    while (value && pos < (int)sizeof(tmp)) {
        tmp[pos++] = (char)('0' + (value % 10u));
        value /= 10u;
    }
    while (pos > 0 && *len < maxlen - 1)
        dst[(*len)++] = tmp[--pos];
    dst[*len] = '\0';
}

static void set_status(const char *text, uint32_t fg)
{
    fs_copy(s_state.status, text, (int)sizeof(s_state.status));
    s_state.status_fg = fg;
}

static void build_path(int idx, char *out, int maxlen)
{
    char parts[12][32];
    int count = 0;
    out[0] = '\0';

    while (idx > 0 && count < 12) {
        const vfs_node_t *n = vfs_node(idx);
        if (!n) break;
        fs_copy(parts[count++], n->name, 32);
        idx = n->parent;
    }

    if (count == 0) {
        fs_copy(out, "/", maxlen);
        return;
    }

    int pos = 0;
    out[pos++] = '/';
    out[pos] = '\0';
    for (int i = count - 1; i >= 0; i--) {
        fs_append(out, &pos, maxlen, parts[i]);
        if (i > 0)
            fs_append(out, &pos, maxlen, "/");
    }
}

static int list_has_parent(void)
{
    return s_state.dir_idx != vfs_root();
}

static void refresh_listing(int keep_selection)
{
    int selected = keep_selection ? s_state.selected_idx : -1;

    s_state.item_count = vfs_list(s_state.dir_idx, s_state.items, FILES_MAX_ITEMS);
    if (s_state.item_count < 0)
        s_state.item_count = 0;
    if (s_state.item_count > FILES_MAX_ITEMS)
        s_state.item_count = FILES_MAX_ITEMS;

    if (selected >= 0) {
        const vfs_node_t *sel = vfs_node(selected);
        if (!sel || sel->parent != s_state.dir_idx)
            selected = -1;
    }
    s_state.selected_idx = selected;
}

static int visible_rows_for_height(uint32_t ch)
{
    if (ch <= (uint32_t)FILES_HEAD_H) return 0;

    int rows = (int)((ch - (uint32_t)FILES_HEAD_H) / (uint32_t)FILES_ROW_H);
    int max_rows = FILES_MAX_ITEMS + (list_has_parent() ? 1 : 0);
    return rows < max_rows ? rows : max_rows;
}

static int row_at(uint32_t rel_x, uint32_t rel_y, uint32_t ch)
{
    if (rel_x >= (uint32_t)FILES_SIDE_W) return -1;
    if (rel_y < (uint32_t)FILES_HEAD_H) return -1;

    int row = (int)((rel_y - (uint32_t)FILES_HEAD_H) / (uint32_t)FILES_ROW_H);
    if (row < 0 || row >= visible_rows_for_height(ch)) return -1;
    return row;
}

static int node_for_row(int row)
{
    if (row < 0) return -1;
    if (list_has_parent()) {
        if (row == 0) return -2;
        row--;
    }
    if (row >= s_state.item_count) return -1;
    return s_state.items[row];
}

static int selection_is_node(void)
{
    return s_state.selected_idx >= 0 && vfs_node(s_state.selected_idx) != NULL;
}

/* Return 1 if name ends with ext (case-insensitive, ext includes the dot). */
static int name_has_ext(const char *name, const char *ext)
{
    int nlen = 0; while (name[nlen]) nlen++;
    int elen = 0; while (ext[elen])  elen++;
    if (nlen < elen) return 0;
    for (int i = 0; i < elen; i++) {
        char a = name[nlen - elen + i];
        char b = ext[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return 1;
}

#define FILES_HTML_FG  RGB(0xFF, 0x80, 0x40)   /* orange  — HTML files  */
#define FILES_MS_FG    RGB(0xC0, 0x80, 0xFF)   /* violet  — MelonScript */

static uint32_t file_kind_color(const vfs_node_t *node)
{
    if (!node) return FILES_FG_DIM;
    if (node->type == VFS_DIR) return FILES_DIR_FG;

    if (name_has_ext(node->name, ".html") || name_has_ext(node->name, ".htm"))
        return FILES_HTML_FG;
    if (name_has_ext(node->name, ".ms"))
        return FILES_MS_FG;

    switch (node->file_kind) {
    case VFS_KIND_CONFIG: return FILES_CFG_FG;
    case VFS_KIND_APP:    return FILES_APP_FG;
    case VFS_KIND_DATA:   return FILES_DATA_FG;
    case VFS_KIND_WAD:    return FILES_WAD_FG;
    case VFS_KIND_TEXT:   return FILES_TEXT_FG;
    default:              return FILES_FG;
    }
}

static const char *file_kind_tag(const vfs_node_t *node)
{
    if (!node) return "---";
    if (node->type == VFS_DIR) return "DIR";

    if (name_has_ext(node->name, ".html") || name_has_ext(node->name, ".htm"))
        return "HTML";
    if (name_has_ext(node->name, ".ms"))
        return " MS ";

    switch (node->file_kind) {
    case VFS_KIND_CONFIG: return "CFG ";
    case VFS_KIND_APP:    return "APP ";
    case VFS_KIND_DATA:   return "DAT ";
    case VFS_KIND_WAD:    return "WAD ";
    case VFS_KIND_TEXT:   return "TXT ";
    default:              return "FILE";
    }
}

static const char *file_kind_title(const vfs_node_t *node)
{
    if (!node) return "Unknown";
    if (node->type == VFS_DIR) return "Directory";

    if (name_has_ext(node->name, ".html") || name_has_ext(node->name, ".htm"))
        return "HTML Document";
    if (name_has_ext(node->name, ".ms"))
        return "MelonScript";

    switch (node->file_kind) {
    case VFS_KIND_CONFIG: return "Config File";
    case VFS_KIND_APP:    return "Application";
    case VFS_KIND_DATA:   return "Data File";
    case VFS_KIND_WAD:    return "WAD Archive File";
    case VFS_KIND_TEXT:   return "Text File";
    default:              return "File";
    }
}

static int file_kind_is_text_preview(const vfs_node_t *node)
{
    if (!node || node->type != VFS_FILE) return 0;
    return node->file_kind == VFS_KIND_TEXT
        || node->file_kind == VFS_KIND_CONFIG;
}

static int selection_is_editable_file(void)
{
    return editor_can_open(s_state.selected_idx);
}

static void draw_box(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t fill)
{
    fb_fill_rect(x, y, w, h, fill);
    fb_draw_rect(x, y, w, h, FILES_BORDER);
}

static void draw_button(uint32_t x, uint32_t y, const char *label, int enabled)
{
    uint32_t bg = enabled ? FILES_BTN_BG : FILES_BTN_DIS;
    uint32_t fg = enabled ? FILES_FG : FILES_FG_DIM;
    fb_fill_rect(x, y, (uint32_t)FILES_BTN_W, (uint32_t)FILES_BTN_H, bg);
    fb_draw_rect(x, y, (uint32_t)FILES_BTN_W, (uint32_t)FILES_BTN_H, FILES_BORDER);
    font_puts_at(x + 8u, y + 2u, label, fg);
}

static void draw_wrapped_text(uint32_t x, uint32_t y, const char *text,
                              uint32_t max_chars, uint32_t max_lines)
{
    uint32_t line = 0;
    char buf[FILES_PREVIEW_CW + 1];

    while (*text && line < max_lines) {
        int n = 0;
        while (*text && *text != '\n' && n < (int)max_chars)
            buf[n++] = *text++;
        buf[n] = '\0';

        font_puts_at(x, y + line * (uint32_t)FONT_H, buf, FILES_FG);
        line++;
        if (*text == '\n') text++;
    }
}

static void draw_wad_preview(uint32_t px, uint32_t body_y, uint32_t status_y,
                             const vfs_node_t *sel)
{
    wad_info_t info;
    uint32_t text_y = body_y + 48u;
    uint32_t text_bottom = status_y > 6u ? status_y - 6u : status_y;
    uint32_t max_lines = text_bottom > text_y
        ? (text_bottom - text_y) / (uint32_t)FONT_H
        : 0u;

    font_puts_at(px + 8u, body_y + 24u, "WAD Archive File", FILES_WAD_FG);
    font_puts_at(px + 8u, body_y + 40u, "Double-click to launch in Doom.", FILES_OK_FG);
    if (wad_read_info(s_state.selected_idx, &info) < 0 || !info.valid) {
        font_puts_at(px + 8u, text_y,
                     "Invalid or incomplete WAD header.", FILES_ERR_FG);
        return;
    }

    char line[96];
    int pos = 0;
    fs_copy(line, "Type: ", (int)sizeof(line));
    pos = fs_len(line);
    fs_append(line, &pos, (int)sizeof(line), info.magic);
    fs_append(line, &pos, (int)sizeof(line), "  Lumps: ");
    fs_append_u32(line, &pos, (int)sizeof(line), info.lump_count);
    font_puts_at(px + 8u, text_y, line, FILES_FG);

    pos = 0;
    fs_copy(line, "Directory offset: ", (int)sizeof(line));
    pos = fs_len(line);
    fs_append_u32(line, &pos, (int)sizeof(line), info.directory_offset);
    fs_append(line, &pos, (int)sizeof(line), "  Size: ");
    fs_append_u32(line, &pos, (int)sizeof(line), sel->size);
    fs_append(line, &pos, (int)sizeof(line), " bytes");
    font_puts_at(px + 8u, text_y + (uint32_t)FONT_H, line, FILES_FG_DIM);

    if (max_lines <= 2u)
        return;

    if (info.truncated_directory) {
        font_puts_at(px + 8u, text_y + 2u * (uint32_t)FONT_H,
                     "Directory table is truncated.", FILES_ERR_FG);
        return;
    }

    font_puts_at(px + 8u, text_y + 2u * (uint32_t)FONT_H,
                 "First lumps:", FILES_FG_DIM);

    uint32_t preview_rows = max_lines - 3u;
    if (preview_rows > 5u)
        preview_rows = 5u;

    for (uint32_t i = 0; i < preview_rows && i < info.lump_count; i++) {
        wad_lump_t lump;
        if (wad_read_lump(s_state.selected_idx, i, &lump) < 0)
            break;

        pos = 0;
        line[0] = '\0';
        fs_append(line, &pos, (int)sizeof(line), lump.name[0] ? lump.name : "<empty>");
        fs_append(line, &pos, (int)sizeof(line), "  @ ");
        fs_append_u32(line, &pos, (int)sizeof(line), lump.offset);
        fs_append(line, &pos, (int)sizeof(line), "  size ");
        fs_append_u32(line, &pos, (int)sizeof(line), lump.size);
        font_puts_at(px + 8u, text_y + (3u + i) * (uint32_t)FONT_H, line, FILES_FG);
    }
}

static void begin_input(files_input_mode_t mode)
{
    s_state.input_mode = mode;
    s_state.input_len = 0;
    s_state.input[0] = '\0';

    if (mode == FILES_INPUT_NEW_FILE) {
        fs_copy(s_state.input, "new.txt", FILES_INPUT_MAX + 1);
        s_state.input_len = fs_len(s_state.input);
        set_status("Creating a new file in the current folder.", FILES_FG_DIM);
    } else if (mode == FILES_INPUT_RENAME) {
        const vfs_node_t *sel = vfs_node(s_state.selected_idx);
        if (sel) {
            fs_copy(s_state.input, sel->name, FILES_INPUT_MAX + 1);
            s_state.input_len = fs_len(s_state.input);
        }
        set_status("Renaming the selected item.", FILES_FG_DIM);
    }
}

static void end_input(void)
{
    s_state.input_mode = FILES_INPUT_NONE;
    s_state.input_len = 0;
    s_state.input[0] = '\0';
}

static void delete_selected(void)
{
    if (!selection_is_node()) {
        set_status("Select an item to delete.", FILES_ERR_FG);
        return;
    }

    if (vfs_delete(s_state.selected_idx) == 0) {
        refresh_listing(0);
        set_status("Item deleted.", FILES_OK_FG);
    } else {
        set_status("Delete failed.", FILES_ERR_FG);
    }
}

static int button_hit(uint32_t rel_x, uint32_t rel_y)
{
    uint32_t btn_y = 20u;
    if (rel_y < btn_y || rel_y >= btn_y + (uint32_t)FILES_BTN_H)
        return -1;

    for (int i = 0; i < 4; i++) {
        uint32_t bx = (uint32_t)FILES_SIDE_W + 20u
                    + (uint32_t)i * ((uint32_t)FILES_BTN_W + (uint32_t)FILES_BTN_GAP);
        if (rel_x >= bx && rel_x < bx + (uint32_t)FILES_BTN_W)
            return i;
    }
    return -1;
}

static void files_paint(window_t *win, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    fb_fill_rect(cx, cy, cw, ch, FILES_BG);

    fb_fill_rect(cx, cy, (uint32_t)FILES_SIDE_W, ch, FILES_SIDE_BG);
    fb_fill_rect(cx, cy, (uint32_t)FILES_SIDE_W, (uint32_t)FILES_HEAD_H, FILES_HDR_BG);
    fb_vline(cx + (uint32_t)FILES_SIDE_W, cy, ch, FILES_BORDER);
    fb_hline(cx, cy + (uint32_t)FILES_HEAD_H, (uint32_t)FILES_SIDE_W, FILES_BORDER);

    char path[160];
    build_path(s_state.dir_idx, path, 160);
    font_puts_at(cx + 6u, cy + 4u, path, FILES_FG);

    int max_rows = visible_rows_for_height(ch);
    int row_base = 0;
    if (list_has_parent()) {
        uint32_t ry = cy + (uint32_t)FILES_HEAD_H;
        if (s_state.selected_idx == -2)
            fb_fill_rect(cx + 1u, ry + 1u, (uint32_t)FILES_SIDE_W - 2u,
                         (uint32_t)FILES_ROW_H - 1u, FILES_SEL_BG);
        font_puts_at(cx + 8u, ry + 2u, "UP", FILES_DIR_FG);
        font_puts_at(cx + 40u, ry + 2u, "..", FILES_DIR_FG);
        row_base = 1;
    }

    for (int i = 0; i < s_state.item_count && i + row_base < max_rows; i++) {
        const vfs_node_t *n = vfs_node(s_state.items[i]);
        if (!n) continue;

        uint32_t ry = cy + (uint32_t)FILES_HEAD_H
                    + (uint32_t)(i + row_base) * (uint32_t)FILES_ROW_H;
        if (s_state.selected_idx == s_state.items[i])
            fb_fill_rect(cx + 1u, ry + 1u, (uint32_t)FILES_SIDE_W - 2u,
                         (uint32_t)FILES_ROW_H - 1u, FILES_SEL_BG);

        font_puts_at(cx + 8u, ry + 2u, file_kind_tag(n), file_kind_color(n));
        font_puts_at(cx + 40u, ry + 2u, n->name, file_kind_color(n));
    }

    uint32_t px = cx + (uint32_t)FILES_SIDE_W + 12u;
    uint32_t py = cy + 12u;
    uint32_t pw = cw - (uint32_t)FILES_SIDE_W - 24u;
    uint32_t ph = ch - 24u;

    draw_box(px, py, pw, ph, RGB(0x0E, 0x0E, 0x18));

    draw_button(px + 8u, py + 8u, "New File", 1);
    draw_button(px + 8u + (uint32_t)(FILES_BTN_W + FILES_BTN_GAP), py + 8u,
                "Rename", selection_is_node());
    draw_button(px + 8u + 2u * (uint32_t)(FILES_BTN_W + FILES_BTN_GAP), py + 8u,
                "Delete", selection_is_node());
    draw_button(px + 8u + 3u * (uint32_t)(FILES_BTN_W + FILES_BTN_GAP), py + 8u,
                "Edit", selection_is_editable_file());

    uint32_t status_y = py + ph - (uint32_t)FILES_STATUS_H;
    uint32_t body_y = py + (uint32_t)FILES_TOOLBAR_H;
    if (s_state.input_mode != FILES_INPUT_NONE) {
        const char *title = (s_state.input_mode == FILES_INPUT_NEW_FILE)
            ? "New file name"
            : "Rename item to";

        font_puts_at(px + 8u, body_y, title, FILES_FG_DIM);
        fb_fill_rect(px + 8u, body_y + 16u, pw - 16u, 18u, FILES_INPUT_BG);
        fb_draw_rect(px + 8u, body_y + 16u, pw - 16u, 18u, FILES_INPUT_BR);
        font_puts_at(px + 12u, body_y + 17u, s_state.input, FILES_FG);

        uint32_t cur_x = px + 12u + (uint32_t)s_state.input_len * (uint32_t)FONT_W;
        if (cur_x + FONT_W < px + pw - 8u)
            fb_fill_rect(cur_x, body_y + 17u, FONT_W, FONT_H, FILES_OK_FG);

        font_puts_at(px + 8u, body_y + 18u + (uint32_t)FONT_H,
                     "Enter=confirm  Esc=cancel", FILES_FG_DIM);
        body_y += (uint32_t)FILES_INPUT_H;
    }

    if (body_y > py + 4u)
        fb_hline(px + 1u, body_y - 4u, pw - 2u, FILES_BORDER);

    if (s_state.selected_idx == -1) {
        font_puts_at(px + 8u, body_y + 4u,
                     "Select a file or folder from the left pane.",
                     FILES_FG_DIM);
    } else if (s_state.selected_idx == -2) {
        font_puts_at(px + 8u, body_y + 4u, "Parent Directory", FILES_DIR_FG);
        font_puts_at(px + 8u, body_y + 24u,
                     "Open this entry to go up one level.", FILES_FG_DIM);
    } else {
        const vfs_node_t *sel = vfs_node(s_state.selected_idx);
        if (sel) {
            font_puts_at(px + 8u, body_y + 4u, sel->name,
                         file_kind_color(sel));

            if (sel->type == VFS_DIR) {
                font_puts_at(px + 8u, body_y + 24u, file_kind_title(sel), FILES_FG_DIM);
                font_puts_at(px + 8u, body_y + 44u,
                             "Click the folder again to open it.", FILES_FG_DIM);
                font_puts_at(px + 8u, body_y + 64u,
                             "Rename and Delete also work on folders.", FILES_FG_DIM);
            } else {
                char buf[VFS_DATA_MAX + 1];
                int n = vfs_read(s_state.selected_idx, buf, VFS_DATA_MAX);
                if (n < 0) n = 0;
                if (n >= VFS_DATA_MAX) n = VFS_DATA_MAX - 1;
                buf[n] = '\0';
                uint32_t text_y = body_y + 48u;
                uint32_t text_bottom = status_y > 6u ? status_y - 6u : status_y;
                uint32_t max_lines = text_bottom > text_y
                    ? (text_bottom - text_y) / (uint32_t)FONT_H
                    : 0u;

                font_puts_at(px + 8u, body_y + 24u,
                             file_kind_title(sel), file_kind_color(sel));

                if (file_kind_is_text_preview(sel)) {
                    if (editor_can_open(s_state.selected_idx))
                        font_puts_at(px + 8u, body_y + 40u,
                                     "Double-click to open in the text editor.",
                                     FILES_OK_FG);
                    uint32_t preview_lines = max_lines;
                    if (sel->size >= VFS_DATA_MAX && preview_lines > 0u)
                        preview_lines--;
                    draw_wrapped_text(px + 8u, text_y, buf,
                                      FILES_PREVIEW_CW, preview_lines);
                    if (sel->size >= VFS_DATA_MAX && max_lines > 0u)
                        font_puts_at(px + 8u,
                                     text_y + preview_lines * (uint32_t)FONT_H,
                                     "Preview truncated to the first 511 bytes.",
                                     FILES_FG_DIM);
                } else if (sel->file_kind == VFS_KIND_APP) {
                    /* ELF64 executable — show info and run hint */
                    font_puts_at(px + 8u, body_y + 40u,
                                 "Double-click to run.", FILES_OK_FG);
                    /* Show file size */
                    char szline[48];
                    int si = 0;
                    const char *szpre = "Size: ";
                    while (*szpre) szline[si++] = *szpre++;
                    uint32_t bytes = sel->size;
                    char tmp[12]; int ti = 0;
                    do { tmp[ti++] = (char)('0' + bytes % 10); bytes /= 10; } while (bytes);
                    while (ti--) szline[si++] = tmp[ti];
                    const char *suf = " bytes";
                    while (*suf) szline[si++] = *suf++;
                    szline[si] = '\0';
                    font_puts_at(px + 8u, text_y, szline, FILES_FG_DIM);
                    /* Check ELF magic in preview buffer */
                    if (n >= 4 && buf[0] == 0x7f && buf[1] == 'E' &&
                        buf[2] == 'L'  && buf[3] == 'F') {
                        const char *arch = (n >= 5 && buf[4] == 2)
                            ? "ELF64" : "ELF32";
                        font_puts_at(px + 8u, text_y + (uint32_t)FONT_H,
                                     arch, FILES_FG_DIM);
                    } else {
                        font_puts_at(px + 8u, text_y + (uint32_t)FONT_H,
                                     "Unrecognised binary format.", FILES_ERR_FG);
                    }
                } else if (sel->file_kind == VFS_KIND_WAD) {
                    draw_wad_preview(px, body_y, status_y, sel);
                } else {
                    font_puts_at(px + 8u, body_y + 48u,
                                 "No preview available.", FILES_FG_DIM);
                }
            }
        }
    }

    fb_hline(px + 1u, status_y - 4u, pw - 2u, FILES_BORDER);
    font_puts_at(px + 8u, status_y,
                 s_state.status, s_state.status_fg);
}

static void open_row(int row)
{
    int node = node_for_row(row);
    if (node == -1) return;

    if (node == -2) {
        const vfs_node_t *cur = vfs_node(s_state.dir_idx);
        if (cur && cur->parent >= 0) {
            s_state.dir_idx = cur->parent;
            refresh_listing(0);
            set_status("Moved to parent directory.", FILES_FG_DIM);
        }
        return;
    }

    const vfs_node_t *n = vfs_node(node);
    if (!n) return;

    if (n->type == VFS_DIR) {
        s_state.dir_idx = node;
        refresh_listing(0);
        set_status("Opened folder.", FILES_FG_DIM);
    } else if (n->file_kind == VFS_KIND_WAD) {
        /* Build the full VFS path for the WAD and open it in Doom. */
        char wad_path[128];
        build_path(node, wad_path, (int)sizeof(wad_path));
        set_status("Launching in Doom...", FILES_OK_FG);
        doom_open_wad(wad_path);
    } else if (n->file_kind == VFS_KIND_APP) {
        /* ELF executable — open console window and run it */
        char elf_path[128];
        build_path(node, elf_path, (int)sizeof(elf_path));
        console_begin(n->name);
        if (process_exec(elf_path) < 0) {
            console_end(-1);   /* load failed; on success console_end is called by process_do_exit */
            set_status("Process failed to load.", FILES_ERR_FG);
        }
        if (s_win) win_draw(s_win);
    } else {
        /* Check for HTML extension → open in browser */
        int nlen = 0;
        while (n->name[nlen]) nlen++;
        int is_html = (nlen >= 5 &&
                       n->name[nlen-5] == '.' &&
                      (n->name[nlen-4] == 'h' || n->name[nlen-4] == 'H') &&
                      (n->name[nlen-3] == 't' || n->name[nlen-3] == 'T') &&
                      (n->name[nlen-2] == 'm' || n->name[nlen-2] == 'M') &&
                      (n->name[nlen-1] == 'l' || n->name[nlen-1] == 'L'));
        int is_htm  = !is_html && (nlen >= 4 &&
                       n->name[nlen-4] == '.' &&
                      (n->name[nlen-3] == 'h' || n->name[nlen-3] == 'H') &&
                      (n->name[nlen-2] == 't' || n->name[nlen-2] == 'T') &&
                      (n->name[nlen-1] == 'm' || n->name[nlen-1] == 'M'));
        if (is_html || is_htm) {
            set_status("Opening in Browser...", FILES_OK_FG);
            browser_open_vfs(node);
        } else if (name_has_ext(n->name, ".ms")) {
            /* Run MelonScript file — open Terminal and stream output there */
            char ms_path[128];
            build_path(node, ms_path, (int)sizeof(ms_path));
            set_status("Opening in Terminal...", FILES_OK_FG);
            terminal_run_file(ms_path);
        } else {
            /* Open in editor if the file is editable, otherwise just select */
            if (editor_can_open(node)) {
                set_status("Opening in editor...", FILES_OK_FG);
                editor_open(node);
            } else {
                s_state.selected_idx = node;
                set_status("File type cannot be opened in the editor.", FILES_FG_DIM);
            }
        }
    }
}

static void files_click(window_t *win, uint32_t mx, uint32_t my, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    if (mx < cx || my < cy || mx >= cx + cw || my >= cy + ch) return;

    uint32_t rx = mx - cx;
    uint32_t ry = my - cy;

    if (rx < (uint32_t)FILES_SIDE_W) {
        int row = row_at(rx, ry, ch);
        if (row < 0) return;

        int node = node_for_row(row);
        if (node == -1) return;

        if (s_state.selected_idx == node)
            open_row(row);
        else
            s_state.selected_idx = node;

        win_draw(win);
        return;
    }

    switch (button_hit(rx, ry)) {
    case 0:
        begin_input(FILES_INPUT_NEW_FILE);
        break;
    case 1:
        if (selection_is_node())
            begin_input(FILES_INPUT_RENAME);
        else
            set_status("Select an item to rename.", FILES_ERR_FG);
        break;
    case 2:
        delete_selected();
        break;
    case 3:
        if (selection_is_editable_file())
            editor_open(s_state.selected_idx);
        else
            set_status("Select a text-like file to edit.", FILES_ERR_FG);
        break;
    default:
        return;
    }

    win_draw(win);
}

int files_key(char c)
{
    if (!s_win || !s_win->active || !win_is_focused(s_win)) return 0;
    if (s_state.input_mode == FILES_INPUT_NONE) return 0;

    if (c == KEY_ESCAPE) {
        end_input();
        set_status("Action cancelled.", FILES_FG_DIM);
        win_draw(s_win);
        return 1;
    }

    if (c == KEY_BACKSPACE) {
        if (s_state.input_len > 0)
            s_state.input[--s_state.input_len] = '\0';
        win_draw(s_win);
        return 1;
    }

    if (c == KEY_TAB) {
        return 1;
    }

    if (c == KEY_ENTER) {
        if (s_state.input_len <= 0) {
            set_status("Name cannot be empty.", FILES_ERR_FG);
            win_draw(s_win);
            return 1;
        }

        if (s_state.input_mode == FILES_INPUT_NEW_FILE) {
            int idx = vfs_create_file(s_state.dir_idx, s_state.input, "");
            if (idx >= 0) {
                refresh_listing(0);
                s_state.selected_idx = idx;
                set_status("File created.", FILES_OK_FG);
                end_input();
            } else {
                set_status("Create failed: invalid or duplicate name.", FILES_ERR_FG);
            }
        } else if (s_state.input_mode == FILES_INPUT_RENAME) {
            if (!selection_is_node()) {
                set_status("Rename failed: selection disappeared.", FILES_ERR_FG);
                end_input();
            } else if (vfs_rename(s_state.selected_idx, s_state.input) == 0) {
                refresh_listing(1);
                set_status("Item renamed.", FILES_OK_FG);
                end_input();
            } else {
                set_status("Rename failed: invalid or duplicate name.", FILES_ERR_FG);
            }
        }

        win_draw(s_win);
        return 1;
    }

    if ((unsigned char)c >= 0x20 && (unsigned char)c <= 0x7E) {
        if (c != '/' && s_state.input_len < FILES_INPUT_MAX) {
            s_state.input[s_state.input_len++] = c;
            s_state.input[s_state.input_len] = '\0';
        }
        win_draw(s_win);
        return 1;
    }

    return 1;
}

static int files_on_close(window_t *w, void *ud)
{
    (void)w; (void)ud;
    s_win = NULL;
    return 1;
}

void files_open(void)
{
    if (s_win && s_win->active && s_win->paint == files_paint) {
        win_focus(s_win);
        win_draw(s_win);
        return;
    }

    s_state.dir_idx = vfs_root();
    s_state.selected_idx = -1;
    s_state.input_mode = FILES_INPUT_NONE;
    s_state.input_len = 0;
    s_state.input[0] = '\0';
    set_status("New File, Rename, and Delete are available in the right pane.",
               FILES_FG_DIM);
    refresh_listing(0);

    s_win = win_create(FILES_X, FILES_Y, FILES_W, FILES_H,
                       "Files", files_paint, NULL);
    if (s_win) {
        s_win->on_click = files_click;
        s_win->on_close = files_on_close;
        win_focus(s_win);
    }
}
