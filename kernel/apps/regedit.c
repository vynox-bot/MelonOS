#include "regedit.h"
#include "window.h"
#include "fb.h"
#include "font.h"
#include "keyboard.h"
#include "port.h"

/* ── Layout ──────────────────────────────────────────────────────────────── */
#define REG_W           660   /* total window width                          */
#define REG_H           420   /* total window height                         */
#define REG_X            80   /* initial x position                          */
#define REG_Y            30   /* initial y position                          */
#define REG_TREE_W      200   /* left pane (key tree) width                  */
#define REG_ROW_H        20   /* height of each tree / value row             */
#define REG_HEAD_H       22   /* column-header strip height                  */
#define REG_STATUS_H     18   /* status bar height at bottom                 */
#define REG_COL_NAME    150   /* "Name" column width inside right pane       */
#define REG_BTN_W        76   /* button width                                */
#define REG_BTN_H        20   /* button height                               */
#define REG_BTN_GAP       8   /* horizontal gap between buttons              */
#define REG_BTN_TOP      24   /* y offset of buttons from content top        */
#define REG_INPUT_BLOCK_H 56  /* height of the inline input editing block    */
#define REG_INPUT_MAX    95   /* max chars in the edit input field           */
#define REG_NAME_MAX     31   /* max chars in a registry value name          */
#define REG_VALUE_MAX    95   /* max chars in a registry value data string   */

/* Derived layout (content-relative y offsets for the right pane) */
#define REG_COLS_TOP    (REG_BTN_TOP + REG_BTN_H + 4)   /* column header y  */
#define REG_VALS_TOP    (REG_COLS_TOP + REG_HEAD_H)      /* value rows start */

/* ── Colours ─────────────────────────────────────────────────────────────── */
#define REG_BG          RGB(0x12, 0x12, 0x20)
#define REG_TREE_BG     RGB(0x17, 0x17, 0x2A)
#define REG_HDR_BG      RGB(0x20, 0x20, 0x36)
#define REG_SEL_BG      RGB(0x2A, 0x42, 0x78)
#define REG_BORDER      RGB(0x44, 0x44, 0x66)
#define REG_FG          RGB(0xE0, 0xE0, 0xFF)
#define REG_FG_DIM      RGB(0x88, 0x88, 0xAA)
#define REG_FG_HIVE     RGB(0xFF, 0xD0, 0x7A)
#define REG_FG_KEY      RGB(0x8C, 0xC8, 0xFF)
#define REG_OK_FG       RGB(0xA0, 0xFF, 0xA0)
#define REG_ERR_FG      RGB(0xFF, 0xA0, 0x88)
#define REG_BTN_BG      RGB(0x24, 0x24, 0x3A)
#define REG_BTN_DIS     RGB(0x18, 0x18, 0x24)
#define REG_INPUT_BG    RGB(0x0B, 0x0B, 0x12)
#define REG_INPUT_BR    RGB(0x5A, 0x72, 0xB0)

/* ── Registry tree (static, pre-defined) ─────────────────────────────────── */
typedef struct {
    int         level;        /* 0 = hive root, 1 = key, 2 = sub-key        */
    const char *display;      /* text shown in the left tree pane            */
    const char *full_path;    /* full path string shown in right pane        */
} reg_tree_node_t;

#define REG_TREE_COUNT  11

static const reg_tree_node_t s_tree[REG_TREE_COUNT] = {
    {0, "HKEY_LOCAL_MACHINE",    "HKLM"},
    {1, "  HARDWARE",            "HKLM\\HARDWARE"},
    {2, "    DESCRIPTION",       "HKLM\\HARDWARE\\DESCRIPTION"},
    {1, "  SOFTWARE",            "HKLM\\SOFTWARE"},
    {2, "    MelonOS",           "HKLM\\SOFTWARE\\MelonOS"},
    {1, "  SYSTEM",              "HKLM\\SYSTEM"},
    {2, "    CurrentControlSet", "HKLM\\SYSTEM\\CurrentControlSet"},
    {0, "HKEY_CURRENT_USER",     "HKCU"},
    {1, "  Desktop",             "HKCU\\Desktop"},
    {1, "  Software",            "HKCU\\Software"},
    {2, "    MelonOS",           "HKCU\\Software\\MelonOS"},
};

