/*
 * MelonScript interpreter
 *
 * Pipeline: source → Lexer → Token stream → Recursive-descent Parser
 *           → AST (arena-alloc'd) → Tree-walking Interpreter → output
 *
 * Design constraints (freestanding kernel, no libc):
 *   - ONE global static context lives in .bss — no heap allocation needed.
 *     (The hobby-OS heap grows one 4 KB page at a time; a 50+ KB kmalloc
 *     would loop forever searching for a contiguous block.)
 *   - A single 24 KB arena stores the parsed AST; it persists across
 *     multiple script_exec() calls so REPL function definitions survive
 *     between inputs.  Call script_reset() to discard everything.
 *   - Strings capped at STR_MAX (96) characters.
 *   - Function call depth limited to MAX_DEPTH (6) to bound stack usage.
 *   - Loop iterations capped at 1 000 000 to prevent hangs.
 */

#include "script.h"
#include <stdint.h>
#include <stddef.h>
#include "../fs/vfs.h"
#include "../ui/window.h"
#include "../drivers/fb.h"
#include "../drivers/font.h"
#include "../drivers/keyboard.h"
#include "../drivers/mouse.h"
#include "../drivers/cursor.h"
#include "../net/net.h"
#include "../net/dns.h"
#include "../net/tcp.h"

/* ── Compile-time limits ─────────────────────────────────────────────────── */
#define ARENA_SIZE      (64 * 1024)
#define ENV_GLOBAL_MAX  32
#define ENV_LOCAL_MAX   12
#define FN_REG_MAX      12
#define STR_MAX         96
#define MAX_DEPTH       24
#define MAX_BLOCK       32
#define MAX_CALL_ARGS    8
#define MAX_FN_PARAMS    8
#define LOOP_LIMIT  1000000
#define ARR_CAP          16   /* max elements per array */

/* ── Network / http_get buffer ───────────────────────────────────────────── */
#define HTTP_BUF   2048
static char s_http_buf[HTTP_BUF];  /* shared, blocking — one call at a time */
#define IMPORT_SRC_MAX 4096
static char s_import_src[IMPORT_SRC_MAX]; /* shared import buffer — safe because source is parsed before sub-exec */

/* ── Script GUI limits ───────────────────────────────────────────────────── */
#define GUI_WIN_MAX   4    /* max windows a script can have open at once */
#define GUI_DL_MAX   32    /* display list entries per script window     */

/* ── String helpers (no libc) ───────────────────────────────────────────── */
static int ms_strlen(const char *s)
{
    int n = 0; while (s[n]) n++; return n;
}
static int ms_strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static void ms_strcpy(char *d, const char *s, int max)
{
    int i = 0;
    while (i < max - 1 && s[i]) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void ms_strcat(char *d, const char *s, int max)
{
    int dl = ms_strlen(d), i = 0;
    while (dl + i < max - 1 && s[i]) { d[dl + i] = s[i]; i++; }
    d[dl + i] = '\0';
}
static void ms_memset(void *p, int v, int n)
{
    unsigned char *b = (unsigned char *)p;
    while (n--) *b++ = (unsigned char)v;
}
static int ms_isdigit(char c) { return c >= '0' && c <= '9'; }
static int ms_isalpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
static int ms_isalnum(char c) { return ms_isalpha(c) || ms_isdigit(c); }
static int ms_isspace(char c) { return c == ' ' || c == '\t' || c == '\r'; }

static void ms_i64tostr(int64_t n, char *buf, int max)
{
    if (max < 2) return;
    if (n == 0) { buf[0] = '0'; buf[1] = 0; return; }
    int neg = (n < 0);
    uint64_t u = neg ? (uint64_t)(-(n + 1)) + 1u : (uint64_t)n;
    char tmp[22]; int i = 0;
    while (u > 0 && i < 21) { tmp[i++] = '0' + (int)(u % 10); u /= 10; }
    int p = 0;
    if (neg && p < max - 1) buf[p++] = '-';
    while (i > 0 && p < max - 1) buf[p++] = tmp[--i];
    buf[p] = '\0';
}
static int64_t ms_strtoi64(const char *s)
{
    int64_t r = 0; int neg = 0;
    while (ms_isspace(*s)) s++;
    if (*s == '-') { neg = 1; s++; }
    while (ms_isdigit(*s)) { r = r * 10 + (*s - '0'); s++; }
    return neg ? -r : r;
}

/* ── Arena allocator ─────────────────────────────────────────────────────── */
typedef struct { char *base; int cap; int used; } arena_t;

static void arena_init(arena_t *a, char *buf, int cap)
{
    a->base = buf; a->cap = cap; a->used = 0;
}
static void *arena_alloc(arena_t *a, int size)
{
    size = (size + 7) & ~7;
    if (a->used + size > a->cap) return NULL;
    char *p = a->base + a->used;
    a->used += size;
    ms_memset(p, 0, size);
    return p;
}
static void arena_reset(arena_t *a) { a->used = 0; }

/* ── Value type ──────────────────────────────────────────────────────────── */
#define VAL_NIL  0
#define VAL_INT  1
#define VAL_BOOL 2
#define VAL_STR  3
#define VAL_ARR  4

/* Array header stored in arena; ARR_CAP val_t elements follow immediately. */
typedef struct { int32_t len; int32_t cap; } arr_hdr_t;
/* Access elements: val_t *elems = (val_t *)(hdr + 1); */

typedef struct { int8_t type; int64_t i; char s[STR_MAX]; arr_hdr_t *arr; } val_t;

static val_t v_nil (void)          { val_t v; ms_memset(&v,0,sizeof(v)); return v; }
static val_t v_int (int64_t n)     { val_t v; ms_memset(&v,0,sizeof(v)); v.type=VAL_INT;  v.i=n;  return v; }
static val_t v_bool(int b)         { val_t v; ms_memset(&v,0,sizeof(v)); v.type=VAL_BOOL; v.i=b?1:0; return v; }
static val_t v_str (const char *s) { val_t v; ms_memset(&v,0,sizeof(v)); v.type=VAL_STR;  ms_strcpy(v.s,s,STR_MAX); return v; }
static val_t v_arr (arr_hdr_t *h)  { val_t v; ms_memset(&v,0,sizeof(v)); v.type=VAL_ARR;  v.arr=h; return v; }

static int val_truthy(val_t v)
{
    switch (v.type) {
    case VAL_NIL:  return 0;
    case VAL_INT:  return v.i != 0;
    case VAL_BOOL: return v.i != 0;
    case VAL_STR:  return v.s[0] != '\0';
    case VAL_ARR:  return v.arr && v.arr->len > 0;
    default: return 0;
    }
}
static void val_to_str(val_t v, char *buf, int max)
{
    switch (v.type) {
    case VAL_NIL:  ms_strcpy(buf, "nil",   max); break;
    case VAL_INT:  ms_i64tostr(v.i, buf, max);  break;
    case VAL_BOOL: ms_strcpy(buf, v.i ? "true" : "false", max); break;
    case VAL_STR:  ms_strcpy(buf, v.s, max);    break;
    case VAL_ARR: {
        ms_strcpy(buf, "[", max);
        if (v.arr) {
            val_t *elems = (val_t *)(v.arr + 1);
            for (int i = 0; i < v.arr->len; i++) {
                if (i) ms_strcat(buf, ", ", max);
                char tmp[STR_MAX]; val_to_str(elems[i], tmp, STR_MAX);
                ms_strcat(buf, tmp, max);
            }
        }
        ms_strcat(buf, "]", max);
        break;
    }
    default:       ms_strcpy(buf, "?",    max);  break;
    }
}

/* ── Script GUI display list ─────────────────────────────────────────────── */
typedef enum {
    DL_NONE=0, DL_FILL, DL_LABEL, DL_BUTTON, DL_RECT, DL_LINE, DL_IMAGE
} dl_type_t;

typedef struct {
    dl_type_t type;
    int32_t   x, y, w, h;
    uint32_t  color;
    uint32_t  color2;   /* button border / secondary colour */
    char      text[64]; /* label text OR vfs path for images */
} dl_entry_t;

typedef struct {
    int        active;
    window_t  *win;
    dl_entry_t dl[GUI_DL_MAX];
    int        dl_count;
    uint32_t   bg_color;
} gui_win_slot_t;

static gui_win_slot_t s_gui_wins[GUI_WIN_MAX];

/* Pre-allocated result for gui_waitclick (avoids arena churn in loops) */
static struct { arr_hdr_t hdr; val_t elems[2]; } s_gui_click_buf;

/* ── PPM image renderer ───────────────────────────────────────────────────── */
static int ppm_skip_ws_cmt(const uint8_t *buf, int len, int pos)
{
    while (pos < len) {
        if (buf[pos]=='#') { while (pos < len && buf[pos]!='\n') pos++; }
        else if (buf[pos]==' '||buf[pos]=='\t'||buf[pos]=='\n'||buf[pos]=='\r') pos++;
        else break;
    }
    return pos;
}
static int ppm_read_int(const uint8_t *buf, int len, int *pos)
{
    *pos = ppm_skip_ws_cmt(buf, len, *pos);
    int n = 0;
    while (*pos < len && buf[*pos]>='0' && buf[*pos]<='9')
        n = n*10 + (buf[(*pos)++]-'0');
    return n;
}
static void gui_draw_ppm(int fidx, uint32_t cx, uint32_t cy, uint32_t cw, uint32_t ch,
                          int32_t ox, int32_t oy)
{
    static uint8_t ppm_buf[8192];
    int rlen = vfs_read(fidx, (char *)ppm_buf, (int)sizeof(ppm_buf)-1);
    if (rlen < 7 || ppm_buf[0]!='P' || ppm_buf[1]!='6') return;
    int pos = 2;
    int iw  = ppm_read_int(ppm_buf, rlen, &pos);
    int ih  = ppm_read_int(ppm_buf, rlen, &pos);
    int mx  = ppm_read_int(ppm_buf, rlen, &pos);
    if (pos < rlen) pos++;           /* skip single whitespace after maxval */
    if (iw<=0 || ih<=0 || mx<=0) return;

    fb_set_clip_rect(cx, cy, cw, ch);
    for (int py = 0; py < ih; py++) {
        for (int px = 0; px < iw; px++) {
            if (pos+2 >= rlen) goto ppm_done;
            uint8_t r=ppm_buf[pos++], g=ppm_buf[pos++], b=ppm_buf[pos++];
            int32_t sx=(int32_t)cx+ox+px, sy=(int32_t)cy+oy+py;
            if (sx>=(int32_t)cx && sx<(int32_t)(cx+cw) &&
                sy>=(int32_t)cy && sy<(int32_t)(cy+ch))
                fb_put_pixel((uint32_t)sx, (uint32_t)sy, RGB(r,g,b));
        }
    }
ppm_done:
    fb_reset_clip();
}

/* ── GUI paint callback (replays display list for a script window) ─────────── */
static void gui_paint_cb(window_t *win, void *ud)
{
    gui_win_slot_t *slot = (gui_win_slot_t *)ud;
    if (!slot || !slot->active) return;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);
    fb_fill_rect(cx, cy, cw, ch, slot->bg_color);
    for (int i = 0; i < slot->dl_count; i++) {
        dl_entry_t *e = &slot->dl[i];
        uint32_t ex = cx + (uint32_t)(e->x >= 0 ? e->x : 0);
        uint32_t ey = cy + (uint32_t)(e->y >= 0 ? e->y : 0);
        switch (e->type) {
        case DL_FILL:
            fb_fill_rect(cx, cy, cw, ch, e->color);
            break;
        case DL_LABEL:
            if (ex < cx+cw && ey < cy+ch)
                font_puts_at(ex, ey, e->text, e->color);
            break;
        case DL_BUTTON: {
            uint32_t bw=(uint32_t)(e->w>0?e->w:60), bh=(uint32_t)(e->h>0?e->h:22);
            fb_fill_rect(ex, ey, bw, bh, e->color);
            fb_draw_rect(ex, ey, bw, bh, e->color2);
            /* Highlight */
            if (bw>2) {
                uint32_t hr=(((e->color>>16)&0xFF)+0x40)&0xFF;
                uint32_t hg=(((e->color>>8 )&0xFF)+0x40)&0xFF;
                uint32_t hb=(( e->color     &0xFF)+0x40)&0xFF;
                fb_hline(ex+1, ey+1, bw-2, RGB(hr,hg,hb));
            }
            /* Centred label */
            int tl=0; while(e->text[tl]) tl++;
            uint32_t tw=(uint32_t)(tl*FONT_W);
            uint32_t tx=ex+(bw>tw?(bw-tw)/2:0), ty=ey+(bh>FONT_H?(bh-FONT_H)/2:0);
            if (tl>0) font_puts_at(tx, ty, e->text, RGB(0xFF,0xFF,0xFF));
            break;
        }
        case DL_RECT:
            fb_fill_rect(ex, ey, (uint32_t)(e->w>0?e->w:1),
                                 (uint32_t)(e->h>0?e->h:1), e->color);
            break;
        case DL_LINE:
            fb_hline(ex, ey, (uint32_t)(e->w>0?e->w:1), e->color);
            break;
        case DL_IMAGE: {
            int fidx = vfs_find_file(e->text);
            if (fidx >= 0) gui_draw_ppm(fidx, cx, cy, cw, ch, e->x, e->y);
            break;
        }
        default: break;
        }
    }
}

