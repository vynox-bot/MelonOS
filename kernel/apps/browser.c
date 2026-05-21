#include "browser.h"

#include "vfs.h"
#include "fb.h"
#include "font.h"
#include "keyboard.h"
#include "window.h"
#include "net.h"
#include "dns.h"
#include "tcp.h"
#include "tls.h"

/* ── Window geometry ─────────────────────────────────────────────────────── */
#define BR_W   520
#define BR_H   380
#define BR_X    60
#define BR_Y    50

/* ── Colours ─────────────────────────────────────────────────────────────── */
#define BR_BG        RGB(0x0E, 0x0E, 0x18)
#define BR_URL_BG    RGB(0x18, 0x18, 0x28)
#define BR_URL_FOCUS RGB(0x20, 0x20, 0x3A)
#define BR_FG        RGB(0xCC, 0xCC, 0xFF)
#define BR_ACCENT    RGB(0x66, 0xAA, 0xFF)
#define BR_MUTED     RGB(0x66, 0x66, 0x88)
#define BR_DIV       RGB(0x28, 0x28, 0x44)
#define BR_GREEN     RGB(0x44, 0xFF, 0x88)
#define BR_WARN      RGB(0xFF, 0xCC, 0x44)
#define BR_ERR       RGB(0xFF, 0x55, 0x55)
#define BR_H1        RGB(0xFF, 0xFF, 0xFF)   /* h1 — pure white              */
#define BR_H2        RGB(0x66, 0xAA, 0xFF)   /* h2 — accent blue             */
#define BR_H3        RGB(0xAA, 0xCC, 0xFF)   /* h3 — lighter blue            */

/* ── Limits ──────────────────────────────────────────────────────────────── */
#define BR_URL_MAX    255
#define BR_HOST_MAX    64
#define BR_PATH_MAX   128
#define BR_RX_MAX    8192   /* receive buffer (raw HTTP response)   */
#define BR_LINE_MAX    80   /* max chars per displayed content line */
#define BR_PAGE_LINES 120   /* max lines of body to store           */

/* ── Per-tab state ───────────────────────────────────────────────────────── */
#define BR_TAB_MAX   3
#define BR_HIST_MAX  8

typedef struct {
    char     url[BR_URL_MAX + 1];
    int      url_len;
    char     status[80];
    int      status_ok;
    char     lines[BR_PAGE_LINES][BR_LINE_MAX + 1];
    uint32_t line_colors[BR_PAGE_LINES];
    int      line_count;
    int      has_content;
    char     link_hrefs[BR_PAGE_LINES][BR_URL_MAX + 1];
    char     hist[BR_HIST_MAX][BR_URL_MAX + 1];
    int      hist_top;
    int      scroll;     /* lines scrolled off the top */
} br_tab_t;

static br_tab_t  s_tabs[BR_TAB_MAX];
static int       s_cur_tab   = 0;
static int       s_tab_count = 1;

/* Redirect per-tab fields through macros — all existing code unchanged */
#define s_url         (s_tabs[s_cur_tab].url)
#define s_url_len     (s_tabs[s_cur_tab].url_len)
#define s_status      (s_tabs[s_cur_tab].status)
#define s_status_ok   (s_tabs[s_cur_tab].status_ok)
#define s_lines       (s_tabs[s_cur_tab].lines)
#define s_line_colors (s_tabs[s_cur_tab].line_colors)
#define s_line_count  (s_tabs[s_cur_tab].line_count)
#define s_has_content (s_tabs[s_cur_tab].has_content)
#define s_link_hrefs  (s_tabs[s_cur_tab].link_hrefs)
#define s_scroll      (s_tabs[s_cur_tab].scroll)

/* ── Shared (window-level) state ─────────────────────────────────────────── */
static window_t *s_win        = (void *)0;
static char      s_rx[BR_RX_MAX + 1];   /* shared receive buffer */
static uint32_t  s_content_y0 = 0;

/* ── Tab bar / toolbar hit-test zones (set by br_paint) ─────────────────── */
static uint32_t  s_tabbar_y0 = 0, s_tabbar_y1 = 0;
static uint32_t  s_tab_x[BR_TAB_MAX];
static uint32_t  s_tab_w    = 0;
static uint32_t  s_tabplus_x = 0;
static uint32_t  s_back_x0 = 0, s_back_x1 = 0, s_back_y0 = 0, s_back_y1 = 0;

/* ── Small helpers ───────────────────────────────────────────────────────── */
static int br_strlen(const char *s)
{
    int n = 0; while (s[n]) n++; return n;
}
static void br_strcpy(char *dst, const char *src, int maxlen)
{
    int i = 0;
    while (i < maxlen - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}
static int br_strncmp(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++) {
        if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i];
        if (!a[i]) return 0;
    }
    return 0;
}
static void br_set_status(const char *msg, int ok)
{
    br_strcpy(s_status, msg, (int)sizeof(s_status));
    s_status_ok = ok;
}

/* ── Extract HTTP status code from first line of response ────────────────── */
static int br_http_status(const char *resp)
{
    /* "HTTP/1.x NNN ..." */
    const char *p = resp;
    while (*p && *p != ' ') p++;   /* skip "HTTP/1.x" */
    if (*p != ' ') return 0;
    p++;
    int code = 0;
    while (*p >= '0' && *p <= '9') { code = code * 10 + (*p - '0'); p++; }
    return code;
}

