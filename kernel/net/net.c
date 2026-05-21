#include "net.h"
#include "rtl8139.h"
#include "arp.h"

/* ── Global network state ────────────────────────────────────────────────── */
uint8_t  net_mac[6]   = {0};
uint32_t net_ip       = 0;
uint32_t net_gateway  = 0;
uint32_t net_subnet   = 0;
uint32_t net_dns      = 0;
uint32_t net_dns_boot_ip = 0;

void net_init(void)
{
    rtl8139_get_mac(net_mac);
}

/* ── IPv4 header checksum ────────────────────────────────────────────────── */
/* Reads bytes in big-endian (network) order, returns result in network byte
 * order so it can be written directly as (ck>>8), (ck). */
uint16_t net_ip_checksum(const void *data, uint32_t bytes)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t sum = 0;
    while (bytes > 1) {
        sum  += ((uint32_t)p[0] << 8) | (uint32_t)p[1];
        p    += 2;
        bytes -= 2;
    }
    if (bytes) sum += (uint32_t)p[0] << 8;
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

/* ── UDP send ────────────────────────────────────────────────────────────── */
static uint8_t s_tx_frame[1514];

int net_udp_send(const uint8_t *dst_mac,
                 uint32_t src_ip, uint32_t dst_ip,
                 uint16_t src_port, uint16_t dst_port,
                 const void *payload, uint16_t payload_len)
{
    static const uint8_t bcast[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    const uint8_t *dm = dst_mac ? dst_mac : bcast;
    uint8_t *f = s_tx_frame;
    int i = 0;

    /* ── Ethernet header ─────────────────────────────────────────────────── */
    for (int j = 0; j < 6; j++) f[i++] = dm[j];
    for (int j = 0; j < 6; j++) f[i++] = net_mac[j];
    f[i++] = 0x08; f[i++] = 0x00;   /* EtherType: IPv4 */

    /* ── IPv4 header (20 bytes) ──────────────────────────────────────────── */
    uint16_t ip_total = (uint16_t)(20 + 8 + payload_len);
    int ip_start = i;
    f[i++] = 0x45;                                    /* ver=4, IHL=5 */
    f[i++] = 0x00;                                    /* DSCP/ECN     */
    f[i++] = (uint8_t)(ip_total >> 8);
    f[i++] = (uint8_t)(ip_total);
    f[i++] = 0x00; f[i++] = 0x01;                    /* ID           */
    f[i++] = 0x40; f[i++] = 0x00;                    /* DF, no frag  */
    f[i++] = 64;                                      /* TTL          */
    f[i++] = 17;                                      /* proto: UDP   */
    f[i++] = 0x00; f[i++] = 0x00;                    /* cksum (fill) */
    f[i++] = (uint8_t)(src_ip >> 24); f[i++] = (uint8_t)(src_ip >> 16);
    f[i++] = (uint8_t)(src_ip >>  8); f[i++] = (uint8_t)(src_ip);
    f[i++] = (uint8_t)(dst_ip >> 24); f[i++] = (uint8_t)(dst_ip >> 16);
    f[i++] = (uint8_t)(dst_ip >>  8); f[i++] = (uint8_t)(dst_ip);
    /* Patch header checksum */
    uint16_t ck = net_ip_checksum(&f[ip_start], 20);
    f[ip_start + 10] = (uint8_t)(ck >> 8);
    f[ip_start + 11] = (uint8_t)(ck);

    /* ── UDP header (8 bytes) ────────────────────────────────────────────── */
    uint16_t udp_len = (uint16_t)(8 + payload_len);
    f[i++] = (uint8_t)(src_port >> 8); f[i++] = (uint8_t)(src_port);
    f[i++] = (uint8_t)(dst_port >> 8); f[i++] = (uint8_t)(dst_port);
    f[i++] = (uint8_t)(udp_len >> 8);  f[i++] = (uint8_t)(udp_len);
    f[i++] = 0x00; f[i++] = 0x00;   /* UDP checksum disabled (IPv4 allows 0) */

    /* ── Payload ─────────────────────────────────────────────────────────── */
    const uint8_t *pl = (const uint8_t *)payload;
    for (uint16_t j = 0; j < payload_len; j++)
        f[i++] = pl[j];

    return rtl8139_send(f, (uint16_t)i);
}

/* ── UDP receive ─────────────────────────────────────────────────────────── */
static uint8_t s_rx_frame[1514];

uint16_t net_udp_recv(uint16_t dst_port,
                      void *buf, uint16_t maxlen,
                      uint32_t *src_ip_out)
{
    uint16_t flen = rtl8139_poll(s_rx_frame, sizeof(s_rx_frame));
    if (flen < 42u) return 0;   /* too short for Ethernet + IPv4 + UDP */

    /* Ethernet type must be 0x0800 (IPv4) */
    if (s_rx_frame[12] != 0x08 || s_rx_frame[13] != 0x00) return 0;

    /* IP protocol at byte 23 (Ethernet 14 + IP offset 9) */
    if (s_rx_frame[23] != 17) return 0;   /* not UDP */

    /* IP header length (IHL field, lower nibble of byte 14, in 32-bit words) */
    uint32_t ihl = (uint32_t)(s_rx_frame[14] & 0x0Fu) * 4u;
    if (ihl < 20u || (14u + ihl + 8u) > (uint32_t)flen) return 0;

    /* UDP destination port */
    uint32_t udp_off = 14u + ihl;
    uint16_t udp_dst = (uint16_t)(((uint16_t)s_rx_frame[udp_off + 2] << 8)
                                 |  (uint16_t)s_rx_frame[udp_off + 3]);
    if (udp_dst != dst_port) return 0;

    /* UDP length field */
    uint16_t udp_len = (uint16_t)(((uint16_t)s_rx_frame[udp_off + 4] << 8)
                                 |  (uint16_t)s_rx_frame[udp_off + 5]);
    if (udp_len < 8u) return 0;
    uint16_t data_len = (uint16_t)(udp_len - 8u);

    /* Source IP (bytes 26-29 for a standard Ethernet frame) */
    if (src_ip_out) {
        *src_ip_out = ((uint32_t)s_rx_frame[26] << 24)
                    | ((uint32_t)s_rx_frame[27] << 16)
                    | ((uint32_t)s_rx_frame[28] <<  8)
                    |  (uint32_t)s_rx_frame[29];
    }

    /* Copy UDP payload */
    uint32_t payload_start = udp_off + 8u;
    if (data_len > maxlen) data_len = maxlen;
    uint8_t *out = (uint8_t *)buf;
    for (uint16_t j = 0; j < data_len; j++)
        out[j] = s_rx_frame[payload_start + j];

    return data_len;
}

/* ── Routing helper ──────────────────────────────────────────────────────── */
int net_route_mac(uint32_t dst_ip, uint8_t mac_out[6])
{
    /* On-subnet: try to resolve directly via ARP */
    if (net_subnet && (dst_ip & net_subnet) == (net_ip & net_subnet)) {
        if (arp_resolve(dst_ip, mac_out)) return 1;
    }
    /* Off-subnet (or ARP failed): use the gateway MAC */
    return arp_lookup(net_gateway, mac_out);
}

/* ── IP → string ─────────────────────────────────────────────────────────── */
void net_ip_str(uint32_t ip, char *buf)
{
    uint8_t bytes[4] = {
        (uint8_t)(ip >> 24), (uint8_t)(ip >> 16),
        (uint8_t)(ip >>  8), (uint8_t)(ip)
    };
    int pos = 0;
    for (int o = 0; o < 4; o++) {
        int v = (int)bytes[o];
        if (v >= 100) buf[pos++] = (char)('0' + v / 100);
        if (v >= 10)  buf[pos++] = (char)('0' + (v / 10) % 10);
        buf[pos++] = (char)('0' + v % 10);
        if (o < 3) buf[pos++] = '.';
    }
    buf[pos] = '\0';
}
