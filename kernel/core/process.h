#pragma once
#include <stdint.h>

/*
 * process.h — Ring-3 process management (preemptive scheduler)
 *
 * process_exec() is non-blocking: it loads an ELF, creates a scheduler task,
 * and returns immediately.  The PIT timer (vector 32) preempts the kernel
 * event loop and gives slices to the user process.  When the user calls
 * sys_exit(), process_do_exit() draws the console exit banner and hands
 * control back to the kernel via sched_exit().
 */

/*
 * Load and spawn an ELF64 binary from the VFS (non-blocking).
 * Returns 0 on success, -1 on load/allocation failure.
 * On success the process runs concurrently; on failure the caller should
 * call console_end(-1) to show the error in the console window.
 */
int process_exec(const char *vfs_path);

/*
 * Called by the syscall handler when the user process calls sys_exit().
 * Draws the console exit banner (if a console is active) and delegates
 * to sched_exit() which frees stacks and iretqs to the next task.
 * Does not return.
 */
void process_do_exit(int code) __attribute__((noreturn));

/* ── Legacy assembly helpers (process_asm.asm) — kept but no longer called ── */
int  proc_save_kreturn(void);
void proc_restore_kreturn(void) __attribute__((noreturn));
void process_enter_user(uint64_t user_rip, uint64_t user_rsp)
     __attribute__((noreturn));

