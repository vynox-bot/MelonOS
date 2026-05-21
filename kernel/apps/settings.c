#include "settings.h"
#include "window.h"
#include "fb.h"
#include "font.h"
#include "desktop.h"
#include "pmm.h"
#include "keyboard.h"
#include "timezone.h"
#include "rtc.h"
#include "../ui/taskbar.h"

/* ── Layout ──────────────────────────────────────────────────────────────── */
#define SET_W           560
#define SET_H           400   /* taller to fit the timezone list             */
#define SET_X            50
#define SET_Y            20
#define SET_SIDEBAR     148   /* sidebar: fits 4 tab labels                  */
#define SET_TAB_H        28   /* height of each tab button                   */
#define SET_TAB_GAP       4   /* vertical gap between tab buttons            */
#define SET_TAB_Y0       10   /* y offset of first tab button (rel. content) */
#define SET_COL_PAD      12   /* left/right padding inside content pane      */
#define SET_LABEL_W     140   /* label column width in two-column rows       */
#define SET_NTABS         4   /* About | Display | Theme | Date & Time       */

/* ── Colours ─────────────────────────────────────────────────────────────── */
#define SET_BG          RGB(0x14, 0x14, 0x22)
#define SET_SIDE_BG     RGB(0x0E, 0x0E, 0x1A)
#define SET_TAB_ACT     RGB(0x26, 0x3A, 0x72)
#define SET_FG          RGB(0xE0, 0xE0, 0xFF)
#define SET_FG_DIM      RGB(0x88, 0x88, 0xAA)
#define SET_FG_ACCENT   RGB(0x60, 0xA0, 0xFF)
#define SET_SEP_CLR     RGB(0x2A, 0x2A, 0x44)
#define SET_VLINE_CLR   RGB(0x44, 0x44, 0x66)
#define SET_LIST_SEL    RGB(0x28, 0x44, 0x88)
#define SET_LIST_BG     RGB(0x18, 0x18, 0x2A)
#define SET_BAR_BG      RGB(0x20, 0x20, 0x38)
#define SET_BAR_BD      RGB(0x55, 0x88, 0xFF)

/* Swatch dimensions (Theme tab) */
#define SW_W             64
#define SW_H             32
#define SW_GAP            8

/* Date & Time tab */
#define TZ_SEARCH_MAX    32
#define TZ_BAR_H         22   /* search bar height                           */
#define TZ_ITEM_H        20   /* list row height (FONT_H=16 + 4px pad)       */
#define TZ_LIST_ROWS      7   /* visible rows                                */

