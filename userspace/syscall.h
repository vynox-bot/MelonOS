/*
 * syscall.h — MelonOS user-space syscall interface
 *
 * Calling convention (mirrors Linux x86-64 with r10 for arg4):
 *   RAX = syscall number
 *   RDI = arg 1,  RSI = arg 2,  RDX = arg 3
 *   R10 = arg 4,  R8  = arg 5,  R9  = arg 6
 *   Return value in RAX (negative on error).
 *
 * SYSCALL clobbers RCX and R11 (hardware; the kernel saves everything else).
 */

#pragma once
#include <stdint.h>

/* ── Syscall numbers ──────────────────────────────────────────────────────── */
#define SYS_EXIT   0
#define SYS_WRITE  1
#define SYS_READ   2
#define SYS_OPEN   3
#define SYS_CLOSE  4

/* Standard file descriptors */
#define STDIN_FILENO   0
#define STDOUT_FILENO  1
#define STDERR_FILENO  2

/* ── Raw syscall helpers ──────────────────────────────────────────────────── */

static inline uint64_t _syscall1(uint64_t num, uint64_t a1)
{
    uint64_t ret;
    __asm__ volatile ("syscall"
        : "=a"(ret)
        : "a"(num), "D"(a1)
        : "rcx", "r11", "memory");
    return ret;
}

static inline uint64_t _syscall3(uint64_t num,
                                  uint64_t a1, uint64_t a2, uint64_t a3)
{
    uint64_t ret;
    __asm__ volatile ("syscall"
        : "=a"(ret)
        : "a"(num), "D"(a1), "S"(a2), "d"(a3)
        : "rcx", "r11", "memory");
    return ret;
}

/* ── Typed wrappers ───────────────────────────────────────────────────────── */

static inline __attribute__((noreturn)) void sys_exit(int code)
{
    _syscall1(SYS_EXIT, (uint64_t)(unsigned int)code);
    __builtin_unreachable();
}

static inline long sys_write(int fd, const void *buf, uint64_t len)
{
    return (long)_syscall3(SYS_WRITE,
                           (uint64_t)(unsigned int)fd,
                           (uint64_t)(uintptr_t)buf,
                           len);
}

/* ── Minimal stdio-like helpers ───────────────────────────────────────────── */

static inline int _strlen(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static inline void print(const char *s)
{
    sys_write(STDOUT_FILENO, s, (uint64_t)_strlen(s));
}

static inline void println(const char *s)
{
    print(s);
    sys_write(STDOUT_FILENO, "\n", 1);
}
