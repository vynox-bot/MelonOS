#pragma once
#include <stdint.h>

/*
 * tcp.h — Minimal IPv4 TCP client (polling, no IRQ, freestanding).
 *
 * Supports up to TCP_MAX_CONNS simultaneous connections.
 * Designed for stop-and-go HTTP/1.0 over QEMU SLIRP where packet loss
 * does not occur, so retransmission is not implemented.
 *
 * Sequence/ack numbers are stored in HOST byte order internally.
 * Packets are serialised in network (big-endian) byte order explicitly.
 */

/* Opaque connection handle. -1 = invalid / failed. */
typedef int tcp_conn_t;

/*
 * Perform a TCP 3-way handshake to dst_ip:dst_port.
 * Resolves the destination MAC via net_route_mac() first.
 * Returns a connection handle on success, -1 on timeout or error.
 */
tcp_conn_t tcp_connect(uint32_t dst_ip, uint16_t dst_port);

/*
 * Send len bytes from buf over an ESTABLISHED connection.
 * Data is split into MSS-sized segments automatically.
 * Returns len on success, -1 if the connection is broken.
 */
int tcp_send(tcp_conn_t conn, const void *buf, uint16_t len);

/*
 * Receive data until:
 *   - The remote side closes the connection (FIN), OR
 *   - timeout_ms milliseconds elapse, OR
 *   - maxlen bytes have been copied.
 * ACKs each incoming segment automatically.
 * Returns the number of bytes written into buf (may be 0 on timeout).
 */
int tcp_recv(tcp_conn_t conn, void *buf, uint16_t maxlen, uint32_t timeout_ms);

/*
 * Initiate a graceful TCP close (FIN → ACK → FIN → ACK).
 * Waits up to ~2 s for the handshake, then forces the slot free.
 */
void tcp_close(tcp_conn_t conn);
