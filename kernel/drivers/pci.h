#pragma once
#include <stdint.h>

/*
 * pci.h — PCI configuration-space access (legacy I/O port method, 0xCF8/0xCFC).
 *
 * Supports 256 buses × 32 devices × 8 functions (PCI 2.1 spec maximum).
 * All accesses are 32-bit DWORD aligned; 16-bit helpers mask/shift accordingly.
 */

uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg);
uint16_t pci_read16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg);
void     pci_write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint32_t v);
void     pci_write16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint16_t v);

/*
 * Scan buses 0-255 for a device with the given vendor + device ID.
 * Returns 1 if found (fills *bus_out, *dev_out, *fn_out), 0 otherwise.
 */
int pci_find_device(uint16_t vendor, uint16_t device,
                    uint8_t *bus_out, uint8_t *dev_out, uint8_t *fn_out);

/* Return the I/O-space base from BAR0 (low bit stripped). */
uint32_t pci_bar0_io(uint8_t bus, uint8_t dev, uint8_t fn);

/* Enable I/O-space access + bus-mastering in the PCI command register. */
void pci_enable_bus_master(uint8_t bus, uint8_t dev, uint8_t fn);
