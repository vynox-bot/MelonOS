; syscall_entry.asm — SYSCALL/SYSRET infrastructure
;
; Sets up the three MSRs that enable the SYSCALL instruction in 64-bit mode,
; then provides the low-level kernel entry stub that SYSCALL jumps to.
;
; Calling convention for user → kernel syscalls:
;   RAX = syscall number
;   RDI = arg 1
;   RSI = arg 2
;   RDX = arg 3
;   R10 = arg 4   (RCX is destroyed by SYSCALL, so Linux/our ABI uses R10)
;   R8  = arg 5
;   Return value in RAX.
;
; MSR layout:
;   EFER  0xC0000080  bit 0 (SCE) must be set
;   STAR  0xC0000081  [47:32]=kernel_CS=0x08, [63:48]=sysret_base=0x18
;                     → SYSRET64: CS=0x18+16|3=0x2B, SS=0x18+8|3=0x23
;   LSTAR 0xC0000082  64-bit SYSCALL target RIP
;   SFMASK 0xC0000084 RFLAGS bits to clear on SYSCALL entry (we clear IF=bit9)

BITS 64

global syscall_init          ; void syscall_init(void *kernel_stack_top)
global syscall_entry         ; internal — written to LSTAR
global syscall_set_kstack    ; void syscall_set_kstack(void *top)

extern syscall_dispatch      ; C: uint64_t syscall_dispatch(num,a1,a2,a3,a4)

section .bss
align 8
s_user_rsp:   resq 1        ; saved user RSP on SYSCALL entry
s_kernel_rsp: resq 1        ; kernel stack top for the running process

section .text

; ── syscall_set_kstack(void *top) ───────────────────────────────────────────
syscall_set_kstack:
    mov  [rel s_kernel_rsp], rdi
    ret

; ── syscall_init(void *kernel_stack_top) ────────────────────────────────────
; Programs all three MSRs and saves the initial kernel stack pointer.
syscall_init:
    mov  [rel s_kernel_rsp], rdi   ; initial kernel stack

    ; Enable SCE (SYSCALL Enable) in EFER
    mov  ecx, 0xC0000080           ; EFER MSR
    rdmsr
    or   eax, 1                    ; SCE = bit 0
    wrmsr

    ; STAR: kernel CS=0x08 at [47:32], sysret_base=0x18 at [63:48]
    mov  ecx, 0xC0000081           ; STAR MSR
    xor  eax, eax                  ; bits[31:0] unused in 64-bit mode
    mov  edx, 0x00180008           ; [63:48]=0x0018, [47:32]=0x0008
    wrmsr

    ; LSTAR: address of our syscall entry stub
    mov  ecx, 0xC0000082           ; LSTAR MSR
    lea  rax, [rel syscall_entry]
    mov  rdx, rax
    shr  rdx, 32                   ; high 32 bits
    wrmsr

    ; SFMASK: clear IF (bit 9) so interrupts are disabled on SYSCALL entry
    mov  ecx, 0xC0000084           ; SFMASK MSR
    mov  eax, 0x200                ; bit 9 = IF
    xor  edx, edx
    wrmsr

    ret

; ── syscall_entry ────────────────────────────────────────────────────────────
; CPU state on entry (after SYSCALL):
;   CS  = 0x08 (kernel code),  SS = 0x10 (kernel data),  CPL = 0
;   RCX = user RIP  (address to return to via SYSRET)
;   R11 = user RFLAGS (restored by SYSRET)
;   RSP = still the USER stack — must switch immediately
;   RAX = syscall number
;   RDI/RSI/RDX = args 1-3,  R10 = arg 4
;   Interrupts OFF (SFMASK cleared IF)
syscall_entry:
    ; 1. Switch to the kernel stack for this process
    mov  [rel s_user_rsp], rsp
    mov  rsp, [rel s_kernel_rsp]

    ; 2. Save user RIP and RFLAGS (needed to SYSRET back to user)
    push rcx                ; user RIP
    push r11                ; user RFLAGS

    ; 3. Save callee-saved registers (System V ABI: rbp, rbx, r12-r15)
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15

    ; 4. Shuffle into System V calling convention for syscall_dispatch:
    ;    syscall_dispatch(uint64_t num, a1, a2, a3, a4)
    ;    C ABI expects: rdi=num, rsi=a1, rdx=a2, rcx=a3, r8=a4
    ;    Current:       rax=num, rdi=a1, rsi=a2, rdx=a3, r10=a4
    mov  r8,  r10           ; arg4
    mov  rcx, rdx           ; arg3
    mov  rdx, rsi           ; arg2
    mov  rsi, rdi           ; arg1
    mov  rdi, rax           ; syscall number

    call syscall_dispatch   ; return value in RAX

    ; 5. Restore callee-saved registers
    pop  r15
    pop  r14
    pop  r13
    pop  r12
    pop  rbx
    pop  rbp

    ; 6. Restore RFLAGS and user RIP for SYSRET
    pop  r11                ; user RFLAGS
    pop  rcx                ; user RIP

    ; 7. Restore user stack
    mov  rsp, [rel s_user_rsp]

    ; 8. Return to user space (64-bit SYSRET)
    ;    CS  ← STAR[63:48]+16 | 3 = 0x2B (user code 64-bit, ring-3)
    ;    SS  ← STAR[63:48]+8  | 3 = 0x23 (user data, ring-3)
    ;    RIP ← RCX,  RFLAGS ← R11
    db 0x48, 0x0F, 0x07   ; REX.W + SYSRET (SYSRETQ)

section .note.GNU-stack noalloc noexec nowrite progbits
