#include "sched.h"
#include "tss.h"
#include "pmm.h"
#include <stdint.h>
#include <stddef.h>

/* Defined in syscall_entry.asm */
extern void syscall_set_kstack(void *top);

/* ── Task table ─────────────────────────────────────────────────────────── */
static task_t s_tasks[SCHED_MAX_TASKS];
static int    s_ntasks = 0;   /* number of live task slots */
static int    s_cur    = 0;   /* index of currently running task */

/* ── sched_init ──────────────────────────────────────────────────────────── */
void sched_init(void)
{
    task_t *k      = &s_tasks[0];
    k->kernel_rsp  = 0;         /* filled on first timer preemption      */
    k->kstack_top  = NULL;      /* kernel bootstrap stack — never freed  */
    k->kstack_pages = 0;
    k->ustack_base  = NULL;
    k->ustack_pages = 0;
    k->pid         = 0;
    k->exit_code   = 0;
    k->state       = TASK_RUNNING;
    /* Name the kernel task */
    const char *kname = "Kernel";
    int ni = 0;
    while (ni < 31 && kname[ni]) { k->name[ni] = kname[ni]; ni++; }
    k->name[ni] = '\0';
    s_ntasks = 1;
    s_cur    = 0;
}

/* ── sched_spawn ─────────────────────────────────────────────────────────── */
task_t *sched_spawn(uint64_t entry, uint64_t user_rsp,
                    void *kstack_top, uint64_t kstack_pages,
                    void *ustack_base, uint64_t ustack_pages,
                    const char *name)
{
    /* Find a free slot (slot 0 is always the kernel task) */
    int idx = -1;
    for (int i = 1; i < SCHED_MAX_TASKS; i++) {
        if (i >= s_ntasks || s_tasks[i].state == TASK_DEAD) {
            idx = i;
            break;
        }
    }
    if (idx < 0)
        return NULL;
    if (idx >= s_ntasks)
        s_ntasks = idx + 1;

    task_t *t = &s_tasks[idx];

    /*
     * Pre-fill the kernel stack so that sched_switch_to_asm() (or the timer
     * IRQ restorer) can pop 15 GPRs + iretq straight into ring-3.
     *
     * Stack layout, lowest addr first (RSP will point at rax):
     *
     *   [kstack_top-160] rax = 0    \
     *   [kstack_top-152] rbx = 0     |
     *   [kstack_top-144] rcx = 0     |  15 GPRs (all zero for a fresh task)
     *   [kstack_top-136] rdx = 0     |
     *   [kstack_top-128] rsi = 0     |
     *   [kstack_top-120] rdi = 0     |
     *   [kstack_top-112] rbp = 0     |
     *   [kstack_top-104] r8  = 0     |
     *   [kstack_top- 96] r9  = 0     |
     *   [kstack_top- 88] r10 = 0     |
     *   [kstack_top- 80] r11 = 0     |
     *   [kstack_top- 72] r12 = 0     |
     *   [kstack_top- 64] r13 = 0     |
     *   [kstack_top- 56] r14 = 0     |
     *   [kstack_top- 48] r15 = 0    /
     *   [kstack_top- 40] RIP    = entry     \
     *   [kstack_top- 32] CS     = 0x2B       |  CPU iretq frame
     *   [kstack_top- 24] RFLAGS = 0x202 (IF) |  (ring-3 selectors, IF=1)
     *   [kstack_top- 16] RSP    = user_rsp   |
     *   [kstack_top-  8] SS     = 0x23      /
     *
     * Pushes are in reverse (high-to-low) order relative to the layout.
     */
    uint64_t *sp = (uint64_t *)kstack_top;

    /* iretq frame (pop order: RIP first, SS last — so push SS first) */
    *--sp = 0x23;        /* SS       */
    *--sp = user_rsp;    /* RSP      */
    *--sp = 0x202;       /* RFLAGS   */
    *--sp = 0x2B;        /* CS       */
    *--sp = entry;       /* RIP      */

    /* 15 GPRs (pop rax first — push rax last) */
    *--sp = 0;           /* r15 */
    *--sp = 0;           /* r14 */
    *--sp = 0;           /* r13 */
    *--sp = 0;           /* r12 */
    *--sp = 0;           /* r11 */
    *--sp = 0;           /* r10 */
    *--sp = 0;           /* r9  */
    *--sp = 0;           /* r8  */
    *--sp = 0;           /* rbp */
    *--sp = 0;           /* rdi */
    *--sp = 0;           /* rsi */
    *--sp = 0;           /* rdx */
    *--sp = 0;           /* rcx */
    *--sp = 0;           /* rbx */
    *--sp = 0;           /* rax */

    t->kernel_rsp  = (uint64_t)(uintptr_t)sp;   /* = kstack_top - 160 */
    t->kstack_top  = kstack_top;
    t->kstack_pages = kstack_pages;
    t->ustack_base  = ustack_base;
    t->ustack_pages = ustack_pages;
    t->pid         = idx;
    t->exit_code   = 0;
    t->state       = TASK_READY;

    /* Copy display name (no stdlib — manual loop) */
    if (name) {
        int i = 0;
        while (i < 31 && name[i]) { t->name[i] = name[i]; i++; }
        t->name[i] = '\0';
    } else {
        t->name[0] = '?'; t->name[1] = '\0';
    }

    return t;
}

/* ── sched_tick_asm ──────────────────────────────────────────────────────── */
/*
 * Called from the timer IRQ handler (sched_asm.asm) with interrupts off.
 * Saves current_rsp into the running task, round-robins to the next READY
 * task, and returns the new kernel RSP (or current_rsp if no switch needed).
 */