/* Timezone database */
typedef struct { const char *label; int offset_min; } tz_entry_t;
static const tz_entry_t s_tz_db[] = {
    { "UTC+0    UTC / London (winter)",              0   },
    { "UTC+0    Reykjavik, Iceland",                 0   },
    { "UTC+0    Accra, Ghana",                       0   },
    { "UTC+1    London (summer, BST)",               60  },
    { "UTC+1    Berlin, Germany (CET)",              60  },
    { "UTC+1    Paris, France",                      60  },
    { "UTC+1    Rome, Italy",                        60  },
    { "UTC+1    Madrid, Spain",                      60  },
    { "UTC+1    Amsterdam, Netherlands",             60  },
    { "UTC+1    Vienna, Austria",                    60  },
    { "UTC+1    Brussels, Belgium",                  60  },
    { "UTC+1    Lagos, Nigeria",                     60  },
    { "UTC+2    Berlin (summer, CEST)",              120 },
    { "UTC+2    Helsinki, Finland",                  120 },
    { "UTC+2    Athens, Greece",                     120 },
    { "UTC+2    Bucharest, Romania",                 120 },
    { "UTC+2    Cairo, Egypt",                       120 },
    { "UTC+2    Johannesburg, South Africa",         120 },
    { "UTC+3    Moscow, Russia",                     180 },
    { "UTC+3    Istanbul, Turkey",                   180 },
    { "UTC+3    Riyadh, Saudi Arabia",               180 },
    { "UTC+3    Nairobi, Kenya",                     180 },
    { "UTC+3:30 Tehran, Iran",                       210 },
    { "UTC+4    Dubai, UAE",                         240 },
    { "UTC+4:30 Kabul, Afghanistan",                 270 },
    { "UTC+5    Karachi, Pakistan",                  300 },
    { "UTC+5:30 Mumbai / Delhi, India (IST)",        330 },
    { "UTC+5:45 Kathmandu, Nepal",                   345 },
    { "UTC+6    Dhaka, Bangladesh",                  360 },
    { "UTC+6:30 Yangon, Myanmar",                    390 },
    { "UTC+7    Bangkok, Thailand",                  420 },
    { "UTC+7    Jakarta, Indonesia",                 420 },
    { "UTC+7    Ho Chi Minh City, Vietnam",          420 },
    { "UTC+8    Beijing / Shanghai, China",          480 },
    { "UTC+8    Singapore",                          480 },
    { "UTC+8    Hong Kong",                          480 },
    { "UTC+8    Perth, Australia (AWST)",            480 },
    { "UTC+9    Tokyo, Japan (JST)",                 540 },
    { "UTC+9    Seoul, South Korea",                 540 },
    { "UTC+9:30 Adelaide, Australia (ACST)",         570 },
    { "UTC+10   Sydney, Australia (AEST)",           600 },
    { "UTC+10   Melbourne, Australia",               600 },
    { "UTC+10   Brisbane, Australia",                600 },
    { "UTC+12   Auckland, New Zealand",              720 },
    { "UTC-3:30 St. John's, Canada (NST)",          -210 },
    { "UTC-4    Halifax, Canada (AST)",             -240 },
    { "UTC-4    Caracas, Venezuela",                -240 },
    { "UTC-4    Santiago, Chile",                   -240 },
    { "UTC-5    New York / Miami, USA (EST)",       -300 },
    { "UTC-5    Toronto, Canada",                   -300 },
    { "UTC-5    Bogota, Colombia",                  -300 },
    { "UTC-5    Lima, Peru",                        -300 },
    { "UTC-6    Chicago, USA (CST)",                -360 },
    { "UTC-6    Mexico City, Mexico",               -360 },
    { "UTC-6    Guatemala City",                    -360 },
    { "UTC-7    Denver, USA (MST)",                 -420 },
    { "UTC-7    Phoenix, USA",                      -420 },
    { "UTC-8    Los Angeles / California (PST)",    -480 },
    { "UTC-8    Seattle, USA",                      -480 },
    { "UTC-8    Vancouver, Canada",                 -480 },
    { "UTC-9    Anchorage, Alaska, USA",            -540 },
    { "UTC-10   Honolulu, Hawaii, USA",             -600 },
    { "UTC-11   Pago Pago, Samoa",                  -660 },
};
#define TZ_COUNT ((int)(sizeof(s_tz_db)/sizeof(s_tz_db[0])))

/* State */
static int       s_tab = 0;
static window_t *s_win = NULL;

/* ── Resolution options ──────────────────────────────────────────────────── */
typedef struct { uint32_t w; uint32_t h; const char *label; } res_opt_t;
static const res_opt_t s_res_opts[] = {
    { 640,  480, "640 x 480"  },
    { 800,  600, "800 x 600"  },
    { 1024, 768, "1024 x 768" },
    { 1280, 720, "1280 x 720" },
};
#define RES_COUNT ((int)(sizeof(s_res_opts)/sizeof(s_res_opts[0])))
#define RES_ITEM_H 20
static uint32_t s_res_list_ry0 = 0;  /* content-relative y of first option */

/* Date & Time search state */
static char s_tz_query[TZ_SEARCH_MAX + 1];
static int  s_tz_qlen   = 0;
static int  s_tz_scroll = 0;
static int  s_tz_sel    = 0;

/* ── String helpers (freestanding — no libc) ─────────────────────────────── */

static void u32_to_str(char *buf, int size, uint32_t v)
{
    char tmp[11]; /* max 10 decimal digits */
    int i = 10;
    tmp[10] = '\0';
    if (v == 0) {
        tmp[--i] = '0';
    } else {
        while (v > 0) {
            tmp[--i] = (char)('0' + (int)(v % 10));
            v /= 10;
        }
    }
    const char *s = tmp + i;
    int j = 0;
    while (j < size - 1 && s[j]) { buf[j] = s[j]; j++; }
    buf[j] = '\0';
}

