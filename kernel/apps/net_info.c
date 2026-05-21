#include "net_info.h"
#include "window.h"
#include "fb.h"
#include "font.h"
#include "../net/net.h"
#include "../net/dns.h"
#include "../drivers/timer.h"

#define NI_W  280
#define NI_H  148
#define NI_X   80
#define NI_Y   60

#define NI_BG      RGB(0x10, 0x14, 0x22)
#define NI_ROW_FG  RGB(0xCC, 0xCC, 0xFF)
#define NI_LBL_FG  RGB(0x66, 0x88, 0xBB)
#define NI_OK_FG   RGB(0x44, 0xFF, 0x88)
#define NI_ERR_FG  RGB(0xFF, 0x55, 0x44)
#define NI_PAD     10u
#define NI_ROW_H   18u

static window_t *s_ni_win  = (void *)0;
static int       s_ping_ms = -2;  /* -2=not measured, -1=failed, >=0=ms */

/* Write decimal uint32 into buf, return pointer past last char. */
static char *ni_u32(char *p, uint32_t v)
{
    if (v >= 1000000000u) { *p++ = (char)('0' + v / 1000000000u % 10); }
    if (v >= 100000000u)  { *p++ = (char)('0' + v / 100000000u  % 10); }
    if (v >= 10000000u)   { *p++ = (char)('0' + v / 10000000u   % 10); }
    if (v >= 1000000u)    { *p++ = (char)('0' + v / 1000000u    % 10); }
    if (v >= 100000u)     { *p++ = (char)('0' + v / 100000u     % 10); }
    if (v >= 10000u)      { *p++ = (char)('0' + v / 10000u      % 10); }
    if (v >= 1000u)       { *p++ = (char)('0' + v / 1000u       % 10); }
    if (v >= 100u)        { *p++ = (char)('0' + v / 100u        % 10); }
    if (v >= 10u)         { *p++ = (char)('0' + v / 10u         % 10); }
    *p++ = (char)('0' + v % 10u);
    return p;
}

/* Format IPv4 (host byte order) into buf (needs ≥16 bytes). */
static void ni_ip_str(uint32_t ip, char *buf)
{
    net_ip_str(ip, buf);
}

/* Format MAC into buf (needs ≥18 bytes). */
static void ni_mac_str(char *buf)
{
    static const char hex[] = "0123456789ABCDEF";
    for (int i = 0; i < 6; i++) {
        buf[i*3]   = hex[net_mac[i] >> 4];
        buf[i*3+1] = hex[net_mac[i] & 0xF];
        buf[i*3+2] = (i < 5) ? ':' : '\0';
    }
    buf[17] = '\0';
}

/* Measure DNS latency in ms by resolving "example.com". */
static int ni_measure_ping_ms(void)
{
    if (net_ip == 0u) return -1;
    uint64_t hz  = (uint64_t)timer_hz();
    if (hz == 0) return -1;
    uint64_t t0  = timer_ticks();
    uint32_t dummy = 0;
    int ok = dns_resolve("example.com", &dummy);
    uint64_t t1  = timer_ticks();
    if (!ok) return -1;
    uint64_t ms  = (t1 - t0) * 1000ULL / hz;
    return (int)ms;
}

/* Draw one labelled row: "Label    value" */
static void ni_row(uint32_t cx, uint32_t y, const char *label, const char *value,
                   uint32_t val_fg)
{
    font_puts_at(cx + NI_PAD, y, label, NI_LBL_FG);
    font_puts_at(cx + NI_PAD + 80u, y, value, val_fg);
}

static void ni_paint(window_t *win, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    fb_fill_rect(cx, cy, cw, ch, NI_BG);

    uint32_t y = cy + 6u;

    if (net_ip == 0u) {
        font_puts_at(cx + NI_PAD, y, "No network connection.", NI_ERR_FG);
        return;
    }

    /* IP */
    char ip_buf[16];
    ni_ip_str(net_ip, ip_buf);
    ni_row(cx, y, "IP:", ip_buf, NI_OK_FG); y += NI_ROW_H;

    /* Gateway */
    char gw_buf[16];
    ni_ip_str(net_gateway, gw_buf);
    ni_row(cx, y, "Gateway:", gw_buf, NI_ROW_FG); y += NI_ROW_H;

    /* DNS */
    char dns_buf[16];
    ni_ip_str(net_dns, dns_buf);
    ni_row(cx, y, "DNS:", dns_buf, NI_ROW_FG); y += NI_ROW_H;

    /* Subnet */
    char sub_buf[16];
    ni_ip_str(net_subnet, sub_buf);
    ni_row(cx, y, "Subnet:", sub_buf, NI_ROW_FG); y += NI_ROW_H;

    /* MAC */
    char mac_buf[18];
    ni_mac_str(mac_buf);
    ni_row(cx, y, "MAC:", mac_buf, NI_ROW_FG); y += NI_ROW_H;

    /* Divider */
    fb_hline(cx + NI_PAD, y + 2u, cw - NI_PAD * 2u, RGB(0x33, 0x33, 0x55));
    y += 8u;

    /* DNS latency as ping proxy */
    font_puts_at(cx + NI_PAD, y, "DNS ping:", NI_LBL_FG);
    if (s_ping_ms == -2) {
        font_puts_at(cx + NI_PAD + 80u, y, "measuring...", NI_LBL_FG);
    } else if (s_ping_ms < 0) {
        font_puts_at(cx + NI_PAD + 80u, y, "failed", NI_ERR_FG);
    } else {
        char ms_buf[16];
        char *p = ms_buf;
        p = ni_u32(p, (uint32_t)s_ping_ms);
        p[0] = ' '; p[1] = 'm'; p[2] = 's'; p[3] = '\0';
        uint32_t fg = (s_ping_ms < 50) ? NI_OK_FG : (s_ping_ms < 200) ? RGB(0xFF, 0xDD, 0x44) : NI_ERR_FG;
        font_puts_at(cx + NI_PAD + 80u, y, ms_buf, fg);
    }
}

static int ni_on_close(window_t *w, void *ud)
{
    (void)w; (void)ud;
    s_ni_win = (void *)0;
    return 1;
}

void net_info_open(void)
{
    if (s_ni_win && s_ni_win->active) {
        win_focus(s_ni_win);
        win_draw(s_ni_win);
        return;
    }
    s_ping_ms = -2;  /* reset so paint shows "measuring..." */
    s_ni_win = win_create(NI_X, NI_Y, NI_W, NI_H, "Network", ni_paint, (void *)0);
    if (!s_ni_win) return;
    s_ni_win->on_close = ni_on_close;
    win_focus(s_ni_win);
    win_draw(s_ni_win);          /* show window with "measuring..." */
    s_ping_ms = ni_measure_ping_ms();  /* blocking, but outside paint */
    win_draw(s_ni_win);          /* redraw with actual ping value */
}
