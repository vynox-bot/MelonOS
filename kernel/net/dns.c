#include "dns.h"
#include "net.h"
#include "timer.h"

/* ── Constants ───────────────────────────────────────────────────────────── */
#define DNS_SERVER_PORT  53u
#define DNS_CLIENT_PORT  1053u   /* ephemeral source port */
#define DNS_TIMEOUT_MS   3000u
#define DNS_MAX_PKT      512u    /* RFC 1035 minimum reassembly buffer */

/* ── Scratch buffers ─────────────────────────────────────────────────────── */
static uint8_t  s_pkt [DNS_MAX_PKT];
static uint8_t  s_recv[DNS_MAX_PKT];
static uint16_t s_txid = 0x4400u;   /* incrementing transaction ID */

/* ── Helpers ─────────────────────────────────────────────────────────────── */
static void dns_w16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static uint16_t dns_r16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

/*
 * Encode a dotted hostname as DNS labels.
 * "www.example.com" → \x03www\x07example\x03com\x00
 * Returns the number of bytes written.
 */
static int dns_encode_name(const char *host, uint8_t *out, int maxlen)
{
    int pos = 0;
    while (*host && pos < maxlen - 2) {
        int label_start = pos++;   /* reserve length byte */
        int label_len   = 0;
        while (*host && *host != '.' && pos < maxlen - 2) {
            out[pos++] = (uint8_t)*host++;
            label_len++;
        }
        out[label_start] = (uint8_t)label_len;
        if (*host == '.') host++;
    }
    if (pos < maxlen) out[pos++] = 0;   /* root label */
    return pos;
}

/*
 * Skip one DNS name field (labels or compressed pointer).
 * Returns the position immediately after the name.
 */
static int dns_skip_name(const uint8_t *pkt, int pos, int pkt_len)
{
    while (pos < pkt_len) {
        uint8_t b = pkt[pos];
        if (b == 0)               return pos + 1;   /* root label       */
        if ((b & 0xC0u) == 0xC0u) return pos + 2;   /* pointer (2 bytes) */
        pos += 1 + (int)(b & 0x3Fu);                /* label            */
    }
    return pos;
}

/* ── Public API ──────────────────────────────────────────────────────────── */
int dns_resolve(const char *hostname, uint32_t *ip_out)
{
    if (!net_ip || !net_dns) return 0;

    /* Find the MAC to use — try on-subnet ARP, fall back to gateway */
    uint8_t dns_mac[6];
    if (!net_route_mac(net_dns, dns_mac)) return 0;

    /* ── Build DNS query ─────────────────────────────────────────────────── */
    uint16_t txid = s_txid++;
    int pos = 0;
    dns_w16(s_pkt + pos, txid);   pos += 2;   /* ID          */
    dns_w16(s_pkt + pos, 0x0100u);pos += 2;   /* Flags: RD=1 */
    dns_w16(s_pkt + pos, 1);      pos += 2;   /* QDCOUNT = 1 */
    dns_w16(s_pkt + pos, 0);      pos += 2;   /* ANCOUNT = 0 */
    dns_w16(s_pkt + pos, 0);      pos += 2;   /* NSCOUNT = 0 */
    dns_w16(s_pkt + pos, 0);      pos += 2;   /* ARCOUNT = 0 */
    pos += dns_encode_name(hostname, s_pkt + pos, (int)(DNS_MAX_PKT - pos));
    dns_w16(s_pkt + pos, 1u);     pos += 2;   /* QTYPE  = A  */
    dns_w16(s_pkt + pos, 1u);     pos += 2;   /* QCLASS = IN */

    net_udp_send(dns_mac, net_ip, net_dns,
                 DNS_CLIENT_PORT, DNS_SERVER_PORT,
                 s_pkt, (uint16_t)pos);

    /* ── Wait for a matching response ───────────────────────────────────── */
    uint64_t deadline = timer_millis() + (uint64_t)DNS_TIMEOUT_MS;
    while (1) {
        timer_update();
        if (timer_millis() >= deadline) return 0;

        uint16_t rlen = net_udp_recv(DNS_CLIENT_PORT,
                                     s_recv, (uint16_t)sizeof(s_recv),
                                     (uint32_t *)0);
        if (rlen < 12u) continue;

        /* Match transaction ID */
        if (dns_r16(s_recv) != txid) continue;

        uint16_t flags = dns_r16(s_recv + 2);
        if (!(flags & 0x8000u)) continue;      /* QR must be 1 (response) */
        if ((flags & 0x000Fu) != 0u) continue; /* RCODE must be 0         */

        uint16_t ancount = dns_r16(s_recv + 6);
        if (ancount == 0u) return 0;           /* no answers              */

        /* ── Skip question section ──────────────────────────────────────── */
        int rpos = 12;
        rpos = dns_skip_name(s_recv, rpos, (int)rlen);   /* QNAME */
        rpos += 4;                                         /* QTYPE + QCLASS */

        /* ── Parse answer records ────────────────────────────────────────── */
        for (uint16_t an = 0; an < ancount; an++) {
            if (rpos + 10 > (int)rlen) break;

            rpos = dns_skip_name(s_recv, rpos, (int)rlen);  /* NAME */
            if (rpos + 10 > (int)rlen) break;

            uint16_t rtype = dns_r16(s_recv + rpos); rpos += 2;
            rpos += 2;   /* CLASS */
            rpos += 4;   /* TTL   */
            uint16_t rdlen = dns_r16(s_recv + rpos); rpos += 2;

            if (rtype == 1u && rdlen == 4u && rpos + 4 <= (int)rlen) {
                /* A record — return the first one */
                *ip_out = ((uint32_t)s_recv[rpos    ] << 24)
                        | ((uint32_t)s_recv[rpos + 1] << 16)
                        | ((uint32_t)s_recv[rpos + 2] <<  8)
                        |  (uint32_t)s_recv[rpos + 3];
                return 1;
            }
            rpos += (int)rdlen;   /* skip non-A records (CNAME etc.) */
        }
        /* Response had answers but no A record — keep waiting */
    }
}
