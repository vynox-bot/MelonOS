; sched_asm.asm — Low-level context-switch helpers for the preemptive scheduler.
;
; Register context layout on the kernel stack (RSP points at rax):
;
;   RSP+  0  rax  \
;   RSP+  8  rbx   |
;   RSP+ 16  rcx   |  15 GPRs (saved / restored by this file's routines)
;   RSP+ 24  rdx   |
;   RSP+ 32  rsi   |
;   RSP+ 40  rdi   |
;   RSP+ 48  rbp   |
;   RSP+ 56  r8    |
;   RSP+ 64  r9    |
;   RSP+ 72  r10   |
;   RSP+ 80  r11   |
;   RSP+ 88  r12   |
;   RSP+ 96  r13   |
;   RSP+104  r14   |
;   RSP+112  r15  /
;   RSP+120  RIP    \  CPU interrupt frame (always present in 64-bit mode,
;   RSP+128  CS      |  even for same-privilege interrupts: the CPU always
;   RSP+136  RFLAGS  |  pushes SS/RSP even when not changing privilege).
;   RSP+144  RSP     |
;   RSP+152  SS     /

BITS 64

global timer_irq_handler    ; replaces irq_stub_32 — full context-switch on PIT tick
global sched_switch_to_asm  ; void sched_switch_to_asm(uint64_t new_rsp) noreturn

extern sched_tick_asm       ; uint64_t sched_tick_asm(uint64_t current_rsp)

section .text

; ── timer_irq_handler ────────────────────────────────────────────────────────
; Handles PIT IRQ0 (vector 32).  Saves all 15 GPRs on the current kernel
; stack, sends EOI, calls sched_tick_asm() to (possibly) switch tasks, then
; restores registers and iretq.
;
; The CPU already pushed the 5-qword interrupt frame (RIP/CS/RFLAGS/RSP/SS)
; before we enter.  After our 15 pushes the total is 20 × 8 = 160 bytes.
;
; Alignment note: from ring-3 TSS RSP0 is always 16-byte aligned, and
; 160 bytes keeps that alignment.  From ring-0 the alignment may vary;
; we round RSP down to 16 before the C call (safe because sched_tick_asm
; gets the pre-alignment RSP via RDI, and we switch to the returned value
; directly afterwards).
timer_irq_handler:
    ; ── Save all GPRs ────────────────────────────────────────────────────
    push r15
    push r14
    push r13
    push r12
    push r11
    push r10
    push r9
    push r8
    push rbp
    push rdi
    push rsi
    push rdx
    push rcx
    push rbx
    push rax

    ; ── EOI to master PIC (IRQ0 is on master, no slave needed) ───────────
    mov  al, 0x20
    out  0x20, al

    ; ── Call sched_tick_asm(current_rsp) → new_rsp ───────────────────────
    ; RDI = context base (RSP after all pushes, before any alignment fix)
    mov  rdi, rsp

    ; Align RSP to 16 bytes for the C ABI before the call instruction.
    ; (160 bytes are already pushed; from ring-3 this is guaranteed aligned;
    ;  from ring-0 we may be off by 8 — round down to be safe.)
    and  rsp, ~0xF

    call sched_tick_asm          ; returns new_rsp (or current_rsp) in rax

    ; ── Switch to the returned context (may be a different task's stack) ──
    mov  rsp, rax

    ; ── Restore GPRs ─────────────────────────────────────────────────────
    pop  rax
    pop  rbx
    pop  rcx
    pop  rdx
    pop  rsi
    pop  rdi
    pop  rbp
    pop  r8
    pop  r9
    pop  r10
    pop  r11
    pop  r12
    pop  r13
    pop  r14
    pop  r15

    iretq                        ; restores RIP/CS/RFLAGS/RSP/SS

; ── sched_switch_to_asm ──────────────────────────────────────────────────────
; void sched_switch_to_asm(uint64_t new_rsp) — noreturn
;
; RDI = new_rsp: pointer to a saved context (15 GPRs + 5-qword iretq frame).
; Sets RSP = new_rsp, pops all GPRs, then iretq.
; Used by sched_exit() to jump directly to the next task's saved context
; without saving the current (exiting) task's state.
sched_switch_to_asm:
    mov  rsp, rdi

    pop  rax
    pop  rbx
    pop  rcx
    pop  rdx
    pop  rsi
    pop  rdi
    pop  rbp
    pop  r8
    pop  r9
    pop  r10
    pop  r11
    pop  r12
    pop  r13
    pop  r14
    pop  r15

    iretq

section .note.GNU-stack noalloc noexec nowrite progbits
