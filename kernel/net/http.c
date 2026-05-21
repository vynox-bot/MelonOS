#include "http.h"
#include "dns.h"
#include "tcp.h"
#include "tls.h"
#include "net.h"
#include <stdint.h>
#include <stddef.h>

/* ── Shared receive buffer — blocking, one request at a time ─────────────── */
#define HTTP_RX_MAX (8 * 1024)
static char s_http_rx[HTTP_RX_MAX];

/* ── String helpers (freestanding) ──────────────────────────────────────── */
static int hlen(const char *s)  { int n=0; while(s[n]) n++; return n; }
static void hcpy(char *d, const char *s, int cap)
{
    int i=0; while(i<cap-1 && s[i]) { d[i]=s[i]; i++; } d[i]='\0';
}
static void hcat(char *d, const char *s, int cap)
{
    int n=hlen(d); hcpy(d+n, s, cap-n);
}

/* Build GET request into req[0..cap).  Returns length. */
static int build_req(char *req, int cap,
                     const char *host, const char *path,
                     const char *extra_hdr)
{
    int n = 0;
#define APPEND(s) do { const char *_s=(s); while(*_s && n<cap-1) req[n++]=*_s++; } while(0)
    APPEND("GET "); APPEND(path);
    APPEND(" HTTP/1.0\r\nHost: "); APPEND(host);
    APPEND("\r\nConnection: close\r\n");
    if (extra_hdr && extra_hdr[0]) { APPEND(extra_hdr); APPEND("\r\n"); }
    APPEND("\r\n");
#undef APPEND
    req[n] = '\0';
    return n;
}

/* Strip HTTP response headers; return pointer to body start and body length */
static int strip_headers(char *buf, int total, char **body_out)
{
    /* Look for \r\n\r\n or \n\n */
    for (int i = 0; i < total - 1; i++) {
        if (buf[i]=='\r' && buf[i+1]=='\n' && i+3<total &&
            buf[i+2]=='\r' && buf[i+3]=='\n') {
            *body_out = buf + i + 4;
            return total - (i + 4);
        }
        if (buf[i]=='\n' && buf[i+1]=='\n') {
            *body_out = buf + i + 2;
            return total - (i + 2);
        }
    }
    *body_out = buf;
    return total;
}

/* ── Public: plain HTTP ──────────────────────────────────────────────────── */
int http_get(const char *host, const char *path, uint16_t port,
             const char *extra_hdr,
             char *out, int out_cap)
{
    if (!net_ip) return -1;
    uint32_t ip = 0;
    if (!dns_resolve(host, &ip)) return -1;

    tcp_conn_t conn = tcp_connect(ip, port);
    if (conn < 0) return -1;

    char req[512];
    int rlen = build_req(req, (int)sizeof(req), host, path, extra_hdr);
    if (tcp_send(conn, req, (uint16_t)rlen) < 0) { tcp_close(conn); return -1; }

    int total = tcp_recv(conn, s_http_rx, HTTP_RX_MAX - 1, 10000);
    tcp_close(conn);
    if (total <= 0) return -1;
    s_http_rx[total] = '\0';

    char *body; int blen = strip_headers(s_http_rx, total, &body);
    if (blen <= 0) return 0;
    if (blen > out_cap - 1) blen = out_cap - 1;
    for (int i = 0; i < blen; i++) out[i] = body[i];
    out[blen] = '\0';
    return blen;
}

/* ── Public: HTTPS (TLS 1.3) ────────────────────────────────────────────── */
int https_get(const char *host, const char *path,
              const char *extra_hdr,
              char *out, int out_cap)
{
    if (!net_ip) return -1;

    tls_conn_t *tc = tls_connect(host, 443);
    if (!tc) return -1;

    char req[1024];
    int rlen = build_req(req, (int)sizeof(req), host, path, extra_hdr);
    if (tls_write(tc, req, rlen) < 0) { tls_close(tc); return -1; }

    int total = 0, n;
    while (total < HTTP_RX_MAX - 1 &&
           (n = tls_read(tc, s_http_rx + total, HTTP_RX_MAX - 1 - total, 10000)) > 0)
        total += n;
    tls_close(tc);
    if (total <= 0) return -1;
    s_http_rx[total] = '\0';

    char *body; int blen = strip_headers(s_http_rx, total, &body);
    if (blen <= 0) return 0;
    if (blen > out_cap - 1) blen = out_cap - 1;
    for (int i = 0; i < blen; i++) out[i] = body[i];
    out[blen] = '\0';
    return blen;
}

/* Suppress unused-variable warnings for the helper functions */
static void http_helpers_used(void) __attribute__((unused));
static void http_helpers_used(void)
{
    (void)hlen; (void)hcpy; (void)hcat;
}