/* ── Extract Location: header value ─────────────────────────────────────── */
static void br_extract_location(const char *resp, char *out, int maxlen)
{
    out[0] = '\0';
    const char *p = resp;
    while (*p) {
        /* find start of a line */
        if ((p[0]=='L'||p[0]=='l') &&
            (p[1]=='o'||p[1]=='O') && (p[2]=='c'||p[2]=='C') &&
            (p[3]=='a'||p[3]=='A') && (p[4]=='t'||p[4]=='T') &&
            (p[5]=='i'||p[5]=='I') && (p[6]=='o'||p[6]=='O') &&
            (p[7]=='n'||p[7]=='N') && p[8] == ':') {
            p += 9;
            while (*p == ' ' || *p == '\t') p++;
            int i = 0;
            while (*p && *p != '\r' && *p != '\n' && i < maxlen - 1)
                out[i++] = *p++;
            out[i] = '\0';
            return;
        }
        /* advance to next line */
        while (*p && *p != '\n') p++;
        if (*p == '\n') p++;
        /* stop at blank line (headers done) */
        if (*p == '\r' || *p == '\n') return;
    }
}

/* ── History ─────────────────────────────────────────────────────────────── */
static void br_memcpy(void *dst, const void *src, int n)
{
    char *d = (char *)dst; const char *s2 = (const char *)src;
    while (n--) *d++ = *s2++;
}

static void br_hist_push(void)
{
    if (!s_url[0]) return;
    br_tab_t *t = &s_tabs[s_cur_tab];
    if (t->hist_top > 0 &&
        br_strncmp(t->hist[t->hist_top - 1], s_url, BR_URL_MAX) == 0) return;
    if (t->hist_top >= BR_HIST_MAX) {
        for (int i = 0; i < BR_HIST_MAX - 1; i++)
            br_strcpy(t->hist[i], t->hist[i + 1], BR_URL_MAX + 1);
        t->hist_top = BR_HIST_MAX - 1;
    }
    br_strcpy(t->hist[t->hist_top], s_url, BR_URL_MAX + 1);
    t->hist_top++;
}

/* ── Tag name comparison (both already lowercased) ──────────────────────── */
static int br_tageq(const char *a, const char *b)
{
    int i = 0;
    while (a[i] && b[i] && a[i] == b[i]) i++;
    return !a[i] && !b[i];
}

/* ── URL parser: "http://host[:port]/path" ───────────────────────────────── */
static int br_parse_url(const char *url,
                         char *host, int host_max,
                         uint16_t *port,
                         char *path, int path_max)
{
    const char *p = url;
    int is_https = 0;
    /* Skip scheme */
    if (br_strncmp(p, "https://", 8) == 0) { p += 8; is_https = 1; }
    else if (br_strncmp(p, "http://", 7) == 0)  p += 7;
    else return 0; /* unknown scheme */

    /* Host (up to ':' or '/' or end) */
    int hi = 0;
    while (*p && *p != ':' && *p != '/' && hi < host_max - 1)
        host[hi++] = *p++;
    host[hi] = '\0';
    if (hi == 0) return 0;

    /* Optional port */
    *port = is_https ? 443 : 80;
    if (*p == ':') {
        p++;
        uint32_t v = 0;
        while (*p >= '0' && *p <= '9') v = v * 10 + (uint32_t)(*p++ - '0');
        if (v > 0 && v < 65536) *port = (uint16_t)v;
    }

    /* Path */
    if (*p == '/') {
        br_strcpy(path, p, path_max);
    } else {
        path[0] = '/'; path[1] = '\0';
    }
    return 1;
}

/* ── HTTP body extractor ─────────────────────────────────────────────────── */
/* Find the blank line separating headers from body ("\r\n\r\n" or "\n\n") */
static const char *br_skip_headers(const char *buf, int len)
{
    for (int i = 0; i < len - 3; i++) {
        if (buf[i]=='\r' && buf[i+1]=='\n' && buf[i+2]=='\r' && buf[i+3]=='\n')
            return buf + i + 4;
        if (buf[i]=='\n' && buf[i+1]=='\n')
            return buf + i + 2;
    }
    return (void *)0;
}

/* ── Attribute extractor ─────────────────────────────────────────────────── */
/*
 * Finds the value of attribute `name` in the tag attribute string starting at
 * html[attr_start].  Handles attr="v", attr='v', and attr=v forms.
 */
static void br_extract_attr(const char *html, int attr_start,
                             const char *name, char *out, int maxlen)
{
    int nlen = 0;
    while (name[nlen]) nlen++;
    const char *p = html + attr_start;
    out[0] = '\0';
    while (*p && *p != '>') {
        /* skip whitespace between attributes */
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
        if (!*p || *p == '>') break;
        /* compare attribute name (case-insensitive) */
        int match = 1;
        for (int k = 0; k < nlen; k++) {
            char tc = p[k];
            if (tc >= 'A' && tc <= 'Z') tc += 32;
            if (tc != name[k]) { match = 0; break; }
        }
        if (match) {
            const char *after = p + nlen;
            if (*after == '=' || *after == '>' || *after == ' '
                    || *after == '\t' || *after == '\n' || !*after) {
                p = after;
                if (*p == '=') {
                    p++;
                    char q = 0;
                    if (*p == '"' || *p == '\'') q = *p++;
                    int n = 0;
                    while (*p && n < maxlen - 1) {
                        if (q && *p == q) break;
                        if (!q && (*p == '>' || *p == ' '
                                || *p == '\t' || *p == '\n')) break;
                        out[n++] = *p++;
                    }
                    out[n] = '\0';
                }
                return;
            }
        }
        /* skip this attribute token */
        while (*p && *p != '>' && *p != '=' && *p != ' '
               && *p != '\t' && *p != '\n') p++;
        if (*p == '=') {
            p++;
            if (*p == '"' || *p == '\'') {
                char q = *p++;
                while (*p && *p != q) p++;
                if (*p) p++;
            } else {
                while (*p && *p != '>' && *p != ' ' && *p != '\t') p++;
            }
        }
    }
}

