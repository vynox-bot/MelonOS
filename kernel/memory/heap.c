#include "heap.h"
#include "pmm.h"
#include <stdint.h>

/*
 * Block header layout (24 bytes on x86-64 due to alignment):
 *
 *   offset  0  │ size_t   size   │  usable bytes following this header
 *   offset  8  │ int      free   │  1 = free, 0 = allocated
 *   offset 12  │ (4-byte pad)    │  to align next pointer
 *   offset 16  │ block_t *next   │  next block in the free-list
 */
typedef struct block {
    size_t        size;
    int           free;
    struct block *next;
} block_t;

#define HEADER_SIZE  sizeof(block_t)    /* 24 bytes */

/*
 * Minimum useful split remainder.  Only split a free block if the leftover
 * region can hold at least a header plus one aligned word of user data.
 */
#define MIN_SPLIT    (HEADER_SIZE + 8)

static block_t *heap_head = (void *)0;

/* ── Internal: add a fresh physical page as a free block ─────────────────── */

static void heap_add_page(void)
{
    void *page = pmm_alloc_page();
    if (!page)
        return;

    block_t *blk = (block_t *)page;
    blk->size = PAGE_SIZE - HEADER_SIZE;
    blk->free = 1;
    blk->next = heap_head;   /* prepend to list */
    heap_head = blk;
}

/* ── Public API ──────────────────────────────────────────────────────────── */

void heap_init(void)
{
    heap_head = (void *)0;
    for (int i = 0; i < INITIAL_PAGES; i++)
        heap_add_page();
}

void *kmalloc(size_t size)
{
    if (!size)
        return (void *)0;

    /* Align every allocation to 8 bytes so headers stay aligned. */
    size = (size + 7) & ~(size_t)7;

retry:
    for (block_t *cur = heap_head; cur; cur = cur->next) {
        if (!cur->free || cur->size < size)
            continue;

        /* Split if the leftover after this allocation would be usable. */
        if (cur->size >= size + MIN_SPLIT) {
            block_t *split = (block_t *)((uint8_t *)cur + HEADER_SIZE + size);
            split->size = cur->size - size - HEADER_SIZE;
            split->free = 1;
            split->next = cur->next;
            cur->next   = split;
            cur->size   = size;
        }

        cur->free = 0;
        return (uint8_t *)cur + HEADER_SIZE;
    }

    /* No suitable block found — allocate enough contiguous pages from PMM to
     * satisfy this request, then retry.  A single pmm_alloc_pages() call
     * guarantees the pages are physically contiguous, so we get one big free
     * block that can cover requests larger than PAGE_SIZE. */
    size_t pages_needed = (size + HEADER_SIZE + PAGE_SIZE - 1) / PAGE_SIZE;
    void *mem = pmm_alloc_pages((uint64_t)pages_needed);
    if (!mem) return (void *)0;

    block_t *blk = (block_t *)mem;
    blk->size = pages_needed * PAGE_SIZE - HEADER_SIZE;
    blk->free = 1;
    blk->next = heap_head;
    heap_head = blk;
    goto retry;
}

void kfree(void *ptr)
{
    if (!ptr)
        return;

    block_t *blk = (block_t *)((uint8_t *)ptr - HEADER_SIZE);
    blk->free = 1;

    /* Forward coalescing: merge with consecutive free neighbours. */
    while (blk->next && blk->next->free) {
        blk->size += HEADER_SIZE + blk->next->size;
        blk->next  = blk->next->next;
    }
}