/* ── GUI on-close callback: mark slot inactive when user clicks X ──────────── */
static int gui_on_close_cb(window_t *win, void *ud)
{
    (void)win;
    gui_win_slot_t *slot = (gui_win_slot_t *)ud;
    if (slot) { slot->active = 0; slot->win = NULL; slot->dl_count = 0; }
    return 1;
}

/* ── GUI helpers ─────────────────────────────────────────────────────────── */
static void gui_close_all_wins(void)
{
    for (int i = 0; i < GUI_WIN_MAX; i++) {
        if (s_gui_wins[i].active && s_gui_wins[i].win)
            win_destroy(s_gui_wins[i].win);
        s_gui_wins[i].active    = 0;
        s_gui_wins[i].win       = NULL;
        s_gui_wins[i].dl_count  = 0;
    }
}
static gui_win_slot_t *gui_get_slot(const char *caller, val_t wid)
{
    (void)caller;
    if (wid.type != VAL_INT) return NULL;
    int idx = (int)wid.i;
    if (idx<0 || idx>=GUI_WIN_MAX) return NULL;
    gui_win_slot_t *slot = &s_gui_wins[idx];
    if (!slot->active || !slot->win || !slot->win->active) return NULL;
    return slot;
}
static dl_entry_t *gui_dl_add(gui_win_slot_t *slot, dl_type_t type)
{
    if (!slot || slot->dl_count >= GUI_DL_MAX) return NULL;
    dl_entry_t *e = &slot->dl[slot->dl_count++];
    ms_memset(e, 0, sizeof(*e));
    e->type = type;
    return e;
}

/* ── Token types ─────────────────────────────────────────────────────────── */
typedef enum {
    T_EOF=0, T_NL,
    T_NUM, T_STR, T_IDENT,
    T_PLUS, T_MINUS, T_STAR, T_SLASH, T_PCT,
    T_EQ,                           /* =  */
    T_EQEQ, T_NEQ,                  /* == != */
    T_LT, T_GT, T_LE, T_GE,        /* < > <= >= */
    T_LPAREN, T_RPAREN, T_COMMA,
    T_LBRACKET, T_RBRACKET,
    T_IF, T_THEN, T_ELIF, T_ELSE, T_END,
    T_WHILE, T_DO,
    T_FOR, T_TO, T_STEP,
    T_FN, T_RETURN,
    T_AND, T_OR, T_NOT,
    T_TRUE, T_FALSE, T_NIL,
    T_BREAK,
    T_IMPORT,
} toktype_t;

typedef struct { toktype_t type; char text[64]; int64_t num; int line; } tok_t;

static const struct { const char *w; toktype_t t; } s_kws[] = {
    {"if",T_IF},{"then",T_THEN},{"elif",T_ELIF},{"else",T_ELSE},{"end",T_END},
    {"while",T_WHILE},{"do",T_DO},{"for",T_FOR},{"to",T_TO},{"step",T_STEP},
    {"fn",T_FN},{"return",T_RETURN},
    {"and",T_AND},{"or",T_OR},{"not",T_NOT},
    {"true",T_TRUE},{"false",T_FALSE},{"nil",T_NIL},
    {"break",T_BREAK},
    {"import",T_IMPORT},
    {NULL,T_EOF}
};

/* ── Lexer ───────────────────────────────────────────────────────────────── */
typedef struct { const char *src; int pos; int line; } lexer_t;

static void lex_init(lexer_t *l, const char *src)
{
    l->src = src; l->pos = 0; l->line = 1;
}

static tok_t lex_read(lexer_t *l)
{
    tok_t t; ms_memset(&t, 0, sizeof(t));
again:
    while (ms_isspace(l->src[l->pos])) l->pos++;
    if (l->src[l->pos] == '#') {
        while (l->src[l->pos] && l->src[l->pos] != '\n') l->pos++;
        goto again;
    }
    t.line = l->line;
    char c = l->src[l->pos];

    if (!c) { t.type = T_EOF; return t; }
    if (c == '\n') { l->pos++; l->line++; t.type = T_NL; t.text[0] = '\n'; return t; }

    /* Number */
    if (ms_isdigit(c)) {
        int i = 0; int64_t n = 0;
        while (ms_isdigit(l->src[l->pos]) && i < 62) {
            t.text[i++] = l->src[l->pos];
            n = n * 10 + (l->src[l->pos] - '0'); l->pos++;
        }
        t.text[i] = 0; t.type = T_NUM; t.num = n; return t;
    }

    /* String */
    if (c == '"' || c == '\'') {
        char q = c; l->pos++;
        int i = 0;
        while (l->src[l->pos] && l->src[l->pos] != q && i < 62) {
            if (l->src[l->pos] == '\\' && l->src[l->pos+1]) {
                l->pos++; char e = l->src[l->pos++];
                if (e == 'n') t.text[i++] = '\n';
                else if (e == 't') t.text[i++] = '\t';
                else t.text[i++] = e;
            } else { t.text[i++] = l->src[l->pos++]; }
        }
        if (l->src[l->pos] == q) l->pos++;
        t.text[i] = 0; t.type = T_STR; return t;
    }

    /* Identifier / keyword */
    if (ms_isalpha(c) || c == '_') {
        int i = 0;
        while ((ms_isalnum(l->src[l->pos]) || l->src[l->pos] == '_') && i < 62) t.text[i++] = l->src[l->pos++];
        t.text[i] = 0; t.type = T_IDENT;
        for (int k = 0; s_kws[k].w; k++)
            if (ms_strcmp(t.text, s_kws[k].w) == 0) { t.type = s_kws[k].t; break; }
        return t;
    }

    /* Operators */
    l->pos++; t.text[0] = c; t.text[1] = 0;
    switch (c) {
    case '+': t.type = T_PLUS;   break;
    case '-': t.type = T_MINUS;  break;
    case '*': t.type = T_STAR;   break;
    case '/': t.type = T_SLASH;  break;
    case '%': t.type = T_PCT;    break;
    case '(': t.type = T_LPAREN;   break;
    case ')': t.type = T_RPAREN;   break;
    case ',': t.type = T_COMMA;    break;
    case '[': t.type = T_LBRACKET; break;
    case ']': t.type = T_RBRACKET; break;
    case '=':
        if (l->src[l->pos] == '=') { l->pos++; t.type=T_EQEQ; t.text[1]='='; t.text[2]=0; }
        else t.type = T_EQ; break;
    case '!':
        if (l->src[l->pos] == '=') { l->pos++; t.type=T_NEQ;  t.text[1]='='; t.text[2]=0; }
        else goto again; break;
    case '<':
        if (l->src[l->pos] == '=') { l->pos++; t.type=T_LE;   t.text[1]='='; t.text[2]=0; }
        else t.type = T_LT; break;
    case '>':
        if (l->src[l->pos] == '=') { l->pos++; t.type=T_GE;   t.text[1]='='; t.text[2]=0; }
        else t.type = T_GT; break;
    default: goto again;
    }
    return t;
}

/* ── Parser ──────────────────────────────────────────────────────────────── */
typedef struct {
    lexer_t  lex;
    tok_t    cur;
    tok_t    peeked;
    int      has_peek;
    arena_t *arena;
    int      error;
    char     errmsg[128];
} parser_t;

static tok_t par_advance(parser_t *p)
{
    if (p->has_peek) { p->has_peek = 0; p->cur = p->peeked; return p->cur; }
    p->cur = lex_read(&p->lex); return p->cur;
}
static tok_t par_peek(parser_t *p)
{
    if (!p->has_peek) { p->peeked = lex_read(&p->lex); p->has_peek = 1; }
    return p->peeked;
}
static int par_check(parser_t *p, toktype_t t) { return p->cur.type == t; }
static int par_match(parser_t *p, toktype_t t)
{
    if (p->cur.type == t) { par_advance(p); return 1; } return 0;
}
static void par_skip_nl(parser_t *p) { while (par_check(p, T_NL)) par_advance(p); }

static void par_error(parser_t *p, const char *msg)
{
    if (p->error) return;
    p->error = 1;
    ms_strcpy(p->errmsg, msg, 128);
    ms_strcat(p->errmsg, " (line ", 128);
    char lb[12]; ms_i64tostr((int64_t)p->cur.line, lb, sizeof(lb));
    ms_strcat(p->errmsg, lb, 128);
    ms_strcat(p->errmsg, ")", 128);
}
static int par_expect(parser_t *p, toktype_t t, const char *what)
{
    if (!par_check(p, t)) {
        char m[80]; ms_strcpy(m, "expected ", 80); ms_strcat(m, what, 80);
        par_error(p, m); return 0;
    }
    par_advance(p); return 1;
}