static void u64_to_str(char *buf, int size, uint64_t v)
{
    char tmp[21]; /* max 20 decimal digits */
    int i = 20;
    tmp[20] = '\0';
    if (v == 0) {
        tmp[--i] = '0';
    } else {
        while (v > 0) {
            tmp[--i] = (char)('0' + (int)(v % 10));
            v /= 10;
        }
    }
    const char *s = tmp + i;
    int j = 0;
    while (j < size - 1 && s[j]) { buf[j] = s[j]; j++; }
    buf[j] = '\0';
}

/* Append src to dst, updating *len; dst has capacity maxlen (incl. NUL). */
static void sapp(char *dst, int *len, int maxlen, const char *src)
{
    while (*len < maxlen - 1 && *src)
        dst[(*len)++] = *src++;
    dst[*len] = '\0';
}

/* Timezone case-insensitive substring search */
static int tz_lc(char c) { return (c>='A'&&c<='Z')?(c+32):c; }
static int tz_match(const char *hay, const char *needle)
{
    if (!needle[0]) return 1;
    for (; *hay; hay++) {
        const char *h = hay, *n = needle;
        while (*n && tz_lc(*h) == tz_lc(*n)) { h++; n++; }
        if (!*n) return 1;
    }
    return 0;
}
static int tz_filter(int *out, int max)
{
    int n = 0;
    for (int i = 0; i < TZ_COUNT && n < max; i++)
        if (tz_match(s_tz_db[i].label, s_tz_query))
            out[n++] = i;
    return n;
}

/* Build "UTC+H:MM" string from offset in minutes */
static void fmt_offset(char *buf, int off)
{
    int i = 0;
    buf[i++]='U'; buf[i++]='T'; buf[i++]='C';
    if (off < 0) { buf[i++] = '-'; off = -off; } else { buf[i++] = '+'; }
    int h = off / 60, m = off % 60;
    if (h >= 10) { buf[i++]=(char)('0'+h/10); buf[i++]=(char)('0'+h%10); }
    else         { buf[i++]=(char)('0'+h); }
    if (m) { buf[i++]=':'; buf[i++]=(char)('0'+m/10); buf[i++]=(char)('0'+m%10); }
    buf[i] = '\0';
}

/* ── Theme data (mirrors desktop.c — kept in sync) ───────────────────────── */

static const uint8_t s_themes[5][6] = {
    {0x0A, 0x10, 0x28, 0x08, 0x14, 0x1A},  /* 0: Navy/Teal  */
    {0x18, 0x08, 0x30, 0x10, 0x04, 0x10},  /* 1: Indigo     */
    {0x08, 0x18, 0x10, 0x04, 0x14, 0x06},  /* 2: Forest     */
    {0x28, 0x08, 0x10, 0x14, 0x04, 0x06},  /* 3: Crimson    */
    {0x10, 0x10, 0x18, 0x08, 0x08, 0x0C},  /* 4: Charcoal   */
};

static const char *s_theme_names[5] = {
    "Navy", "Indigo", "Forest", "Crimson", "Charcoal"
};

/* Draw a mini gradient swatch at (bx, by) of size bw x bh for theme i. */
static void draw_swatch(uint32_t bx, uint32_t by,
                        uint32_t bw, uint32_t bh, int t)
{
    if (t < 0 || t > 4) return;
    const uint8_t *th = s_themes[t];
    for (uint32_t x = 0; x < bw; x++) {
        uint8_t r = th[0] + (uint8_t)((x * th[3]) / bw);
        uint8_t g = th[1] + (uint8_t)((x * th[4]) / bw);
        uint8_t b = th[2] + (uint8_t)((x * th[5]) / bw);
        fb_vline(bx + x, by, bh, RGB(r, g, b));
    }
}

/* ── Shared drawing helpers ──────────────────────────────────────────────── */

