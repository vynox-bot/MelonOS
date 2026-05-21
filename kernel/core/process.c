#include "process.h"
#include "sched.h"
#include "elf.h"
#include "tss.h"
#include "pmm.h"
#include "console.h"
#include <stdint.h>

/* Defined in syscall_entry.asm */
extern void syscall_set_kstack(void *top);

#define USER_STACK_PAGES  16u   /* 64 KiB user stack  */
#define KSTACK_PAGES       8u   /* 32 KiB kernel stack */

/*
 * process_exec — load and spawn a ring-3 ELF process (non-blocking).
 *
 * Returns 0 on success, -1 on load or allocation failure.  The process runs
 * concurrently with the kernel's event loop; when it calls sys_exit(),
 * process_do_exit() is invoked which draws the exit banner and switches back
 * to the kernel task.
 */
int process_exec(const char *vfs_path)
{
    /* ── 1. Load ELF ──────────────────────────────────────────────────── */
    elf_image_t img;
    if (!elf_load(vfs_path, &img))
        return -1;

    /* ── 2. Allocate user stack ───────────────────────────────────────── */
    void *ustack = pmm_alloc_pages(USER_STACK_PAGES);
    if (!ustack)
        return -1;
    /* Stack grows down: start RSP at the very top, aligned to 16. */
    uint64_t user_rsp = ((uint64_t)(uintptr_t)ustack
                         + USER_STACK_PAGES * PAGE_SIZE) & ~0xFULL;

    /* ── 3. Allocate kernel stack for this process ───────────────────── */
    void *kstack = pmm_alloc_pages(KSTACK_PAGES);
    if (!kstack) {
        pmm_free_n_pages(ustack, USER_STACK_PAGES);
        return -1;
    }
    void *kstack_top = (uint8_t *)kstack + KSTACK_PAGES * PAGE_SIZE;

    /* ── 4. Derive display name from ELF path basename ──────────────────── */
    /* e.g. "0:/apps/hello.app" → "hello.app" */
    const char *name = vfs_path;
    for (const char *p = vfs_path; *p; p++)
        if (*p == '/') name = p + 1;

    /* ── 5. Spawn the task (pre-fills kstack for first iretq to ring-3) ─ */
    task_t *task = sched_spawn(img.entry, user_rsp,
                               kstack_top, KSTACK_PAGES,
                               ustack,     USER_STACK_PAGES,
                               name);
    if (!task) {
        pmm_free_n_pages(ustack, USER_STACK_PAGES);
        pmm_free_n_pages(kstack, KSTACK_PAGES);
        return -1;
    }

    /*
     * The task is now READY.  The PIT timer (vector 32 → timer_irq_handler)
     * will preempt the kernel's event loop and switch to this task on the
     * next tick.  process_exec() returns immediately so the kernel UI stays
     * responsive while the user process runs.
     */
    return 0;
}

/*
 * process_do_exit — called by sys_exit() from syscall_dispatch().
 *
 * Draws the console exit banner, then delegates to sched_exit() which
 * frees the stacks and switches to the next READY task.  Does not return.
 */
void process_do_exit(int code)
{
    /* Show the exit banner in the console window (if one is open). */
    if (console_is_active())
        console_end(code);

    sched_exit(code);   /* noreturn: frees stacks, iretq to next task */
}