/* ── AST node types ──────────────────────────────────────────────────────── */
typedef enum {
    N_NUM=1, N_STR, N_BOOL, N_NIL,
    N_IDENT,
    N_BINOP, N_UNOP,
    N_ASSIGN,
    N_BLOCK,
    N_IF, N_WHILE, N_FOR,
    N_FNDEF, N_CALL,
    N_RETURN, N_BREAK,
    N_EXPRSTMT,
    N_ARRAY, N_INDEX, N_IDXASSIGN,
    N_IMPORT,
} nodetype_t;

typedef struct node node_t;
struct node {
    nodetype_t  type;
    int64_t     inum;       /* N_NUM, N_BOOL */
    char        sval[48];   /* N_STR, N_IDENT, var/fn/loop names */
    int         iop;        /* operator token for N_BINOP / N_UNOP */
    node_t    **ch;         /* arena: array of child pointers */
    int         nch;
    char      (*names)[32]; /* arena: function param name strings */
    int         nnames;
};

static node_t *node_new(arena_t *a, nodetype_t type)
{
    node_t *n = (node_t *)arena_alloc(a, sizeof(node_t));
    if (n) n->type = type;
    return n;
}
static node_t **node_ch(arena_t *a, int n)
{
    return (node_t **)arena_alloc(a, n * (int)sizeof(node_t *));
}

/* ── Forward declarations ────────────────────────────────────────────────── */
static node_t *parse_expr(parser_t *p);
static node_t *parse_stmt(parser_t *p);
static node_t *parse_block(parser_t *p);

/* ── Expression parser ───────────────────────────────────────────────────── */

static node_t *parse_call(parser_t *p, const char *name)
{
    node_t *n = node_new(p->arena, N_CALL);
    if (!n) { par_error(p, "out of memory"); return NULL; }
    ms_strcpy(n->sval, name, sizeof(n->sval));
    par_advance(p); /* consume '(' */
    node_t *args[MAX_CALL_ARGS]; int na = 0;
    par_skip_nl(p);
    if (!par_check(p, T_RPAREN)) {
        do {
            par_skip_nl(p);
            if (na >= MAX_CALL_ARGS) { par_error(p, "too many arguments"); break; }
            node_t *a = parse_expr(p);
            if (!a || p->error) return NULL;
            args[na++] = a;
            par_skip_nl(p);
        } while (par_match(p, T_COMMA));
    }
    if (!par_expect(p, T_RPAREN, "')'")) return NULL;
    if (na > 0) {
        n->ch = node_ch(p->arena, na);
        if (!n->ch) { par_error(p, "out of memory"); return NULL; }
        for (int i = 0; i < na; i++) n->ch[i] = args[i];
    }
    n->nch = na;
    return n;
}

static node_t *parse_primary(parser_t *p)
{
    if (p->error) return NULL;
    tok_t t = p->cur;
    if (t.type == T_NUM)   { node_t *n=node_new(p->arena,N_NUM);  if(!n){par_error(p,"out of memory");return NULL;} n->inum=t.num;                      par_advance(p); return n; }
    if (t.type == T_STR)   { node_t *n=node_new(p->arena,N_STR);  if(!n){par_error(p,"out of memory");return NULL;} ms_strcpy(n->sval,t.text,sizeof(n->sval)); par_advance(p); return n; }
    if (t.type == T_TRUE)  { node_t *n=node_new(p->arena,N_BOOL); if(!n){par_error(p,"out of memory");return NULL;} n->inum=1;                           par_advance(p); return n; }
    if (t.type == T_FALSE) { node_t *n=node_new(p->arena,N_BOOL); if(!n){par_error(p,"out of memory");return NULL;} n->inum=0;                           par_advance(p); return n; }
    if (t.type == T_NIL)   { node_t *n=node_new(p->arena,N_NIL);  if(!n){par_error(p,"out of memory");return NULL;}                                      par_advance(p); return n; }
    if (t.type == T_IDENT) {
        par_advance(p);
        if (par_check(p, T_LPAREN)) return parse_call(p, t.text);
        if (par_check(p, T_LBRACKET)) {
            par_advance(p); /* consume '[' */
            node_t *idx = parse_expr(p); if (!idx || p->error) return NULL;
            if (!par_expect(p, T_RBRACKET, "']'")) return NULL;
            node_t *n = node_new(p->arena, N_INDEX);
            if (!n) { par_error(p, "out of memory"); return NULL; }
            ms_strcpy(n->sval, t.text, sizeof(n->sval));
            n->ch = node_ch(p->arena, 1); if (!n->ch) { par_error(p, "out of memory"); return NULL; }
            n->ch[0] = idx; n->nch = 1; return n;
        }
        node_t *n = node_new(p->arena, N_IDENT);
        if (!n) { par_error(p, "out of memory"); return NULL; }
        ms_strcpy(n->sval, t.text, sizeof(n->sval));
        return n;
    }
    if (t.type == T_LBRACKET) {
        par_advance(p);
        node_t *aelems[ARR_CAP]; int ne = 0;
        par_skip_nl(p);
        if (!par_check(p, T_RBRACKET)) {
            do {
                par_skip_nl(p);
                if (ne >= ARR_CAP) { par_error(p, "array literal too large"); break; }
                node_t *e = parse_expr(p); if (!e || p->error) return NULL;
                aelems[ne++] = e;
                par_skip_nl(p);
            } while (par_match(p, T_COMMA));
        }
        if (!par_expect(p, T_RBRACKET, "']'")) return NULL;
        node_t *n = node_new(p->arena, N_ARRAY);
        if (!n) { par_error(p, "out of memory"); return NULL; }
        if (ne > 0) {
            n->ch = node_ch(p->arena, ne);
            if (!n->ch) { par_error(p, "out of memory"); return NULL; }
            for (int i = 0; i < ne; i++) n->ch[i] = aelems[i];
        }
        n->nch = ne; return n;
    }
    if (t.type == T_LPAREN) {
        par_advance(p);
        node_t *n = parse_expr(p);
        if (!par_expect(p, T_RPAREN, "')'")) return NULL;
        return n;
    }
    par_error(p, "unexpected token");
    return NULL;
}

static node_t *parse_unary(parser_t *p)
{
    if (par_check(p, T_MINUS) || par_check(p, T_NOT)) {
        int op = p->cur.type; par_advance(p);
        node_t *n = node_new(p->arena, N_UNOP);
        if (!n) { par_error(p, "out of memory"); return NULL; }
        n->iop = op;
        n->ch = node_ch(p->arena, 1);
        if (!n->ch) { par_error(p, "out of memory"); return NULL; }
        n->nch = 1; n->ch[0] = parse_unary(p);
        if (!n->ch[0] || p->error) return NULL;
        return n;
    }
    return parse_primary(p);
}

static node_t *parse_binop(parser_t *p, node_t *(*sub)(parser_t *), int nops, const toktype_t *ops)
{
    node_t *left = sub(p); if (!left || p->error) return NULL;
    while (!p->error) {
        int matched = 0; int op = 0;
        for (int i = 0; i < nops; i++) if (par_check(p, ops[i])) { op = ops[i]; par_advance(p); matched = 1; break; }
        if (!matched) break;
        node_t *right = sub(p); if (!right || p->error) return NULL;
        node_t *n = node_new(p->arena, N_BINOP);
        if (!n) { par_error(p, "out of memory"); return NULL; }
        n->iop = op;
        n->ch = node_ch(p->arena, 2);
        if (!n->ch) { par_error(p, "out of memory"); return NULL; }
        n->nch = 2; n->ch[0] = left; n->ch[1] = right;
        left = n;
    }
    return left;
}

static node_t *parse_mul(parser_t *p)
{
    static const toktype_t ops[] = {T_STAR, T_SLASH, T_PCT};
    return parse_binop(p, parse_unary, 3, ops);
}
static node_t *parse_add(parser_t *p)
{
    static const toktype_t ops[] = {T_PLUS, T_MINUS};
    return parse_binop(p, parse_mul, 2, ops);
}
static node_t *parse_cmp(parser_t *p)
{
    static const toktype_t ops[] = {T_EQEQ, T_NEQ, T_LT, T_GT, T_LE, T_GE};
    return parse_binop(p, parse_add, 6, ops);
}

static node_t *parse_and(parser_t *p)
{
    static const toktype_t ops[] = {T_AND};
    return parse_binop(p, parse_cmp, 1, ops);
}
static node_t *parse_or(parser_t *p)
{
    static const toktype_t ops[] = {T_OR};
    return parse_binop(p, parse_and, 1, ops);
}
static node_t *parse_expr(parser_t *p) { return parse_or(p); }

/* ── Statement parser ────────────────────────────────────────────────────── */

static int is_block_end(parser_t *p)
{
    toktype_t t = p->cur.type;
    return (t == T_END || t == T_ELSE || t == T_ELIF || t == T_EOF);
}

static node_t *parse_block(parser_t *p)
{
    node_t *stmts[MAX_BLOCK]; int n = 0;
    par_skip_nl(p);
    while (!is_block_end(p) && !p->error) {
        node_t *s = parse_stmt(p);
        if (p->error) break;
        if (s && n < MAX_BLOCK) stmts[n++] = s;
        par_skip_nl(p);
    }
    node_t *blk = node_new(p->arena, N_BLOCK);
    if (!blk) { par_error(p, "out of memory"); return NULL; }
    if (n > 0) {
        blk->ch = node_ch(p->arena, n);
        if (!blk->ch) { par_error(p, "out of memory"); return NULL; }
        for (int i = 0; i < n; i++) blk->ch[i] = stmts[i];
    }
    blk->nch = n;
    return blk;
}

/* parse_if is called after 'if' or 'elif' token has been consumed. */
static node_t *parse_if(parser_t *p)
{
    node_t *n = node_new(p->arena, N_IF);
    if (!n) { par_error(p, "out of memory"); return NULL; }
    node_t *cond = parse_expr(p); if (!cond || p->error) return NULL;
    if (!par_expect(p, T_THEN, "'then'")) return NULL;
    par_skip_nl(p);
    node_t *then = parse_block(p); if (!then || p->error) return NULL;

    /* ch[0]=cond  ch[1]=then_block  ch[2]=elif/else/NULL */
    n->ch = node_ch(p->arena, 3);
    if (!n->ch) { par_error(p, "out of memory"); return NULL; }
    n->ch[0] = cond; n->ch[1] = then; n->ch[2] = NULL;
    n->nch = 2;

    par_skip_nl(p);
    if (par_check(p, T_ELIF)) {
        par_advance(p);
        node_t *elif = parse_if(p); /* recursion — elif IS a nested if */
        if (!elif || p->error) return NULL;
        n->ch[2] = elif; n->nch = 3;
    } else if (par_check(p, T_ELSE)) {
        par_advance(p); par_skip_nl(p);
        node_t *els = parse_block(p); if (!els || p->error) return NULL;
        n->ch[2] = els; n->nch = 3;
        par_skip_nl(p);
        if (!par_expect(p, T_END, "'end'")) return NULL;
    } else {
        if (!par_expect(p, T_END, "'end'")) return NULL;
    }
    return n;
}

