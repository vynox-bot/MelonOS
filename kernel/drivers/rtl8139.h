#pragma once
#include <stdint.h>

/*
 * rtl8139.h — RTL8139 Fast-Ethernet NIC driver (polling mode, no IRQ).
 *
 * QEMU emulates the RTL8139 when started with:
 *   -netdev user,id=net0 -device rtl8139,netdev=net0
 *
 * The driver provides raw Ethernet frame send/receive only.
 * Higher protocol layers (ARP, IP, UDP, TCP) are built on top.
 */

/* Initialize the NIC.  Scans PCI, configures DMA buffers.
 * Returns 1 if an RTL8139 was found and initialized, 0 otherwise. */
int      rtl8139_init(void);

/* 1 if the NIC is present and initialized. */
int      rtl8139_available(void);

/* Fill mac[6] with the hardware MAC address. */
void     rtl8139_get_mac(uint8_t mac[6]);

/* Transmit a raw Ethernet frame.  len must be 14..1514 bytes.
 * Returns 1 on success, 0 on error or NIC not present. */
int      rtl8139_send(const void *data, uint16_t len);

/* Poll for a received frame.  Copies up to maxlen bytes into buf.
 * Returns the number of bytes received, or 0 if nothing arrived. */
uint16_t rtl8139_poll(void *buf, uint16_t maxlen);

/* Debug: I/O base address (set during rtl8139_init). */
extern uint16_t rtl8139_dbg_io_base;
