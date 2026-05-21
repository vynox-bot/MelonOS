#include "diagnostics.h"

#include "fb.h"
#include "font.h"
#include "keyboard.h"
#include "timer.h"
#include "window.h"
#include "rtl8139.h"
#include "net.h"
#include "arp.h"
#include "dns.h"

#define DIAG_W           460
#define DIAG_H           430
#define DIAG_X           120
#define DIAG_Y            50
#define DIAG_PAD          10
#define DIAG_ROW_H        18
#define DIAG_REFRESH_TICKS 5u

#define DIAG_BG         RGB(0x12, 0x12, 0x1E)
#define DIAG_PANEL_BG   RGB(0x1A, 0x1A, 0x2A)
#define DIAG_BORDER     RGB(0x44, 0x44, 0x66)
#define DIAG_FG         RGB(0xE0, 0xE0, 0xFF)
#define DIAG_FG_DIM     RGB(0x88, 0x88, 0xAA)
#define DIAG_FG_ACCENT  RGB(0x60, 0xC8, 0xFF)
#define DIAG_FG_ON      RGB(0xA0, 0xFF, 0xA0)
#define DIAG_FG_OFF     RGB(0xAA, 0x88, 0x88)

static window_t *s_win = NULL;
static uint32_t  s_refresh_accum = 0;
static uint8_t   s_gateway_mac[6];
static int       s_gateway_mac_valid = 0;