uint64_t sched_tick_asm(uint64_t current_rsp)
{
    if (s_ntasks <= 1)
        return current_rsp;   /* only the kernel task — nothing to switch to */

    task_t *cur = &s_tasks[s_cur];
    cur->kernel_rsp = current_rsp;

    /* Voluntarily relinquish CPU if still RUNNING */
    if (cur->state == TASK_RUNNING)
        cur->state = TASK_READY;

    /* Round-robin: find next READY task (skipping DEAD slots) */
    int next_idx = -1;
    for (int i = 1; i <= s_ntasks; i++) {
        int idx = (s_cur + i) % s_ntasks;
        if (s_tasks[idx].state == TASK_READY) {
            next_idx = idx;
            break;
        }
    }

    if (next_idx < 0) {
        /* No other READY task — keep running current */
        cur->state = TASK_RUNNING;
        return current_rsp;
    }

    /* Switch to next task */
    s_cur = next_idx;
    task_t *next = &s_tasks[next_idx];
    next->state = TASK_RUNNING;

    /* Update kernel-entry stack pointers for ring-3 tasks */
    if (next->kstack_top) {
        tss_set_rsp0((uint64_t)(uintptr_t)next->kstack_top);
        syscall_set_kstack(next->kstack_top);
    }

    return next->kernel_rsp;
}

/* ── sched_exit ──────────────────────────────────────────────────────────── */
void sched_exit(int code)
{
    task_t *cur = &s_tasks[s_cur];
    cur->state    = TASK_DEAD;
    cur->exit_code = code;

    /* Free user stack (we are still on the kernel stack — safe) */
    if (cur->ustack_base && cur->ustack_pages)
        pmm_free_n_pages(cur->ustack_base, cur->ustack_pages);

    /* Find next READY task */
    int next_idx = -1;
    for (int i = 0; i < s_ntasks; i++) {
        if (i != s_cur && s_tasks[i].state == TASK_READY) {
            next_idx = i;
            break;
        }
    }
    if (next_idx < 0) {
        /* Fallback: wake kernel task (task 0) */
        s_tasks[0].state = TASK_READY;
        next_idx = 0;
    }

    s_cur = next_idx;
    task_t *next = &s_tasks[next_idx];
    next->state = TASK_RUNNING;

    if (next->kstack_top) {
        tss_set_rsp0((uint64_t)(uintptr_t)next->kstack_top);
        syscall_set_kstack(next->kstack_top);
    }

    /*
     * Free our kernel stack.  We are about to leave it permanently via
     * sched_switch_to_asm().  The call instruction will push a return
     * address on this stack, but since sched_switch_to_asm() is noreturn
     * and immediately moves RSP to the new task's stack, the freed pages
     * are never read again after the switch.  Interrupts are off (SFMASK
     * cleared IF on SYSCALL entry), so no concurrent reallocation occurs.
     */
    if (cur->kstack_pages) {
        void *kbase = (uint8_t *)cur->kstack_top
                      - cur->kstack_pages * (uint64_t)PAGE_SIZE;
        pmm_free_n_pages(kbase, cur->kstack_pages);
    }

    sched_switch_to_asm(next->kernel_rsp);   /* noreturn */
}

/* ── sched_list ──────────────────────────────────────────────────────────── */
/*
 * Copy a snapshot of all non-DEAD tasks into out[].
 * Returns the number of entries written.
 */
int sched_list(task_info_t *out, int max_count)
{
    __asm__ volatile ("cli");
    int n = 0;
    for (int i = 0; i < s_ntasks && n < max_count; i++) {
        if (s_tasks[i].state == TASK_DEAD)
            continue;
        out[n].pid   = s_tasks[i].pid;
        out[n].state = s_tasks[i].state;
        int j = 0;
        while (j < 31 && s_tasks[i].name[j]) {
            out[n].name[j] = s_tasks[i].name[j];
            j++;
        }
        out[n].name[j] = '\0';
        n++;
    }
    __asm__ volatile ("sti");
    return n;
}

/* ── sched_kill ──────────────────────────────────────────────────────────── */
/*
 * Terminate a user task by PID (cannot kill pid 0).
 * Must be called from the kernel task (task 0) — the target is READY, not
 * currently on the CPU, so its stacks can be freed immediately.
 */
int sched_kill(int pid)
{
    if (pid == 0)
        return -1;   /* refuse to kill the kernel task */

    __asm__ volatile ("cli");

    for (int i = 1; i < s_ntasks; i++) {
        if (s_tasks[i].pid != pid || s_tasks[i].state == TASK_DEAD)
            continue;

        s_tasks[i].state     = TASK_DEAD;
        s_tasks[i].exit_code = -9;   /* SIGKILL-equivalent */

        /* Free user stack */
        if (s_tasks[i].ustack_base && s_tasks[i].ustack_pages) {
            pmm_free_n_pages(s_tasks[i].ustack_base, s_tasks[i].ustack_pages);
            s_tasks[i].ustack_base  = NULL;
            s_tasks[i].ustack_pages = 0;
        }

        /* Free kernel stack */
        if (s_tasks[i].kstack_top && s_tasks[i].kstack_pages) {
            void *kbase = (uint8_t *)s_tasks[i].kstack_top
                          - s_tasks[i].kstack_pages * (uint64_t)PAGE_SIZE;
            pmm_free_n_pages(kbase, s_tasks[i].kstack_pages);
            s_tasks[i].kstack_pages = 0;
        }

        __asm__ volatile ("sti");
        return 0;
    }

    __asm__ volatile ("sti");
    return -1;   /* not found */
}
