#include "tcp.h"
#include "net.h"
#include "rtl8139.h"
#include "timer.h"

/* ── Limits ───────────────────────────────────────────────────────────────── */
#define TCP_MAX_CONNS    4
#define TCP_RXBUF_SIZE   8192u   /* must be a power of 2 */
#define TCP_MSS          1460u   /* max segment data (1500 - 20 IP - 20 TCP) */
#define TCP_WINDOW       4096u   /* advertised receive window                */
#define TCP_TIMEOUT_SYN  3000u   /* connect timeout (ms)                     */
#define TCP_TIMEOUT_RECV 8000u   /* default recv timeout (ms)                */
#define TCP_TIMEOUT_FIN  2000u   /* close timeout (ms)                       */

/* ── TCP flags ────────────────────────────────────────────────────────────── */
#define TCP_FIN   0x01u
#define TCP_SYN   0x02u
#define TCP_RST   0x04u
#define TCP_PSH   0x08u
#define TCP_ACK   0x10u

/* ── Connection states ────────────────────────────────────────────────────── */
#define TCP_ST_CLOSED       0
#define TCP_ST_SYN_SENT     1
#define TCP_ST_ESTABLISHED  2
#define TCP_ST_FIN_WAIT1    3
#define TCP_ST_FIN_WAIT2    4
#define TCP_ST_CLOSE_WAIT   5
#define TCP_ST_LAST_ACK     6
#define TCP_ST_TIME_WAIT    7

/* ── Per-connection state ─────────────────────────────────────────────────── */
typedef struct {
    uint8_t  state;
    uint8_t  remote_mac[6];
    uint32_t remote_ip;
    uint16_t remote_port;
    uint16_t local_port;
    uint32_t seq;          /* next byte seq to send   */
    uint32_t ack;          /* next byte we expect      */
    /* Circular receive ring */
    uint8_t  rxbuf[TCP_RXBUF_SIZE];
    uint32_t rxhead;       /* consumer read index      */
    uint32_t rxtail;       /* producer write index     */
} tcp_conn_s;

/* ── Module-level state ───────────────────────────────────────────────────── */
static tcp_conn_s s_conns[TCP_MAX_CONNS];
static uint16_t   s_next_port = 49152u;
static uint8_t    s_tx[1514];
static uint8_t    s_rx[1514];

/* ── Internal return codes from tcp_proc_frame ────────────────────────────── */
#define TCP_EV_NONE     0
#define TCP_EV_SYN_ACK  1
#define TCP_EV_DATA     2
#define TCP_EV_FIN      3
#define TCP_EV_RST      4
#define TCP_EV_ACK      5   /* pure ACK, no data, no FIN */

/* ── Helper: 16/32-bit big-endian read/write ──────────────────────────────── */
static inline uint16_t r16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}
static inline uint32_t r32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
         | ((uint32_t)p[2] <<  8) |  (uint32_t)p[3];
}
static inline void w16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static inline void w32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >>  8); p[3] = (uint8_t)v;
}