/* Two-column label + value row. */
static void draw_row(uint32_t lx, uint32_t y,
                     const char *label, const char *value)
{
    font_puts_at(lx,                       y, label, SET_FG_DIM);
    font_puts_at(lx + (uint32_t)SET_LABEL_W, y, value, SET_FG);
}

/* Accent section header + thin separator line below it. */
static void draw_section(uint32_t lx, uint32_t y, uint32_t w,
                         const char *title)
{
    font_puts_at(lx, y, title, SET_FG_ACCENT);
    fb_hline(lx, y + (uint32_t)FONT_H + 2u, w, SET_SEP_CLR);
}

/* Apply a timezone offset: updates the live clock immediately and saves
 * to CMOS so the setting persists across reboots.  Closes the settings
 * window so the user can see the taskbar clock update. */
static void settings_select_tz(int offset_min)
{
    timezone_set_offset(offset_min);
    rtc_cmos_save_tz(offset_min);
    taskbar_draw_clock();           /* immediately update the taskbar clock */
    if (s_win) win_draw(s_win);     /* refresh "Current offset:" row        */
}

/* ── Per-tab content painters ────────────────────────────────────────────── */

static void paint_about(uint32_t px, uint32_t py, uint32_t pw)
{
    uint32_t lx = px + (uint32_t)SET_COL_PAD;
    uint32_t sw = pw > 2u*(uint32_t)SET_COL_PAD ? pw-2u*(uint32_t)SET_COL_PAD : pw;
    uint32_t y  = py + 12u;

    draw_section(lx, y, sw, "Operating System");
    y += (uint32_t)FONT_H + 8u;
    draw_row(lx, y, "Name:",         "MelonOS");               y += 20u;
    draw_row(lx, y, "Version:",      "0.1.0");                  y += 20u;
    draw_row(lx, y, "Architecture:", "x86-64");                 y += 20u;
    draw_row(lx, y, "Kernel type:",  "Freestanding C");         y += 30u;

    draw_section(lx, y, sw, "Memory");
    y += (uint32_t)FONT_H + 8u;

    char sf[12], st[12];
    u64_to_str(sf, 12, pmm_free_pages());
    u64_to_str(st, 12, pmm_total_pages());
    char pages[40]; int pn = 0;
    sapp(pages, &pn, 40, sf);
    sapp(pages, &pn, 40, " / ");
    sapp(pages, &pn, 40, st);
    sapp(pages, &pn, 40, " pages (4 KB each)");
    draw_row(lx, y, "Available:", pages); y += 20u;

    char sfk[16];
    u64_to_str(sfk, 16, pmm_free_pages() * 4ULL);
    char kbfree[24]; int kn = 0;
    sapp(kbfree, &kn, 24, sfk);
    sapp(kbfree, &kn, 24, " KB free");
    draw_row(lx, y, "Free:", kbfree);
}

static void paint_display(uint32_t px, uint32_t py, uint32_t pw)
{
    uint32_t lx = px + (uint32_t)SET_COL_PAD;
    uint32_t sw = pw > 2u*(uint32_t)SET_COL_PAD ? pw-2u*(uint32_t)SET_COL_PAD : pw;
    uint32_t y  = py + 12u;

    draw_section(lx, y, sw, "Display");
    y += (uint32_t)FONT_H + 8u;

    /* Resolution picker */
    font_puts_at(lx, y, "Resolution:", SET_FG_DIM);
    y += 20u;

    /* Record content-relative y for click detection */
    s_res_list_ry0 = y - py;

    uint32_t cur_w = fb_width(), cur_h = fb_height();
    for (int i = 0; i < RES_COUNT; i++) {
        int is_cur = (s_res_opts[i].w == cur_w && s_res_opts[i].h == cur_h);
        uint32_t row_bg = is_cur ? SET_LIST_SEL : SET_LIST_BG;
        fb_fill_rect(lx, y, sw, (uint32_t)RES_ITEM_H - 2u, row_bg);
        fb_draw_rect(lx, y, sw, (uint32_t)RES_ITEM_H - 2u, SET_SEP_CLR);
        uint32_t fg = is_cur ? SET_FG_ACCENT : SET_FG;
        const char *bullet = is_cur ? "* " : "  ";
        font_puts_at(lx + 6u, y + 2u, bullet, fg);
        font_puts_at(lx + 6u + 2u*(uint32_t)FONT_W, y + 2u, s_res_opts[i].label, fg);
        y += (uint32_t)RES_ITEM_H;
    }
    y += 10u;

    draw_row(lx, y, "Color depth:", "24 bpp");     y += 20u;
    draw_row(lx, y, "Framebuffer:", "Linear VBE"); y += 30u;

    draw_section(lx, y, sw, "Memory");
    y += (uint32_t)FONT_H + 8u;
    draw_row(lx, y, "Page size:",   "4096 bytes"); y += 20u;

    char stot[12], sfre[12], suse[12];
    u64_to_str(stot, 12, pmm_total_pages());
    u64_to_str(sfre, 12, pmm_free_pages());
    u64_to_str(suse, 12, pmm_used_pages());
    draw_row(lx, y, "Total pages:", stot); y += 20u;
    draw_row(lx, y, "Free pages:",  sfre); y += 20u;
    draw_row(lx, y, "Used pages:",  suse);
}

