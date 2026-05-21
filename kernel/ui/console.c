#include "console.h"
#include "window.h"
#include "fb.h"
#include "font.h"

/* ── Layout ──────────────────────────────────────────────────────────────── */
#define CON_W           580
#define CON_H           320
#define CON_X           110
#define CON_Y            60
#define CON_PAD           6
#define CON_MAX_LINES    64
#define CON_LINE_W      120   /* max chars per stored line */

/* ── Colours ──────────────────────────────────────────────────────────────── */
#define CON_BG          RGB(0x08, 0x08, 0x10)
#define CON_FG          RGB(0xCC, 0xFF, 0xCC)
#define CON_DIM         RGB(0x66, 0x88, 0x66)
#define CON_EXIT_OK     RGB(0x80, 0xFF, 0x80)
#define CON_EXIT_ERR    RGB(0xFF, 0x80, 0x80)
#define CON_BORDER      RGB(0x33, 0x44, 0x33)

/* ── State ───────────────────────────────────────────────────────────────── */
static window_t *s_win   = NULL;
static int       s_active = 0;   /* 1 = process is running / window open */

static char      s_lines[CON_MAX_LINES][CON_LINE_W];
static int       s_count = 0;   /* total lines pushed */
static int       s_scroll = 0;

/* accumulator for partial lines (no newline yet) */
static char      s_lb[CON_LINE_W];
static int       s_ll = 0;

static char      s_title[48];

/* ── Helpers ──────────────────────────────────────────────────────────────── */
static void con_strcpy(char *dst, const char *src, int max)
{
    int i = 0;
    while (i < max - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void con_push(const char *line)
{
    int slot = s_count % CON_MAX_LINES;
    con_strcpy(s_lines[slot], line, CON_LINE_W);
    s_count++;
    s_scroll = 0;   /* snap to bottom */
}

/* ── Paint ───────────────────────────────────────────────────────────────── */
static void con_paint(window_t *w, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(w, &cx, &cy, &cw, &ch);

    fb_fill_rect(cx, cy, cw, ch, CON_BG);
    fb_draw_rect(cx, cy, cw, ch, CON_BORDER);

    uint32_t inner_x = cx + (uint32_t)CON_PAD;
    uint32_t inner_y = cy + (uint32_t)CON_PAD;
    uint32_t inner_w = cw > 2u * (uint32_t)CON_PAD ? cw - 2u * (uint32_t)CON_PAD : 0u;
    uint32_t inner_h = ch > 2u * (uint32_t)CON_PAD ? ch - 2u * (uint32_t)CON_PAD : 0u;

    uint32_t rows = inner_h / (uint32_t)FONT_H;
    uint32_t cols = inner_w / (uint32_t)FONT_W;
    if (!rows || !cols) return;

    /* Determine which lines to show */
    int total = s_count;
    int first = total > (int)rows ? total - (int)rows - s_scroll : 0;
    if (first < 0) first = 0;
    int last  = first + (int)rows;
    if (last > total) last = total;

    for (int li = first; li < last; li++) {
        const char *line = s_lines[li % CON_MAX_LINES];
        uint32_t py = inner_y + (uint32_t)(li - first) * (uint32_t)FONT_H;

        /* Pick colour: last line that starts with "───" is exit banner */
        uint32_t color = CON_FG;
        if (line[0] == '\x01') {            /* exit banner marker */
            int code = (int)(unsigned char)line[1];
            color = (code == 0) ? CON_EXIT_OK : CON_EXIT_ERR;
            line += 2;
        }

        /* Print up to cols characters */
        char buf[CON_LINE_W + 1];
        int ci = 0;
        while (ci < (int)cols && line[ci]) { buf[ci] = line[ci]; ci++; }
        buf[ci] = '\0';
        font_puts_at(inner_x, py, buf, color);
    }
}

/* ── Close callback ───────────────────────────────────────────────────────── */
static int con_on_close(window_t *w, void *ud)
{
    (void)w; (void)ud;
    s_win    = NULL;
    s_active = 0;
    return 1;
}

static void con_scroll_cb(window_t *w, int8_t delta, void *ud)
{
    (void)w; (void)ud;
    s_scroll -= (int)delta;
    if (s_scroll < 0) s_scroll = 0;
    if (s_win) win_draw(s_win);
}

/* ── Public API ───────────────────────────────────────────────────────────── */

void console_begin(const char *prog_name)
{
    /* Reset state */
    s_count  = 0;
    s_scroll = 0;
    s_ll     = 0;
    s_lb[0]  = '\0';

    /* Build title */
    const char *pre = "Console: ";
    int ti = 0;
    while (*pre && ti < (int)sizeof(s_title) - 1) s_title[ti++] = *pre++;
    int ni = 0;
    while (prog_name[ni] && ti < (int)sizeof(s_title) - 1)
        s_title[ti++] = prog_name[ni++];
    s_title[ti] = '\0';

    /* Close any existing console window */
    if (s_win) {
        win_destroy(s_win);
        s_win = NULL;
    }

    s_win = win_create(CON_X, CON_Y, CON_W, CON_H,
                       s_title, con_paint, NULL);
    if (!s_win) return;

    s_win->on_close  = con_on_close;
    s_win->on_scroll = con_scroll_cb;
    s_active = 1;

    win_focus(s_win);
    win_draw(s_win);
}

void console_write(const char *buf, int len)
{
    for (int i = 0; i < len; i++) {
        char c = buf[i];
        if (c == '\n' || s_ll >= CON_LINE_W - 1) {
            s_lb[s_ll] = '\0';
            con_push(s_lb);
            s_ll = 0;
            if (c == '\n') continue;
        }
        if (c != '\r' && (unsigned char)c >= 0x20u)
            s_lb[s_ll++] = c;
    }
    if (s_win) win_draw(s_win);
}

void console_end(int exit_code)
{
    /* Flush any partial line */
    if (s_ll > 0) {
        s_lb[s_ll] = '\0';
        con_push(s_lb);
        s_ll = 0;
    }

    /* Push a separator + exit-code banner.
     * First byte 0x01 = exit marker, second byte = code clamped to 0-255. */
    char banner[CON_LINE_W];
    banner[0] = '\x01';
    banner[1] = (char)(unsigned char)(exit_code & 0xFF);
    const char *msg = exit_code == 0
        ? "--- Process exited successfully (0) ---"
        : "--- Process exited with error ---";
    int bi = 2;
    while (*msg && bi < CON_LINE_W - 1) banner[bi++] = *msg++;
    banner[bi] = '\0';
    con_push(banner);

    /* Mark not actively running (window stays open for reading) */
    s_active = 0;

    /* Update title to show exit code */
    if (s_win) {
        /* Append exit marker to the title in-place (48-char limit) */
        char *t = s_win->title;
        int tlen = 0;
        while (t[tlen]) tlen++;
        const char *suf = exit_code == 0 ? " [OK]" : " [ERR]";
        while (*suf && tlen < 47) t[tlen++] = *suf++;
        t[tlen] = '\0';
        win_draw(s_win);
    }
}

int console_is_active(void)
{
    return s_active;
}