/* ── TCP checksum (IPv4 pseudo-header + TCP segment) ─────────────────────── */
static uint16_t tcp_checksum(uint32_t src_ip, uint32_t dst_ip,
                              const uint8_t *tcp_seg, uint16_t tcp_len)
{
    uint32_t sum = 0;
    /* Pseudo-header: src IP words */
    sum += (src_ip >> 16) & 0xFFFFu;
    sum +=  src_ip        & 0xFFFFu;
    /* dst IP words */
    sum += (dst_ip >> 16) & 0xFFFFu;
    sum +=  dst_ip        & 0xFFFFu;
    /* zero + protocol (6) */
    sum += 6u;
    /* TCP segment length */
    sum += (uint32_t)tcp_len;

    /* TCP header + data, big-endian pairs */
    const uint8_t *p = tcp_seg;
    uint16_t n = tcp_len;
    while (n > 1u) {
        sum += ((uint32_t)p[0] << 8) | (uint32_t)p[1];
        p += 2; n -= 2u;
    }
    if (n) sum += (uint32_t)p[0] << 8;  /* odd trailing byte */

    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

/* ── Build and transmit one TCP segment ───────────────────────────────────── */
static void tcp_send_seg(tcp_conn_s *c, uint8_t flags,
                          const void *data, uint16_t data_len)
{
    uint8_t *f = s_tx;
    int i = 0;

    /* ── Ethernet header ─────────────────────────────────────────────────── */
    for (int j = 0; j < 6; j++) f[i++] = c->remote_mac[j];
    for (int j = 0; j < 6; j++) f[i++] = net_mac[j];
    f[i++] = 0x08; f[i++] = 0x00;                   /* EtherType IPv4 */

    /* ── IPv4 header (20 bytes) ──────────────────────────────────────────── */
    uint16_t ip_total = (uint16_t)(20u + 20u + data_len);
    int ip_start = i;
    f[i++] = 0x45;                                    /* ver=4, IHL=5  */
    f[i++] = 0x00;                                    /* DSCP/ECN      */
    w16(&f[i], ip_total);    i += 2;
    f[i++] = 0x00; f[i++] = 0x00;                    /* ID            */
    f[i++] = 0x40; f[i++] = 0x00;                    /* DF, no frag   */
    f[i++] = 64;                                      /* TTL           */
    f[i++] = 6;                                       /* proto TCP     */
    f[i++] = 0x00; f[i++] = 0x00;                    /* cksum (fill)  */
    w32(&f[i], net_ip);        i += 4;
    w32(&f[i], c->remote_ip);  i += 4;
    /* Fill IP checksum */
    uint16_t ip_ck = net_ip_checksum(&f[ip_start], 20);
    f[ip_start + 10] = (uint8_t)(ip_ck >> 8);
    f[ip_start + 11] = (uint8_t)ip_ck;

    /* ── TCP header (20 bytes, no options) ───────────────────────────────── */
    int tcp_start = i;
    w16(&f[i], c->local_port);   i += 2;
    w16(&f[i], c->remote_port);  i += 2;
    w32(&f[i], c->seq);          i += 4;
    w32(&f[i], c->ack);          i += 4;
    f[i++] = 0x50;                                    /* data offset=5 */
    f[i++] = flags;
    w16(&f[i], TCP_WINDOW);      i += 2;
    f[i++] = 0x00; f[i++] = 0x00;                    /* cksum (fill)  */
    f[i++] = 0x00; f[i++] = 0x00;                    /* urgent ptr    */

    /* ── Data ────────────────────────────────────────────────────────────── */
    const uint8_t *pl = (const uint8_t *)data;
    for (uint16_t j = 0; j < data_len; j++) f[i++] = pl[j];

    /* Fill TCP checksum */
    uint16_t tcp_len = (uint16_t)(20u + data_len);
    uint16_t tcp_ck = tcp_checksum(net_ip, c->remote_ip, &f[tcp_start], tcp_len);
    f[tcp_start + 16] = (uint8_t)(tcp_ck >> 8);
    f[tcp_start + 17] = (uint8_t)tcp_ck;

    rtl8139_send(f, (uint16_t)i);
}

/* ── Process one received Ethernet frame for connection c ─────────────────── */
/*
 * Validates Ethernet + IPv4 + TCP headers, verifies the frame belongs to c,
 * then drives the state machine, appends payload to the rx ring, and
 * sends ACKs as needed.
 *
 * Returns one of the TCP_EV_* constants.
 */
static int tcp_proc_frame(tcp_conn_s *c, const uint8_t *f, uint16_t flen)
{
    /* Minimum frame: 14 Eth + 20 IP + 20 TCP = 54 */
    if (flen < 54u) return TCP_EV_NONE;
    if (f[12] != 0x08 || f[13] != 0x00) return TCP_EV_NONE;  /* IPv4 only */
    if (f[23] != 6u) return TCP_EV_NONE;                       /* TCP only  */

    uint32_t ihl      = (uint32_t)(f[14] & 0x0Fu) * 4u;
    if (ihl < 20u) return TCP_EV_NONE;
    uint32_t tcp_off  = 14u + ihl;
    if (tcp_off + 20u > (uint32_t)flen) return TCP_EV_NONE;

    /* Verify this segment is from the expected remote endpoint */
    uint32_t src_ip   = r32(f + 26);
    uint16_t src_port = r16(f + tcp_off);
    uint16_t dst_port = r16(f + tcp_off + 2);
    if (src_ip   != c->remote_ip)   return TCP_EV_NONE;
    if (src_port != c->remote_port) return TCP_EV_NONE;
    if (dst_port != c->local_port)  return TCP_EV_NONE;

    uint32_t seq    = r32(f + tcp_off + 4);
    uint32_t ack_n  = r32(f + tcp_off + 8);
    uint32_t doff   = (uint32_t)(f[tcp_off + 12] >> 4) * 4u;  /* TCP hdr bytes */
    uint8_t  flags  = f[tcp_off + 13];
    (void)ack_n;   /* used only for FIN_WAIT/LAST_ACK transitions below */

    /* ── RST: hard close ─────────────────────────────────────────────────── */
    if (flags & TCP_RST) {
        c->state = TCP_ST_CLOSED;
        return TCP_EV_RST;
    }

    /* ── SYN+ACK (connect handshake reply) ───────────────────────────────── */
    if (flags & TCP_SYN) {
        if (flags & TCP_ACK) {
            /* Server's ISN is seq; ACK our SYN by pointing past it */
            c->ack = seq + 1u;
            return TCP_EV_SYN_ACK;
        }
        return TCP_EV_NONE;  /* bare SYN in non-listen mode — ignore */
    }

    /* ── Pure ACK in active-close states ────────────────────────────────── */
    if ((flags & TCP_ACK) && !(flags & TCP_FIN)) {
        uint16_t ip_total = r16(f + 16);
        uint32_t pl_len = 0;
        if ((uint32_t)ip_total > ihl + doff)
            pl_len = (uint32_t)ip_total - ihl - doff;
        if (pl_len == 0) {
            if (c->state == TCP_ST_FIN_WAIT1) {
                c->state = TCP_ST_FIN_WAIT2;
                return TCP_EV_ACK;
            }
            if (c->state == TCP_ST_LAST_ACK) {
                c->state = TCP_ST_CLOSED;
                return TCP_EV_ACK;
            }
        }
    }

    /* ── Compute payload length ──────────────────────────────────────────── */
    uint16_t ip_total   = r16(f + 16);
    uint16_t payload_len = 0;
    if ((uint32_t)ip_total > ihl + doff)
        payload_len = (uint16_t)((uint32_t)ip_total - ihl - doff);
    /* Clamp to actual bytes in frame */
    uint32_t payload_start = tcp_off + doff;
    if (payload_start + (uint32_t)payload_len > (uint32_t)flen)
        payload_len = (flen > (uint16_t)payload_start)
                    ? (uint16_t)(flen - (uint16_t)payload_start) : 0u;

    /* ── Accumulate new ack value ────────────────────────────────────────── */
    uint32_t new_ack = seq + (uint32_t)payload_len;
    if (flags & TCP_FIN) new_ack++;  /* FIN consumes one sequence number */

    /* ── Store payload into rx ring ──────────────────────────────────────── */
    if (payload_len > 0) {
        for (uint16_t j = 0; j < payload_len; j++) {
            uint32_t next = (c->rxtail + 1u) & (TCP_RXBUF_SIZE - 1u);
            if (next != c->rxhead) {           /* drop if ring is full */
                c->rxbuf[c->rxtail] = f[payload_start + j];
                c->rxtail = next;
            }
        }
    }

    /* ── Send ACK if the sequence advanced ───────────────────────────────── */
    if (new_ack != c->ack) {
        c->ack = new_ack;
        tcp_send_seg(c, TCP_ACK, (void *)0, 0);
    }

    /* ── FIN: remote is closing its write side ────────────────────────────── */
    if (flags & TCP_FIN) {
        if (c->state == TCP_ST_FIN_WAIT1 || c->state == TCP_ST_FIN_WAIT2)
            c->state = TCP_ST_TIME_WAIT;
        else
            c->state = TCP_ST_CLOSE_WAIT;
        return TCP_EV_FIN;
    }

    return (payload_len > 0) ? TCP_EV_DATA : TCP_EV_ACK;
}

/* ════════════════════════════════════════════════════════════════════════════
 * Public API
 * ════════════════════════════════════════════════════════════════════════════ */

tcp_conn_t tcp_connect(uint32_t dst_ip, uint16_t dst_port)
{
    if (!net_ip) return -1;

    /* Find a free connection slot */
    int idx = -1;
    for (int i = 0; i < TCP_MAX_CONNS; i++) {
        if (s_conns[i].state == TCP_ST_CLOSED) { idx = i; break; }
    }
    if (idx < 0) return -1;

    /* Resolve destination MAC (ARP or gateway) */
    tcp_conn_s *c = &s_conns[idx];
    if (!net_route_mac(dst_ip, c->remote_mac)) return -1;

    /* Initialise slot */
    c->remote_ip   = dst_ip;
    c->remote_port = dst_port;
    c->local_port  = s_next_port;
    s_next_port++;
    if (s_next_port == 0u) s_next_port = 49152u;   /* wrap safely */

    /* Derive ISN from timer so it changes each connection */
    c->seq    = (uint32_t)(timer_millis() ^ 0xBEEF0000u);
    c->ack    = 0;
    c->rxhead = 0;
    c->rxtail = 0;
    c->state  = TCP_ST_SYN_SENT;

    /* ── Send SYN ────────────────────────────────────────────────────────── */
    tcp_send_seg(c, TCP_SYN, (void *)0, 0);
    c->seq++;   /* SYN consumes one sequence number */

    /* ── Wait for SYN+ACK ────────────────────────────────────────────────── */
    uint64_t deadline = timer_millis() + (uint64_t)TCP_TIMEOUT_SYN;
    while (1) {
        timer_update();
        if (timer_millis() >= deadline) {
            c->state = TCP_ST_CLOSED;
            return -1;
        }
        uint16_t flen = rtl8139_poll(s_rx, sizeof(s_rx));
        if (flen < 54u) continue;

        int ev = tcp_proc_frame(c, s_rx, flen);
        if (ev == TCP_EV_RST) return -1;
        if (ev == TCP_EV_SYN_ACK) {
            c->state = TCP_ST_ESTABLISHED;
            tcp_send_seg(c, TCP_ACK, (void *)0, 0);  /* complete handshake */
            return (tcp_conn_t)idx;
        }
    }
}

int tcp_send(tcp_conn_t conn, const void *buf, uint16_t len)
{
    if (conn < 0 || conn >= TCP_MAX_CONNS) return -1;
    tcp_conn_s *c = &s_conns[conn];
    if (c->state != TCP_ST_ESTABLISHED) return -1;

    const uint8_t *p = (const uint8_t *)buf;
    uint16_t remaining = len;

    while (remaining > 0u) {
        uint16_t chunk = (remaining > TCP_MSS) ? TCP_MSS : remaining;
        tcp_send_seg(c, TCP_PSH | TCP_ACK, p, chunk);
        c->seq    += (uint32_t)chunk;
        p         += chunk;
        remaining -= chunk;
    }
    return (int)len;
}

int tcp_recv(tcp_conn_t conn, void *buf, uint16_t maxlen, uint32_t timeout_ms)
{
    if (conn < 0 || conn >= TCP_MAX_CONNS) return 0;
    tcp_conn_s *c = &s_conns[conn];

    uint8_t  *out   = (uint8_t *)buf;
    uint16_t  total = 0;
    uint64_t  deadline = timer_millis() + (uint64_t)timeout_ms;

    while (total < maxlen) {
        timer_update();

        /* ── Drain rx ring into caller's buffer ─────────────────────────── */
        while (c->rxhead != c->rxtail && total < maxlen) {
            out[total++] = c->rxbuf[c->rxhead];
            c->rxhead = (c->rxhead + 1u) & (TCP_RXBUF_SIZE - 1u);
        }

        /* ── Remote closed its write side → we have all the data ─────────── */
        if (c->state == TCP_ST_CLOSE_WAIT ||
            c->state == TCP_ST_TIME_WAIT  ||
            c->state == TCP_ST_CLOSED)
            break;

        /* ── Timeout ─────────────────────────────────────────────────────── */
        if (timer_millis() >= deadline) break;

        /* ── Poll NIC for more segments ──────────────────────────────────── */
        uint16_t flen = rtl8139_poll(s_rx, sizeof(s_rx));
        if (flen >= 54u) tcp_proc_frame(c, s_rx, flen);
    }

    return (int)total;
}

void tcp_close(tcp_conn_t conn)
{
    if (conn < 0 || conn >= TCP_MAX_CONNS) return;
    tcp_conn_s *c = &s_conns[conn];
    if (c->state == TCP_ST_CLOSED) return;

    /* Send our FIN if we haven't already */
    if (c->state == TCP_ST_ESTABLISHED || c->state == TCP_ST_CLOSE_WAIT) {
        c->state = (c->state == TCP_ST_ESTABLISHED)
                 ? TCP_ST_FIN_WAIT1 : TCP_ST_LAST_ACK;
        tcp_send_seg(c, TCP_FIN | TCP_ACK, (void *)0, 0);
        c->seq++;   /* FIN consumes one sequence number */
    }

    /* Wait for the teardown to complete (FIN_WAIT or LAST_ACK path) */
    uint64_t deadline = timer_millis() + (uint64_t)TCP_TIMEOUT_FIN;
    while (timer_millis() < deadline) {
        timer_update();
        uint16_t flen = rtl8139_poll(s_rx, sizeof(s_rx));
        if (flen >= 54u) tcp_proc_frame(c, s_rx, flen);
        if (c->state == TCP_ST_TIME_WAIT ||
            c->state == TCP_ST_CLOSED)
            break;
    }

    c->state = TCP_ST_CLOSED;
}