/* ── URL resolver ────────────────────────────────────────────────────────── */
/*
 * Resolves href relative to s_url.
 * Returns 1 if result is http:// navigable, 0 otherwise.
 * out[0] is set to '\0' for non-displayable hrefs (javascript:, mailto:, #).
 */
static int br_resolve_url(const char *href, char *out, int maxlen)
{
    out[0] = '\0';
    if (!href || !href[0] || href[0] == '#') return 0;
    /* absolute http:// */
    if (br_strncmp(href, "http://", 7) == 0) {
        br_strcpy(out, href, maxlen); return 1;
    }
    /* absolute https:// — navigate via TLS */
    if (br_strncmp(href, "https://", 8) == 0) {
        br_strcpy(out, href, maxlen); return 1;
    }
    /* any other scheme (javascript:, mailto:, ftp:, ...) — skip */
    for (int k = 0; href[k] && href[k] != '/'; k++)
        if (href[k] == ':') return 0;
    /* protocol-relative //host/path → prepend "http:" */
    if (href[0] == '/' && href[1] == '/') {
        if (maxlen < 6) return 0;
        out[0]='h'; out[1]='t'; out[2]='t'; out[3]='p'; out[4]=':';
        br_strcpy(out + 5, href, maxlen - 5);
        return 1;
    }
    /* root-relative /path */
    if (href[0] == '/') {
        const char *p = s_url;
        if (br_strncmp(p, "http://", 7) == 0) p += 7;
        while (*p && *p != '/') p++;
        int hlen = (int)(p - s_url);
        if (hlen >= maxlen) return 0;
        for (int k = 0; k < hlen; k++) out[k] = s_url[k];
        br_strcpy(out + hlen, href, maxlen - hlen);
        return 1;
    }
    /* path-relative — find last '/' after scheme://host in s_url */
    int blen = br_strlen(s_url);
    const char *p = s_url;
    if (br_strncmp(p, "http://", 7) == 0) p += 7;
    while (*p && *p != '/') p++;
    int after_host = (int)(p - s_url);
    int slash = after_host;
    for (int k = blen - 1; k >= after_host; k--)
        if (s_url[k] == '/') { slash = k; break; }
    int pfx = slash + 1;
    if (pfx >= maxlen) return 0;
    for (int k = 0; k < pfx; k++) out[k] = s_url[k];
    br_strcpy(out + pfx, href, maxlen - pfx);
    return 1;
}

/* ── HTML parser → s_lines[] + s_line_colors[] ──────────────────────────── */
/*
 * Parses HTML into display lines.
 * - Skips <head>, <script>, <style> blocks entirely.
 * - Skips <!-- comments --> and <!DOCTYPE> declarations.
 * - h1–h6 → heading colors; closing restores BR_FG.
 * - <a href="..."> → text in BR_ACCENT; after </a> shows "-> url" in BR_MUTED.
 * - <li> → "- " bullet prefix.
 * - Block elements (p/div/section/article/header/footer/nav/main/aside/tr/ul/ol)
 *   flush the current line on open and close.
 * - <br> → flush.
 * - <hr> → dashed separator line.
 * - &amp; &lt; &gt; &nbsp; &quot; decoded.
 * - All whitespace (including spaces) collapsed to single space; leading
 *   whitespace on each new line is suppressed.
 * - Auto-wraps at BR_LINE_MAX chars.
 */