static void dg_copy(char *dst, const char *src, int maxlen)
{
    int i = 0;
    while (i < maxlen - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void dg_append(char *dst, int *len, int maxlen, const char *src)
{
    while (*src && *len < maxlen - 1)
        dst[(*len)++] = *src++;
    dst[*len] = '\0';
}

static void dg_append_u64(char *dst, int *len, int maxlen, uint64_t value)
{
    char tmp[21];
    int pos = 0;

    if (value == 0) {
        if (*len < maxlen - 1) {
            dst[(*len)++] = '0';
            dst[*len] = '\0';
        }
        return;
    }

    while (value && pos < (int)sizeof(tmp)) {
        tmp[pos++] = (char)('0' + (int)(value % 10u));
        value /= 10u;
    }
    while (pos > 0 && *len < maxlen - 1)
        dst[(*len)++] = tmp[--pos];
    dst[*len] = '\0';
}

static void draw_section(uint32_t x, uint32_t y, uint32_t w, const char *title)
{
    font_puts_at(x, y, title, DIAG_FG_ACCENT);
    fb_hline(x, y + (uint32_t)FONT_H + 2u, w, DIAG_BORDER);
}

static void draw_row(uint32_t x, uint32_t y, const char *label,
                     const char *value, uint32_t fg)
{
    font_puts_at(x, y, label, DIAG_FG_DIM);
    font_puts_at(x + 120u, y, value, fg);
}

static void draw_key_status(uint32_t x, uint32_t y, const char *name, uint16_t key)
{
    int down = keyboard_is_down(key);
    font_puts_at(x, y, name, DIAG_FG_DIM);
    font_puts_at(x + 72u, y, down ? "DOWN" : "UP", down ? DIAG_FG_ON : DIAG_FG_OFF);
}

static void build_down_line(char *out, int maxlen)
{
    struct key_name { const char *name; uint16_t key; } keys[] = {
        { "Up", KBD_RAW_UP },
        { "Down", KBD_RAW_DOWN },
        { "Left", KBD_RAW_LEFT },
        { "Right", KBD_RAW_RIGHT },
        { "W", KBD_RAW_W },
        { "A", KBD_RAW_A },
        { "S", KBD_RAW_S },
        { "D", KBD_RAW_D },
        { "Space", KBD_RAW_SPACE },
        { "Enter", KBD_RAW_ENTER },
        { "Esc", KBD_RAW_ESC },
        { "LShift", KBD_RAW_LEFTSHIFT },
        { "RShift", KBD_RAW_RIGHTSHIFT },
        { "LCtrl", KBD_RAW_LEFTCTRL },
        { "RCtrl", KBD_RAW_RIGHTCTRL },
        { "LAlt", KBD_RAW_LEFTALT },
        { "RAlt", KBD_RAW_RIGHTALT },
    };

    int len = 0;
    int found = 0;
    out[0] = '\0';
    for (uint32_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (!keyboard_is_down(keys[i].key))
            continue;
        if (found)
            dg_append(out, &len, maxlen, ", ");
        dg_append(out, &len, maxlen, keys[i].name);
        found = 1;
    }
    if (!found)
        dg_copy(out, "No tracked keys are currently held.", maxlen);
}

static void diagnostics_refresh_net_cache(void)
{
    s_gateway_mac_valid = 0;
    if (!rtl8139_available() || !net_ip || !net_gateway)
        return;

    if (arp_lookup(net_gateway, s_gateway_mac)) {
        s_gateway_mac_valid = 1;
        return;
    }

    if (arp_resolve(net_gateway, s_gateway_mac))
        s_gateway_mac_valid = 1;
}

static void diagnostics_paint(window_t *win, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    fb_fill_rect(cx, cy, cw, ch, DIAG_BG);
    fb_fill_rect(cx + 6u, cy + 6u, cw - 12u, ch - 12u, DIAG_PANEL_BG);
    fb_draw_rect(cx + 6u, cy + 6u, cw - 12u, ch - 12u, DIAG_BORDER);

    uint32_t x = cx + (uint32_t)DIAG_PAD;
    uint32_t y = cy + (uint32_t)DIAG_PAD;
    uint32_t w = cw - 2u * (uint32_t)DIAG_PAD;
    char buf[96];
    int len;

    draw_section(x, y, w, "Timer");
    y += 20u;

    len = 0; buf[0] = '\0';
    dg_append_u64(buf, &len, (int)sizeof(buf), timer_ticks());
    draw_row(x, y, "Ticks:", buf, DIAG_FG); y += (uint32_t)DIAG_ROW_H;

    len = 0; buf[0] = '\0';
    dg_append_u64(buf, &len, (int)sizeof(buf), timer_millis());
    dg_append(buf, &len, (int)sizeof(buf), " ms");
    draw_row(x, y, "Millis:", buf, DIAG_FG); y += (uint32_t)DIAG_ROW_H;

    len = 0; buf[0] = '\0';
    dg_append_u64(buf, &len, (int)sizeof(buf), timer_hz());
    dg_append(buf, &len, (int)sizeof(buf), " Hz");
    draw_row(x, y, "Frequency:", buf, DIAG_FG); y += 26u;

    draw_section(x, y, w, "Raw Keyboard State");
    y += 20u;

    draw_key_status(x, y, "Up Arrow", KBD_RAW_UP);
    draw_key_status(x + 140u, y, "Down Arrow", KBD_RAW_DOWN);
    draw_key_status(x + 290u, y, "Space", KBD_RAW_SPACE);
    y += (uint32_t)DIAG_ROW_H;

    draw_key_status(x, y, "Left Arrow", KBD_RAW_LEFT);
    draw_key_status(x + 140u, y, "Right Arrow", KBD_RAW_RIGHT);
    draw_key_status(x + 290u, y, "Enter", KBD_RAW_ENTER);
    y += (uint32_t)DIAG_ROW_H;

    draw_key_status(x, y, "W", KBD_RAW_W);
    draw_key_status(x + 70u, y, "A", KBD_RAW_A);
    draw_key_status(x + 140u, y, "S", KBD_RAW_S);
    draw_key_status(x + 210u, y, "D", KBD_RAW_D);
    draw_key_status(x + 290u, y, "Esc", KBD_RAW_ESC);
    y += (uint32_t)DIAG_ROW_H;

    draw_key_status(x, y, "LShift", KBD_RAW_LEFTSHIFT);
    draw_key_status(x + 140u, y, "RShift", KBD_RAW_RIGHTSHIFT);
    draw_key_status(x + 290u, y, "LAlt", KBD_RAW_LEFTALT);
    y += (uint32_t)DIAG_ROW_H;

    draw_key_status(x, y, "LCtrl", KBD_RAW_LEFTCTRL);
    draw_key_status(x + 140u, y, "RCtrl", KBD_RAW_RIGHTCTRL);
    draw_key_status(x + 290u, y, "RAlt", KBD_RAW_RIGHTALT);
    y += 26u;

    draw_section(x, y, w, "Tracked Keys Held");
    y += 20u;
    build_down_line(buf, (int)sizeof(buf));
    font_puts_at(x, y, buf, DIAG_FG);
    y += 26u;

    /* ── Network ─────────────────────────────────────────────────────────── */
    draw_section(x, y, w, "Network");
    y += 20u;

    if (rtl8139_available()) {
        uint8_t mac[6];
        rtl8139_get_mac(mac);
        /* Format MAC as XX:XX:XX:XX:XX:XX */
        static const char hex[] = "0123456789ABCDEF";
        char mac_str[18];
        for (int mi = 0; mi < 6; mi++) {
            mac_str[mi * 3 + 0] = hex[(mac[mi] >> 4) & 0xF];
            mac_str[mi * 3 + 1] = hex[ mac[mi]       & 0xF];
            mac_str[mi * 3 + 2] = (mi < 5) ? ':' : '\0';
        }
        mac_str[17] = '\0';
        draw_row(x, y, "NIC:", "RTL8139", DIAG_FG_ON);  y += (uint32_t)DIAG_ROW_H;
        draw_row(x, y, "MAC:", mac_str,   DIAG_FG);      y += (uint32_t)DIAG_ROW_H;
        char ip_str[16];
        if (net_ip) {
            net_ip_str(net_ip,      ip_str); draw_row(x, y, "IP:",      ip_str, DIAG_FG_ON);  y += (uint32_t)DIAG_ROW_H;
            net_ip_str(net_gateway, ip_str); draw_row(x, y, "Gateway:", ip_str, DIAG_FG);     y += (uint32_t)DIAG_ROW_H;
            net_ip_str(net_dns,     ip_str); draw_row(x, y, "DNS:",     ip_str, DIAG_FG_DIM); y += (uint32_t)DIAG_ROW_H;
            /* Gateway MAC from ARP */
            if (s_gateway_mac_valid) {
                char gw_mac_str[18];
                for (int mi = 0; mi < 6; mi++) {
                    gw_mac_str[mi * 3 + 0] = hex[(s_gateway_mac[mi] >> 4) & 0xF];
                    gw_mac_str[mi * 3 + 1] = hex[ s_gateway_mac[mi]       & 0xF];
                    gw_mac_str[mi * 3 + 2] = (mi < 5) ? ':' : '\0';
                }
                gw_mac_str[17] = '\0';
                draw_row(x, y, "GW MAC:", gw_mac_str, DIAG_FG_ON);
            } else {
                draw_row(x, y, "GW MAC:", "resolving...", DIAG_FG_DIM);
            }
            y += (uint32_t)DIAG_ROW_H;
            /* DNS boot test resolve result */
            if (net_dns_boot_ip) {
                net_ip_str(net_dns_boot_ip, ip_str);
                draw_row(x, y, "example.com:", ip_str, DIAG_FG_ON);
            } else {
                draw_row(x, y, "example.com:", "unresolved", DIAG_FG_DIM);
            }
        } else {
            draw_row(x, y, "IP:", "DHCP pending...", DIAG_FG_OFF);
        }
    } else {
        draw_row(x, y, "NIC:", "not found", DIAG_FG_OFF);
    }
}

static int diag_on_close(window_t *w, void *ud)
{
    (void)w; (void)ud;
    s_win = NULL;
    return 1;
}

void diagnostics_open(void)
{
    if (s_win && s_win->active && s_win->paint == diagnostics_paint) {
        win_focus(s_win);
        win_draw(s_win);
        return;
    }

    s_refresh_accum = 0;
    diagnostics_refresh_net_cache();
    s_win = win_create(DIAG_X, DIAG_Y, DIAG_W, DIAG_H,
                       "Diagnostics", diagnostics_paint, NULL);
    if (s_win) {
        s_win->on_close = diag_on_close;
        win_focus(s_win);
    }
}

void diagnostics_tick(uint32_t elapsed_ticks)
{
    if (!s_win || !s_win->active || s_win->paint != diagnostics_paint || elapsed_ticks == 0)
        return;

    s_refresh_accum += elapsed_ticks;
    if (s_refresh_accum >= DIAG_REFRESH_TICKS) {
        s_refresh_accum = 0;
        diagnostics_refresh_net_cache();
        win_draw(s_win);
    }
}