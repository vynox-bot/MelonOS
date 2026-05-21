#include "dhcp.h"
#include "net.h"
#include "rtl8139.h"
#include "timer.h"

/* ── DHCP constants ──────────────────────────────────────────────────────── */
#define DHCP_SERVER_PORT  67u
#define DHCP_CLIENT_PORT  68u

/* Magic cookie: decimal 99.130.83.99 */
#define DHCP_MAGIC_0  0x63u
#define DHCP_MAGIC_1  0x82u
#define DHCP_MAGIC_2  0x53u
#define DHCP_MAGIC_3  0x63u

/* DHCP message types (option 53) */
#define DHCP_DISCOVER  1u
#define DHCP_OFFER     2u
#define DHCP_REQUEST   3u
#define DHCP_ACK       5u

/* Maximum DHCP packet size (RFC 2131 minimum: 576 bytes) */
#define DHCP_PKT_MAX   576u

/* Per-phase timeout in ms.  QEMU SLIRP responds in < 50 ms. */
#define DHCP_TIMEOUT_MS  3000u

/* ── Scratch buffers ─────────────────────────────────────────────────────── */
static uint8_t s_pkt[DHCP_PKT_MAX];
static uint8_t s_recv[DHCP_PKT_MAX];

/* ── Debug exports (raw packet bytes for diagnostics) ────────────────────── */
uint8_t  dhcp_dbg_yiaddr[4];
uint8_t  dhcp_dbg_gw[4];
uint8_t  dhcp_dbg_dns[4];
uint32_t dhcp_dbg_src_ip  = 0;   /* source IP of accepted ACK packet        */
uint16_t dhcp_dbg_rlen    = 0;   /* length of accepted ACK packet           */
int      dhcp_dbg_result  = 0;   /* 1 = success, 0 = pending/failed         */

/* ── Internal helpers ────────────────────────────────────────────────────── */
static void dhcp_zero(uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) p[i] = 0;
}

/*
 * Build a DHCP BOOTREQUEST packet.
 *   type        — DHCP_DISCOVER or DHCP_REQUEST
 *   offered_ip  — offered IP to request (host byte order, 0 for DISCOVER)
 *   server_ip   — DHCP server IP from the OFFER (host byte order, 0 for DISCOVER)
 * Returns total packet length.
 */
static int dhcp_build(uint8_t *pkt, uint32_t xid, uint8_t type,
                      uint32_t offered_ip, uint32_t server_ip)
{
    dhcp_zero(pkt, DHCP_PKT_MAX);

    pkt[0] = 1;    /* op: BOOTREQUEST */
    pkt[1] = 1;    /* htype: Ethernet */
    pkt[2] = 6;    /* hlen: MAC length */
    pkt[3] = 0;    /* hops */

    /* Transaction ID (network byte order) */
    pkt[4] = (uint8_t)(xid >> 24);
    pkt[5] = (uint8_t)(xid >> 16);
    pkt[6] = (uint8_t)(xid >>  8);
    pkt[7] = (uint8_t)(xid);

    /* Flags: broadcast bit so server replies to broadcast address */
    pkt[10] = 0x80;
    pkt[11] = 0x00;

    /* chaddr: our MAC + 10 bytes padding (already zeroed) */
    for (int j = 0; j < 6; j++) pkt[28 + j] = net_mac[j];

    /* Magic cookie */
    pkt[236] = DHCP_MAGIC_0;
    pkt[237] = DHCP_MAGIC_1;
    pkt[238] = DHCP_MAGIC_2;
    pkt[239] = DHCP_MAGIC_3;

    /* Options */
    int o = 240;

    /* Option 53: DHCP Message Type */
    pkt[o++] = 53; pkt[o++] = 1; pkt[o++] = type;

    if (type == DHCP_REQUEST) {
        /* Option 50: Requested IP Address */
        pkt[o++] = 50; pkt[o++] = 4;
        pkt[o++] = (uint8_t)(offered_ip >> 24);
        pkt[o++] = (uint8_t)(offered_ip >> 16);
        pkt[o++] = (uint8_t)(offered_ip >>  8);
        pkt[o++] = (uint8_t)(offered_ip);

        /* Option 54: DHCP Server Identifier */
        pkt[o++] = 54; pkt[o++] = 4;
        pkt[o++] = (uint8_t)(server_ip >> 24);
        pkt[o++] = (uint8_t)(server_ip >> 16);
        pkt[o++] = (uint8_t)(server_ip >>  8);
        pkt[o++] = (uint8_t)(server_ip);
    }

    /* Option 55: Parameter Request List (subnet=1, router=3, DNS=6) */
    pkt[o++] = 55; pkt[o++] = 3; pkt[o++] = 1; pkt[o++] = 3; pkt[o++] = 6;

    /* Option 255: End */
    pkt[o++] = 255;

    return o;
}

