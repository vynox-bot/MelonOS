; kernel/apps/doom_longjmp.asm
; Minimal setjmp / longjmp for MelonOS's Doom integration.
; System V AMD64 ABI (Linux x86-64).
;
; jmp_buf layout — 8 × uint64_t (64 bytes):
;   [0]   rbx
;   [8]   r12
;   [16]  r13
;   [24]  r14
;   [32]  r15
;   [40]  rbp   (caller's rbp — unchanged by setjmp since it has no prologue)
;   [48]  rsp   (caller's rsp = setjmp's rsp + 8, i.e. after ret pops retaddr)
;   [56]  rip   (return address = where execution resumes after longjmp)

bits 64
section .text

global setjmp
global longjmp

; int setjmp(uint64_t *env)  — rdi = env
; Returns 0 on direct call; returns the val passed to longjmp on resume.
setjmp:
    mov  [rdi +  0], rbx
    mov  [rdi +  8], r12
    mov  [rdi + 16], r13
    mov  [rdi + 24], r14
    mov  [rdi + 32], r15
    mov  [rdi + 40], rbp          ; save caller's rbp (we have no frame pointer ourselves)
    lea  rax, [rsp + 8]           ; caller's rsp = our rsp + 8 (ret will pop the retaddr)
    mov  [rdi + 48], rax
    mov  rax, [rsp]               ; return address sitting at the top of the stack
    mov  [rdi + 56], rax
    xor  eax, eax                 ; return 0
    ret

; void longjmp(uint64_t *env, int val)  — rdi = env, esi = val
; Never returns.
longjmp:
    mov  rbx, [rdi +  0]
    mov  r12, [rdi +  8]
    mov  r13, [rdi + 16]
    mov  r14, [rdi + 24]
    mov  r15, [rdi + 32]
    mov  rbp, [rdi + 40]
    mov  rsp, [rdi + 48]          ; restore caller's stack pointer
    ; rdi is still valid (unchanged); load return value into rax
    mov  eax, esi
    test eax, eax
    jnz  .nonzero
    mov  eax, 1                   ; longjmp(env, 0) must act as longjmp(env, 1)
.nonzero:
    jmp  qword [rdi + 56]        ; jump to the saved return address

; Mark stack as non-executable (suppresses linker warning)
section .note.GNU-stack noalloc noexec nowrite progbits