static void br_parse_html(const char *html)
{
    s_line_count = 0;
    for (int _i = 0; _i < BR_PAGE_LINES; _i++) s_link_hrefs[_i][0] = '\0';

    uint32_t cur_color  = BR_FG;
    uint32_t save_color = BR_FG;        /* color saved on <a> entry        */
    int      in_anchor  = 0;           /* inside <a>...</a>               */
    char     cur_href[BR_PATH_MAX];    /* resolved href of current anchor */
    int      li_prefix  = 0;           /* prepend "- " on next li line    */
    char     lb[BR_LINE_MAX + 1];      /* line accumulator                */
    int      ll = 0;                   /* chars in lb                     */
    int      i  = 0;
    cur_href[0] = '\0';

/* Flush lb to s_lines[] if non-empty, then reset. */
#define FLUSH_LINE() do { \
    int _fl = ll; \
    while (_fl > 0 && lb[_fl-1] == ' ') _fl--; \
    if (_fl > 0 && s_line_count < BR_PAGE_LINES) { \
        lb[_fl] = '\0'; \
        for (int _k = 0; _k <= _fl; _k++) s_lines[s_line_count][_k] = lb[_k]; \
        s_line_colors[s_line_count] = cur_color; \
        if (in_anchor && cur_href[0]) \
            br_strcpy(s_link_hrefs[s_line_count], cur_href, BR_URL_MAX + 1); \
        s_line_count++; \
    } \
    ll = 0; \
} while (0)

    while (html[i] && s_line_count < BR_PAGE_LINES) {
        char c = html[i];

        /* ── Tag ──────────────────────────────────────────────────── */
        if (c == '<') {
            i++;

            /* HTML comments <!-- ... --> */
            if (html[i]=='!' && html[i+1]=='-' && html[i+2]=='-') {
                i += 3;
                while (html[i]) {
                    if (html[i]=='-' && html[i+1]=='-' && html[i+2]=='>')
                        { i += 3; break; }
                    i++;
                }
                continue;
            }
            /* <!DOCTYPE ...> and other <!...> declarations */
            if (html[i] == '!') {
                while (html[i] && html[i] != '>') i++;
                if (html[i] == '>') i++;
                continue;
            }

            int closing = (html[i] == '/');
            if (closing) i++;

            /* Read lowercased tag name */
            char tag[16]; int tn = 0;
            while (html[i] && html[i] != '>' && html[i] != ' '
                   && html[i] != '\t' && html[i] != '\n' && tn < 15) {
                char tc = html[i++];
                if (tc >= 'A' && tc <= 'Z') tc += 32;
                tag[tn++] = tc;
            }
            tag[tn] = '\0';
            int attr_start = i;   /* points to first char after tag name */

            /* Skip entire content blocks: head / script / style */
            if (!closing && (br_tageq(tag,"head") || br_tageq(tag,"script")
                          || br_tageq(tag,"style"))) {
                while (html[i] && html[i] != '>') i++;
                if (html[i] == '>') i++;
                while (html[i]) {
                    if (html[i]=='<' && html[i+1]=='/') {
                        int j = i+2, cn = 0; char ct[16];
                        while (html[j] && html[j]!='>' && cn<15) {
                            char tc = html[j++];
                            if (tc>='A'&&tc<='Z') tc+=32;
                            ct[cn++] = tc;
                        }
                        ct[cn] = '\0';
                        if (br_tageq(ct, tag)) {
                            while (html[i] && html[i]!='>') i++;
                            if (html[i]=='>') i++;
                            break;
                        }
                    }
                    i++;
                }
                continue;
            }

            /* For <a> opening: extract href and set anchor state */
            if (!closing && br_tageq(tag, "a")) {
                char href[BR_PATH_MAX]; href[0] = '\0';
                cur_href[0] = '\0';
                br_extract_attr(html, attr_start, "href", href, BR_PATH_MAX);
                if (href[0]) {
                    br_resolve_url(href, cur_href, BR_PATH_MAX);
                    if (cur_href[0]) {
                        save_color = cur_color;
                        cur_color  = BR_ACCENT;
                        in_anchor  = 1;
                    }
                }
            }

            /* Skip remaining tag attributes to '>' */
            while (html[i] && html[i] != '>') i++;
            if (html[i] == '>') i++;

            /* ── Opening tags ─────────────────────────────────────── */
            if (!closing) {
                /* headings h1–h6 */
                if (tag[0]=='h' && tag[1]>='1' && tag[1]<='6' && !tag[2]) {
                    FLUSH_LINE();
                    cur_color = (tag[1]=='1') ? BR_H1
                              : (tag[1]=='2') ? BR_H2 : BR_H3;
                }
                /* block-level elements → flush */
                else if (br_tageq(tag,"p")       || br_tageq(tag,"div")
                      || br_tageq(tag,"section") || br_tageq(tag,"article")
                      || br_tageq(tag,"header")  || br_tageq(tag,"footer")
                      || br_tageq(tag,"nav")     || br_tageq(tag,"main")
                      || br_tageq(tag,"aside")   || br_tageq(tag,"tr")
                      || br_tageq(tag,"ul")      || br_tageq(tag,"ol")) {
                    FLUSH_LINE();
                }
                /* line break */
                else if (br_tageq(tag,"br")) {
                    FLUSH_LINE();
                }
                /* list item */
                else if (br_tageq(tag,"li")) {
                    FLUSH_LINE();
                    li_prefix = 1;
                }
                /* horizontal rule */
                else if (br_tageq(tag,"hr") && s_line_count < BR_PAGE_LINES) {
                    FLUSH_LINE();
                    int dn = 0;
                    while (dn < BR_LINE_MAX - 1) s_lines[s_line_count][dn++] = '-';
                    s_lines[s_line_count][dn] = '\0';
                    s_line_colors[s_line_count++] = BR_DIV;
                }
                /* <a> anchor state was set above before skip-to-> */
            }
            /* ── Closing tags ─────────────────────────────────────── */
            else {
                /* headings */
                if (tag[0]=='h' && tag[1]>='1' && tag[1]<='6' && !tag[2]) {
                    FLUSH_LINE(); cur_color = BR_FG;
                }
                /* anchor: flush link text, restore color, show href */
                else if (br_tageq(tag,"a")) {
                    if (in_anchor) {
                        FLUSH_LINE();
                        cur_color = save_color;
                        in_anchor = 0;
                        if (cur_href[0] && s_line_count < BR_PAGE_LINES) {
                            uint32_t save2 = cur_color;
                            cur_color = BR_MUTED;
                            lb[0]='-'; lb[1]='>'; lb[2]=' '; ll = 3;
                            for (int k = 0; cur_href[k] && ll < BR_LINE_MAX; k++)
                                lb[ll++] = cur_href[k];
                            FLUSH_LINE();
                            /* make the -> url line itself clickable too */
                            if (s_line_count > 0 && cur_href[0])
                                br_strcpy(s_link_hrefs[s_line_count - 1], cur_href, BR_URL_MAX + 1);
                            cur_color = save2;
                            cur_href[0] = '\0';
                        }
                    }
                }
                /* block-level closing → flush */
                else if (br_tageq(tag,"p")       || br_tageq(tag,"div")
                      || br_tageq(tag,"section") || br_tageq(tag,"article")
                      || br_tageq(tag,"header")  || br_tageq(tag,"footer")
                      || br_tageq(tag,"nav")     || br_tageq(tag,"main")
                      || br_tageq(tag,"aside")   || br_tageq(tag,"li")
                      || br_tageq(tag,"ul")      || br_tageq(tag,"ol")
                      || br_tageq(tag,"tr")) {
                    FLUSH_LINE();
                }
            }
            continue;
        }

        /* ── HTML Entity ───────────────────────────────────────────── */
        if (c == '&') {
            i++;
            const char *s = html + i;
            char ec = 0; int adv = 0;
            if (s[0]=='a'&&s[1]=='m'&&s[2]=='p'&&s[3]==';')                 { ec='&'; adv=4; }
            else if (s[0]=='l'&&s[1]=='t'&&s[2]==';')                        { ec='<'; adv=3; }
            else if (s[0]=='g'&&s[1]=='t'&&s[2]==';')                        { ec='>'; adv=3; }
            else if (s[0]=='n'&&s[1]=='b'&&s[2]=='s'&&s[3]=='p'&&s[4]==';') { ec=' '; adv=5; }
            else if (s[0]=='q'&&s[1]=='u'&&s[2]=='o'&&s[3]=='t'&&s[4]==';') { ec='"'; adv=5; }
            if (adv > 0) {
                i += adv;
                /* treat &nbsp; like a regular space for collapsing */
                if (ec == ' ') {
                    if (ll > 0 && lb[ll-1] != ' ' && ll < BR_LINE_MAX) lb[ll++] = ' ';
                } else if (ec >= 0x21 && ec <= 0x7E && ll < BR_LINE_MAX) {
                    lb[ll++] = ec;
                }
            } else {
                if (ll < BR_LINE_MAX) lb[ll++] = '&';
            }
            continue;
        }

        /* ── Whitespace: collapse ALL whitespace (incl. spaces) ────── */
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            if (ll > 0 && lb[ll-1] != ' ' && ll < BR_LINE_MAX) lb[ll++] = ' ';
            i++; continue;
        }

        /* ── Printable non-space character ─────────────────────────── */
        if (c > 0x20 && c <= 0x7E) {
            /* prepend list bullet on first char of new li line */
            if (ll == 0 && li_prefix) {
                if (2 < BR_LINE_MAX) { lb[ll++] = '-'; lb[ll++] = ' '; }
                li_prefix = 0;
            }
            if (ll < BR_LINE_MAX) lb[ll++] = c;
            if (ll >= BR_LINE_MAX) { FLUSH_LINE(); }
        }
        i++;
    }
    FLUSH_LINE();
