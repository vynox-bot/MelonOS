#pragma once
#include <stdint.h>

/*
 * tss.h — 64-bit Task State Segment
 *
 * The TSS is needed for ring-3 → ring-0 stack switching on SYSCALL/interrupt.
 * RSP0 must point to the top of the *kernel* stack for the current process.
 * Update it via tss_set_rsp0() before entering user mode.
 */

/* 64-bit TSS structure (Intel SDM 7.7) */
typedef struct __attribute__((packed)) {
    uint32_t reserved0;
    uint64_t rsp0;          /* kernel stack pointer for ring-0 transitions */
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist[7];        /* IST stacks — not used */
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;    /* I/O permission bitmap offset (= sizeof TSS → no IOPM) */
} tss64_t;

/*
 * Initialise the TSS struct and write the 16-byte TSS descriptor into the
 * two GDT slots returned by gdt_tss_slots().  Must be called before gdt_init().
 */
void tss_init(void);

/* Update RSP0 (kernel stack top) for the current process. */
void tss_set_rsp0(uint64_t rsp0);