/* ── Registry value pool (editable) ──────────────────────────────────────── */
typedef struct {
    int  tree_idx;                    /* which tree node owns this value      */
    char name [REG_NAME_MAX  + 1];   /* value name; '\0' first byte = unused */
    char value[REG_VALUE_MAX + 1];   /* value data                           */
} reg_val_t;

#define REG_VAL_POOL  48

static reg_val_t s_values[REG_VAL_POOL] = {
    /* HKLM\HARDWARE\DESCRIPTION  (tree[2]) */
    {2,  "(Default)",    "ACPI x86_64 PC"},
    {2,  "BusType",      "PCI"},
    /* HKLM\SOFTWARE\MelonOS      (tree[4]) */
    {4,  "Version",      "0.1.0"},
    {4,  "BuildDate",    "Apr 2026"},
    {4,  "Architecture", "x86_64"},
    {4,  "InstallPath",  "/"},
    /* HKLM\SYSTEM\CurrentControlSet (tree[6]) */
    {6,  "ComputerName", "MELON"},
    {6,  "SystemRoot",   "/"},
    {6,  "BootDevice",   "hd0"},
    /* HKCU\Desktop                (tree[8]) */
    {8,  "Theme",        "Navy"},
    {8,  "Wallpaper",    "Gradient"},
    {8,  "ColorDepth",   "24bpp"},
    /* HKCU\Software\MelonOS       (tree[10]) */
    {10, "StartCount",   "1"},
    {10, "LastUser",     "user"},
    /* remaining slots zeroed — name[0]=='\0' marks unused */
};

/* ── Input mode ──────────────────────────────────────────────────────────── */
typedef enum {
    REG_MODE_NONE      = 0,
    REG_MODE_NEW_NAME,    /* step 1: user types the name of a new value      */
    REG_MODE_NEW_DATA,    /* step 2: user types the data of a new value      */
    REG_MODE_EDIT_DATA,   /* user types new data for an existing value       */
} reg_input_mode_t;

/* ── Module state ────────────────────────────────────────────────────────── */
static window_t         *s_win      = NULL;
static int               s_tree_sel = 0;
static int               s_val_list[REG_VAL_POOL];
static int               s_val_count = 0;
static int               s_val_sel   = -1;
static reg_input_mode_t  s_mode      = REG_MODE_NONE;
static char              s_input    [REG_INPUT_MAX + 1];
static int               s_input_len = 0;
static char              s_new_name [REG_NAME_MAX  + 1];
static char              s_status   [96];
static uint32_t          s_status_fg;