static node_t *parse_while(parser_t *p)
{
    node_t *n = node_new(p->arena, N_WHILE);
    if (!n) { par_error(p, "out of memory"); return NULL; }
    node_t *cond = parse_expr(p); if (!cond || p->error) return NULL;
    if (!par_expect(p, T_DO, "'do'")) return NULL;
    par_skip_nl(p);
    node_t *body = parse_block(p); if (!body || p->error) return NULL;
    if (!par_expect(p, T_END, "'end'")) return NULL;
    n->ch = node_ch(p->arena, 2);
    if (!n->ch) { par_error(p, "out of memory"); return NULL; }
    n->ch[0] = cond; n->ch[1] = body; n->nch = 2;
    return n;
}

static node_t *parse_for(parser_t *p)
{
    node_t *n = node_new(p->arena, N_FOR);
    if (!n) { par_error(p, "out of memory"); return NULL; }
    if (!par_check(p, T_IDENT)) { par_error(p, "expected variable name"); return NULL; }
    ms_strcpy(n->sval, p->cur.text, sizeof(n->sval)); par_advance(p);
    if (!par_expect(p, T_EQ, "'='")) return NULL;
    node_t *from = parse_expr(p); if (!from || p->error) return NULL;
    if (!par_expect(p, T_TO, "'to'")) return NULL;
    node_t *to = parse_expr(p); if (!to || p->error) return NULL;
    node_t *step = NULL;
    if (par_check(p, T_STEP)) { par_advance(p); step = parse_expr(p); if (!step || p->error) return NULL; }
    if (!par_expect(p, T_DO, "'do'")) return NULL;
    par_skip_nl(p);
    node_t *body = parse_block(p); if (!body || p->error) return NULL;
    if (!par_expect(p, T_END, "'end'")) return NULL;
    /* ch[0]=from  ch[1]=to  ch[2]=step(may be NULL)  ch[3]=body */
    n->ch = node_ch(p->arena, 4);
    if (!n->ch) { par_error(p, "out of memory"); return NULL; }
    n->ch[0] = from; n->ch[1] = to; n->ch[2] = step; n->ch[3] = body; n->nch = 4;
    return n;
}

static node_t *parse_fndef(parser_t *p)
{
    node_t *n = node_new(p->arena, N_FNDEF);
    if (!n) { par_error(p, "out of memory"); return NULL; }
    if (!par_check(p, T_IDENT)) { par_error(p, "expected function name"); return NULL; }
    ms_strcpy(n->sval, p->cur.text, sizeof(n->sval)); par_advance(p);
    if (!par_expect(p, T_LPAREN, "'('")) return NULL;
    char pnames[MAX_FN_PARAMS][32]; int np = 0;
    if (!par_check(p, T_RPAREN)) {
        do {
            if (np >= MAX_FN_PARAMS) { par_error(p, "too many params"); break; }
            if (!par_check(p, T_IDENT)) { par_error(p, "expected param name"); break; }
            ms_strcpy(pnames[np++], p->cur.text, 32); par_advance(p);
        } while (par_match(p, T_COMMA));
    }
    if (!par_expect(p, T_RPAREN, "')'")) return NULL;
    par_skip_nl(p);
    node_t *body = parse_block(p); if (!body || p->error) return NULL;
    if (!par_expect(p, T_END, "'end'")) return NULL;
    n->ch = node_ch(p->arena, 1);
    if (!n->ch) { par_error(p, "out of memory"); return NULL; }
    n->ch[0] = body; n->nch = 1;
    if (np > 0) {
        n->names = (char (*)[32])arena_alloc(p->arena, np * 32);
        if (!n->names) { par_error(p, "out of memory"); return NULL; }
        for (int i = 0; i < np; i++) ms_strcpy(n->names[i], pnames[i], 32);
    }
    n->nnames = np;
    return n;
}

static node_t *parse_stmt(parser_t *p)
{
    par_skip_nl(p);
    if (p->error || par_check(p, T_EOF)) return NULL;

    if (par_check(p, T_IF))     { par_advance(p); return parse_if(p); }
    if (par_check(p, T_WHILE))  { par_advance(p); return parse_while(p); }
    if (par_check(p, T_FOR))    { par_advance(p); return parse_for(p); }
    if (par_check(p, T_FN))     { par_advance(p); return parse_fndef(p); }

    if (par_check(p, T_IMPORT)) {
        par_advance(p);
        if (!par_check(p, T_STR)) { par_error(p, "expected library name after 'import'"); return NULL; }
        node_t *n = node_new(p->arena, N_IMPORT);
        if (!n) { par_error(p, "out of memory"); return NULL; }
        ms_strcpy(n->sval, p->cur.text, sizeof(n->sval));
        par_advance(p); par_match(p, T_NL); return n;
    }

    if (par_check(p, T_RETURN)) {
        par_advance(p);
        node_t *n = node_new(p->arena, N_RETURN);
        if (!n) { par_error(p, "out of memory"); return NULL; }
        if (!par_check(p, T_NL) && !par_check(p, T_EOF) && !is_block_end(p)) {
            n->ch = node_ch(p->arena, 1);
            if (!n->ch) { par_error(p, "out of memory"); return NULL; }
            n->ch[0] = parse_expr(p); n->nch = 1;
            if (!n->ch[0] || p->error) return NULL;
        }
        par_match(p, T_NL); return n;
    }

    if (par_check(p, T_BREAK)) {
        par_advance(p); par_match(p, T_NL);
        return node_new(p->arena, N_BREAK);
    }

    /* IDENT '=' expr  →  assignment (not ==) */
    if (par_check(p, T_IDENT) && par_peek(p).type == T_EQ) {
        tok_t name = p->cur; par_advance(p); par_advance(p); /* IDENT, '=' */
        node_t *n = node_new(p->arena, N_ASSIGN);
        if (!n) { par_error(p, "out of memory"); return NULL; }
        ms_strcpy(n->sval, name.text, sizeof(n->sval));
        n->ch = node_ch(p->arena, 1);
        if (!n->ch) { par_error(p, "out of memory"); return NULL; }
        n->ch[0] = parse_expr(p); n->nch = 1;
        if (!n->ch[0] || p->error) return NULL;
        par_match(p, T_NL); return n;
    }

    /* IDENT '[' expr ']' '=' expr  →  index assignment */
    if (par_check(p, T_IDENT) && par_peek(p).type == T_LBRACKET) {
        tok_t name = p->cur; par_advance(p); /* consume IDENT */
        par_advance(p); /* consume '[' */
        node_t *idx = parse_expr(p); if (!idx || p->error) return NULL;
        if (!par_expect(p, T_RBRACKET, "']'")) return NULL;
        if (!par_check(p, T_EQ)) { par_error(p, "expected '=' after index"); return NULL; }
        par_advance(p); /* consume '=' */
        node_t *rhs = parse_expr(p); if (!rhs || p->error) return NULL;
        node_t *n = node_new(p->arena, N_IDXASSIGN);
        if (!n) { par_error(p, "out of memory"); return NULL; }
        ms_strcpy(n->sval, name.text, sizeof(n->sval));
        n->ch = node_ch(p->arena, 2); if (!n->ch) { par_error(p, "out of memory"); return NULL; }
        n->ch[0] = idx; n->ch[1] = rhs; n->nch = 2;
        par_match(p, T_NL); return n;
    }

    /* expression statement (e.g. a bare function call) */
    node_t *e = parse_expr(p); if (!e || p->error) return NULL;
    node_t *n = node_new(p->arena, N_EXPRSTMT);
    if (!n) { par_error(p, "out of memory"); return NULL; }
    n->ch = node_ch(p->arena, 1);
    if (!n->ch) { par_error(p, "out of memory"); return NULL; }
    n->ch[0] = e; n->nch = 1;
    par_match(p, T_NL); return n;
}

/* ── Variable environments ───────────────────────────────────────────────── */
typedef struct { char keys[ENV_GLOBAL_MAX][40]; val_t vals[ENV_GLOBAL_MAX]; int count; } genv_t;
typedef struct { char keys[ENV_LOCAL_MAX ][40]; val_t vals[ENV_LOCAL_MAX ]; int count; } lenv_t;

static val_t *genv_get(genv_t *e, const char *k)
{
    for (int i = 0; i < e->count; i++) if (ms_strcmp(e->keys[i], k) == 0) return &e->vals[i];
    return NULL;
}
static void genv_set(genv_t *e, const char *k, val_t v)
{
    for (int i = 0; i < e->count; i++) if (ms_strcmp(e->keys[i], k) == 0) { e->vals[i] = v; return; }
    if (e->count < ENV_GLOBAL_MAX) { ms_strcpy(e->keys[e->count], k, 40); e->vals[e->count++] = v; }
}
static val_t *lenv_get(lenv_t *e, const char *k)
{
    for (int i = 0; i < e->count; i++) if (ms_strcmp(e->keys[i], k) == 0) return &e->vals[i];
    return NULL;
}
static void lenv_set(lenv_t *e, const char *k, val_t v)
{
    for (int i = 0; i < e->count; i++) if (ms_strcmp(e->keys[i], k) == 0) { e->vals[i] = v; return; }
    if (e->count < ENV_LOCAL_MAX) { ms_strcpy(e->keys[e->count], k, 40); e->vals[e->count++] = v; }
}

/* ── Context struct ──────────────────────────────────────────────────────── */
typedef struct { char name[32]; node_t *def; } fn_entry_t;

struct script_ctx {
    char              arena_buf[ARENA_SIZE];
    arena_t           arena;
    genv_t            global;
    fn_entry_t        fns[FN_REG_MAX];
    int               fn_count;
    script_output_fn  out_fn;
    void             *out_ud;
    script_input_fn   in_fn;
    void             *in_ud;
    script_ctrlc_fn   ctrlc_fn;      /* optional focus-aware Ctrl+C check  */
    void             *ctrlc_ud;
    int              *p_cancelled;   /* optional: set non-zero to abort */
    char              errmsg[128];
    int               had_error;
    /* import dedup tracking */
    char              imported[16][32];
    int               imported_n;
};

/* ── Interpreter state ───────────────────────────────────────────────────── */
typedef struct {
    script_ctx_t *ctx;
    lenv_t        local;
    int           in_fn;
    int           returning;
    val_t         retval;
    int           breaking;
    int           error;
    char          errmsg[128];
    int           depth;
} interp_t;

static void in_error(interp_t *in, const char *msg)
{
    if (!in->error) { in->error = 1; ms_strcpy(in->errmsg, msg, 128); }
}

/* Returns 1 if Ctrl+C should abort the script right now.
 * Uses the registered ctrlc_fn (focus-aware) when available, else falls back
 * to p_cancelled (set by terminal_key / term_input_fn). */
