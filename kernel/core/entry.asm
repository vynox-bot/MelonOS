; entry.asm — 64-bit kernel entry point
;
; The bootloader jumps here (0x100000) immediately after entering long mode.
; This stub sets up a clean stack and calls the C kernel_main().

BITS 64

global _start
extern kernel_main
extern _bss_start
extern _kernel_end

; Mark stack as non-executable (suppresses linker warning)
section .note.GNU-stack noalloc noexec nowrite progbits

; ── Dedicated kernel bootstrap stack ────────────────────────────────────────
; Placed in .bss so it lives AFTER all .text/.rodata/.data sections (i.e.
; well past the 29 MB Doom engine code and embedded WAD).  Using a fixed
; low address like 0xA0000 would land inside .text and corrupt machine code
; the first time anything is pushed onto the stack.
section .bss
    alignb 16
kernel_stack_bottom:
    resb 131072             ; 128 KiB bootstrap stack
kernel_stack_top:

section .text.start         ; linker script places this section first
_start:
    cli                     ; disable interrupts — no IDT yet; any IRQ = triple fault
    ; ── Zero BSS (C guarantees static storage is zero-initialised) ────────
    ; Must be done before calling any C code.  Use REP STOSQ — no stack
    ; needed since STOSQ only touches RDI/RCX/RAX.
    lea  rdi, [rel _bss_start]
    lea  rcx, [rel _kernel_end]
    sub  rcx, rdi           ; byte count
    add  rcx, 7
    shr  rcx, 3             ; round up to 8-byte chunks
    xor  eax, eax           ; value = 0 (xor eax,eax zero-extends to rax)
    rep  stosq

    ; Point RSP at the top of the dedicated BSS stack.
    ; Use LEA (RIP-relative) rather than MOV imm64 so the correct *physical*
    ; address is computed at run time regardless of the ELF/PE VMA offset.
    lea  rsp, [rel kernel_stack_top]

    ; x86-64 System V ABI requires RSP to be 16-byte aligned before
    ; a call instruction (which pushes 8 bytes). Align to 16 first.
    and  rsp, ~0xF

    ; ── Enable SSE / SSE2 ───────────────────────────────────────────────
    ; Doom code is compiled without -mno-sse so it emits SSE2 instructions
    ; for floating-point.  Without these bits the CPU raises #NM / #UD on
    ; the very first SSE instruction, causing a triple fault.
    ;
    ; 1. Clear CR0.EM (bit 2)  — do not emulate x87; use hardware FPU/SSE
    ; 2. Set   CR0.MP (bit 1)  — monitor coprocessor (needed with TS)
    ; 3. Clear CR0.TS (bit 3)  — clear "task switched" (no lazy FPU save yet)
    mov  rax, cr0
    and  rax, ~((1 << 2) | (1 << 3))   ; clear EM and TS
    or   rax,  (1 << 1)                  ; set MP
    mov  cr0, rax
    ;
    ; 4. Set CR4.OSFXSR    (bit 9)  — enable FXSAVE/FXRSTOR
    ; 5. Set CR4.OSXMMEXCPT (bit 10) — enable #XF SIMD FP exceptions
    mov  rax, cr4
    or   rax, (1 << 9) | (1 << 10)
    mov  cr4, rax

    call kernel_main

    ; kernel_main should never return, but halt safely if it does.
.hang:
    cli
    hlt
    jmp  .hang