#undef FLUSH_LINE
}

/* ── Fetch ───────────────────────────────────────────────────────────────── */
static void br_fetch(void)
{
    s_has_content = 0;
    s_line_count  = 0;
    s_scroll      = 0;

    if (net_ip == 0u) {
        br_set_status("No network.", 0);
        return;
    }

    /* Follow up to 3 redirects */
    for (int redir = 0; redir < 4; redir++) {

    /* Parse URL */
    char     host[BR_HOST_MAX];
    char     path[BR_PATH_MAX];
    uint16_t port;
    if (!br_parse_url(s_url, host, BR_HOST_MAX, &port, path, BR_PATH_MAX)) {
        br_set_status("Bad URL. Use: http://hostname/path", 0);
        return;
    }

    br_set_status("Resolving...", 1);
    win_draw(s_win);

    /* DNS */
    uint32_t ip = 0;
    if (!dns_resolve(host, &ip)) {
        br_set_status("DNS failed.", 0);
        win_draw(s_win);
        return;
    }

    br_set_status("Connecting...", 1);
    win_draw(s_win);

    int is_https = (port == 443);
    int rx_len   = 0;

    if (is_https) {
        tls_conn_t *tc = tls_connect(host, port);
        if (!tc) {
            char errmsg[] = "TLS fail sNN.NN";
            errmsg[9]  = (char)('0' + (tls_error_step % 10));
            errmsg[11] = (char)('0' + (tls_error_substep / 10 % 10));
            errmsg[12] = (char)('0' + (tls_error_substep % 10));
            br_set_status(errmsg, 0);
            win_draw(s_win);
            return;
        }
        char req[256]; char *r = req;
        const char *m = "GET "; while (*m) *r++ = *m++;
        for (int i = 0; path[i]; i++) *r++ = path[i];
        const char *p2 = " HTTP/1.0\r\nHost: "; while (*p2) *r++ = *p2++;
        for (int i = 0; host[i]; i++) *r++ = host[i];
        const char *t2 = "\r\nConnection: close\r\n\r\n"; while (*t2) *r++ = *t2++;
        *r = '\0';
        br_set_status("TLS: writing...", 1); win_draw(s_win);
        if (tls_write(tc, req, (int)(r - req)) < 0) {
            tls_close(tc);
            br_set_status("TLS send failed.", 0); win_draw(s_win); return;
        }
        br_set_status("TLS: reading...", 1); win_draw(s_win);
        int n;
        while (rx_len < BR_RX_MAX - 1 &&
               (n = tls_read(tc, s_rx + rx_len, BR_RX_MAX - 1 - rx_len, 8000)) > 0)
            rx_len += n;
        tls_close(tc);
    } else {
        tcp_conn_t conn = tcp_connect(ip, port);
        if (conn < 0) {
            br_set_status("TCP connect failed.", 0); win_draw(s_win); return;
        }
        char req[256]; char *r = req;
        const char *m = "GET "; while (*m) *r++ = *m++;
        for (int i = 0; path[i]; i++) *r++ = path[i];
        const char *p2 = " HTTP/1.0\r\nHost: "; while (*p2) *r++ = *p2++;
        for (int i = 0; host[i]; i++) *r++ = host[i];
        const char *t2 = "\r\nConnection: close\r\n\r\n"; while (*t2) *r++ = *t2++;
        *r = '\0';
        br_set_status("Sending...", 1); win_draw(s_win);
        if (tcp_send(conn, req, (uint16_t)(r - req)) < 0) {
            tcp_close(conn);
            br_set_status("Send failed.", 0); win_draw(s_win); return;
        }
        br_set_status("Receiving...", 1); win_draw(s_win);
        rx_len = tcp_recv(conn, s_rx, BR_RX_MAX, 8000);
        tcp_close(conn);
    }

    s_rx[rx_len < 0 ? 0 : rx_len] = '\0';
    if (rx_len <= 0) {
        br_set_status("No response.", 0); win_draw(s_win); return;
    }

    /* ── Redirect? ────────────────────────────────────────────────────────── */
    int code = br_http_status(s_rx);
    if ((code == 301 || code == 302 || code == 303 || code == 307 || code == 308)
            && redir < 3) {
        char loc[BR_URL_MAX + 1];
        br_extract_location(s_rx, loc, BR_URL_MAX + 1);
        if (loc[0]) {
            char resolved[BR_URL_MAX + 1];
            if (br_resolve_url(loc, resolved, BR_URL_MAX + 1) && resolved[0]) {
                br_strcpy(s_url, resolved, BR_URL_MAX + 1);
            } else {
                br_strcpy(s_url, loc, BR_URL_MAX + 1);
            }
            s_url_len = br_strlen(s_url);
            br_set_status("Redirecting...", 1);
            win_draw(s_win);
            continue;  /* follow redirect */
        }
    }

    /* ── Parse and display ───────────────────────────────────────────────── */
    br_set_status("Parsing HTML...", 1);
    win_draw(s_win);
    const char *body = br_skip_headers(s_rx, rx_len);
    if (!body) body = s_rx;
    br_parse_html(body);
    s_has_content = 1;
    br_set_status("OK", 1);
    win_draw(s_win);
    return;

    } /* end redirect loop */

    br_set_status("Too many redirects.", 0);
    win_draw(s_win);
}