static int in_ctrlc(interp_t *in)
{
    if (in->ctx->ctrlc_fn) {
        if (in->ctx->ctrlc_fn(in->ctx->ctrlc_ud)) return 1;
    }
    if (in->ctx->p_cancelled && *in->ctx->p_cancelled) return 1;
    return 0;
}

/* Emit output (splits on '\n', delivers one line at a time). */
static void in_emit(interp_t *in, const char *text)
{
    if (!in->ctx->out_fn) return;
    char line[STR_MAX * 2 + 4]; int li = 0;
    for (int i = 0; text[i]; i++) {
        if (text[i] == '\n') {
            line[li] = '\0'; in->ctx->out_fn(line, in->ctx->out_ud); li = 0;
        } else if (li < (int)sizeof(line) - 2) {
            line[li++] = text[i];
        }
    }
    if (li > 0) { line[li] = '\0'; in->ctx->out_fn(line, in->ctx->out_ud); }
}

static val_t in_get(interp_t *in, const char *name)
{
    if (in->in_fn) {
        val_t *v = lenv_get(&in->local, name); if (v) return *v;
    }
    val_t *v = genv_get(&in->ctx->global, name); if (v) return *v;
    return v_nil();
}
static void in_set(interp_t *in, const char *name, val_t v)
{
    if (in->in_fn) {
        /* If already in local, update it */
        if (lenv_get(&in->local, name))        { lenv_set(&in->local, name, v); return; }
        /* If exists in global, update global */
        if (genv_get(&in->ctx->global, name))  { genv_set(&in->ctx->global, name, v); return; }
        /* New var → local */
        lenv_set(&in->local, name, v); return;
    }
    genv_set(&in->ctx->global, name, v);
}

/* ── Forward decl ────────────────────────────────────────────────────────── */
static val_t eval_expr(interp_t *in, node_t *n);
static void  exec_block(interp_t *in, node_t *block);

