#include "pmm.h"

/*
 * Bitmap storage: 1536 pages → 1536 bits → 24 uint64_t words (192 bytes).
 * Placed in BSS so it is zeroed automatically (0 = free).
 */
#define BITMAP_WORDS  ((PMM_PAGES + 63) / 64)  /* 248 words = 1984 bytes */
static uint64_t bitmap[BITMAP_WORDS];

/* Exported by the linker script — first byte after the kernel binary. */
extern uint8_t _kernel_end[];

/* ── Bit helpers ─────────────────────────────────────────────────────────── */

static inline void bit_set(uint64_t idx)
{
    bitmap[idx / 64] |=  (1ULL << (idx % 64));
}

static inline void bit_clr(uint64_t idx)
{
    bitmap[idx / 64] &= ~(1ULL << (idx % 64));
}

static inline int bit_tst(uint64_t idx)
{
    return !!(bitmap[idx / 64] & (1ULL << (idx % 64)));
}

/* ── Public API ──────────────────────────────────────────────────────────── */

void pmm_init(void)
{
    /*
     * BSS is already zeroed so all pages start free.
     * Mark every page from PMM_BASE up to just past _kernel_end as used so
     * the heap allocator never hands out memory occupied by the kernel binary
     * (text, rodata, data, bss — including any embedded WAD arrays).
     */
    uint64_t kend = (uint64_t)(uintptr_t)_kernel_end;
    /* Round up to the next 4 KiB page boundary. */
    kend = (kend + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);

    for (uint64_t addr = PMM_BASE; addr < kend && addr < PMM_END; addr += PAGE_SIZE) {
        uint64_t i = (addr - PMM_BASE) / PAGE_SIZE;
        bit_set(i);
    }
}

void *pmm_alloc_page(void)
{
    for (uint64_t i = 0; i < PMM_PAGES; i++) {
        if (!bit_tst(i)) {
            bit_set(i);
            return (void *)(PMM_BASE + i * PAGE_SIZE);
        }
    }
    return (void *)0;   /* out of physical memory */
}

void *pmm_alloc_pages(uint64_t n)
{
    if (n == 0 || n > PMM_PAGES) return (void *)0;
    for (uint64_t i = 0; i <= PMM_PAGES - n; i++) {
        uint64_t j;
        for (j = 0; j < n; j++) {
            if (bit_tst(i + j)) break;
        }
        if (j == n) {
            for (uint64_t k = 0; k < n; k++)
                bit_set(i + k);
            return (void *)(PMM_BASE + i * PAGE_SIZE);
        }
    }
    return (void *)0;   /* no contiguous run found */
}

void pmm_free_page(void *phys)
{
    uint64_t addr = (uint64_t)phys;
    if (addr < PMM_BASE || addr >= PMM_END)
        return;
    uint64_t idx = (addr - PMM_BASE) / PAGE_SIZE;
    bit_clr(idx);
}

void pmm_free_n_pages(void *phys, uint64_t n)
{
    uint64_t addr = (uint64_t)phys;
    if (addr < PMM_BASE || addr >= PMM_END || n == 0)
        return;
    uint64_t idx = (addr - PMM_BASE) / PAGE_SIZE;
    for (uint64_t i = 0; i < n && idx + i < PMM_PAGES; i++)
        bit_clr(idx + i);
}

uint64_t pmm_free_pages(void)
{
    uint64_t free = 0;
    for (uint64_t i = 0; i < PMM_PAGES; i++)
        if (!bit_tst(i))
            free++;
    return free;
}

uint64_t pmm_used_pages(void)
{
    return PMM_PAGES - pmm_free_pages();
}

uint64_t pmm_total_pages(void)
{
    return PMM_PAGES;
}
