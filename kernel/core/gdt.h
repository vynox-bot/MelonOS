#pragma once
#include <stdint.h>

/*
 * gdt.h — GDT selectors and initialisation
 *
 * GDT layout:
 *   0x00  null
 *   0x08  kernel code 64-bit  (DPL=0, L=1)
 *   0x10  kernel data         (DPL=0)
 *   0x18  user code 32-bit compat (DPL=3)  ← SYSRET compatibility slot
 *   0x20  user data           (DPL=3)
 *   0x28  user code 64-bit    (DPL=3, L=1)
 *   0x30  TSS low  (16-byte 64-bit TSS descriptor, part 1)
 *   0x38  TSS high (16-byte 64-bit TSS descriptor, part 2)
 *
 * STAR MSR uses: kernel_cs=0x08, sysret_base=0x18
 *   → SYSRET64: CS = 0x18+16 | 3 = 0x2B, SS = 0x18+8 | 3 = 0x23
 */

#define GDT_SEL_KCODE  0x08u
#define GDT_SEL_KDATA  0x10u
#define GDT_SEL_UCODE32 0x18u  /* compat placeholder */
#define GDT_SEL_UDATA  0x20u
#define GDT_SEL_UCODE  0x28u   /* 64-bit user code   */
#define GDT_SEL_TSS    0x30u

/* RPL=3 versions used in IRET frame */
#define GDT_SEL_UCODE_RPL3  (GDT_SEL_UCODE  | 3u)  /* 0x2B */
#define GDT_SEL_UDATA_RPL3  (GDT_SEL_UDATA  | 3u)  /* 0x23 */

/*
 * Install new GDT, reload all segment registers, and load the TSS.
 * Must be called after tss_init().
 */
void gdt_init(void);

/* Return pointer to the two GDT slots reserved for the TSS descriptor
 * (indices 6 and 7, i.e. offsets 0x30 and 0x38). */
uint64_t *gdt_tss_slots(void);