/* ── Built-in functions ──────────────────────────────────────────────────── */
static val_t call_builtin(interp_t *in, const char *name, node_t **args, int nargs)
{
    /* Evaluate all arguments upfront */
    val_t v[MAX_CALL_ARGS];
    for (int i = 0; i < nargs && !in->error; i++) v[i] = eval_expr(in, args[i]);
    if (in->error) return v_nil();

    /* print(...) — space-separated, newline appended */
    if (ms_strcmp(name, "print") == 0) {
        char buf[STR_MAX * 2]; int p2 = 0;
        for (int i = 0; i < nargs; i++) {
            if (i && p2 < (int)sizeof(buf) - 2) buf[p2++] = ' ';
            char tmp[STR_MAX]; val_to_str(v[i], tmp, STR_MAX);
            for (int j = 0; tmp[j] && p2 < (int)sizeof(buf) - 2; j++) buf[p2++] = tmp[j];
        }
        buf[p2] = '\0';
        in_emit(in, buf); in_emit(in, "\n");
        return v_nil();
    }
    /* write(...) — no trailing newline */
    if (ms_strcmp(name, "write") == 0) {
        char buf[STR_MAX * 2]; int p2 = 0;
        for (int i = 0; i < nargs; i++) {
            if (i && p2 < (int)sizeof(buf) - 2) buf[p2++] = ' ';
            char tmp[STR_MAX]; val_to_str(v[i], tmp, STR_MAX);
            for (int j = 0; tmp[j] && p2 < (int)sizeof(buf) - 2; j++) buf[p2++] = tmp[j];
        }
        buf[p2] = '\0';
        in_emit(in, buf);
        return v_nil();
    }
    if (ms_strcmp(name, "str") == 0) {
        if (nargs != 1) { in_error(in, "str() needs 1 arg"); return v_nil(); }
        char tmp[STR_MAX]; val_to_str(v[0], tmp, STR_MAX); return v_str(tmp);
    }
    if (ms_strcmp(name, "int") == 0) {
        if (nargs != 1) { in_error(in, "int() needs 1 arg"); return v_nil(); }
        if (v[0].type == VAL_INT)  return v[0];
        if (v[0].type == VAL_BOOL) return v_int(v[0].i);
        if (v[0].type == VAL_STR)  return v_int(ms_strtoi64(v[0].s));
        return v_int(0);
    }
    if (ms_strcmp(name, "bool") == 0) {
        if (nargs != 1) { in_error(in, "bool() needs 1 arg"); return v_nil(); }
        return v_bool(val_truthy(v[0]));
    }
    if (ms_strcmp(name, "len") == 0) {
        if (nargs != 1) { in_error(in, "len() needs 1 arg"); return v_nil(); }
        if (v[0].type == VAL_STR) return v_int(ms_strlen(v[0].s));
        if (v[0].type == VAL_ARR) return v_int(v[0].arr ? v[0].arr->len : 0);
        return v_int(0);
    }
    if (ms_strcmp(name, "at") == 0) {
        if (nargs != 2 || v[0].type != VAL_STR || v[1].type != VAL_INT)
            { in_error(in, "at() needs string, int"); return v_nil(); }
        int idx = (int)v[1].i;
        int slen = ms_strlen(v[0].s);
        if (idx < 0 || idx >= slen) return v_str("");
        char ch[2]; ch[0] = v[0].s[idx]; ch[1] = '\0';
        return v_str(ch);
    }
    if (ms_strcmp(name, "type") == 0) {
        if (nargs != 1) { in_error(in, "type() needs 1 arg"); return v_nil(); }
        const char *tn = "nil";
        switch (v[0].type) { case VAL_INT: tn="int"; break; case VAL_BOOL: tn="bool"; break; case VAL_STR: tn="str"; break; case VAL_ARR: tn="array"; break; }
        return v_str(tn);
    }
    if (ms_strcmp(name, "abs") == 0) {
        if (nargs != 1 || v[0].type != VAL_INT) { in_error(in, "abs() needs 1 int"); return v_nil(); }
        return v_int(v[0].i < 0 ? -v[0].i : v[0].i);
    }
    if (ms_strcmp(name, "min") == 0) {
        if (nargs != 2 || v[0].type != VAL_INT || v[1].type != VAL_INT) { in_error(in, "min() needs 2 ints"); return v_nil(); }
        return v_int(v[0].i < v[1].i ? v[0].i : v[1].i);
    }
    if (ms_strcmp(name, "max") == 0) {
        if (nargs != 2 || v[0].type != VAL_INT || v[1].type != VAL_INT) { in_error(in, "max() needs 2 ints"); return v_nil(); }
        return v_int(v[0].i > v[1].i ? v[0].i : v[1].i);
    }
    if (ms_strcmp(name, "exit") == 0) { in->returning = 1; in->retval = v_nil(); return v_nil(); }
    if (ms_strcmp(name, "input") == 0) {
        if (nargs >= 1) { char tmp[STR_MAX]; val_to_str(v[0], tmp, STR_MAX); in_emit(in, tmp); in_emit(in, "\n"); }
        if (in->ctx->in_fn) {
            char ibuf[STR_MAX]; ibuf[0] = '\0';
            in->ctx->in_fn(ibuf, STR_MAX, in->ctx->in_ud);
            return v_str(ibuf);
        }
        return v_str("");
    }
    if (ms_strcmp(name, "push") == 0) {
        if (nargs != 2 || v[0].type != VAL_ARR) { in_error(in, "push() needs array, value"); return v_nil(); }
        arr_hdr_t *hdr = v[0].arr;
        if (!hdr || hdr->len >= hdr->cap) { in_error(in, "array is full"); return v_nil(); }
        val_t *elems = (val_t *)(hdr + 1);
        elems[hdr->len++] = v[1];
        return v_nil();
    }
    if (ms_strcmp(name, "pop") == 0) {
        if (nargs != 1 || v[0].type != VAL_ARR) { in_error(in, "pop() needs array"); return v_nil(); }
        arr_hdr_t *hdr = v[0].arr;
        if (!hdr || hdr->len == 0) { in_error(in, "pop() on empty array"); return v_nil(); }
        val_t *elems = (val_t *)(hdr + 1);
        return elems[--(hdr->len)];
    }
    if (ms_strcmp(name, "readfile") == 0) {
        if (nargs != 1 || v[0].type != VAL_STR) { in_error(in, "readfile() needs path string"); return v_nil(); }
        int fidx = vfs_find_file(v[0].s);
        if (fidx < 0) return v_nil();
        char buf[STR_MAX];
        int rlen = vfs_read(fidx, buf, STR_MAX - 1);
        if (rlen < 0) rlen = 0;
        buf[rlen] = '\0';
        return v_str(buf);
    }
    if (ms_strcmp(name, "writefile") == 0) {
        if (nargs != 2 || v[0].type != VAL_STR || v[1].type != VAL_STR)
            { in_error(in, "writefile() needs path, data strings"); return v_nil(); }
        int fidx = vfs_find_file(v[0].s);
        if (fidx >= 0) {
            vfs_write(fidx, v[1].s, ms_strlen(v[1].s));
        } else {
            char tmp[STR_MAX]; ms_strcpy(tmp, v[0].s, STR_MAX);
            int last_slash = -1;
            for (int j = 0; tmp[j]; j++) if (tmp[j] == '/') last_slash = j;
            if (last_slash < 0) { in_error(in, "writefile: invalid path"); return v_nil(); }
            tmp[last_slash] = '\0';
            const char *fname = v[0].s + last_slash + 1;
            int diridx = vfs_find_dir(last_slash == 0 ? "/" : tmp);
            if (diridx < 0) { in_error(in, "writefile: dir not found"); return v_nil(); }
            fidx = vfs_create_file(diridx, fname, v[1].s);
            if (fidx < 0) { in_error(in, "writefile: create failed"); return v_nil(); }
        }
        return v_nil();
    }
    /* ── http_get / http_status ─────────────────────────────────────────── */
    if (ms_strcmp(name, "http_get") == 0 || ms_strcmp(name, "http_status") == 0) {
        int want_status = (name[5] == 's');  /* http_get: name[5]='e', http_status: name[5]='s' */
        if (nargs != 1 || v[0].type != VAL_STR) {
            in_error(in, "http_get/http_status need url string"); return v_nil();
        }
        if (net_ip == 0u) {
            if (want_status) return v_int(0);
            return v_str("");
        }
        /* ── Parse http://host[:port]/path ─────────────────────────── */
        const char *url = v[0].s;
        /* skip "http://" */
        if (url[0]=='h' && url[1]=='t' && url[2]=='t' && url[3]=='p' &&
            url[4]==':'  && url[5]=='/' && url[6]=='/') url += 7;
        char ms_host[64]; char ms_path[64];
        uint16_t ms_port = 80;
        /* copy host up to '/', ':', or end */
        int hi = 0;
        while (*url && *url != '/' && *url != ':' && hi < 63)
            ms_host[hi++] = *url++;
        ms_host[hi] = '\0';
        if (*url == ':') {
            url++;
            ms_port = 0;
            while (*url >= '0' && *url <= '9') { ms_port = (uint16_t)(ms_port*10 + (*url-'0')); url++; }
        }
        if (*url == '/') {
            int pi = 0;
            while (*url && pi < 63) ms_path[pi++] = *url++;
            ms_path[pi] = '\0';
        } else {
            ms_path[0] = '/'; ms_path[1] = '\0';
        }
        if (ms_host[0] == '\0') {
            in_error(in, "http_get: empty host"); return v_nil();
        }
        /* ── DNS ─────────────────────────────────────────────────────── */
        uint32_t ip = 0;
        if (!dns_resolve(ms_host, &ip)) {
            if (want_status) return v_int(0);
            return v_str("");
        }
        /* ── TCP connect ─────────────────────────────────────────────── */
        tcp_conn_t conn = tcp_connect(ip, ms_port);
        if (conn < 0) {
            if (want_status) return v_int(0);
            return v_str("");
        }
        /* ── Build GET request ───────────────────────────────────────── */
        char req[256]; char *r = req;
        const char *m = "GET "; while (*m) *r++ = *m++;
        const char *pp = ms_path; while (*pp) *r++ = *pp++;
        const char *proto = " HTTP/1.0\r\nHost: "; while (*proto) *r++ = *proto++;
        const char *hh = ms_host; while (*hh) *r++ = *hh++;
        const char *tail = "\r\nConnection: close\r\n\r\n"; while (*tail) *r++ = *tail++;
        *r = '\0';
        /* ── Send ────────────────────────────────────────────────────── */
        if (tcp_send(conn, req, (uint16_t)(r - req)) < 0) {
            tcp_close(conn);
            if (want_status) return v_int(0);
            return v_str("");
        }
        /* ── Recv ────────────────────────────────────────────────────── */
        int rlen = tcp_recv(conn, s_http_buf, HTTP_BUF - 1, 8000);
        tcp_close(conn);
        if (rlen <= 0) {
            if (want_status) return v_int(0);
            return v_str("");
        }
        s_http_buf[rlen] = '\0';
        /* ── Extract status code ─────────────────────────────────────── */
        int status = 0;
        /* "HTTP/1.x NNN" */
        char *sp = s_http_buf;
        while (*sp && *sp != ' ') sp++;  /* skip "HTTP/1.x" */
        if (*sp == ' ') {
            sp++;
            while (*sp >= '0' && *sp <= '9') { status = status*10 + (*sp-'0'); sp++; }
        }
        if (want_status) return v_int((int64_t)status);
        /* ── Find body (skip headers) ────────────────────────────────── */
        const char *body = s_http_buf;
        char *p = s_http_buf;
        while (*p) {
            if (p[0]=='\r' && p[1]=='\n' && p[2]=='\r' && p[3]=='\n') { body = p+4; break; }
            if (p[0]=='\n' && p[1]=='\n') { body = p+2; break; }
            p++;
        }
        char out[STR_MAX]; ms_strcpy(out, body, STR_MAX);
        return v_str(out);
    }
    /* ── GUI built-ins ─────────────────────────────────────────────────────── */
#if 0  /* GUI builtins temporarily disabled */

    /* gui_window(title, w, h)  OR  gui_window(title, x, y, w, h) */
    if (ms_strcmp(name, "gui_window") == 0) {
        if (nargs < 3 || v[0].type != VAL_STR) {
            in_error(in, "gui_window(title, w, h) or gui_window(title, x, y, w, h)");
            return v_nil();
        }
        int32_t wx, wy; uint32_t ww, wh;
        if (nargs >= 5 && v[1].type==VAL_INT && v[2].type==VAL_INT &&
                          v[3].type==VAL_INT && v[4].type==VAL_INT) {
            wx=(int32_t)v[1].i; wy=(int32_t)v[2].i;
            ww=(uint32_t)v[3].i; wh=(uint32_t)v[4].i;
        } else if (v[1].type==VAL_INT && v[2].type==VAL_INT) {
            ww=(uint32_t)v[1].i; wh=(uint32_t)v[2].i;
            wx=(int32_t)((fb_width() >ww ? fb_width() -ww : 0)/2);
            wy=(int32_t)((fb_height()>wh ? fb_height()-wh : 0)/2);
        } else { in_error(in, "gui_window: bad args"); return v_nil(); }
        int idx = -1;
        for (int si = 0; si < GUI_WIN_MAX; si++)
            if (!s_gui_wins[si].active) { idx = si; break; }
        if (idx < 0) { in_error(in, "gui_window: too many windows open"); return v_nil(); }
        gui_win_slot_t *slot = &s_gui_wins[idx];
        ms_memset(slot, 0, sizeof(*slot));
        slot->active   = 1;
        slot->bg_color = RGB(0x1A, 0x1A, 0x2E);
        slot->win = win_create(wx, wy, ww, wh, v[0].s, gui_paint_cb, slot);
        if (!slot->win) { slot->active = 0; in_error(in, "gui_window: pool full"); return v_nil(); }
        slot->win->on_close = gui_on_close_cb;
        return v_int((int64_t)idx);
    }

    /* gui_close(wid) */
    if (ms_strcmp(name, "gui_close") == 0) {
        if (nargs < 1) { in_error(in, "gui_close(wid)"); return v_nil(); }
        gui_win_slot_t *slot = gui_get_slot("gui_close", v[0]);
        if (!slot) return v_nil();
        win_destroy(slot->win);
        slot->active = 0; slot->win = NULL; slot->dl_count = 0;
        return v_nil();
    }

    /* gui_clear(wid) — reset display list, keep window */
    if (ms_strcmp(name, "gui_clear") == 0) {
        if (nargs < 1) { in_error(in, "gui_clear(wid)"); return v_nil(); }
        gui_win_slot_t *slot = gui_get_slot("gui_clear", v[0]);
        if (!slot) return v_nil();
        slot->dl_count = 0;
        return v_nil();
    }

    /* gui_fill(wid, color) — set background fill */
    if (ms_strcmp(name, "gui_fill") == 0) {
        if (nargs < 2 || v[1].type != VAL_INT) {
            in_error(in, "gui_fill(wid, color)"); return v_nil();
        }
        gui_win_slot_t *slot = gui_get_slot("gui_fill", v[0]);
        if (!slot) return v_nil();
        slot->bg_color = (uint32_t)v[1].i;
        dl_entry_t *e = gui_dl_add(slot, DL_FILL);
        if (e) e->color = slot->bg_color;
        return v_nil();
    }

    /* gui_label(wid, text, x, y [, color]) */
    if (ms_strcmp(name, "gui_label") == 0) {
        if (nargs < 4 || v[0].type!=VAL_INT || v[1].type!=VAL_STR ||
                         v[2].type!=VAL_INT || v[3].type!=VAL_INT) {
            in_error(in, "gui_label(wid, text, x, y [, color])"); return v_nil();
        }
        gui_win_slot_t *slot = gui_get_slot("gui_label", v[0]);
        if (!slot) return v_nil();
        dl_entry_t *e = gui_dl_add(slot, DL_LABEL);
        if (!e) { in_error(in, "gui_label: display list full"); return v_nil(); }
        ms_strcpy(e->text, v[1].s, sizeof(e->text));
        e->x = (int32_t)v[2].i; e->y = (int32_t)v[3].i;
        e->color = (nargs>=5 && v[4].type==VAL_INT) ? (uint32_t)v[4].i : RGB(0xFF,0xFF,0xFF);
        return v_nil();
    }

    /* gui_button(wid, text, x, y, w, h [, color]) */
    if (ms_strcmp(name, "gui_button") == 0) {
        if (nargs < 6 || v[0].type!=VAL_INT || v[1].type!=VAL_STR ||
                         v[2].type!=VAL_INT || v[3].type!=VAL_INT ||
                         v[4].type!=VAL_INT || v[5].type!=VAL_INT) {
            in_error(in, "gui_button(wid, text, x, y, w, h [, color])"); return v_nil();
        }
        gui_win_slot_t *slot = gui_get_slot("gui_button", v[0]);
        if (!slot) return v_nil();
        dl_entry_t *e = gui_dl_add(slot, DL_BUTTON);
        if (!e) { in_error(in, "gui_button: display list full"); return v_nil(); }
        ms_strcpy(e->text, v[1].s, sizeof(e->text));
        e->x=(int32_t)v[2].i; e->y=(int32_t)v[3].i;
        e->w=(int32_t)v[4].i; e->h=(int32_t)v[5].i;
        uint32_t clr=(nargs>=7&&v[6].type==VAL_INT)?(uint32_t)v[6].i:RGB(0x38,0x5B,0xC8);
        e->color=clr; e->color2=RGB(0x60,0x90,0xFF);
        return v_nil();
    }

    /* gui_rect(wid, x, y, w, h [, color]) */
    if (ms_strcmp(name, "gui_rect") == 0) {
        if (nargs < 5 || v[0].type!=VAL_INT || v[1].type!=VAL_INT ||
                         v[2].type!=VAL_INT || v[3].type!=VAL_INT || v[4].type!=VAL_INT) {
            in_error(in, "gui_rect(wid, x, y, w, h [, color])"); return v_nil();
        }
        gui_win_slot_t *slot = gui_get_slot("gui_rect", v[0]);
        if (!slot) return v_nil();
        dl_entry_t *e = gui_dl_add(slot, DL_RECT);
        if (!e) return v_nil();
        e->x=(int32_t)v[1].i; e->y=(int32_t)v[2].i;
        e->w=(int32_t)v[3].i; e->h=(int32_t)v[4].i;
        e->color=(nargs>=6&&v[5].type==VAL_INT)?(uint32_t)v[5].i:RGB(0xFF,0xFF,0xFF);
        return v_nil();
    }

    /* gui_line(wid, x, y, len [, color]) */
    if (ms_strcmp(name, "gui_line") == 0) {
        if (nargs < 4 || v[0].type!=VAL_INT || v[1].type!=VAL_INT ||
                         v[2].type!=VAL_INT || v[3].type!=VAL_INT) {
            in_error(in, "gui_line(wid, x, y, len [, color])"); return v_nil();
        }
        gui_win_slot_t *slot = gui_get_slot("gui_line", v[0]);
        if (!slot) return v_nil();
        dl_entry_t *e = gui_dl_add(slot, DL_LINE);
        if (!e) return v_nil();
        e->x=(int32_t)v[1].i; e->y=(int32_t)v[2].i; e->w=(int32_t)v[3].i;
        e->color=(nargs>=5&&v[4].type==VAL_INT)?(uint32_t)v[4].i:RGB(0xFF,0xFF,0xFF);
        return v_nil();
    }

    /* gui_image(wid, path, x, y) — load PPM from VFS and draw at (x,y) */
    if (ms_strcmp(name, "gui_image") == 0) {
        if (nargs < 4 || v[0].type!=VAL_INT || v[1].type!=VAL_STR ||
                         v[2].type!=VAL_INT || v[3].type!=VAL_INT) {
            in_error(in, "gui_image(wid, path, x, y)"); return v_nil();
        }
        gui_win_slot_t *slot = gui_get_slot("gui_image", v[0]);
        if (!slot) return v_nil();
        dl_entry_t *e = gui_dl_add(slot, DL_IMAGE);
        if (!e) { in_error(in, "gui_image: display list full"); return v_nil(); }
        ms_strcpy(e->text, v[1].s, sizeof(e->text));
        e->x=(int32_t)v[2].i; e->y=(int32_t)v[3].i;
        return v_nil();
    }

    /* gui_repaint(wid) — redraw the window immediately */
    if (ms_strcmp(name, "gui_repaint") == 0) {
        if (nargs < 1) { in_error(in, "gui_repaint(wid)"); return v_nil(); }
        gui_win_slot_t *slot = gui_get_slot("gui_repaint", v[0]);
        if (!slot) return v_nil();
        win_draw(slot->win);
        return v_nil();
    }

    /* gui_color(r, g, b) — pack 8-bit components into an int 0xRRGGBB */
    if (ms_strcmp(name, "gui_color") == 0) {
        if (nargs != 3 || v[0].type!=VAL_INT || v[1].type!=VAL_INT || v[2].type!=VAL_INT) {
            in_error(in, "gui_color(r, g, b)"); return v_nil();
        }
        uint32_t r=(uint32_t)(v[0].i&0xFF), g=(uint32_t)(v[1].i&0xFF), b=(uint32_t)(v[2].i&0xFF);
        return v_int((int64_t)RGB(r,g,b));
    }

    /* gui_waitkey() — block until a key is pressed; returns char code.
     * Returns nil and sets error on Ctrl+C. */
    if (ms_strcmp(name, "gui_waitkey") == 0) {
        for (;;) {
            mouse_packet_t _mp;
            if (mouse_poll(&_mp)) {
                cursor_erase(); cursor_move(_mp.dx, _mp.dy); cursor_draw();
            }
            keyboard_update();
            char kc = keyboard_poll();
            if (!kc) { __asm__ volatile ("pause"); continue; }
            if (in_ctrlc(in)) { in_error(in, "^C: cancelled"); return v_nil(); }
            return v_int((int64_t)(uint8_t)kc);
        }
    }

    /* gui_waitclick(wid) — block until left-click inside the window content
     * area.  Returns [x, y] relative to content area, or nil on Ctrl+C/Escape. */
    if (ms_strcmp(name, "gui_waitclick") == 0) {
        if (nargs < 1) { in_error(in, "gui_waitclick(wid)"); return v_nil(); }
        gui_win_slot_t *slot = gui_get_slot("gui_waitclick", v[0]);
        if (!slot) return v_nil();
        uint8_t prev_btn = 0;
        for (;;) {
            mouse_packet_t mpkt;
            int got = mouse_poll(&mpkt);
            if (got) {
                cursor_erase();
                cursor_move(mpkt.dx, mpkt.dy);
                uint32_t mx=cursor_x(), my=cursor_y();
                /* Rising-edge left click? */
                if ((mpkt.buttons & MOUSE_BTN_LEFT) && !(prev_btn & MOUSE_BTN_LEFT)) {
                    uint32_t wcx,wcy,wcw,wch;
                    win_content_rect(slot->win, &wcx,&wcy,&wcw,&wch);
                    cursor_draw();
                    if (mx>=wcx && mx<wcx+wcw && my>=wcy && my<wcy+wch) {
                        /* Hit! Return [x, y] content-relative */
                        s_gui_click_buf.hdr.len = 2;
                        s_gui_click_buf.hdr.cap = 2;
                        s_gui_click_buf.elems[0] = v_int((int64_t)(mx - wcx));
                        s_gui_click_buf.elems[1] = v_int((int64_t)(my - wcy));
                        return v_arr(&s_gui_click_buf.hdr);
                    }
                } else {
                    cursor_draw();
                }
                prev_btn = mpkt.buttons;
                /* Forward the event to the WM so dragging/close still work */
                wm_mouse_event(mx, my, mpkt.buttons, prev_btn);
            }
            keyboard_update();
            char kc = keyboard_poll();
            if (kc == KEY_ESCAPE) return v_nil();
            if (in_ctrlc(in)) { in_error(in, "^C: cancelled"); return v_nil(); }
            if (!got && !kc) __asm__ volatile ("pause");
        }
    }

#endif  /* GUI builtins temporarily disabled */

    in_error(in, "unknown function");
    return v_nil();
}

