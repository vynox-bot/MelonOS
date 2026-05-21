; process_asm.asm — Low-level helpers for ring-3 process launch and exit.
;
; proc_save_kreturn / proc_restore_kreturn implement a minimal setjmp/longjmp
; that lets the kernel save its call-frame before entering user mode and
; restore it cleanly when a user process calls sys_exit().

BITS 64

global proc_save_kreturn      ; int  proc_save_kreturn(void)   — returns 0 first time, 1 on restore
global proc_restore_kreturn   ; void proc_restore_kreturn(void) — noreturn: restores saved frame
global process_enter_user     ; void process_enter_user(uint64_t rip, uint64_t rsp)

section .bss
align 8
; Saved kernel context (callee-saved registers + RSP + return address).
; 8 × 8 = 64 bytes.
s_kreturn:
    .rbp: resq 1
    .rbx: resq 1
    .r12: resq 1
    .r13: resq 1
    .r14: resq 1
    .r15: resq 1
    .rsp: resq 1   ; kernel RSP after the call to proc_save_kreturn returns
    .rip: resq 1   ; return address (instruction after the call)

section .text

; ── int proc_save_kreturn(void) ──────────────────────────────────────────────
; Saves all callee-saved registers and the return address/RSP.
; Returns 0 on the direct call.
; When proc_restore_kreturn() is later called (from sys_exit), execution
; "reappears" at the call site with return value 1.
proc_save_kreturn:
    pop  rax                       ; pop return address (RSP now = pre-call value)

    mov  [rel s_kreturn.rbp], rbp
    mov  [rel s_kreturn.rbx], rbx
    mov  [rel s_kreturn.r12], r12
    mov  [rel s_kreturn.r13], r13
    mov  [rel s_kreturn.r14], r14
    mov  [rel s_kreturn.r15], r15
    mov  [rel s_kreturn.rsp], rsp  ; RSP after return address was popped
    mov  [rel s_kreturn.rip], rax  ; return address

    xor  eax, eax                  ; return 0 ("first call")
    jmp  [rel s_kreturn.rip]       ; tail-return via the saved address

; ── void proc_restore_kreturn(void) — noreturn ───────────────────────────────
; Restores the kernel context saved by proc_save_kreturn().
; Appears to the original caller as proc_save_kreturn() returning 1.
proc_restore_kreturn:
    mov  rbp, [rel s_kreturn.rbp]
    mov  rbx, [rel s_kreturn.rbx]
    mov  r12, [rel s_kreturn.r12]
    mov  r13, [rel s_kreturn.r13]
    mov  r14, [rel s_kreturn.r14]
    mov  r15, [rel s_kreturn.r15]
    mov  rsp, [rel s_kreturn.rsp]  ; restore original kernel stack
    mov  eax, 1                    ; return value = 1 ("restored")
    jmp  [rel s_kreturn.rip]       ; jump to the saved return address

; ── void process_enter_user(uint64_t user_rip, uint64_t user_rsp) ────────────
; Performs an IRET to ring-3, launching the user process.  Never returns to
; the caller; the process eventually calls sys_exit() which calls
; proc_restore_kreturn() to resume the kernel.
;
; rdi = user RIP (entry point)
; rsi = user RSP (top of user stack)
;
; IRET frame layout (CPU pops in this order, so push in reverse):
;   [rsp+0]  RIP    ← popped first
;   [rsp+8]  CS
;   [rsp+16] RFLAGS
;   [rsp+24] RSP (user)
;   [rsp+32] SS     ← popped last
process_enter_user:
    push 0x23                      ; user SS  (GDT_SEL_UDATA | 3)
    push rsi                       ; user RSP
    push 0x202                     ; RFLAGS: IF=1 (bit9), reserved bit1=1
    push 0x2B                      ; user CS  (GDT_SEL_UCODE | 3)
    push rdi                       ; user RIP
    iretq

section .note.GNU-stack noalloc noexec nowrite progbits
