#pragma once
#include <stdint.h>
#include <stddef.h>

/*
 * Physical Memory Manager (PMM)
 *
 * Manages physical pages in the range [PMM_BASE, PMM_END) using a
 * flat bitmap (1 bit per 4 KiB page; 0 = free, 1 = used).
 *
 * This range starts at 2 MiB so it never overlaps with:
 *   0x00001000–0x00003FFF  page tables (PML4/PDPT/PD)
 *   0x00007C00–0x00007DFF  bootloader MBR
 *   0x00100000–0x001A8000  kernel binary + BSS (~680 KiB)
 *   0x000B8000             VGA text buffer (ISA hole 0xA0000–0xBFFFF)
 *
 * The bootloader maps 8 MiB of physical memory (0x000000–0x7FFFFF),
 * so PMM_END = 0x800000 is safely accessible.
 */

#define PAGE_SIZE    4096ULL
#define PMM_BASE     0x200000ULL    /* 2 MiB — start of managed range        */
#define PMM_END      0x20000000ULL  /* 512 MiB — exclusive upper bound       */
#define PMM_PAGES    ((PMM_END - PMM_BASE) / PAGE_SIZE)   /* 130,560 pages   */

/* Initialise the bitmap (all pages free). */
void     pmm_init(void);

/* Allocate one 4 KiB physical page; returns physical address, or NULL. */
void    *pmm_alloc_page(void);

/* Allocate n *contiguous* 4 KiB pages; returns base physical address, or NULL. */
void    *pmm_alloc_pages(uint64_t n);

/* Return a previously allocated page to the pool. */
void     pmm_free_page(void *phys);

/* Return n contiguous previously allocated pages to the pool. */
void     pmm_free_n_pages(void *phys, uint64_t n);

/* Diagnostic counters. */
uint64_t pmm_free_pages(void);
uint64_t pmm_used_pages(void);
uint64_t pmm_total_pages(void);
