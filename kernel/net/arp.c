#include "arp.h"
#include "net.h"
#include "rtl8139.h"
#include "timer.h"

/* ── ARP EtherType / opcodes ────────────────────────────────────────────── */
#define ETH_ARP         0x0806u
#define ARP_REQUEST     1u
#define ARP_REPLY       2u
#define ARP_TIMEOUT_MS  1000u

/* ── ARP cache — small fixed table ─────────────────────────────────────── */
#define ARP_CACHE_SIZE  8

static struct {
    uint32_t ip;
    uint8_t  mac[6];
    int      valid;
} s_cache[ARP_CACHE_SIZE];

/* ── Internal helpers ────────────────────────────────────────────────────── */

/* Write a 16-bit big-endian value into a byte buffer. */
static void arp_w16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v);
}

/* Read a 16-bit big-endian value from a byte buffer. */
static uint16_t arp_r16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void cache_set(uint32_t ip, const uint8_t *mac)
{
    /* Update existing entry if present */
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (s_cache[i].valid && s_cache[i].ip == ip) {
            for (int j = 0; j < 6; j++) s_cache[i].mac[j] = mac[j];
            return;
        }
    }
    /* Find a free slot */
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (!s_cache[i].valid) {
            s_cache[i].ip    = ip;
            s_cache[i].valid = 1;
            for (int j = 0; j < 6; j++) s_cache[i].mac[j] = mac[j];
            return;
        }
    }
    /* Evict slot 0 (simple LRU approximation) */
    s_cache[0].ip    = ip;
    s_cache[0].valid = 1;
    for (int j = 0; j < 6; j++) s_cache[0].mac[j] = mac[j];
}

/*
 * Build and send a raw ARP packet (28-byte payload in a 42-byte frame).
 *   opcode     — ARP_REQUEST or ARP_REPLY
 *   dst_mac    — Ethernet destination (broadcast for REQUEST, sender for REPLY)
 *   target_ip  — IP we are asking about (REQUEST) or replying to (REPLY)
 *   target_mac — Known target MAC (zeros for REQUEST, sender MAC for REPLY)
 */
static void arp_send(uint16_t opcode,
                     const uint8_t *dst_mac,
                     uint32_t target_ip,
                     const uint8_t *target_mac)
{
    static uint8_t s_frame[42];
    static const uint8_t bcast[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    const uint8_t *dm = dst_mac ? dst_mac : bcast;

    /* ── Ethernet header (14 bytes) ──────────────────────────────────────── */
    for (int i = 0; i < 6; i++) s_frame[i]     = dm[i];
    for (int i = 0; i < 6; i++) s_frame[6 + i] = net_mac[i];
    arp_w16(&s_frame[12], (uint16_t)ETH_ARP);

    /* ── ARP payload (28 bytes, offset 14) ───────────────────────────────── */
    uint8_t *a = &s_frame[14];
    arp_w16(a + 0,  0x0001u);          /* HTYPE = Ethernet              */
    arp_w16(a + 2,  0x0800u);          /* PTYPE = IPv4                  */
    a[4] = 6;                          /* HLEN  = 6                     */
    a[5] = 4;                          /* PLEN  = 4                     */
    arp_w16(a + 6,  opcode);           /* OPER                          */
    /* SHA: sender hardware address */
    for (int i = 0; i < 6; i++) a[8  + i] = net_mac[i];
    /* SPA: sender protocol address (our IP, network byte order) */
    a[14] = (uint8_t)(net_ip >> 24);
    a[15] = (uint8_t)(net_ip >> 16);
    a[16] = (uint8_t)(net_ip >>  8);
    a[17] = (uint8_t)(net_ip);
    /* THA: target hardware address */
    for (int i = 0; i < 6; i++) a[18 + i] = target_mac ? target_mac[i] : 0;
    /* TPA: target protocol address */
    a[24] = (uint8_t)(target_ip >> 24);
    a[25] = (uint8_t)(target_ip >> 16);
    a[26] = (uint8_t)(target_ip >>  8);
    a[27] = (uint8_t)(target_ip);

    rtl8139_send(s_frame, 42u);
}

/* Parse a received Ethernet frame as ARP. Returns 1 if it was an ARP packet
 * targeting our IP (and was handled), 0 otherwise. */
static int arp_handle(const uint8_t *frame, uint16_t len,
                      uint32_t *sender_ip_out, uint8_t *sender_mac_out)
{
    if (len < 42u) return 0;
    /* EtherType must be ARP */
    if (frame[12] != 0x08 || frame[13] != 0x06) return 0;

    const uint8_t *a = frame + 14;
    if (arp_r16(a + 0) != 0x0001u) return 0;   /* HTYPE = Ethernet */
    if (arp_r16(a + 2) != 0x0800u) return 0;   /* PTYPE = IPv4     */
    if (a[4] != 6 || a[5] != 4)   return 0;   /* HLEN/PLEN        */

    uint32_t spa = ((uint32_t)a[14] << 24) | ((uint32_t)a[15] << 16)
                 | ((uint32_t)a[16] <<  8) |  (uint32_t)a[17];
    uint32_t tpa = ((uint32_t)a[24] << 24) | ((uint32_t)a[25] << 16)
                 | ((uint32_t)a[26] <<  8) |  (uint32_t)a[27];

    /* Cache the sender regardless of opcode */
    cache_set(spa, &a[8]);

    if (sender_ip_out)  *sender_ip_out  = spa;
    if (sender_mac_out) for (int i = 0; i < 6; i++) sender_mac_out[i] = a[8 + i];

    /* If it is a REQUEST targeting us, send a REPLY */
    uint16_t op = arp_r16(a + 6);
    if (op == ARP_REQUEST && tpa == net_ip && net_ip != 0) {
        arp_send(ARP_REPLY, &a[8], spa, &a[8]);
    }

    return 1;
}

/* ── Public API ──────────────────────────────────────────────────────────── */

int arp_lookup(uint32_t target_ip, uint8_t mac_out[6])
{
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (s_cache[i].valid && s_cache[i].ip == target_ip) {
            for (int j = 0; j < 6; j++) mac_out[j] = s_cache[i].mac[j];
            return 1;
        }
    }
    return 0;
}

void arp_rx(const uint8_t *frame, uint16_t len)
{
    arp_handle(frame, len, (uint32_t *)0, (uint8_t *)0);
}

int arp_resolve(uint32_t target_ip, uint8_t mac_out[6])
{
    if (!rtl8139_available() || !net_ip) return 0;

    /* Already cached? */
    if (arp_lookup(target_ip, mac_out)) return 1;

    /* Send ARP REQUEST (broadcast) */
    static const uint8_t zero[6] = {0};
    arp_send(ARP_REQUEST, (uint8_t *)0, target_ip, zero);

    /* Poll for REPLY */
    static uint8_t s_rx[1514];
    uint64_t deadline = timer_millis() + (uint64_t)ARP_TIMEOUT_MS;
    while (1) {
        timer_update();
        if (timer_millis() >= deadline) return 0;

        uint16_t flen = rtl8139_poll(s_rx, sizeof(s_rx));
        if (flen < 42u) continue;

        uint32_t spa = 0;
        uint8_t  sha[6];
        if (!arp_handle(s_rx, flen, &spa, sha)) continue;
        if (spa != target_ip) continue;

        /* Found it */
        for (int i = 0; i < 6; i++) mac_out[i] = sha[i];
        return 1;
    }
}
