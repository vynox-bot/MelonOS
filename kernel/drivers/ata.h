#pragma once
#include <stdint.h>

/*
 * ata.h — bare-metal ATA PIO sector reader (primary IDE, LBA28)
 *
 * Reads sectors from the same drive the bootloader loaded us from.
 * Blocking: polls the status register until each sector is ready.
 */

/* Read `count` 512-byte sectors starting at LBA `lba` into `buf`.
 * `buf` must be at least count * 512 bytes. */
void ata_read_sectors(uint32_t lba, uint32_t count, void *buf);

/* Write `count` 512-byte sectors starting at LBA `lba` from `buf`.
 * Issues a cache-flush after all sectors are written. */
void ata_write_sectors(uint32_t lba, uint32_t count, const void *buf);
