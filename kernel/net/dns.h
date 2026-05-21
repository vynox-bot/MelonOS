#pragma once
#include <stdint.h>

/*
 * dns.h — DNS resolver (UDP, A-record only).
 *
 * Sends a single-question DNS query to net_dns:53 and waits for an answer.
 * Handles label compression (RFC 1035 §4.1.4) and CNAME chains in answers.
 * Requires net_ip, net_dns, and the gateway MAC to be resolved first.
 *
 * Returns 1 if an A record was found (fills *ip_out in host byte order).
 * Returns 0 on timeout or error.
 */
int dns_resolve(const char *hostname, uint32_t *ip_out);
