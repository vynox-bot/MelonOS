#pragma once
#include <stdint.h>

/*
 * dhcp.h — DHCP client (DISCOVER → OFFER → REQUEST → ACK, polling).
 *
 * On success, populates net_ip, net_gateway, net_subnet, net_dns.
 * Blocks for up to ~3 seconds per exchange step (QEMU responds in < 50 ms).
 * Calls timer_update() internally so the PIT counter advances during polling.
 *
 * Returns 1 if an IP was leased, 0 on failure (NIC absent or timeout).
 */
int dhcp_request(void);

/* Debug: raw bytes from the DHCP ACK (set by dhcp_request on success) */
extern uint8_t  dhcp_dbg_yiaddr[4];   /* s_recv[16..19] from ACK  */
extern uint8_t  dhcp_dbg_gw[4];       /* router option bytes      */
extern uint8_t  dhcp_dbg_dns[4];      /* DNS option bytes         */
extern uint32_t dhcp_dbg_src_ip;      /* source IP of accepted ACK */
extern uint16_t dhcp_dbg_rlen;        /* payload length of accepted ACK */
extern int      dhcp_dbg_result;      /* 1=success, 0=fail/pending */