/* ── String helpers (freestanding — no libc) ─────────────────────────────── */
static int rg_len(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static void rg_cpy(char *dst, const char *src, int max)
{
    int i = 0;
    while (i < max - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

/* ── Helpers ─────────────────────────────────────────────────────────────── */
static void set_status(const char *msg, uint32_t fg)
{
    rg_cpy(s_status, msg, (int)sizeof(s_status));
    s_status_fg = fg;
}

static void refresh_values(void)
{
    s_val_count = 0;
    s_val_sel   = -1;
    for (int i = 0; i < REG_VAL_POOL; i++) {
        if (s_values[i].name[0] != '\0' && s_values[i].tree_idx == s_tree_sel)
            s_val_list[s_val_count++] = i;
    }
}

static int rg_str_eq(const char *a, const char *b)
{
    while (*a && *b && *a == *b) { a++; b++; }
    return (*a == '\0' && *b == '\0');
}

/* ── Drawing helpers ─────────────────────────────────────────────────────── */
static void draw_btn(uint32_t x, uint32_t y, const char *label, int enabled)
{
    uint32_t bg = enabled ? REG_BTN_BG : REG_BTN_DIS;
    uint32_t fg = enabled ? REG_FG     : REG_FG_DIM;
    fb_fill_rect(x, y, (uint32_t)REG_BTN_W, (uint32_t)REG_BTN_H, bg);
    fb_draw_rect(x, y, (uint32_t)REG_BTN_W, (uint32_t)REG_BTN_H, REG_BORDER);
    font_puts_at(x + 8u, y + 2u, label, fg);
}

/* ── Hit tests ───────────────────────────────────────────────────────────── */
/* rx, ry are relative to the right-pane origin (cx + REG_TREE_W + 1, cy). */
static int btn_hit(uint32_t rx, uint32_t ry)
{
    if (ry < (uint32_t)REG_BTN_TOP ||
        ry >= (uint32_t)(REG_BTN_TOP + REG_BTN_H))
        return -1;
    for (int i = 0; i < 3; i++) {
        uint32_t bx = 8u + (uint32_t)i * (uint32_t)(REG_BTN_W + REG_BTN_GAP);
        if (rx >= bx && rx < bx + (uint32_t)REG_BTN_W)
            return i;
    }
    return -1;
}

/* ry is relative to content cy.  Returns tree node index or -1. */
static int tree_row_at(uint32_t ry)
{
    if (ry < (uint32_t)REG_HEAD_H)
        return -1;
    int row = (int)((ry - (uint32_t)REG_HEAD_H) / (uint32_t)REG_ROW_H);
    return (row >= 0 && row < REG_TREE_COUNT) ? row : -1;
}

/* ry is relative to content cy; ch is content height.
 * Returns index into s_val_list[] or -1. */
static int val_row_at(uint32_t ry, uint32_t ch)
{
    uint32_t top = (uint32_t)REG_VALS_TOP;
    uint32_t bottom = ch - (uint32_t)REG_STATUS_H
                    - (s_mode != REG_MODE_NONE
                       ? (uint32_t)REG_INPUT_BLOCK_H + 4u : 4u);
    if (ry < top || ry >= bottom) return -1;
    int row = (int)((ry - top) / (uint32_t)REG_ROW_H);
    return (row >= 0 && row < s_val_count) ? row : -1;
}

/* ── Paint callback ──────────────────────────────────────────────────────── */
static void regedit_paint(window_t *win, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    /* Full background */
    fb_fill_rect(cx, cy, cw, ch, REG_BG);

    /* ── Left pane (key tree) ────────────────────────────────────────────── */
    fb_fill_rect(cx, cy, (uint32_t)REG_TREE_W, ch, REG_TREE_BG);

    /* Tree header row */
    fb_fill_rect(cx, cy, (uint32_t)REG_TREE_W, (uint32_t)REG_HEAD_H, REG_HDR_BG);
    fb_hline(cx, cy + (uint32_t)REG_HEAD_H, (uint32_t)REG_TREE_W, REG_BORDER);
    font_puts_at(cx + 6u, cy + 3u, "Registry Key", REG_FG_DIM);

    /* Vertical divider */
    fb_vline(cx + (uint32_t)REG_TREE_W, cy, ch, REG_BORDER);

    /* Tree node rows */
    for (int i = 0; i < REG_TREE_COUNT; i++) {
        uint32_t ry = cy + (uint32_t)REG_HEAD_H
                    + (uint32_t)i * (uint32_t)REG_ROW_H;
        if (ry + (uint32_t)REG_ROW_H > cy + ch - (uint32_t)REG_STATUS_H) break;

        if (s_tree_sel == i)
            fb_fill_rect(cx + 1u, ry + 1u,
                         (uint32_t)REG_TREE_W - 2u, (uint32_t)REG_ROW_H - 1u,
                         REG_SEL_BG);

        uint32_t fg = (s_tree[i].level == 0) ? REG_FG_HIVE : REG_FG_KEY;
        font_puts_at(cx + 6u, ry + 2u, s_tree[i].display, fg);
    }

    /* ── Right pane ──────────────────────────────────────────────────────── */
    uint32_t rp_x = cx + (uint32_t)REG_TREE_W + 1u;
    uint32_t rp_w = cw - (uint32_t)REG_TREE_W - 1u;

    /* Path text (top-left of right pane) */
    font_puts_at(rp_x + 6u, cy + 4u, s_tree[s_tree_sel].full_path, REG_FG_DIM);

    /* Separator below path */
    fb_hline(rp_x, cy + (uint32_t)REG_BTN_TOP - 2u, rp_w, REG_BORDER);

    /* Toolbar buttons */
    int has_sel = (s_val_sel >= 0 && s_val_sel < s_val_count);
    draw_btn(rp_x + 8u,
             cy + (uint32_t)REG_BTN_TOP,
             "New Value", 1);
    draw_btn(rp_x + 8u + (uint32_t)(REG_BTN_W + REG_BTN_GAP),
             cy + (uint32_t)REG_BTN_TOP,
             "Edit Value", has_sel);
    draw_btn(rp_x + 8u + 2u * (uint32_t)(REG_BTN_W + REG_BTN_GAP),
             cy + (uint32_t)REG_BTN_TOP,
             "Delete",     has_sel);

    /* Column header */
    uint32_t col_y = cy + (uint32_t)REG_COLS_TOP;
    fb_fill_rect(rp_x, col_y, rp_w, (uint32_t)REG_HEAD_H, REG_HDR_BG);
    fb_hline(rp_x, col_y, rp_w, REG_BORDER);
    fb_hline(rp_x, col_y + (uint32_t)REG_HEAD_H, rp_w, REG_BORDER);
    font_puts_at(rp_x + 6u,                          col_y + 3u, "Name", REG_FG_DIM);
    font_puts_at(rp_x + 6u + (uint32_t)REG_COL_NAME, col_y + 3u, "Data", REG_FG_DIM);
    fb_vline(rp_x + (uint32_t)REG_COL_NAME, col_y, (uint32_t)REG_HEAD_H, REG_BORDER);

    /* Determine bottom of visible value area */
    uint32_t abs_status_y = cy + ch - (uint32_t)REG_STATUS_H;
    uint32_t val_bottom   = abs_status_y
                          - (s_mode != REG_MODE_NONE
                             ? (uint32_t)REG_INPUT_BLOCK_H + 6u : 4u);

    /* Value rows */
    uint32_t vals_y = cy + (uint32_t)REG_VALS_TOP;
    for (int i = 0; i < s_val_count; i++) {
        uint32_t row_y = vals_y + (uint32_t)i * (uint32_t)REG_ROW_H;
        if (row_y + (uint32_t)REG_ROW_H > val_bottom) break;

        if (s_val_sel == i)
            fb_fill_rect(rp_x + 1u, row_y + 1u,
                         rp_w - 2u, (uint32_t)REG_ROW_H - 1u, REG_SEL_BG);

        const reg_val_t *v = &s_values[s_val_list[i]];
        font_puts_at(rp_x + 6u,                          row_y + 2u, v->name,  REG_FG);
        font_puts_at(rp_x + 6u + (uint32_t)REG_COL_NAME, row_y + 2u, v->value, REG_FG_DIM);
        fb_vline(rp_x + (uint32_t)REG_COL_NAME, row_y, (uint32_t)REG_ROW_H, REG_BORDER);
    }

    if (s_val_count == 0 && s_mode == REG_MODE_NONE)
        font_puts_at(rp_x + 8u, vals_y + 4u, "(no values)", REG_FG_DIM);

    /* ── Inline input block ──────────────────────────────────────────────── */
    if (s_mode != REG_MODE_NONE) {
        uint32_t blk_y = abs_status_y - (uint32_t)REG_INPUT_BLOCK_H - 4u;
        fb_hline(rp_x, blk_y - 2u, rp_w, REG_BORDER);

        const char *prompt =
            (s_mode == REG_MODE_NEW_NAME) ? "New value name:"     :
            (s_mode == REG_MODE_NEW_DATA) ? "New value data:"     :
                                            "Edit value data:";
        font_puts_at(rp_x + 8u, blk_y, prompt, REG_FG_DIM);

        uint32_t inp_y = blk_y + (uint32_t)FONT_H + 4u;
        fb_fill_rect(rp_x + 8u, inp_y, rp_w - 16u, 18u, REG_INPUT_BG);
        fb_draw_rect(rp_x + 8u, inp_y, rp_w - 16u, 18u, REG_INPUT_BR);
        font_puts_at(rp_x + 12u, inp_y + 1u, s_input, REG_FG);

        /* Text cursor */
        uint32_t cur_x = rp_x + 12u + (uint32_t)s_input_len * (uint32_t)FONT_W;
        if (cur_x + (uint32_t)FONT_W < rp_x + rp_w - 8u)
            fb_fill_rect(cur_x, inp_y + 1u,
                         (uint32_t)FONT_W, (uint32_t)FONT_H - 2u, REG_OK_FG);

        font_puts_at(rp_x + 8u, inp_y + 20u, "Enter=confirm  Esc=cancel", REG_FG_DIM);
    }

    /* ── Status bar ──────────────────────────────────────────────────────── */
    fb_hline(rp_x, abs_status_y - 2u, rp_w, REG_BORDER);
    font_puts_at(rp_x + 8u, abs_status_y, s_status, s_status_fg);
}

/* ── Click handler ───────────────────────────────────────────────────────── */
static void regedit_click(window_t *win, uint32_t mx, uint32_t my, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    if (mx < cx || my < cy || mx >= cx + cw || my >= cy + ch) return;

    uint32_t rx = mx - cx;
    uint32_t ry = my - cy;

    /* ── Left pane: select a tree node ──────────────────────────────────── */
    if (rx < (uint32_t)REG_TREE_W) {
        int row = tree_row_at(ry);
        if (row >= 0) {
            s_tree_sel = row;
            s_mode = REG_MODE_NONE;
            refresh_values();
            set_status(s_tree[row].full_path, REG_FG_DIM);
            win_draw(win);
        }
        return;
    }

    /* ── Right pane ──────────────────────────────────────────────────────── */
    uint32_t rpx = rx - (uint32_t)REG_TREE_W - 1u;

    /* Button hit? */
    int btn = btn_hit(rpx, ry);
    if (btn >= 0) {
        switch (btn) {
        case 0: /* New Value */
            s_mode = REG_MODE_NEW_NAME;
            s_input_len = 0;
            s_input[0] = '\0';
            set_status("Type a name for the new value, then press Enter.", REG_FG_DIM);
            break;
        case 1: /* Edit Value */
            if (s_val_sel >= 0 && s_val_sel < s_val_count) {
                rg_cpy(s_input, s_values[s_val_list[s_val_sel]].value,
                       REG_INPUT_MAX + 1);
                s_input_len = rg_len(s_input);
                s_mode = REG_MODE_EDIT_DATA;
                set_status("Edit the value data, then press Enter.", REG_FG_DIM);
            }
            break;
        case 2: /* Delete */
            if (s_val_sel >= 0 && s_val_sel < s_val_count) {
                s_values[s_val_list[s_val_sel]].name[0] = '\0';
                refresh_values();
                set_status("Value deleted.", REG_OK_FG);
            }
            break;
        }
        win_draw(win);
        return;
    }

    /* Value row hit? */
    int vrow = val_row_at(ry, ch);
    if (vrow >= 0) {
        s_val_sel = vrow;
        set_status(s_values[s_val_list[vrow]].name, REG_FG_DIM);
        win_draw(win);
    }
}

/* ── Key handler ─────────────────────────────────────────────────────────── */
int regedit_key(char c)
{
    if (!s_win || !s_win->active || !win_is_focused(s_win)) return 0;
    if (s_mode == REG_MODE_NONE) return 0;

    /* Escape — cancel input */
    if (c == KEY_ESCAPE) {
        s_mode = REG_MODE_NONE;
        s_input_len = 0;
        s_input[0] = '\0';
        set_status("Cancelled.", REG_FG_DIM);
        win_draw(s_win);
        return 1;
    }

    /* Backspace */
    if (c == KEY_BACKSPACE) {
        if (s_input_len > 0)
            s_input[--s_input_len] = '\0';
        win_draw(s_win);
        return 1;
    }

    /* Enter — confirm */
    if (c == KEY_ENTER) {
        if (s_input_len == 0) {
            set_status("Input cannot be empty.", REG_ERR_FG);
            win_draw(s_win);
            return 1;
        }

        switch (s_mode) {
        case REG_MODE_NEW_NAME: {
            /* Check for duplicate name under the current key */
            for (int i = 0; i < s_val_count; i++) {
                if (rg_str_eq(s_values[s_val_list[i]].name, s_input)) {
                    set_status("A value with that name already exists.", REG_ERR_FG);
                    win_draw(s_win);
                    return 1;
                }
            }
            rg_cpy(s_new_name, s_input, REG_NAME_MAX + 1);
            s_input_len = 0;
            s_input[0] = '\0';
            s_mode = REG_MODE_NEW_DATA;
            set_status("Now enter the value data.", REG_FG_DIM);
            break;
        }
        case REG_MODE_NEW_DATA: {
            /* Find a free slot in the pool */
            int slot = -1;
            for (int i = 0; i < REG_VAL_POOL; i++) {
                if (s_values[i].name[0] == '\0') { slot = i; break; }
            }
            if (slot < 0) {
                set_status("Registry pool is full.", REG_ERR_FG);
                s_mode = REG_MODE_NONE;
                break;
            }
            s_values[slot].tree_idx = s_tree_sel;
            rg_cpy(s_values[slot].name,  s_new_name, REG_NAME_MAX  + 1);
            rg_cpy(s_values[slot].value, s_input,    REG_VALUE_MAX + 1);
            refresh_values();
            /* Select the newly created value */
            for (int i = 0; i < s_val_count; i++) {
                if (s_val_list[i] == slot) { s_val_sel = i; break; }
            }
            s_mode = REG_MODE_NONE;
            set_status("Value created.", REG_OK_FG);
            break;
        }
        case REG_MODE_EDIT_DATA:
            if (s_val_sel >= 0 && s_val_sel < s_val_count) {
                rg_cpy(s_values[s_val_list[s_val_sel]].value,
                       s_input, REG_VALUE_MAX + 1);
                set_status("Value updated.", REG_OK_FG);
            }
            s_mode = REG_MODE_NONE;
            break;

        default:
            s_mode = REG_MODE_NONE;
            break;
        }

        s_input_len = 0;
        s_input[0] = '\0';
        win_draw(s_win);
        return 1;
    }

    /* Printable ASCII */
    if ((unsigned char)c >= 0x20u && (unsigned char)c <= 0x7Eu) {
        if (s_input_len < REG_INPUT_MAX) {
            s_input[s_input_len++] = c;
            s_input[s_input_len]   = '\0';
        }
        win_draw(s_win);
        return 1;
    }

    return 1; /* consume all keys while input is active */
}

/* ── ShutOnApp check ─────────────────────────────────────────────────────── */
/*
 * Check if HKCU\Software\MelonOS :: ShutOnApp == "1".
 * If so, perform an immediate ACPI shutdown.
 * Call this before opening any application.
 */
void regedit_maybe_shutdown(void)
{
    /* HKCU\Software\MelonOS is tree node 10 */
    for (int i = 0; i < REG_VAL_POOL; i++) {
        if (s_values[i].name[0] == '\0') continue;
        if (s_values[i].tree_idx != 10)  continue;
        if (!rg_str_eq(s_values[i].name, "ShutOnApp")) continue;
        if (!rg_str_eq(s_values[i].value, "1"))        continue;

        /* Shutdown sequence */
        fb_fill_rect(0, 0, fb_width(), fb_height(), RGB(0x00, 0x00, 0x00));
        font_puts_centered(fb_height() / 2 - 10,
                           "Shutting down...",
                           RGB(0xCC, 0xCC, 0xFF));
        for (volatile uint64_t _i = 0; _i < 500000000ULL; _i++) {}
        outw(0x604, 0x2000);   /* QEMU ACPI shutdown */
        outw(0xB004, 0x2000);  /* Bochs / older QEMU fallback */
        __asm__ volatile ("cli; hlt");
    }
}

/* ── Open / focus ────────────────────────────────────────────────────────── */
static int regedit_on_close(window_t *w, void *ud)
{
    (void)w; (void)ud;
    s_win = NULL;
    return 1;
}

void regedit_open(void)
{
    if (s_win && s_win->active && s_win->paint == regedit_paint) {
        win_focus(s_win);
        win_draw(s_win);
        return;
    }

    s_tree_sel  = 0;
    s_val_sel   = -1;
    s_mode      = REG_MODE_NONE;
    s_input_len = 0;
    s_input[0]  = '\0';
    rg_cpy(s_status, "Ready.", (int)sizeof(s_status));
    s_status_fg = REG_FG_DIM;
    refresh_values();

    s_win = win_create(REG_X, REG_Y, REG_W, REG_H,
                       "Registry Editor", regedit_paint, NULL);
    if (s_win) {
        s_win->on_click = regedit_click;
        s_win->on_close = regedit_on_close;
        win_focus(s_win);
    }
}
