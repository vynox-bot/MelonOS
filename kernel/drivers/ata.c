#include "ata.h"
#include "../core/port.h"

/* Primary IDE controller ports (LBA28 mode, master drive) */
#define ATA_DATA      0x1F0u
#define ATA_SECT_CNT  0x1F2u
#define ATA_LBA_LO    0x1F3u
#define ATA_LBA_MID   0x1F4u
#define ATA_LBA_HI    0x1F5u
#define ATA_DRIVE_REG 0x1F6u
#define ATA_CMD_REG   0x1F7u   /* write = command, read = status */

#define ATA_STATUS_BSY 0x80u   /* drive is busy                  */
#define ATA_STATUS_DRQ 0x08u   /* data request — sector is ready */

void ata_write_sectors(uint32_t lba, uint32_t count, const void *buf)
{
    const uint16_t *p = (const uint16_t *)buf;

    for (uint32_t s = 0; s < count; s++, lba++) {
        /* Poll until not busy */
        while (inb(ATA_CMD_REG) & ATA_STATUS_BSY) {}

        outb(ATA_DRIVE_REG, 0xE0u | ((lba >> 24) & 0x0Fu));
        outb(ATA_SECT_CNT,  1u);
        outb(ATA_LBA_LO,   (uint8_t)(lba & 0xFFu));
        outb(ATA_LBA_MID,  (uint8_t)((lba >>  8) & 0xFFu));
        outb(ATA_LBA_HI,   (uint8_t)((lba >> 16) & 0xFFu));
        outb(ATA_CMD_REG,  0x30u);   /* WRITE SECTORS */

        /* Poll until DRQ is set */
        while (!(inb(ATA_CMD_REG) & ATA_STATUS_DRQ)) {}

        /* Write 256 words = 512 bytes */
        for (int i = 0; i < 256; i++)
            outw(ATA_DATA, *p++);
    }

    /* Flush write cache */
    while (inb(ATA_CMD_REG) & ATA_STATUS_BSY) {}
    outb(ATA_CMD_REG, 0xE7u);   /* CACHE FLUSH */
    while (inb(ATA_CMD_REG) & ATA_STATUS_BSY) {}
}

void ata_read_sectors(uint32_t lba, uint32_t count, void *buf)
{
    uint16_t *p = (uint16_t *)buf;

    while (count > 0) {
        /* ATA LBA28: sector count field is 8 bits; 0 means 256. Batch up to 256. */
        uint32_t batch = count > 256u ? 256u : count;
        uint8_t  sc    = (uint8_t)(batch == 256u ? 0u : batch);

        /* Poll until not busy */
        while (inb(ATA_CMD_REG) & ATA_STATUS_BSY) {}

        /* Select master drive, LBA mode, bits [27:24] */
        outb(ATA_DRIVE_REG, 0xE0u | ((lba >> 24) & 0x0Fu));
        outb(ATA_SECT_CNT,  sc);
        outb(ATA_LBA_LO,   (uint8_t)(lba & 0xFFu));
        outb(ATA_LBA_MID,  (uint8_t)((lba >>  8) & 0xFFu));
        outb(ATA_LBA_HI,   (uint8_t)((lba >> 16) & 0xFFu));
        outb(ATA_CMD_REG,  0x20u);   /* READ SECTORS */

        /* Read each sector in the batch */
        for (uint32_t s = 0; s < batch; s++) {
            /* Poll until DRQ is set (drive has data ready) */
            while (!(inb(ATA_CMD_REG) & ATA_STATUS_DRQ)) {
                if (inb(ATA_CMD_REG) & 0x01u) break; /* ERR bit — abort */
            }
            /* Read 256 words = 512 bytes */
            for (int i = 0; i < 256; i++)
                *p++ = inw(ATA_DATA);
        }

        lba   += batch;
        count -= batch;
    }
}
