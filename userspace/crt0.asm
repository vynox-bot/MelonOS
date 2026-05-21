; crt0.asm — C runtime startup stub for MelonOS user-space ELFs
;
; The kernel enters here (via IRET) with RSP pointing to the top of the
; user stack and interrupts enabled.  We call main() then sys_exit().

BITS 64

global _start
extern main

section .text
_start:
    ; Stack is already 16-byte aligned by the kernel.
    ; Push a fake return address (0) so main's stack frame sees a valid caller.
    push 0

    ; Call main with no arguments.
    xor edi, edi     ; argc = 0
    xor esi, esi     ; argv = NULL

    call main

    ; main() returned — call sys_exit(return_value).
    ; SYS_EXIT = 0, arg1 (exit code) = EAX return value → move to EDI.
    mov  edi, eax    ; exit code
    xor  eax, eax    ; syscall number 0 = SYS_EXIT
    syscall

    ; Should never reach here, but hang safely.
.hang:
    jmp .hang

section .note.GNU-stack noalloc noexec nowrite progbits