static void paint_theme(uint32_t px, uint32_t py, uint32_t pw)
{
    uint32_t lx = px + (uint32_t)SET_COL_PAD;
    uint32_t sw = pw > 2u*(uint32_t)SET_COL_PAD ? pw-2u*(uint32_t)SET_COL_PAD : pw;
    uint32_t y  = py + 12u;

    draw_section(lx, y, sw, "Wallpaper Theme");
    y += (uint32_t)FONT_H + 8u;

    int active = desktop_get_theme();
    for (int i = 0; i < 5; i++) {
        uint32_t sx = lx + (uint32_t)i * ((uint32_t)SW_W + (uint32_t)SW_GAP);
        draw_swatch(sx, y, (uint32_t)SW_W, (uint32_t)SW_H, i);
        uint32_t bc = (i == active) ? RGB(0xFF,0xFF,0xFF) : RGB(0x44,0x44,0x66);
        fb_draw_rect(sx, y, (uint32_t)SW_W, (uint32_t)SW_H, bc);
        font_puts_at(sx + 2u, y + (uint32_t)SW_H + 4u, s_theme_names[i], SET_FG_DIM);
    }
    font_puts_at(lx, y + (uint32_t)SW_H + (uint32_t)FONT_H + 10u,
                 "Click a swatch to apply the wallpaper theme.", SET_FG_DIM);
}

