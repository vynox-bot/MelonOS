#pragma once
#include <stdint.h>

/*
 * net.h — Global network state + Ethernet/IPv4/UDP helpers.
 *
 * All IP addresses are stored in HOST byte order (e.g. 10.0.2.15 = 0x0A00020F).
 * Network packets are written/read in NETWORK byte order explicitly.
 */

/* ── Global state (populated by dhcp_request) ───────────────────────────── */
extern uint8_t  net_mac[6];      /* hardware MAC (from NIC)                  */
extern uint32_t net_ip;          /* our IPv4 (host byte order); 0 = unset    */
extern uint32_t net_gateway;     /* default gateway (host byte order)        */
extern uint32_t net_subnet;      /* subnet mask (host byte order)            */
extern uint32_t net_dns;         /* primary DNS server (host byte order)     */
extern uint32_t net_dns_boot_ip; /* IP from boot DNS test resolve (0=failed) */

/* Copy MAC from the NIC into net_mac. */
void net_init(void);

/* IPv4 header checksum over `bytes` bytes of data. */
uint16_t net_ip_checksum(const void *data, uint32_t bytes);

/*
 * Build and transmit an Ethernet/IPv4/UDP datagram.
 *   dst_mac  — destination MAC; NULL = FF:FF:FF:FF:FF:FF (broadcast)
 *   src_ip   — source IP (host byte order); 0 = send as 0.0.0.0
 *   dst_ip   — destination IP (host byte order)
 * Returns 1 on success, 0 on error.
 */
int net_udp_send(const uint8_t *dst_mac,
                 uint32_t src_ip, uint32_t dst_ip,
                 uint16_t src_port, uint16_t dst_port,
                 const void *payload, uint16_t payload_len);

/*
 * Poll the NIC for one received UDP packet on dst_port.
 * Copies up to maxlen bytes of the UDP payload into buf.
 * If src_ip_out is non-NULL it is filled with the sender's IP.
 * Returns payload length, or 0 if no matching packet arrived.
 */
uint16_t net_udp_recv(uint16_t dst_port,
                      void *buf, uint16_t maxlen,
                      uint32_t *src_ip_out);

/* Write "a.b.c.d\0" into buf (needs at least 16 bytes). */
void net_ip_str(uint32_t ip, char *buf);

/*
 * Choose the Ethernet MAC for sending to dst_ip.
 * If dst_ip is on the local subnet, ARPs for it directly.
 * Falls back to the cached gateway MAC for off-subnet destinations.
 * Returns 1 if a MAC was found, 0 if the ARP cache has no entry.
 */
int net_route_mac(uint32_t dst_ip, uint8_t mac_out[6]);
