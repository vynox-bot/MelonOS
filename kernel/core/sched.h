#pragma once
#include <stdint.h>

/*
 * sched.h — Preemptive round-robin scheduler
 *
 * Two levels of context switching:
 *   1. Timer IRQ (PIT IRQ0, vector 32): preempts the running task, saves the
 *      full register context on the task's kernel stack, picks the next READY
 *      task, and restores its context (pop + iretq).
 *   2. sched_exit(): called by process_do_exit() when a user task calls
 *      sys_exit.  Marks the task DEAD and switches directly to the next READY
 *      task (skips saving the current context since we are exiting).
 *
 * Stack frame layout (lowest address first, i.e. RSP points at rax):
 *
 *   RSP+  0  rax  \
 *   RSP+  8  rbx   |
 *   RSP+ 16  rcx   |  15 general-purpose registers
 *   RSP+ 24  rdx   |  (saved/restored by sched_asm.asm handlers)
 *   RSP+ 32  rsi   |
 *   RSP+ 40  rdi   |
 *   RSP+ 48  rbp   |
 *   RSP+ 56  r8    |
 *   RSP+ 64  r9    |
 *   RSP+ 72  r10   |
 *   RSP+ 80  r11   |
 *   RSP+ 88  r12   |
 *   RSP+ 96  r13   |
 *   RSP+104  r14   |
 *   RSP+112  r15  /
 *   RSP+120  RIP    \
 *   RSP+128  CS      |  CPU interrupt frame (5 qwords, always present in
 *   RSP+136  RFLAGS  |  64-bit mode even for same-privilege interrupts)
 *   RSP+144  RSP     |
 *   RSP+152  SS     /
 *
 * A newly-spawned user task has this frame pre-filled on its kernel stack
 * with CS=0x2B / SS=0x23 (ring-3 selectors) and IF=1 in RFLAGS, so the
 * first time the scheduler switches to it the iretq lands in ring-3 at the
 * ELF entry point with the correct user stack.
 */

#define SCHED_MAX_TASKS  16

typedef enum {
    TASK_READY   = 0,
    TASK_RUNNING = 1,
    TASK_DEAD    = 2,
} task_state_t;

typedef struct task {
    uint64_t     kernel_rsp;    /* saved kernel-stack pointer (context on stack) */
    void        *kstack_top;    /* top of kernel stack (for TSS RSP0)            */
    uint64_t     kstack_pages;  /* pages in kernel stack (0 = do not free)       */
    void        *ustack_base;   /* base of user stack  (NULL = none)             */
    uint64_t     ustack_pages;  /* pages in user stack (0 = do not free)         */
    int          pid;
    int          exit_code;
    task_state_t state;
    char         name[32];      /* display name (ELF basename or "Kernel")       */
} task_t;

/*
 * Snapshot of a single task for safe use outside sched.c.
 * Filled by sched_list() with interrupts disabled.
 */
typedef struct {
    int          pid;
    task_state_t state;
    char         name[32];
} task_info_t;

/* Initialise the scheduler.  Must be called once before sched_spawn(). */
void    sched_init(void);

/*
 * Create a ring-3 user task.
 *   entry       – user-space RIP (ELF entry point)
 *   user_rsp    – user-space RSP (top of user stack, 16-byte aligned)
 *   kstack_top  – top of the already-allocated kernel stack
 *   kstack_pages – page count of kstack (passed back to PMM on exit)
 *   ustack_base  – base of user stack allocation
 *   ustack_pages – page count of ustack
 * Returns the new task_t *, or NULL if the task table is full.
 * 'name' is the display name shown in the task manager (e.g., ELF filename).
 */
task_t *sched_spawn(uint64_t entry, uint64_t user_rsp,
                    void *kstack_top, uint64_t kstack_pages,
                    void *ustack_base, uint64_t ustack_pages,
                    const char *name);

/*
 * Called by process_do_exit() when a user task calls sys_exit().
 * Marks the current task as DEAD, frees its stacks, and switches
 * to the next READY task.  Does not return.
 */
void    sched_exit(int code) __attribute__((noreturn));

/*
 * Called from the timer IRQ handler (sched_asm.asm).
 * Saves current_rsp into the running task, picks the next READY task,
 * updates TSS RSP0 and the SYSCALL kernel stack if switching to a user task,
 * and returns the new kernel RSP (or current_rsp if no switch).
 */
uint64_t sched_tick_asm(uint64_t current_rsp);

/* ── Assembly helpers (sched_asm.asm) ────────────────────────────────────── */

/* Switch to a task whose context is fully on the stack at new_rsp.
 * Pops all 15 GPRs then iretq.  Does not return. */
void sched_switch_to_asm(uint64_t new_rsp) __attribute__((noreturn));

/* ── Task introspection ──────────────────────────────────────────────────── */

/*
 * Copy a snapshot of all non-DEAD tasks into out[].  Returns the number of
 * entries written (always <= max_count).  Safe to call from anywhere.
 */
int sched_list(task_info_t *out, int max_count);

/*
 * Terminate a user task by PID.  Cannot kill pid 0 (kernel).
 * Marks the task DEAD and frees both stacks.
 * Returns 0 on success, -1 if pid is not found or is already dead.
 */
int sched_kill(int pid);