/* ── Expression evaluator ────────────────────────────────────────────────── */
static val_t eval_expr(interp_t *in, node_t *n)
{
    if (!n || in->error || in->returning || in->breaking) return v_nil();
    switch (n->type) {
    case N_NUM:   return v_int(n->inum);
    case N_STR:   return v_str(n->sval);
    case N_BOOL:  return v_bool((int)n->inum);
    case N_NIL:   return v_nil();
    case N_IDENT: return in_get(in, n->sval);

    case N_UNOP: {
        val_t op = eval_expr(in, n->ch[0]); if (in->error) return v_nil();
        if (n->iop == T_MINUS) {
            if (op.type != VAL_INT) { in_error(in, "unary '-' on non-int"); return v_nil(); }
            return v_int(-op.i);
        }
        if (n->iop == T_NOT) return v_bool(!val_truthy(op));
        return v_nil();
    }

    case N_BINOP: {
        /* Short-circuit logical operators */
        if (n->iop == T_AND) {
            val_t l = eval_expr(in, n->ch[0]); if (in->error) return v_nil();
            if (!val_truthy(l)) return v_bool(0);
            return v_bool(val_truthy(eval_expr(in, n->ch[1])));
        }
        if (n->iop == T_OR) {
            val_t l = eval_expr(in, n->ch[0]); if (in->error) return v_nil();
            if (val_truthy(l)) return v_bool(1);
            return v_bool(val_truthy(eval_expr(in, n->ch[1])));
        }
        val_t L = eval_expr(in, n->ch[0]); if (in->error) return v_nil();
        val_t R = eval_expr(in, n->ch[1]); if (in->error) return v_nil();

        /* String concatenation with + */
        if (n->iop == T_PLUS && (L.type == VAL_STR || R.type == VAL_STR)) {
            char ls[STR_MAX], rs[STR_MAX];
            val_to_str(L, ls, STR_MAX); val_to_str(R, rs, STR_MAX);
            char res[STR_MAX * 2]; ms_strcpy(res, ls, sizeof(res)); ms_strcat(res, rs, sizeof(res));
            return v_str(res);
        }

        /* Equality / comparison */
        int isCmp = (n->iop==T_EQEQ||n->iop==T_NEQ||n->iop==T_LT||n->iop==T_GT||n->iop==T_LE||n->iop==T_GE);
        if (isCmp) {
            /* nil equality */
            if (L.type == VAL_NIL && R.type == VAL_NIL) return v_bool(n->iop == T_EQEQ);
            if (L.type == VAL_NIL || R.type == VAL_NIL) return v_bool(n->iop == T_NEQ);
            int cmp;
            if (L.type == VAL_STR && R.type == VAL_STR) {
                cmp = ms_strcmp(L.s, R.s);
            } else {
                int64_t li = (L.type == VAL_INT || L.type == VAL_BOOL) ? L.i : ms_strtoi64(L.s);
                int64_t ri = (R.type == VAL_INT || R.type == VAL_BOOL) ? R.i : ms_strtoi64(R.s);
                cmp = (li > ri) ? 1 : (li < ri) ? -1 : 0;
            }
            switch (n->iop) {
            case T_EQEQ: return v_bool(cmp == 0);
            case T_NEQ:  return v_bool(cmp != 0);
            case T_LT:   return v_bool(cmp  < 0);
            case T_GT:   return v_bool(cmp  > 0);
            case T_LE:   return v_bool(cmp <= 0);
            case T_GE:   return v_bool(cmp >= 0);
            default: break;
            }
        }

        /* Integer arithmetic */
        if (L.type != VAL_INT || R.type != VAL_INT) {
            in_error(in, "arithmetic on non-integer"); return v_nil();
        }
        switch (n->iop) {
        case T_PLUS:  return v_int(L.i + R.i);
        case T_MINUS: return v_int(L.i - R.i);
        case T_STAR:  return v_int(L.i * R.i);
        case T_SLASH: if (!R.i) { in_error(in, "division by zero"); return v_nil(); } return v_int(L.i / R.i);
        case T_PCT:   if (!R.i) { in_error(in, "modulo by zero");   return v_nil(); } return v_int(L.i % R.i);
        default: break;
        }
        return v_nil();
    }

    case N_ARRAY: {
        arr_hdr_t *hdr = (arr_hdr_t *)arena_alloc(&in->ctx->arena,
                            (int)sizeof(arr_hdr_t) + ARR_CAP * (int)sizeof(val_t));
        if (!hdr) { in_error(in, "out of memory"); return v_nil(); }
        hdr->len = 0; hdr->cap = ARR_CAP;
        val_t *elems = (val_t *)(hdr + 1);
        for (int i = 0; i < n->nch; i++) {
            elems[i] = eval_expr(in, n->ch[i]);
            if (in->error) return v_nil();
            hdr->len++;
        }
        return v_arr(hdr);
    }
    case N_INDEX: {
        val_t arrv = in_get(in, n->sval);
        if (arrv.type != VAL_ARR || !arrv.arr) { in_error(in, "not an array"); return v_nil(); }
        val_t idxv = eval_expr(in, n->ch[0]); if (in->error) return v_nil();
        if (idxv.type != VAL_INT) { in_error(in, "array index must be int"); return v_nil(); }
        int64_t ii = idxv.i;
        if (ii < 0 || ii >= arrv.arr->len) { in_error(in, "array index out of bounds"); return v_nil(); }
        val_t *elems = (val_t *)(arrv.arr + 1);
        return elems[(int)ii];
    }

    case N_CALL: {
        /* Look up user-defined functions first */
        script_ctx_t *ctx = in->ctx;
        for (int i = 0; i < ctx->fn_count; i++) {
            if (ms_strcmp(ctx->fns[i].name, n->sval) != 0) continue;
            node_t *def = ctx->fns[i].def;
            if (n->nch != def->nnames) { in_error(in, "wrong argument count"); return v_nil(); }
            if (in->depth >= MAX_DEPTH) { in_error(in, "call depth exceeded"); return v_nil(); }
            /* Create a child interpreter with fresh local scope */
            interp_t child;
            ms_memset(&child, 0, sizeof(child));
            child.ctx   = ctx;
            child.in_fn = 1;
            child.depth = in->depth + 1;
            /* Bind parameters */
            for (int j = 0; j < def->nnames; j++) {
                val_t arg = eval_expr(in, n->ch[j]);
                if (in->error) return v_nil();
                lenv_set(&child.local, def->names[j], arg);
            }
            exec_block(&child, def->ch[0]);
            if (child.error) { ms_strcpy(in->errmsg, child.errmsg, 128); in->error = 1; return v_nil(); }
            return child.returning ? child.retval : v_nil();
        }
        /* Fall through to built-ins */
        return call_builtin(in, n->sval, n->ch, n->nch);
    }

    default: return v_nil();
    }
}