/* ── Navigation helpers (after br_fetch so they can call it) ─────────────── */
static void br_go_back(void)
{
    br_tab_t *t = &s_tabs[s_cur_tab];
    if (t->hist_top == 0) return;
    br_strcpy(s_url, t->hist[--t->hist_top], BR_URL_MAX + 1);
    s_url_len = br_strlen(s_url);
    br_fetch();
}

static void br_new_tab(void)
{
    if (s_tab_count >= BR_TAB_MAX) return;
    s_cur_tab = s_tab_count++;
    s_url[0] = '\0'; s_url_len = 0;
    s_status[0] = '\0'; s_status_ok = 0;
    s_line_count = 0; s_has_content = 0;
    s_tabs[s_cur_tab].hist_top = 0;
    win_draw(s_win);
}

static void br_close_tab(int idx)
{
    if (s_tab_count <= 1) {
        s_url[0] = '\0'; s_url_len = 0;
        s_status[0] = '\0'; s_status_ok = 0;
        s_line_count = 0; s_has_content = 0;
        s_tabs[0].hist_top = 0;
        win_draw(s_win); return;
    }
    for (int i = idx; i < s_tab_count - 1; i++)
        br_memcpy(&s_tabs[i], &s_tabs[i + 1], (int)sizeof(br_tab_t));
    s_tab_count--;
    if (s_cur_tab >= s_tab_count) s_cur_tab = s_tab_count - 1;
    win_draw(s_win);
}

/* ── on_close ────────────────────────────────────────────────────────────── */
static int br_on_close(window_t *w, void *ud)
{
    (void)w; (void)ud;
    s_win = (void *)0;
    return 1;
}

static void br_scroll_cb(window_t *w, int8_t delta, void *ud)
{
    (void)w; (void)ud;
    /* delta < 0 = wheel up = scroll page up (decrease s_scroll) */
    s_scroll -= (int)delta * 3;
    if (s_scroll < 0) s_scroll = 0;
    win_draw(s_win);
}

/* ── Click handler ──────────────────────────────────────────────────────── */
static void br_on_click(window_t *w, uint32_t mx, uint32_t my, void *ud)
{
    (void)ud;

    /* ── Tab bar ──────────────────────────────────────────────────────────── */
    if (s_tabbar_y0 && my >= s_tabbar_y0 && my < s_tabbar_y1) {
        /* [+] new tab */
        if (mx >= s_tabplus_x && mx < s_tabplus_x + 20u) {
            br_new_tab(); return;
        }
        /* tab switch or close */
        if (s_tab_w > 0u) {
            for (int ti = 0; ti < s_tab_count; ti++) {
                if (mx >= s_tab_x[ti] && mx < s_tab_x[ti] + s_tab_w) {
                    /* [x] close zone: right-most FONT_W+8 px of tab */
                    if (mx >= s_tab_x[ti] + s_tab_w - (uint32_t)FONT_W - 8u)
                        br_close_tab(ti);
                    else {
                        s_cur_tab = ti;
                        win_draw(w);
                    }
                    return;
                }
            }
        }
        return;
    }

    /* ── Back button ─────────────────────────────────────────────────────── */
    if (s_back_x0 && mx >= s_back_x0 && mx < s_back_x1
                  && my >= s_back_y0 && my < s_back_y1) {
        br_go_back(); return;
    }

    /* ── Content link clicks ─────────────────────────────────────────────── */
    if (!s_has_content || s_content_y0 == 0) return;
    if (my < s_content_y0) return;
    int line = (int)((my - s_content_y0) / (uint32_t)(FONT_H + 2)) + s_scroll;
    if (line < 0 || line >= s_line_count) return;
    if (!s_link_hrefs[line][0]) return;
    const char *href = s_link_hrefs[line];
    br_hist_push();
    br_strcpy(s_url, href, BR_URL_MAX + 1);
    s_url_len = br_strlen(s_url);
    win_draw(w);
    br_fetch();
}