/*
 * Find a DHCP option by code.
 * Returns pointer to the option's LENGTH byte (data follows at [1..]),
 * or NULL if not found.
 */
static uint8_t *dhcp_opt(uint8_t *pkt, int pkt_len, uint8_t code)
{
    int o = 240;
    while (o + 1 < pkt_len) {
        uint8_t c = pkt[o];
        if (c == 255) break;          /* End option */
        if (c == 0)  { o++; continue; }  /* Pad option */
        uint8_t l = pkt[o + 1];
        if (c == code) return &pkt[o + 1];
        o += 2 + (int)l;
    }
    return (uint8_t *)0;
}

/*
 * Read a 4-byte IP from an option (opt_ptr = pointer to length byte).
 * Returned in host byte order.
 */
static uint32_t dhcp_read_ip(const uint8_t *p)
{
    return ((uint32_t)p[1] << 24)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] <<  8)
         |  (uint32_t)p[4];
}

/* Check the DHCP magic cookie at offset 236 */
static int dhcp_magic_ok(const uint8_t *pkt)
{
    return pkt[236] == DHCP_MAGIC_0 && pkt[237] == DHCP_MAGIC_1
        && pkt[238] == DHCP_MAGIC_2 && pkt[239] == DHCP_MAGIC_3;
}