static void paint_datetime(uint32_t px, uint32_t py, uint32_t pw)
{
    uint32_t lx = px + (uint32_t)SET_COL_PAD;
    uint32_t sw = pw > 2u*(uint32_t)SET_COL_PAD ? pw-2u*(uint32_t)SET_COL_PAD : pw;
    uint32_t y  = py + 12u;

    /* Section header */
    draw_section(lx, y, sw, "Timezone");
    y += (uint32_t)FONT_H + 8u;

    /* Current offset */
    char cur[12]; fmt_offset(cur, timezone_offset_minutes());
    draw_row(lx, y, "Current offset:", cur);
    y += 24u;

    /* Search bar */
    fb_fill_rect(lx, y, sw, (uint32_t)TZ_BAR_H, SET_BAR_BG);
    fb_draw_rect(lx, y, sw, (uint32_t)TZ_BAR_H, SET_BAR_BD);
    static char disp[TZ_SEARCH_MAX + 2];
    int di = 0;
    for (int i = 0; i < s_tz_qlen; i++) disp[di++] = s_tz_query[i];
    disp[di++] = '_'; disp[di] = '\0';
    font_puts_at(lx + 6u, y + 3u, disp, SET_FG);
    if (s_tz_qlen == 0)
        font_puts_at(lx + 6u, y + 3u, "Type to search city or timezone...", SET_FG_DIM);
    y += (uint32_t)TZ_BAR_H + 4u;

    /* Filtered list */
    int matches[TZ_COUNT];
    int nm = tz_filter(matches, TZ_COUNT);
    if (s_tz_scroll > nm - TZ_LIST_ROWS) s_tz_scroll = nm - TZ_LIST_ROWS;
    if (s_tz_scroll < 0) s_tz_scroll = 0;
    if (s_tz_sel >= nm) s_tz_sel = nm > 0 ? nm - 1 : 0;

    fb_fill_rect(lx, y, sw, (uint32_t)(TZ_LIST_ROWS * TZ_ITEM_H), SET_LIST_BG);
    for (int row = 0; row < TZ_LIST_ROWS; row++) {
        int mi = s_tz_scroll + row;
        uint32_t ry = y + (uint32_t)(row * TZ_ITEM_H);
        if (mi >= nm) break;
        if (mi == s_tz_sel) {
            fb_fill_rect(lx, ry, sw, (uint32_t)TZ_ITEM_H, SET_LIST_SEL);
            font_puts_at(lx + 8u, ry + 2u, s_tz_db[matches[mi]].label, SET_FG);
        } else {
            font_puts_at(lx + 8u, ry + 2u, s_tz_db[matches[mi]].label,
                         RGB(0xCC, 0xCC, 0xEE));
        }
    }
    /* Scrollbar */
    if (nm > TZ_LIST_ROWS) {
        uint32_t sb_x = lx + sw - 4u;
        uint32_t sb_h = (uint32_t)(TZ_LIST_ROWS * TZ_ITEM_H);
        uint32_t th_h = sb_h * (uint32_t)TZ_LIST_ROWS / (uint32_t)nm;
        if (th_h < 4) th_h = 4;
        uint32_t th_y = y + sb_h * (uint32_t)s_tz_scroll / (uint32_t)nm;
        fb_fill_rect(sb_x, y, 4u, sb_h, RGB(0x28,0x28,0x40));
        fb_fill_rect(sb_x, th_y, 4u, th_h, SET_BAR_BD);
    }
    y += (uint32_t)(TZ_LIST_ROWS * TZ_ITEM_H) + 4u;

    /* Result count hint */
    char nm_s[8]; int ni = 0;
    if (nm == 0) { nm_s[ni++] = '0'; } else {
        int tmp = nm, st = 0;
        while (tmp) { nm_s[ni++] = (char)('0' + tmp % 10); tmp /= 10; }
        int en = ni - 1;
        while (st < en) { char t = nm_s[st]; nm_s[st]=nm_s[en]; nm_s[en]=t; st++; en--; }
    }
    nm_s[ni] = '\0';
    static char hint[48]; int hn = 0;
    sapp(hint, &hn, 48, nm_s);
    sapp(hint, &hn, 48, " results  |  arrows + Enter or click to select");
    font_puts_at(lx, y, hint, SET_FG_DIM);
}

/* ── Main paint callback ─────────────────────────────────────────────────── */

static void settings_paint(window_t *win, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    /* Fill whole content area */
    fb_fill_rect(cx, cy, cw, ch, SET_BG);

    /* Sidebar background */
    fb_fill_rect(cx, cy, (uint32_t)SET_SIDEBAR, ch, SET_SIDE_BG);

    /* Vertical separator line between sidebar and content pane */
    fb_vline(cx + (uint32_t)SET_SIDEBAR, cy, ch, SET_VLINE_CLR);

    /* ── Tab buttons ──────────────────────────────────────────────────────── */
    static const char *tab_labels[SET_NTABS] = {
        "About", "Display", "Theme", "Date & Time"
    };
    for (int i = 0; i < SET_NTABS; i++) {
        uint32_t ty = cy + (uint32_t)SET_TAB_Y0
                      + (uint32_t)i * ((uint32_t)SET_TAB_H + (uint32_t)SET_TAB_GAP);

        if (i == s_tab) {
            /* Active: filled highlight + 3-px left accent bar */
            fb_fill_rect(cx, ty, (uint32_t)SET_SIDEBAR,
                         (uint32_t)SET_TAB_H, SET_TAB_ACT);
            fb_fill_rect(cx, ty, 3u, (uint32_t)SET_TAB_H, SET_FG_ACCENT);
        }

        uint32_t text_y = ty + ((uint32_t)SET_TAB_H - (uint32_t)FONT_H) / 2u;
        font_puts_at(cx + 6u, text_y,
                     tab_labels[i],
                     (i == s_tab) ? SET_FG : SET_FG_DIM);
    }

    /* ── Content pane ─────────────────────────────────────────────────────── */
    uint32_t px = cx + (uint32_t)SET_SIDEBAR + 1u;
    uint32_t pw = cw > (uint32_t)SET_SIDEBAR + 1u
                  ? cw - (uint32_t)SET_SIDEBAR - 1u : 0u;

    switch (s_tab) {
    case 0: paint_about(px, cy, pw);    break;
    case 1: paint_display(px, cy, pw);  break;
    case 2: paint_theme(px, cy, pw);    break;
    case 3: paint_datetime(px, cy, pw); break;
    default: break;
    }
}

