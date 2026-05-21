#pragma once
#include <stddef.h>

/*
 * Kernel heap allocator
 *
 * Built on top of the PMM: heap_init() pre-allocates a handful of physical
 * pages and builds an initial free list from them.  When kmalloc() exhausts
 * all existing blocks it calls pmm_alloc_page() to grow the heap by one more
 * page (4 KiB) at a time — no contiguous memory required.
 *
 * kfree() marks the block free and coalesces it with any immediately
 * following free blocks in the linked list (forward coalescing).
 */

/* Pages pre-allocated by heap_init() (also used by kernel.c for display). */
#define INITIAL_PAGES  4

/* Initialise the heap — must be called after pmm_init(). */
void  heap_init(void);

/* Allocate at least `size` bytes; returns NULL if out of memory. */
void *kmalloc(size_t size);

/* Release a pointer previously returned by kmalloc(). */
void  kfree(void *ptr);