/* ── Paint ───────────────────────────────────────────────────────────────── */
static void br_paint(window_t *w, void *ud)
{
    (void)ud;

    uint32_t cx, cy, cw, ch;
    win_content_rect(w, &cx, &cy, &cw, &ch);
    if (cw < 2u || ch < 2u) return;

    fb_fill_rect(cx, cy, cw, ch, BR_BG);

    uint32_t pad = 10u;
    uint32_t x   = cx + pad;
    uint32_t y   = cy + pad;
    uint32_t iw  = (cw > 2u * pad) ? cw - 2u * pad : 0u;

    /* ── Tab bar ──────────────────────────────────────────────────────────── */
    uint32_t tab_h = 18u;
    s_tabbar_y0 = y; s_tabbar_y1 = y + tab_h;
    if (iw > 0u) {
        uint32_t plus_w = 20u;
        uint32_t tabs_w = (iw > plus_w + 4u) ? iw - plus_w - 4u : iw;
        s_tab_w = (s_tab_count > 0) ? tabs_w / (uint32_t)s_tab_count : tabs_w;
        for (int ti = 0; ti < s_tab_count; ti++) {
            s_tab_x[ti] = x + (uint32_t)ti * s_tab_w;
            uint32_t tx  = s_tab_x[ti];
            uint32_t tbg = (ti == s_cur_tab) ? BR_URL_FOCUS : RGB(0x12, 0x12, 0x20);
            uint32_t tfg = (ti == s_cur_tab) ? BR_FG        : BR_MUTED;
            fb_fill_rect(tx, y, s_tab_w - 1u, tab_h, tbg);
            /* tab label: strip scheme, show hostname */
            const char *lbl = s_tabs[ti].url;
            if (br_strncmp(lbl, "https://", 8) == 0) lbl += 8;
            else if (br_strncmp(lbl, "http://",  7) == 0) lbl += 7;
            else if (br_strncmp(lbl, "file:///", 8) == 0) lbl += 8;
            if (!lbl[0]) lbl = "New Tab";
            char tlbl[18]; int tli = 0;
            while (lbl[tli] && lbl[tli] != '/' && tli < 15)
                { tlbl[tli] = lbl[tli]; tli++; }
            tlbl[tli] = '\0';
            font_puts_at(tx + 4u, y + (tab_h - (uint32_t)FONT_H) / 2u, tlbl, tfg);
            /* [x] close */
            font_puts_at(tx + s_tab_w - (uint32_t)FONT_W - 5u,
                         y + (tab_h - (uint32_t)FONT_H) / 2u, "x", BR_MUTED);
        }
        /* [+] new tab */
        s_tabplus_x = x + (uint32_t)s_tab_count * s_tab_w;
        fb_fill_rect(s_tabplus_x, y, plus_w, tab_h, RGB(0x12, 0x12, 0x20));
        font_puts_at(s_tabplus_x + 6u, y + (tab_h - (uint32_t)FONT_H) / 2u, "+", BR_MUTED);
        fb_hline(x, y + tab_h, iw, BR_DIV);
    }
    y += tab_h + 4u;

    /* ── Address bar (back button + URL field) ────────────────────────────── */
    uint32_t bar_h   = 22u;
    int      focused = win_is_focused(w);
    uint32_t bar_bg  = focused ? BR_URL_FOCUS : BR_URL_BG;
    uint32_t bar_bdr = focused ? BR_ACCENT    : BR_DIV;
    uint32_t back_w  = 24u;

    s_back_x0 = x; s_back_x1 = x + back_w - 2u;
    s_back_y0 = y; s_back_y1 = y + bar_h;

    if (iw > 0u) {
        /* back button */
        int can_back = (s_tabs[s_cur_tab].hist_top > 0);
        fb_fill_rect(x, y, back_w - 2u, bar_h, bar_bg);
        fb_draw_rect(x, y, back_w - 2u, bar_h, bar_bdr);
        font_puts_at(x + 7u, y + (bar_h - (uint32_t)FONT_H) / 2u,
                     "<", can_back ? BR_ACCENT : BR_MUTED);
        /* url field */
        uint32_t ux = x + back_w;
        uint32_t uw = iw - back_w;
        fb_fill_rect(ux, y, uw, bar_h, bar_bg);
        fb_draw_rect(ux, y, uw, bar_h, bar_bdr);
        uint32_t ty = y + (bar_h - (uint32_t)FONT_H) / 2u;
        font_puts_at(ux + 6u, ty, s_url, BR_FG);
        if (focused) {
            uint32_t cur_x = ux + 6u + (uint32_t)s_url_len * (uint32_t)FONT_W;
            fb_vline(cur_x, ty, (uint32_t)FONT_H, BR_ACCENT);
        }
    }
    y += bar_h + 6u;

    /* ── Status line ──────────────────────────────────────────────────────── */
    if (s_status[0]) {
        uint32_t sc = s_status_ok ? BR_GREEN : BR_WARN;
        if (iw > 0u) fb_hline(x, y, iw, BR_DIV);
        y += 4u;
        font_puts_at(x, y, s_status, sc);
        y += (uint32_t)FONT_H + 4u;
    }

    if (iw > 0u) fb_hline(x, y, iw, BR_DIV);
    y += 8u;

    /* ── Content area ─────────────────────────────────────────────────────── */
    s_content_y0 = y;
    if (s_has_content) {
        /* clamp scroll */
        uint32_t vis_h    = cy + ch > y ? cy + ch - y : 0u;
        int      vis_lines = (int)(vis_h / (uint32_t)(FONT_H + 2));
        if (vis_lines < 1) vis_lines = 1;
        int max_scroll = s_line_count - vis_lines;
        if (max_scroll < 0) max_scroll = 0;
        if (s_scroll > max_scroll) s_scroll = max_scroll;
        if (s_scroll < 0) s_scroll = 0;

        /* scroll indicator on right edge */
        if (s_scroll > 0) {
            font_puts_at(cx + cw - (uint32_t)FONT_W - 4u, y, "^", BR_MUTED);
        }
        if (s_scroll < max_scroll) {
            uint32_t ind_y = cy + ch - (uint32_t)FONT_H - 2u;
            if (ind_y > y) font_puts_at(cx + cw - (uint32_t)FONT_W - 4u, ind_y, "v", BR_MUTED);
        }

        for (int i = s_scroll; i < s_line_count; i++) {
            if (y + (uint32_t)FONT_H > cy + ch) break;
            font_puts_at(x, y, s_lines[i], s_line_colors[i]);
            if (s_link_hrefs[i][0]) {
                uint32_t uw = (uint32_t)br_strlen(s_lines[i]) * (uint32_t)FONT_W;
                fb_hline(x, y + (uint32_t)FONT_H - 1u, uw, s_line_colors[i]);
            }
            y += (uint32_t)FONT_H + 2u;
        }
    } else {
        /* Home / welcome screen */
        font_puts_at(x, y, "MelonOS Browser", BR_ACCENT);
        y += (uint32_t)FONT_H + 8u;
        font_puts_at(x, y, "Type a URL and press Enter.", BR_FG);
        y += (uint32_t)FONT_H + 4u;
        font_puts_at(x, y, "Example:  http://example.com/", BR_MUTED);
        y += (uint32_t)FONT_H + 16u;

        if (net_ip != 0u) {
            char ip[16]; net_ip_str(net_ip, ip);
            font_puts_at(x, y, "Network: ", BR_MUTED);
            font_puts_at(x + 9u * (uint32_t)FONT_W, y, ip, BR_GREEN);
            y += (uint32_t)FONT_H + 2u;
            font_puts_at(x, y,
                net_dns_boot_ip ? "DNS:     OK" : "DNS:     --",
                net_dns_boot_ip ? BR_GREEN : BR_MUTED);
        } else {
            font_puts_at(x, y, "Network: not connected", BR_MUTED);
        }
    }
}

