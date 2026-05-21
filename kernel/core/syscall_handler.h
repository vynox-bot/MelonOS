#pragma once
#include <stdint.h>

/* ── Syscall numbers ──────────────────────────────────────────────────────── */
#define SYS_EXIT   0
#define SYS_WRITE  1
#define SYS_READ   2
#define SYS_OPEN   3
#define SYS_CLOSE  4

/* Standard file descriptors */
#define FD_STDIN   0
#define FD_STDOUT  1
#define FD_STDERR  2

/*
 * C-side syscall dispatcher — called from syscall_entry.asm.
 * Returns the syscall result in RAX (negative errno on error).
 */
uint64_t syscall_dispatch(uint64_t num,
                          uint64_t a1, uint64_t a2,
                          uint64_t a3, uint64_t a4);