/* ── Statement executor ──────────────────────────────────────────────────── */
static void exec_block(interp_t *in, node_t *block)
{
    if (!block || in->error || in->returning || in->breaking) return;
    for (int i = 0; i < block->nch; i++) {
        node_t *s = block->ch[i]; if (!s) continue;
        /* Inline exec_stmt here for stack efficiency */
        switch (s->type) {
        case N_ASSIGN:
            { val_t v = eval_expr(in, s->ch[0]); if (!in->error) in_set(in, s->sval, v); break; }
        case N_EXPRSTMT:
            eval_expr(in, s->ch[0]); break;
        case N_RETURN:
            in->retval = (s->nch > 0) ? eval_expr(in, s->ch[0]) : v_nil();
            in->returning = 1; break;
        case N_BREAK:
            in->breaking = 1; break;
        case N_IDXASSIGN: {
            val_t idxv = eval_expr(in, s->ch[0]); if (in->error) break;
            val_t newv = eval_expr(in, s->ch[1]); if (in->error) break;
            if (idxv.type != VAL_INT) { in_error(in, "array index must be int"); break; }
            val_t *av = NULL;
            if (in->in_fn) av = lenv_get(&in->local, s->sval);
            if (!av) av = genv_get(&in->ctx->global, s->sval);
            if (!av || av->type != VAL_ARR || !av->arr) { in_error(in, "not an array"); break; }
            int64_t ii = idxv.i;
            if (ii < 0 || ii >= av->arr->len) { in_error(in, "array index out of bounds"); break; }
            val_t *elems = (val_t *)(av->arr + 1);
            elems[(int)ii] = newv;
            break;
        }
        case N_FNDEF: {
            /* Register / overwrite function in context */
            int idx = -1;
            for (int fi = 0; fi < in->ctx->fn_count; fi++)
                if (ms_strcmp(in->ctx->fns[fi].name, s->sval) == 0) { idx = fi; break; }
            if (idx < 0 && in->ctx->fn_count < FN_REG_MAX) idx = in->ctx->fn_count++;
            if (idx >= 0) { ms_strcpy(in->ctx->fns[idx].name, s->sval, 32); in->ctx->fns[idx].def = s; }
            break;
        }
        case N_IF: {
            node_t *cur = s;
            while (cur && cur->type == N_IF) {
                val_t cond = eval_expr(in, cur->ch[0]); if (in->error) break;
                if (val_truthy(cond)) { exec_block(in, cur->ch[1]); goto if_done; }
                cur = (cur->nch > 2) ? cur->ch[2] : NULL;
            }
            if (cur) exec_block(in, cur); /* else block */
            if_done: break;
        }
        case N_WHILE: {
            int iter = 0;
            while (!in->error && !in->returning) {
                /* Ctrl+C / cancellation check: also drains PS/2 buffer */
                if (in_ctrlc(in)) { in_error(in, "^C: cancelled"); break; }
                val_t cond = eval_expr(in, s->ch[0]); if (in->error) break;
                if (!val_truthy(cond)) break;
                exec_block(in, s->ch[1]);
                if (in->breaking) { in->breaking = 0; break; }
                if (++iter > LOOP_LIMIT) { in_error(in, "loop limit exceeded"); break; }
            }
            break;
        }
        case N_FOR: {
            val_t fv = eval_expr(in, s->ch[0]); if (in->error) break;
            val_t tv = eval_expr(in, s->ch[1]); if (in->error) break;
            val_t sv = s->ch[2] ? eval_expr(in, s->ch[2]) : v_int(1); if (in->error) break;
            if (fv.type != VAL_INT || tv.type != VAL_INT || sv.type != VAL_INT)
                { in_error(in, "for: integer values required"); break; }
            int64_t cur2 = fv.i, to2 = tv.i, step = sv.i;
            if (step == 0) step = 1;
            int iter = 0;
            while (!in->error && !in->returning) {
                /* Ctrl+C / cancellation check: also drains PS/2 buffer */
                if (in_ctrlc(in)) { in_error(in, "^C: cancelled"); break; }
                if (step > 0 ? cur2 > to2 : cur2 < to2) break;
                in_set(in, s->sval, v_int(cur2));
                exec_block(in, s->ch[3]);
                if (in->breaking) { in->breaking = 0; break; }
                cur2 += step;
                if (++iter > LOOP_LIMIT) { in_error(in, "loop limit exceeded"); break; }
            }
            break;
        }
        case N_BLOCK:
            exec_block(in, s); break;
        case N_IMPORT: {
            script_ctx_t *ictx = in->ctx;
            /* dedup: skip if already imported this session */
            int already = 0;
            for (int j = 0; j < ictx->imported_n; j++)
                if (ms_strcmp(ictx->imported[j], s->sval) == 0) { already = 1; break; }
            if (already) break;
            /* build VFS path */
            char lib_path[64];
            ms_strcpy(lib_path, "/system/MelonScript/libs/", sizeof(lib_path));
            ms_strcat(lib_path, s->sval, sizeof(lib_path));
            ms_strcat(lib_path, ".ms", sizeof(lib_path));
            /* load source — parse immediately so buffer can be reused by nested imports */
            int fidx = vfs_find_file(lib_path);
            if (fidx < 0) { in_error(in, "import: library not found"); break; }
            int rlen = vfs_read(fidx, s_import_src, IMPORT_SRC_MAX - 1);
            if (rlen < 0) { in_error(in, "import: read error"); break; }
            s_import_src[rlen] = '\0';
            /* parse into current arena */
            parser_t lp; ms_memset(&lp, 0, sizeof(lp));
            lex_init(&lp.lex, s_import_src);
            lp.arena = &ictx->arena;
            par_advance(&lp);
            node_t *lib_stmts[MAX_BLOCK]; int ln = 0;
            par_skip_nl(&lp);
            while (!par_check(&lp, T_EOF) && !lp.error) {
                node_t *ls = parse_stmt(&lp);
                if (lp.error) break;
                if (ls && ln < MAX_BLOCK) lib_stmts[ln++] = ls;
                par_skip_nl(&lp);
            }
            if (lp.error) { in_error(in, lp.errmsg); break; }
            /* build synthetic block and exec in sub-interpreter (shares ctx) */
            node_t lib_blk; ms_memset(&lib_blk, 0, sizeof(lib_blk));
            lib_blk.type = N_BLOCK; lib_blk.nch = ln;
            if (ln > 0) {
                lib_blk.ch = node_ch(&ictx->arena, ln);
                if (!lib_blk.ch) { in_error(in, "import: arena full"); break; }
                for (int j = 0; j < ln; j++) lib_blk.ch[j] = lib_stmts[j];
            }
            interp_t sub; ms_memset(&sub, 0, sizeof(sub));
            sub.ctx = ictx;
            exec_block(&sub, &lib_blk);
            if (sub.error) { in_error(in, sub.errmsg); break; }
            /* mark as imported */
            if (ictx->imported_n < 16)
                ms_strcpy(ictx->imported[ictx->imported_n++], s->sval, 32);
            break;
        }
        default: break;
        }
        if (in->error || in->returning || in->breaking) return;
    }
}

/* ── Single static context (lives in .bss, no heap needed) ──────────────── */
static script_ctx_t s_static_ctx;
static int          s_static_valid = 0;

/* ── Public API ──────────────────────────────────────────────────────────── */
script_ctx_t *script_create(script_output_fn out_fn, void *out_ud)
{
    if (!s_static_valid) {
        ms_memset(&s_static_ctx, 0, sizeof(s_static_ctx));
        arena_init(&s_static_ctx.arena, s_static_ctx.arena_buf, ARENA_SIZE);
        s_static_valid = 1;
    }
    s_static_ctx.out_fn = out_fn;
    s_static_ctx.out_ud = out_ud;
    return &s_static_ctx;
}

void script_destroy(script_ctx_t *ctx)
{
    (void)ctx; /* no-op: static allocation, nothing to free */
}

void script_reset(script_ctx_t *ctx)
{
    if (!ctx) return;
    arena_reset(&ctx->arena);
    ms_memset(&ctx->global,   0, sizeof(ctx->global));
    ms_memset(ctx->fns,       0, sizeof(ctx->fns));
    ctx->fn_count  = 0;
    ctx->had_error = 0;
    ctx->errmsg[0] = '\0';
    ctx->imported_n = 0;
}

int script_exec(script_ctx_t *ctx, const char *src)
{
    if (!ctx || !src) return -1;
    ctx->had_error = 0; ctx->errmsg[0] = '\0';

    /* Parse */
    parser_t p; ms_memset(&p, 0, sizeof(p));
    lex_init(&p.lex, src);
    p.arena = &ctx->arena;
    par_advance(&p); /* prime */

    node_t *stmts[MAX_BLOCK]; int n = 0;
    par_skip_nl(&p);
    while (!par_check(&p, T_EOF) && !p.error) {
        node_t *s = parse_stmt(&p);
        if (p.error) break;
        if (s && n < MAX_BLOCK) stmts[n++] = s;
        par_skip_nl(&p);
    }
    if (p.error) { ms_strcpy(ctx->errmsg, p.errmsg, 128); ctx->had_error = 1; return -1; }

    /* Build synthetic top-level block (stack-allocated — no arena needed) */
    node_t blk; ms_memset(&blk, 0, sizeof(blk));
    blk.type = N_BLOCK; blk.nch = n;
    if (n > 0) {
        blk.ch = node_ch(&ctx->arena, n);
        if (!blk.ch) { ms_strcpy(ctx->errmsg, "out of arena memory", 128); ctx->had_error = 1; return -1; }
        for (int i = 0; i < n; i++) blk.ch[i] = stmts[i];
    }

    /* Interpret */
    interp_t in; ms_memset(&in, 0, sizeof(in));
    in.ctx = ctx;
    exec_block(&in, &blk);
    if (in.error) { ms_strcpy(ctx->errmsg, in.errmsg, 128); ctx->had_error = 1; return -1; }
    return 0;
}

const char *script_errmsg(script_ctx_t *ctx)
{
    return ctx ? ctx->errmsg : "null context";
}

void script_set_input_fn(script_ctx_t *ctx, script_input_fn in_fn, void *in_ud)
{
    if (!ctx) return;
    ctx->in_fn = in_fn;
    ctx->in_ud = in_ud;
}

void script_set_ctrlc_fn(script_ctx_t *ctx, script_ctrlc_fn fn, void *ud)
{
    if (!ctx) return;
    ctx->ctrlc_fn = fn;
    ctx->ctrlc_ud = ud;
}

void script_set_cancelled(script_ctx_t *ctx, int *p_cancelled)
{
    if (!ctx) return;
    ctx->p_cancelled = p_cancelled;
}

void script_close_gui_wins(script_ctx_t *ctx)
{
    (void)ctx;
    gui_close_all_wins();
}
