#include "tss.h"
#include "gdt.h"
#include <stdint.h>

/* Single global TSS (one CPU, one ring-3 process at a time) */
static tss64_t s_tss;

/* Build a 64-bit TSS descriptor (16 bytes = two 8-byte GDT entries).
 *
 * Descriptor layout:
 *   Word 0 [15: 0]  limit[15:0]
 *   Word 1 [31:16]  base[15:0]
 *   Word 2 [39:32]  base[23:16]
 *   Word 2 [47:40]  access: P=1, DPL=0, S=0, type=0x9 (available 64-bit TSS)
 *   Word 2 [51:48]  limit[19:16]
 *   Word 2 [55:52]  flags: G=0 (byte granularity)
 *   Word 2 [63:56]  base[31:24]
 *   Word 3 [31: 0]  base[63:32]
 *   Word 3 [63:32]  reserved (0)
 */
static void make_tss_desc(uint64_t *lo, uint64_t *hi,
                          tss64_t *tss, uint32_t limit)
{
    uint64_t base = (uint64_t)(uintptr_t)tss;
    *lo = (uint64_t)(limit & 0xFFFFu)
        | ((base  & 0xFFFFu)        << 16)
        | (((base >> 16) & 0xFFu)   << 32)
        | ((uint64_t)0x89u          << 40)   /* P=1, DPL=0, S=0, type=0x9 */
        | (((uint64_t)(limit >> 16) & 0xFu) << 48)
        | (((base >> 24) & 0xFFu)   << 56);
    *hi = (base >> 32);
}

void tss_init(void)
{
    /* Point iomap_base past the end of the TSS → no I/O permission bitmap */
    s_tss.iomap_base = (uint16_t)sizeof(tss64_t);

    /* Write TSS descriptor into the two GDT slots reserved at 0x30/0x38 */
    uint64_t *slots = gdt_tss_slots();
    make_tss_desc(&slots[0], &slots[1], &s_tss,
                  (uint32_t)(sizeof(tss64_t) - 1u));
}

void tss_set_rsp0(uint64_t rsp0)
{
    s_tss.rsp0 = rsp0;
}
