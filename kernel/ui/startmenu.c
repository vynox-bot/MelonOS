#include "startmenu.h"
#include "fb.h"
#include "font.h"
#include "port.h"
#include "taskbar.h"
#include "terminal.h"
#include "files.h"
#include "settings.h"
#include "diagnostics.h"
#include "regedit.h"
#include "browser.h"
#include "doom.h"

/* ── Menu geometry (computed at runtime from screen height) ──────────────── */
static uint32_t menu_x(void) { return TASKBAR_PADDING; }
static uint32_t menu_y(void) { return fb_height() - TASKBAR_H - SM_TOTAL_H - 2; }

/* ── State ───────────────────────────────────────────────────────────────── */
static int      s_open = 0;
static uint32_t s_saved[SM_TOTAL_H][SM_W];  /* pixel save buffer (~80 KB BSS) */

/* ── Search state ────────────────────────────────────────────────────────── */
#define SM_SEARCH_MAX 30
static char s_search[SM_SEARCH_MAX + 1];
static int  s_search_len = 0;

/* ── Item table ──────────────────────────────────────────────────────────── */
static const struct { const char *label; const char *keyword; uint32_t fg; } s_items[] = {
    { "  Terminal",         "terminal",         SM_FG     },
    { "  Files",            "files",            SM_FG     },
    { "  Settings",         "settings",         SM_FG_DIM },
    { "  Diagnostics",      "diagnostics",      SM_FG_DIM },
    { "  Registry Editor",  "registry editor",  SM_FG_DIM },
    { "  Browser",          "browser",          SM_FG     },
    { "  Doom",             "doom",             SM_FG     },
};

/* Filtered index list — indices into s_items[], length s_filtered_n */
static int s_filtered[SM_NUM_ITEMS];
static int s_filtered_n = SM_NUM_ITEMS;

/* ── Internal draw helper ────────────────────────────────────────────────── */

