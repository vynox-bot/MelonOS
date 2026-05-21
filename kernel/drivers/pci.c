#include "pci.h"
#include "../core/port.h"

#define PCI_ADDR_PORT  0xCF8u
#define PCI_DATA_PORT  0xCFCu

/* Build the 32-bit address for the PCI CONFIG_ADDRESS register. */
static uint32_t cfg_addr(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg)
{
    return 0x80000000u
         | ((uint32_t)bus              << 16)
         | ((uint32_t)(dev  & 0x1Fu)  << 11)
         | ((uint32_t)(fn   & 0x07u)  <<  8)
         | ((uint32_t) reg  & 0xFCu);   /* must be DWORD-aligned */
}

uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg)
{
    outl(PCI_ADDR_PORT, cfg_addr(bus, dev, fn, reg));
    return inl(PCI_DATA_PORT);
}

uint16_t pci_read16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg)
{
    outl(PCI_ADDR_PORT, cfg_addr(bus, dev, fn, reg));
    uint32_t v = inl(PCI_DATA_PORT);
    return (uint16_t)(v >> ((reg & 2u) * 8u));
}

void pci_write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint32_t v)
{
    outl(PCI_ADDR_PORT, cfg_addr(bus, dev, fn, reg));
    outl(PCI_DATA_PORT, v);
}

void pci_write16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint16_t v)
{
    outl(PCI_ADDR_PORT, cfg_addr(bus, dev, fn, reg));
    uint32_t old   = inl(PCI_DATA_PORT);
    unsigned shift = (reg & 2u) * 8u;
    old = (old & ~(0xFFFFu << shift)) | ((uint32_t)v << shift);
    outl(PCI_DATA_PORT, old);
}

int pci_find_device(uint16_t vendor, uint16_t device,
                    uint8_t *bus_out, uint8_t *dev_out, uint8_t *fn_out)
{
    for (uint32_t bus = 0; bus < 256u; bus++) {
        for (uint32_t dev = 0; dev < 32u; dev++) {
            uint32_t id = pci_read32((uint8_t)bus, (uint8_t)dev, 0, 0);
            /* 0xFFFFFFFF = no device; 0x00000000 = invalid */
            if (id == 0xFFFFFFFFu || id == 0x00000000u) continue;
            if ((uint16_t)(id & 0xFFFFu) == vendor &&
                (uint16_t)(id >> 16)     == device) {
                *bus_out = (uint8_t)bus;
                *dev_out = (uint8_t)dev;
                *fn_out  = 0;
                return 1;
            }
        }
    }
    return 0;
}

uint32_t pci_bar0_io(uint8_t bus, uint8_t dev, uint8_t fn)
{
    uint32_t bar = pci_read32(bus, dev, fn, 0x10);
    return bar & 0xFFFFFFFCu;   /* strip the I/O-space indicator bit */
}

void pci_enable_bus_master(uint8_t bus, uint8_t dev, uint8_t fn)
{
    uint16_t cmd = pci_read16(bus, dev, fn, 0x04);
    cmd |= (1u << 0);   /* I/O Space Enable   */
    cmd |= (1u << 2);   /* Bus Master Enable  */
    pci_write16(bus, dev, fn, 0x04, cmd);
}
