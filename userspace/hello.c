/*
 * hello.c — First MelonOS user-space program
 *
 * Compile with:  make -C userspace
 * Install with:  make           (copies hello.elf into assets/fs/apps/)
 * Run in OS:     exec /apps/hello.elf   (in the terminal)
 */

#include "syscall.h"

int main(void)
{
    println("Hello from user space!");
    println("MelonOS ring-3 ELF process is running.");
    println("sys_write and sys_exit both work.");
    return 0;
}
