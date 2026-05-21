#pragma once
#include <stdint.h>

/*
 * arp.h — ARP (Address Resolution Protocol) for IPv4 over Ethernet.
 *
 * Maintains a small static cache of IP → MAC mappings.
 * arp_resolve() sends an ARP REQUEST and waits for a REPLY.
 * arp_lookup() returns a cached result without blocking.
 *
 * Must call net_init() and have a valid net_ip before using.
 */

/* Send an ARP REQUEST for target_ip and wait up to ~1 s for a REPLY.
 * Fills mac_out[6] and caches the result on success.
 * Returns 1 on success, 0 on timeout. */
int arp_resolve(uint32_t target_ip, uint8_t mac_out[6]);

/* Look up target_ip in the cache without sending a packet.
 * Returns 1 and fills mac_out if found, 0 otherwise. */
int arp_lookup(uint32_t target_ip, uint8_t mac_out[6]);

/* Process an inbound Ethernet frame (raw frame, len bytes).
 * Call this from the main receive path to keep the cache warm.
 * Automatically replies to ARP REQUESTs targeting our own IP. */
void arp_rx(const uint8_t *frame, uint16_t len);