/* ── Public API ──────────────────────────────────────────────────────────── */
void browser_open_vfs(int node_idx)
{
    const vfs_node_t *n = vfs_node(node_idx);
    if (!n || n->type != VFS_FILE) return;

    /* Open/focus the browser window */
    browser_open();
    if (!s_win) return;

    /* Set URL bar to file:///name */
    s_url[0]='f'; s_url[1]='i'; s_url[2]='l'; s_url[3]='e';
    s_url[4]=':'; s_url[5]='/'; s_url[6]='/'; s_url[7]='/';
    int ni = 8;
    for (int k = 0; n->name[k] && ni < BR_URL_MAX; k++)
        s_url[ni++] = n->name[k];
    s_url[ni] = '\0';
    s_url_len = ni;

    /* Read file data */
    const uint8_t *src = n->is_ro_ref ? n->ro_data : n->data;
    uint32_t sz = n->size;
    if (!src || sz == 0) {
        br_set_status("Empty file.", 0);
        win_draw(s_win);
        return;
    }

    /* Copy into rx buffer and null-terminate */
    int cplen = (sz < (uint32_t)(BR_RX_MAX - 1)) ? (int)sz : (BR_RX_MAX - 1);
    for (int i = 0; i < cplen; i++) s_rx[i] = (char)src[i];
    s_rx[cplen] = '\0';

    s_has_content = 0;
    s_line_count  = 0;
    br_set_status("Parsing HTML...", 1);
    win_draw(s_win);
    br_parse_html(s_rx);
    s_has_content = 1;
    br_set_status("OK", 1);
    win_draw(s_win);
}

void browser_open(void)
{
    if (s_win && s_win->active && s_win->paint == br_paint) {
        win_focus(s_win);
        win_draw(s_win);
        return;
    }
    br_strcpy(s_url, "http://example.com/", BR_URL_MAX);
    s_url_len    = br_strlen(s_url);
    s_status[0]  = '\0';
    s_has_content = 0;
    s_line_count  = 0;
    s_cur_tab     = 0;
    s_tab_count   = 1;
    s_tabs[0].hist_top = 0;

    s_win = win_create(BR_X, BR_Y, BR_W, BR_H, "Browser", br_paint, (void *)0);
    if (!s_win) return;
    s_win->on_close  = br_on_close;
    s_win->on_click  = br_on_click;
    s_win->on_scroll = br_scroll_cb;
    win_focus(s_win);
}

int browser_key(char c)
{
    if (!s_win || !s_win->active || !win_is_focused(s_win))
        return 0;

    if (c == KEY_UP) {
        if (s_scroll > 0) { s_scroll--; win_draw(s_win); }
        return 1;
    }
    if (c == KEY_DOWN) {
        s_scroll++;  /* clamped in br_paint */
        win_draw(s_win);
        return 1;
    }
    if (c == KEY_PGUP) {
        s_scroll -= 10; if (s_scroll < 0) s_scroll = 0;
        win_draw(s_win);
        return 1;
    }
    if (c == KEY_PGDN) {
        s_scroll += 10;  /* clamped in br_paint */
        win_draw(s_win);
        return 1;
    }
    if (c == KEY_ENTER) {
        br_hist_push();
        br_fetch();
        return 1;
    }
    if (c == KEY_ESCAPE) {
        br_strcpy(s_url, "http://example.com/", BR_URL_MAX);
        s_url_len    = br_strlen(s_url);
        s_status[0]  = '\0';
        s_has_content = 0;
        s_line_count  = 0;
        win_draw(s_win);
        return 1;
    }
    if (c == KEY_BACKSPACE) {
        if (s_url_len > 0) { s_url[--s_url_len] = '\0'; win_draw(s_win); }
        return 1;
    }
    if (c >= 0x20 && c <= 0x7E && s_url_len < BR_URL_MAX) {
        s_url[s_url_len++] = c;
        s_url[s_url_len]   = '\0';
        win_draw(s_win);
        return 1;
    }
    return 1;
}
