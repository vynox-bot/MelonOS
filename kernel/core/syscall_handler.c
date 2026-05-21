#include "syscall_handler.h"
#include "process.h"
#include "terminal.h"
#include "console.h"
#include <stdint.h>

/* ── Bounds-check a user pointer ─────────────────────────────────────────── */
/*
 * Very basic sanity check: reject NULL and kernel-only addresses.
 * We don't yet have per-process page tables so we can't do a proper
 * page-walk; this just catches obvious bad calls.
 * User ELF code lives at ≥ 0x10000000 (256 MiB), stacks anywhere below 512 MiB.
 * The kernel lives at 0x100000–~30 MiB.  We reject the kernel range.
 */
static int ptr_ok(uint64_t addr, uint64_t len)
{
    if (addr == 0 || len == 0)
        return 0;
    /* Reject overlap with kernel image region (1 MiB – 32 MiB). */
    if (addr < 0x02000000ULL && addr + len > 0x00100000ULL)
        return 0;
    /* Reject anything above the 512 MiB PMM_END we manage. */
    if (addr + len > 0x20000000ULL)
        return 0;
    return 1;
}

/* ── sys_exit ─────────────────────────────────────────────────────────────── */
static uint64_t sys_exit(int code)
{
    process_do_exit(code);   /* noreturn */
}

/* ── sys_write ────────────────────────────────────────────────────────────── */
static uint64_t sys_write(int fd, uint64_t buf_addr, uint64_t len)
{
    if (fd != FD_STDOUT && fd != FD_STDERR)
        return (uint64_t)-1;
    if (!ptr_ok(buf_addr, len))
        return (uint64_t)-1;
    if (len > 65536u)
        len = 65536u;

    if (console_is_active())
        console_write((const char *)buf_addr, (int)len);
    else
        terminal_write((const char *)buf_addr, (int)len);
    return len;
}

/* ── Dispatcher ───────────────────────────────────────────────────────────── */
uint64_t syscall_dispatch(uint64_t num,
                          uint64_t a1, uint64_t a2,
                          uint64_t a3, uint64_t a4)
{
    (void)a4;
    switch (num) {
    case SYS_EXIT:  return sys_exit((int)a1);
    case SYS_WRITE: return sys_write((int)a1, a2, a3);
    case SYS_READ:  return 0;   /* not yet implemented */
    default:        return (uint64_t)-1;
    }
}