static int sm_tolower(char c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

/* Case-insensitive substring check: does 'haystack' contain 'needle'? */
static int sm_contains(const char *haystack, const char *needle)
{
    if (!needle || !needle[0]) return 1;
    for (; *haystack; haystack++) {
        const char *h = haystack, *n = needle;
        while (*n && sm_tolower(*h) == sm_tolower(*n)) { h++; n++; }
        if (!*n) return 1;
    }
    return 0;
}

static void rebuild_filter(void)
{
    s_filtered_n = 0;
    for (int i = 0; i < SM_NUM_ITEMS; i++) {
        if (sm_contains(s_items[i].keyword, s_search))
            s_filtered[s_filtered_n++] = i;
    }
}

static void draw(void)
{
    uint32_t mx = menu_x();
    uint32_t my = menu_y();

    fb_draw_rect(mx - 1, my - 1, SM_W + 2, SM_TOTAL_H + 2, SM_BORDER);

    /* ── Header ─────────────────────────────────────────────────────────── */
    fb_fill_rect(mx, my, SM_W, SM_HEADER_H, SM_HEADER_BG);
    /* Subtle top-highlight line */
    fb_hline(mx + 1, my + 1, SM_W - 2, RGB(0x60, 0x90, 0xFF));
    font_puts_at(mx + 10, my + 5, "@ MelonOS", SM_FG);

    /* ── Search box ─────────────────────────────────────────────────────── */
    uint32_t sy = my + SM_HEADER_H;
    fb_fill_rect(mx, sy, SM_W, SM_SEARCH_H, RGB(0x0E, 0x0E, 0x1E));
    /* Inner rounded feel: thin border */
    fb_draw_rect(mx + 4, sy + 3, SM_W - 8, SM_SEARCH_H - 6, RGB(0x44, 0x44, 0x88));
    fb_fill_rect(mx + 5, sy + 4, SM_W - 10, SM_SEARCH_H - 8, RGB(0x1A, 0x1A, 0x30));
    /* Placeholder or text */
    if (s_search_len == 0) {
        font_puts_at(mx + 9, sy + (SM_SEARCH_H - FONT_H) / 2,
                     "Search...", RGB(0x55, 0x55, 0x77));
    } else {
        font_puts_at(mx + 9, sy + (SM_SEARCH_H - FONT_H) / 2,
                     s_search, SM_FG);
    }
    /* Cursor blip at end of text */
    {
        int cx_off = 9 + s_search_len * FONT_W;
        if (cx_off < SM_W - 8)
            fb_vline(mx + cx_off, sy + 4, SM_SEARCH_H - 8, RGB(0xAA, 0xAA, 0xFF));
    }

    /* ── First divider ───────────────────────────────────────────────────── */
    uint32_t y = sy + SM_SEARCH_H;
    fb_fill_rect(mx, y, SM_W, SM_DIVIDER_H, SM_DIVIDER_CLR);
    y += SM_DIVIDER_H;

    /* ── Filtered menu items ─────────────────────────────────────────────── */
    /* Fill all item rows with BG first (covers leftover items when filter shrinks) */
    fb_fill_rect(mx, y, SM_W, SM_NUM_ITEMS * SM_ITEM_H, SM_BG);
    for (int fi = 0; fi < s_filtered_n; fi++) {
        int i = s_filtered[fi];
        fb_fill_rect(mx, y, SM_W, SM_ITEM_H, SM_BG);
        /* Left accent bar for all items */
        fb_vline(mx, y, SM_ITEM_H, SM_BORDER);
        fb_vline(mx + SM_W - 1, y, SM_ITEM_H, SM_BORDER);
        font_puts_at(mx + 16, y + (SM_ITEM_H - FONT_H) / 2,
                     s_items[i].label, s_items[i].fg);
        y += SM_ITEM_H;
    }
    /* Fill any remaining empty rows */
    uint32_t remaining_rows = SM_NUM_ITEMS - (uint32_t)s_filtered_n;
    if (remaining_rows > 0) {
        fb_fill_rect(mx, y, SM_W, remaining_rows * SM_ITEM_H, SM_BG);
        fb_vline(mx, y, remaining_rows * SM_ITEM_H, SM_BORDER);
        fb_vline(mx + SM_W - 1, y, remaining_rows * SM_ITEM_H, SM_BORDER);
        y += remaining_rows * SM_ITEM_H;
    }

    /* ── Second divider ──────────────────────────────────────────────────── */
    fb_fill_rect(mx, y, SM_W, SM_DIVIDER_H, SM_DIVIDER_CLR);
    y += SM_DIVIDER_H;

    /* ── Restart item ─────────────────────────────────────────────────────── */
    fb_fill_rect(mx, y, SM_W, SM_ITEM_H, SM_BG);
    fb_vline(mx, y, SM_ITEM_H, SM_BORDER);
    fb_vline(mx + SM_W - 1, y, SM_ITEM_H, SM_BORDER);
    font_puts_at(mx + 16, y + (SM_ITEM_H - FONT_H) / 2, "  Restart", SM_FG_RESTART);
    y += SM_ITEM_H;

    /* ── Power Off item ──────────────────────────────────────────────────── */
    fb_fill_rect(mx, y, SM_W, SM_ITEM_H, SM_BG);
    fb_vline(mx, y, SM_ITEM_H, SM_BORDER);
    fb_vline(mx + SM_W - 1, y, SM_ITEM_H, SM_BORDER);
    font_puts_at(mx + 16, y + (SM_ITEM_H - FONT_H) / 2, "  Power Off", SM_FG_POWER);

    /* ── Bottom border line ──────────────────────────────────────────────── */
    fb_hline(mx, my + SM_TOTAL_H, SM_W, SM_BORDER);
}

/* ── Helpers: item y-ranges ──────────────────────────────────────────────── */
/* Returns the s_items[] index of the item hit by cy, or -1 if no item.
   SM_NUM_ITEMS → Restart, SM_NUM_ITEMS+1 → Power Off */
static int item_at(uint32_t cy)
{
    uint32_t my = menu_y();
    uint32_t y  = my + SM_HEADER_H + SM_SEARCH_H + SM_DIVIDER_H;
    for (int fi = 0; fi < s_filtered_n; fi++) {
        if (cy >= y && cy < y + SM_ITEM_H) return s_filtered[fi];
        y += SM_ITEM_H;
    }
    /* Skip empty rows if filter hid some items */
    y += (uint32_t)(SM_NUM_ITEMS - s_filtered_n) * SM_ITEM_H;
    /* Check restart + power items */
    y += SM_DIVIDER_H;
    if (cy >= y && cy < y + SM_ITEM_H) return SM_NUM_ITEMS;     /* Restart */
    y += SM_ITEM_H;
    if (cy >= y && cy < y + SM_ITEM_H) return SM_NUM_ITEMS + 1; /* Power Off */
    return -1;
}

/* ── Public API ──────────────────────────────────────────────────────────── */

void startmenu_open(void)
{
    if (s_open) {
        draw();
        return;
    }
    /* Reset search on fresh open */
    s_search[0] = '\0';
    s_search_len = 0;
    rebuild_filter();
    /* Save pixels underneath */
    uint32_t mx = menu_x();
    uint32_t my = menu_y();
    uint32_t W  = fb_width();
    uint32_t H  = fb_height();
    for (uint32_t row = 0; row < SM_TOTAL_H; row++) {
        uint32_t py = my + row;
        for (uint32_t col = 0; col < SM_W; col++) {
            uint32_t px = mx + col;
            s_saved[row][col] = (px < W && py < H) ? fb_get_pixel(px, py) : 0;
        }
    }
    s_open = 1;
    draw();
}

void startmenu_close(void)
{
    if (!s_open) return;
    /* Restore saved pixels */
    uint32_t mx = menu_x();
    uint32_t my = menu_y();
    uint32_t W  = fb_width();
    uint32_t H  = fb_height();
    for (uint32_t row = 0; row < SM_TOTAL_H; row++) {
        uint32_t py = my + row;
        if (py >= H) break;
        for (uint32_t col = 0; col < SM_W; col++) {
            uint32_t px = mx + col;
            if (px < W) fb_put_pixel(px, py, s_saved[row][col]);
        }
    }
    s_open = 0;
}

int startmenu_is_open(void) { return s_open; }

void startmenu_redraw(void)
{
    if (s_open) draw();
}

int startmenu_hit(uint32_t x, uint32_t y)
{
    if (!s_open) return 0;
    uint32_t mx = menu_x();
    uint32_t my = menu_y();
    return x >= mx && x < mx + SM_W && y >= my && y < my + SM_TOTAL_H;
}

void startmenu_click(uint32_t x, uint32_t y)
{
    if (!s_open) return;
    uint32_t mx = menu_x();
    if (x < mx || x >= mx + SM_W) { startmenu_close(); return; }

    int item = item_at(y);
    startmenu_close();  /* close before any action */

    switch (item) {
        case 0: /* Terminal */
            regedit_maybe_shutdown();
            terminal_open();
            break;
        case 1: /* Files */
            regedit_maybe_shutdown();
            files_open();
            break;
        case 2: /* Settings */
            regedit_maybe_shutdown();
            settings_open();
            break;
        case 3: /* Diagnostics */
            regedit_maybe_shutdown();
            diagnostics_open();
            break;
        case 4: /* Registry Editor */
            regedit_maybe_shutdown();
            regedit_open();
            break;
        case 5: /* Browser */
            regedit_maybe_shutdown();
            browser_open();
            break;
        case 6: /* Doom */
            regedit_maybe_shutdown();
            doom_open();
            break;
        case SM_NUM_ITEMS: /* Restart */
            fb_fill_rect(0, 0, fb_width(), fb_height(), RGB(0x00, 0x00, 0x00));
            font_puts_centered(fb_height() / 2,
                               "Restarting...",
                               RGB(0xFF, 0xCC, 0x66));
            for (volatile uint64_t _i = 0; _i < 300000000ULL; _i++) {}
            /* Keyboard controller CPU reset (port 0x64 pulse reset line) */
            outb(0x64, 0xFE);
            /* Fallback: triple fault */
            __asm__ volatile ("cli; lidt (%%rax); int3" :: "a"(0));
            break;
        case SM_NUM_ITEMS + 1: /* Power Off */
            /* ── Shutdown screen ─────────────────────────────────────── */
            fb_fill_rect(0, 0, fb_width(), fb_height(), RGB(0x00, 0x00, 0x00));
            font_puts_centered(fb_height() / 2 - 10,
                               "Shutting down...",
                               RGB(0xCC, 0xCC, 0xFF));
            /* Brief visible pause before power-off */
            for (volatile uint64_t _i = 0; _i < 500000000ULL; _i++) {}
            /* QEMU ACPI shutdown (PIIX4 PM1a_CNT S5). */
            outw(0x604, 0x2000);
            /* Fallback: Bochs/older QEMU */
            outw(0xB004, 0x2000);
            /* Should not reach here; halt the CPU. */
            __asm__ volatile ("cli; hlt");
            break;
        default:
            break;
    }
}

/* ── Launch an app by s_items[] index ───────────────────────────────────── */
static void launch_item(int idx)
{
    startmenu_close();
    switch (idx) {
        case 0: regedit_maybe_shutdown(); terminal_open();    break;
        case 1: regedit_maybe_shutdown(); files_open();       break;
        case 2: regedit_maybe_shutdown(); settings_open();    break;
        case 3: regedit_maybe_shutdown(); diagnostics_open(); break;
        case 4: regedit_maybe_shutdown(); regedit_open();     break;
        case 5: regedit_maybe_shutdown(); browser_open();     break;
        case 6: regedit_maybe_shutdown(); doom_open();        break;
        default: break;
    }
}

/* ── Keyboard handler ────────────────────────────────────────────────────── */
int startmenu_key(char c)
{
    if (!s_open) return 0;

    if (c == 27) { /* Escape */
        startmenu_close();
        return 1;
    }

    if (c == '\n' || c == '\r') { /* Enter — launch first match */
        if (s_filtered_n > 0) {
            launch_item(s_filtered[0]);
        } else {
            startmenu_close();
        }
        return 1;
    }

    if (c == '\b') { /* Backspace */
        if (s_search_len > 0) {
            s_search[--s_search_len] = '\0';
            rebuild_filter();
            draw();
        }
        return 1;
    }

    /* Printable character */
    if (c >= 0x20 && c < 0x7F && s_search_len < SM_SEARCH_MAX) {
        s_search[s_search_len++] = c;
        s_search[s_search_len]   = '\0';
        rebuild_filter();
        draw();
        return 1;
    }

    return 0;
}