/* ── Click handler ───────────────────────────────────────────────────────── */

static void settings_click(window_t *win, uint32_t mx, uint32_t my,
                            void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    /* Ignore out-of-bounds */
    if (mx < cx || my < cy || mx >= cx + cw || my >= cy + ch) return;

    uint32_t rx = mx - cx;  /* click position relative to content top-left */
    uint32_t ry = my - cy;

    /* Sidebar: tab switch */
    if (rx < (uint32_t)SET_SIDEBAR) {
        for (int i = 0; i < SET_NTABS; i++) {
            uint32_t ty = (uint32_t)SET_TAB_Y0
                          + (uint32_t)i * ((uint32_t)SET_TAB_H
                                           + (uint32_t)SET_TAB_GAP);
            if (ry >= ty && ry < ty + (uint32_t)SET_TAB_H) {
                if (s_tab != i) {
                    s_tab = i;
                    /* Always start the timezone list fresh when entering tab 3 */
                    if (i == 3) {
                        s_tz_qlen     = 0;
                        s_tz_query[0] = '\0';
                        s_tz_scroll   = 0;
                        s_tz_sel      = 0;
                    }
                    win_draw(win);
                }
                return;
            }
        }
        return;
    }

    /* Display tab: resolution list click */
    if (s_tab == 1 && s_res_list_ry0 > 0) {
        uint32_t list_end = s_res_list_ry0 + (uint32_t)(RES_COUNT * RES_ITEM_H);
        if (ry >= s_res_list_ry0 && ry < list_end) {
            int idx = (int)((ry - s_res_list_ry0) / (uint32_t)RES_ITEM_H);
            if (idx >= 0 && idx < RES_COUNT) {
                uint32_t nw = s_res_opts[idx].w;
                uint32_t nh = s_res_opts[idx].h;
                if (nw != fb_width() || nh != fb_height()) {
                    if (fb_set_resolution(nw, nh)) {
                        win_destroy(s_win);
                        s_win = NULL;
                        scene_repaint();
                    }
                }
            }
            return;
        }
    }

    /* Theme tab: swatch click */
    if (s_tab == 2) {
        uint32_t lx = (uint32_t)SET_SIDEBAR + 1u + (uint32_t)SET_COL_PAD;
        uint32_t swy = 12u + (uint32_t)FONT_H + 8u;

        if (ry >= swy && ry < swy + (uint32_t)SW_H) {
            for (int i = 0; i < 5; i++) {
                uint32_t sx = lx + (uint32_t)i * ((uint32_t)SW_W
                                                   + (uint32_t)SW_GAP);
                if (rx >= sx && rx < sx + (uint32_t)SW_W) {
                    desktop_set_theme(i);
                    scene_repaint();
                    return;
                }
            }
        }
    }

    /* Date & Time tab: list row click */
    if (s_tab == 3) {
        uint32_t lx  = (uint32_t)SET_SIDEBAR + 1u + (uint32_t)SET_COL_PAD;
        uint32_t sw  = (cw > (uint32_t)SET_SIDEBAR + 1u
                        ? cw - (uint32_t)SET_SIDEBAR - 1u : 0u);
        sw = sw > 2u*(uint32_t)SET_COL_PAD ? sw - 2u*(uint32_t)SET_COL_PAD : sw;
        /* list starts at y = py+12 + FONT_H+8 (section) + 24 (offset) + TZ_BAR_H+4 */
        uint32_t list_y = 12u + (uint32_t)FONT_H + 8u + 24u
                          + (uint32_t)TZ_BAR_H + 4u;
        uint32_t list_h = (uint32_t)(TZ_LIST_ROWS * TZ_ITEM_H);
        if (rx >= lx && rx < lx + sw && ry >= list_y && ry < list_y + list_h) {
            int row = (int)((ry - list_y) / (uint32_t)TZ_ITEM_H);
            int matches[TZ_COUNT];
            int nm = tz_filter(matches, TZ_COUNT);
            int mi = s_tz_scroll + row;
            if (mi < nm) {
                s_tz_sel = mi;
                settings_select_tz(s_tz_db[matches[mi]].offset_min);
                /* settings_select_tz destroys s_win — return immediately */
                return;
            }
        }
    }
}

