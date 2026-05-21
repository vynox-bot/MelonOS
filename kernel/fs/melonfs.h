#pragma once
#include <stdint.h>

/*
 * melonfs.h — MelonFS: on-disk filesystem for MelonOS
 *
 * Layout inside melon.img (all sizes in 512-byte sectors):
 *   [base_lba + 0]       : header  (1 sector)
 *   [base_lba + 1..16]   : directory table (16 sectors, 128 entries × 64 bytes)
 *   [base_lba + 17..]    : packed file data (sector-aligned)
 *
 * Populated at build time by tools/mkmelonfs.c from assets/fs/.
 * Read at boot by melonfs_init(), which loads all files into the VFS.
 */

#define MELONFS_BASE_LBA     4096u
#define MELONFS_VERSION      1u
#define MELONFS_MAX_FILES    128u
#define MELONFS_DIR_SECTORS  16u

/*
 * Read the on-disk directory and load all files into the VFS.
 * Must be called after heap_init() and before any VFS reads.
 * Silently returns if the disk has no valid MelonFS header.
 */
void melonfs_init(void);

/*
 * Repack and write the current VFS state back to MelonFS on disk.
 * Skips WAD files and read-only reference nodes (embedded large assets).
 * Called automatically after mutating VFS operations.
 */
void melonfs_flush(void);