/* ── Public API ──────────────────────────────────────────────────────────── */
int dhcp_request(void)
{
    if (!rtl8139_available()) return 0;

    const uint32_t xid   = 0x4D454C4Fu;   /* "MELO" — arbitrary transaction ID */
    const uint32_t bcast = 0xFFFFFFFFu;   /* 255.255.255.255 */

    /* ── Phase 1: DISCOVER ────────────────────────────────────────────────── */
    int plen = dhcp_build(s_pkt, xid, DHCP_DISCOVER, 0, 0);
    net_udp_send((uint8_t *)0, 0, bcast,
                 DHCP_CLIENT_PORT, DHCP_SERVER_PORT,
                 s_pkt, (uint16_t)plen);

    /* ── Phase 2: Wait for OFFER ─────────────────────────────────────────── */
    uint32_t offered_ip = 0;
    uint32_t server_ip  = 0;
    {
        uint64_t deadline = timer_millis() + (uint64_t)DHCP_TIMEOUT_MS;
        while (1) {
            timer_update();
            if (timer_millis() >= deadline) return 0;

            uint32_t from = 0;
            uint16_t rlen = net_udp_recv(DHCP_CLIENT_PORT,
                                         s_recv, (uint16_t)sizeof(s_recv),
                                         &from);
            if (rlen < 241u) continue;
            if (s_recv[0] != 2) continue;          /* must be BOOTREPLY      */
            if (s_recv[1] != 1) continue;          /* htype must be Ethernet */
            if (s_recv[2] != 6) continue;          /* hlen must be 6         */
            if (!dhcp_magic_ok(s_recv)) continue;

            /* Match transaction ID */
            uint32_t rxid = ((uint32_t)s_recv[4] << 24)
                          | ((uint32_t)s_recv[5] << 16)
                          | ((uint32_t)s_recv[6] <<  8)
                          |  (uint32_t)s_recv[7];
            if (rxid != xid) continue;

            /* Must be DHCP OFFER (option 53 = 2) */
            uint8_t *mt = dhcp_opt(s_recv, (int)rlen, 53);
            if (!mt || mt[1] != DHCP_OFFER) continue;

            /* yiaddr: offered IP (bytes 16-19, network byte order) */
            offered_ip = ((uint32_t)s_recv[16] << 24)
                       | ((uint32_t)s_recv[17] << 16)
                       | ((uint32_t)s_recv[18] <<  8)
                       |  (uint32_t)s_recv[19];
            if (!offered_ip) continue;             /* yiaddr must be non-zero */

            /* Server ID from option 54; fall back to IP packet source */
            uint8_t *si = dhcp_opt(s_recv, (int)rlen, 54);
            server_ip = (si && si[0] >= 4) ? dhcp_read_ip(si) : from;

            break;
        }
    }
    if (!offered_ip) return 0;

    /* ── Phase 3: REQUEST ────────────────────────────────────────────────── */
    plen = dhcp_build(s_pkt, xid, DHCP_REQUEST, offered_ip, server_ip);
    net_udp_send((uint8_t *)0, 0, bcast,
                 DHCP_CLIENT_PORT, DHCP_SERVER_PORT,
                 s_pkt, (uint16_t)plen);

    /* ── Phase 4: Wait for ACK ───────────────────────────────────────────── */
    {
        uint64_t deadline = timer_millis() + (uint64_t)DHCP_TIMEOUT_MS;
        while (1) {
            timer_update();
            if (timer_millis() >= deadline) return 0;

            uint32_t ack_from = 0;
            uint16_t rlen = net_udp_recv(DHCP_CLIENT_PORT,
                                         s_recv, (uint16_t)sizeof(s_recv),
                                         &ack_from);
            if (rlen < 241u) continue;
            if (s_recv[0] != 2) continue;          /* must be BOOTREPLY      */
            if (s_recv[1] != 1) continue;          /* htype must be Ethernet */
            if (s_recv[2] != 6) continue;          /* hlen must be 6         */
            if (!dhcp_magic_ok(s_recv)) continue;

            uint32_t rxid = ((uint32_t)s_recv[4] << 24)
                          | ((uint32_t)s_recv[5] << 16)
                          | ((uint32_t)s_recv[6] <<  8)
                          |  (uint32_t)s_recv[7];
            if (rxid != xid) continue;

            uint8_t *mt = dhcp_opt(s_recv, (int)rlen, 53);
            if (!mt || mt[1] != DHCP_ACK) continue;
            if (!s_recv[16] && !s_recv[17] && !s_recv[18] && !s_recv[19]) continue; /* yiaddr 0 */

            /* Lease confirmed — capture debug info and fill global state */
            dhcp_dbg_src_ip = ack_from;
            dhcp_dbg_rlen   = rlen;
            dhcp_dbg_yiaddr[0]=s_recv[16]; dhcp_dbg_yiaddr[1]=s_recv[17];
            dhcp_dbg_yiaddr[2]=s_recv[18]; dhcp_dbg_yiaddr[3]=s_recv[19];
            net_ip = ((uint32_t)s_recv[16] << 24)
                   | ((uint32_t)s_recv[17] << 16)
                   | ((uint32_t)s_recv[18] <<  8)
                   |  (uint32_t)s_recv[19];

            uint8_t *sub = dhcp_opt(s_recv, (int)rlen, 1);   /* subnet mask */
            uint8_t *gw  = dhcp_opt(s_recv, (int)rlen, 3);   /* router      */
            uint8_t *dns = dhcp_opt(s_recv, (int)rlen, 6);   /* DNS server  */

            if (sub && sub[0] >= 4) net_subnet  = dhcp_read_ip(sub);
            if (gw  && gw[0]  >= 4) {
                dhcp_dbg_gw[0]=gw[1]; dhcp_dbg_gw[1]=gw[2];
                dhcp_dbg_gw[2]=gw[3]; dhcp_dbg_gw[3]=gw[4];
                net_gateway = dhcp_read_ip(gw);
            }
            if (dns && dns[0] >= 4) {
                dhcp_dbg_dns[0]=dns[1]; dhcp_dbg_dns[1]=dns[2];
                dhcp_dbg_dns[2]=dns[3]; dhcp_dbg_dns[3]=dns[4];
                net_dns = dhcp_read_ip(dns);
            }

            dhcp_dbg_result = 1;
            return 1;
        }
    }

    return 0;   /* unreachable — satisfies compiler */
}