/* ── Public API ──────────────────────────────────────────────────────────── */

static int settings_on_close(window_t *w, void *ud)
{
    (void)w; (void)ud;
    s_win = NULL;
    return 1;
}

static void settings_scroll_cb(window_t *w, int8_t delta, void *ud)
{
    (void)w; (void)ud;
    if (s_tab != 3) return;   /* only the Date & Time tab has a scrollable list */
    s_tz_scroll += (int)delta;
    if (s_tz_scroll < 0) s_tz_scroll = 0;
    win_draw(s_win);
}

void settings_open(void)
{
    if (s_win && s_win->active && s_win->paint == settings_paint) {
        win_focus(s_win);
        win_draw(s_win);
        return;
    }

    s_win = win_create((int32_t)SET_X, (int32_t)SET_Y,
                       (uint32_t)SET_W, (uint32_t)SET_H,
                       "Settings", settings_paint, NULL);
    if (s_win) {
        s_win->on_click  = settings_click;
        s_win->on_close  = settings_on_close;
        s_win->on_scroll = settings_scroll_cb;
        win_focus(s_win);
    }
}

void settings_open_datetime(void)
{
    /* Reset search state so the list always starts fresh */
    s_tz_qlen   = 0;
    s_tz_query[0] = '\0';
    s_tz_scroll = 0;
    s_tz_sel    = 0;
    s_tab = 3;
    settings_open();
    if (s_win) win_draw(s_win);
}

int settings_key(char k)
{
    if (!s_win || !s_win->active || !win_is_focused(s_win) || s_tab != 3) return 0;

    if (k == '\b') {
        /* Backspace */
        if (s_tz_qlen > 0) {
            s_tz_query[--s_tz_qlen] = '\0';
            s_tz_scroll = 0; s_tz_sel = 0;
            win_draw(s_win);
        }
        return 1;
    }
    if (k == '\r' || k == '\n') {
        /* Enter: select highlighted entry, close settings, show restart dialog */
        int matches[TZ_COUNT];
        int nm = tz_filter(matches, TZ_COUNT);
        if (nm > 0 && s_tz_sel < nm)
            settings_select_tz(s_tz_db[matches[s_tz_sel]].offset_min);
        return 1;
    }
    if (k == KEY_UP) {
        if (s_tz_sel > 0) {
            s_tz_sel--;
            if (s_tz_sel < s_tz_scroll) s_tz_scroll = s_tz_sel;
            win_draw(s_win);
        }
        return 1;
    }
    if (k == KEY_DOWN) {
        int matches[TZ_COUNT];
        int nm = tz_filter(matches, TZ_COUNT);
        if (s_tz_sel < nm - 1) {
            s_tz_sel++;
            if (s_tz_sel >= s_tz_scroll + TZ_LIST_ROWS)
                s_tz_scroll = s_tz_sel - TZ_LIST_ROWS + 1;
            win_draw(s_win);
        }
        return 1;
    }
    /* Printable char: append to query */
    if (k >= 0x20 && k < 0x7F && s_tz_qlen < TZ_SEARCH_MAX) {
        s_tz_query[s_tz_qlen++] = k;
        s_tz_query[s_tz_qlen]   = '\0';
        s_tz_scroll = 0; s_tz_sel = 0;
        win_draw(s_win);
        return 1;
    }
    return 0;
}
