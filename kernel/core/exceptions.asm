; exceptions.asm — Minimal x86-64 IDT for CPU exceptions (vectors 0-31)
;
; Sets up an Interrupt Descriptor Table that catches exceptions and calls
; a C handler: void exception_handler_c(int vec, uint64_t ec, uint64_t rip,
;                                        uint64_t cs, uint64_t ret_addr)
; where ret_addr = *(old_rsp) = return address from the bad call instruction.
; In 64-bit mode the CPU always saves RSP/SS on the exception frame even for
; same-privilege faults; we dereference old_rsp in exc_common to get ret_addr.
;
; The kernel CS selector inherited from the bootloader is 0x18 (.code64).

BITS 64

global idt_init
extern exception_handler_c
extern timer_irq_handler   ; sched_asm.asm — full context-switch timer handler

; ── IDT storage (48 entries × 16 bytes = 768 bytes) ────────────────────────
section .bss
align 16
idt:    resb 768                ; 48 × 16-byte gate descriptors (0-31 CPU, 32-47 IRQ)
idt_end:

section .data
align 2
idt_desc:
    dw  767                     ; limit = 768 - 1  (48 entries)
    dq  idt                     ; base (filled in by idt_init at run time)

section .text

; ── idt_set_gate(idx, handler_addr) — write one IDT entry ──────────────────
; Uses CS selector 0x08 (64-bit kernel code segment — valid after gdt_init()).
; Type = 0x8E = interrupt gate (64-bit), DPL=0, P=1.
;
;  Gate descriptor layout (16 bytes):
;   [15: 0]  offset[15:0]
;   [31:16]  CS selector
;   [39:32]  IST=0, reserved=0
;   [47:40]  type=0x8E (P=1, DPL=0, type=1110)
;   [63:48]  offset[31:16]
;   [95:64]  offset[63:32]
;  [127:96]  reserved (zero)
;
; rdi = entry index, rsi = handler address
%macro SET_GATE 2
    mov  rdi, %1
    lea  rsi, [rel %2]
    call idt_set_gate_fn
%endmacro

idt_set_gate_fn:
    ; rdi = index, rsi = handler addr
    imul rdi, rdi, 16           ; byte offset = index * 16
    lea  rax, [rel idt]
    add  rax, rdi               ; rax = &idt[index]

    mov  rdx, rsi               ; handler addr
    mov  word [rax + 0],  dx    ; offset[15:0]
    mov  word [rax + 2],  0x08  ; CS selector (kernel code, our GDT slot 1)
    mov  byte [rax + 4],  0     ; IST = 0
    mov  byte [rax + 5],  0x8E  ; P=1, DPL=0, type=0xE (64-bit int gate)
    shr  rdx, 16
    mov  word [rax + 6],  dx    ; offset[31:16]
    shr  rdx, 16
    mov  dword [rax + 8],  edx  ; offset[63:32]
    mov  dword [rax + 12], 0    ; reserved
    ret

; ── idt_init ─────────────────────────────────────────────────────────────────
idt_init:
    ; Patch the IDT base address into the descriptor (idt is in BSS, so the
    ; address isn't known at assemble time in NASM RIP-relative mode).
    lea  rax, [rel idt]
    mov  [rel idt_desc + 2], rax

    SET_GATE  0, exc_stub_0
    SET_GATE  1, exc_stub_1
    SET_GATE  2, exc_stub_2
    SET_GATE  3, exc_stub_3
    SET_GATE  4, exc_stub_4
    SET_GATE  5, exc_stub_5
    SET_GATE  6, exc_stub_6
    SET_GATE  7, exc_stub_7
    SET_GATE  8, exc_stub_8     ; double fault (has error code)
    SET_GATE  9, exc_stub_9
    SET_GATE 10, exc_stub_10    ; invalid TSS (has error code)
    SET_GATE 11, exc_stub_11    ; segment not present (has error code)
    SET_GATE 12, exc_stub_12    ; stack segment fault (has error code)
    SET_GATE 13, exc_stub_13    ; general protection fault (has error code)
    SET_GATE 14, exc_stub_14    ; page fault (has error code)
    SET_GATE 15, exc_stub_15
    SET_GATE 16, exc_stub_16
    SET_GATE 17, exc_stub_17    ; alignment check (has error code)
    SET_GATE 18, exc_stub_18
    SET_GATE 19, exc_stub_19
    SET_GATE 20, exc_stub_20
    SET_GATE 21, exc_stub_21    ; control protection exception
    SET_GATE 22, exc_stub_22
    SET_GATE 23, exc_stub_23
    SET_GATE 24, exc_stub_24
    SET_GATE 25, exc_stub_25
    SET_GATE 26, exc_stub_26
    SET_GATE 27, exc_stub_27
    SET_GATE 28, exc_stub_28
    SET_GATE 29, exc_stub_29
    SET_GATE 30, exc_stub_30
    SET_GATE 31, exc_stub_31

    ; ── Remap 8259 PIC: IRQ0-7 → vectors 32-39, IRQ8-15 → 40-47 ────────────
    ; Master PIC init
    mov  al, 0x11 ; ICW1: init + ICW4
    out  0x20, al
    mov  al, 0x11
    out  0xA0, al
    ; ICW2: vector offsets
    mov  al, 0x20 ; master → vector 32
    out  0x21, al
    mov  al, 0x28 ; slave  → vector 40
    out  0xA1, al
    ; ICW3: cascade wiring
    mov  al, 0x04 ; master: slave on IRQ2 (bit 2)
    out  0x21, al
    mov  al, 0x02 ; slave: cascade identity = 2
    out  0xA1, al
    ; ICW4: 8086 mode
    mov  al, 0x01
    out  0x21, al
    mov  al, 0x01
    out  0xA1, al
    ; OCW1: unmask all IRQs (allow all hardware interrupts)
    mov  al, 0x00
    out  0x21, al
    out  0xA1, al

    ; ── IRQ gates (vectors 32–47) ────────────────────────────────────────────
    SET_GATE 32, timer_irq_handler   ; PIT IRQ0 → full context-switch handler
    SET_GATE 33, irq_stub_33
    SET_GATE 34, irq_stub_34
    SET_GATE 35, irq_stub_35
    SET_GATE 36, irq_stub_36
    SET_GATE 37, irq_stub_37
    SET_GATE 38, irq_stub_38
    SET_GATE 39, irq_stub_39
    SET_GATE 40, irq_stub_40
    SET_GATE 41, irq_stub_41
    SET_GATE 42, irq_stub_42
    SET_GATE 43, irq_stub_43
    SET_GATE 44, irq_stub_44
    SET_GATE 45, irq_stub_45
    SET_GATE 46, irq_stub_46
    SET_GATE 47, irq_stub_47

    lidt [rel idt_desc]
    ret

; ── Exception stubs ──────────────────────────────────────────────────────────
; Exceptions WITHOUT error code: push a dummy 0 to keep the stack frame uniform.
; Exceptions WITH error code: CPU already pushed it; just fall through.
;
; After the stubs, stack layout (relative to RSP after pushes):
;   +0   vector number
;   +8   error code (0 if none)
;   +16  RIP
;   +24  CS
;   +32  RFLAGS
;   +40  RSP (old)
;   +48  SS

%macro EXC_NO_EC 1
exc_stub_%1:
    push qword 0            ; dummy error code
    push qword %1           ; vector number
    jmp  exc_common
%endmacro

%macro EXC_HAS_EC 1
exc_stub_%1:
    push qword %1           ; vector number (EC already on stack)
    jmp  exc_common
%endmacro

; Vectors that push an error code:
;   8 (DF), 10 (TS), 11 (NP), 12 (SS), 13 (GP), 14 (PF), 17 (AC), 21 (CP)

EXC_NO_EC   0
EXC_NO_EC   1
EXC_NO_EC   2
EXC_NO_EC   3
EXC_NO_EC   4
EXC_NO_EC   5
EXC_NO_EC   6
EXC_NO_EC   7
EXC_HAS_EC  8
EXC_NO_EC   9
EXC_HAS_EC 10
EXC_HAS_EC 11
EXC_HAS_EC 12
EXC_HAS_EC 13
EXC_HAS_EC 14
EXC_NO_EC  15
EXC_NO_EC  16
EXC_HAS_EC 17
EXC_NO_EC  18
EXC_NO_EC  19
EXC_NO_EC  20
EXC_HAS_EC 21
EXC_NO_EC  22
EXC_NO_EC  23
EXC_NO_EC  24
EXC_NO_EC  25
EXC_NO_EC  26
EXC_NO_EC  27
EXC_NO_EC  28
EXC_NO_EC  29
EXC_NO_EC  30
EXC_NO_EC  31

; ── Hardware IRQ stubs (vectors 32–47, mapped from PIC) ──────────────────────
; Each stub sends End-Of-Interrupt to the PIC(s) and irets.
; IRQ 0–7  → master PIC (0x20) EOI to port 0x20
; IRQ 8–15 → slave  PIC (0xA0) EOI to both 0xA0 and 0x20

%macro IRQ_MASTER 1          ; %1 = vector (32..39)
irq_stub_%1:
    push rax
    mov  al, 0x20            ; EOI command
    out  0x20, al            ; master PIC
    pop  rax
    iretq
%endmacro

%macro IRQ_SLAVE 1           ; %1 = vector (40..47)
irq_stub_%1:
    push rax
    mov  al, 0x20            ; EOI command
    out  0xA0, al            ; slave PIC
    out  0x20, al            ; master PIC (cascade)
    pop  rax
    iretq
%endmacro

; irq_stub_32 removed — replaced by timer_irq_handler in sched_asm.asm
IRQ_MASTER 33
IRQ_MASTER 34
IRQ_MASTER 35
IRQ_MASTER 36
IRQ_MASTER 37
IRQ_MASTER 38
IRQ_MASTER 39
IRQ_SLAVE  40
IRQ_SLAVE  41
IRQ_SLAVE  42
IRQ_SLAVE  43
IRQ_SLAVE  44
IRQ_SLAVE  45
IRQ_SLAVE  46
IRQ_SLAVE  47

; ── Common exception handler ─────────────────────────────────────────────────
; Stack (RSP+0 = top):
;   [rsp+ 0] vector  (pushed by stub)
;   [rsp+ 8] error_code
;   [rsp+16] rip
;   [rsp+24] cs
;   [rsp+32] rflags
;   [rsp+40] rsp (pre-exception)
;   [rsp+48] ss

exc_common:
    ; Save caller-saved registers (C ABI: we can clobber rax, rcx, rdx, rsi, rdi, r8-r11)
    push rax
    push rcx
    push rdx
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11

    ; Arguments to exception_handler_c(int vec, uint64_t ec, uint64_t rip,
    ;                                   uint64_t cs, uint64_t caller)
    ;   rdi = vec, rsi = error_code, rdx = rip, rcx = cs, r8 = caller
    ;
    ; Stack offsets after the 9 register pushes (same-privilege, no-EC path):
    ;   saved r11  at [rsp+0]
    ;   saved r10  at [rsp+8]
    ;   saved r9   at [rsp+16]
    ;   saved r8   at [rsp+24]
    ;   saved rdi  at [rsp+32]
    ;   saved rsi  at [rsp+40]
    ;   saved rdx  at [rsp+48]
    ;   saved rcx  at [rsp+56]
    ;   saved rax  at [rsp+64]
    ;   vector     at [rsp+72]
    ;   error_code at [rsp+80]
    ;   rip        at [rsp+88]  (CPU-pushed faulting RIP)
    ;   cs         at [rsp+96]  (CPU-pushed CS)
    ;   rflags     at [rsp+104] (CPU-pushed RFLAGS)
    ;   old_rsp    at [rsp+112] (CPU-pushed RSP before exception; in 64-bit
    ;                            mode the CPU always saves RSP/SS even for
    ;                            same-privilege exceptions)
    ;   ss         at [rsp+120] (CPU-pushed SS)
    ;
    ; For a crash via `call fn` where fn=bad_ptr:
    ;   old_rsp = RSP after `call` pushed the return address
    ;   *(old_rsp) = return address (the instruction after the bad call)

    mov  edi, [rsp + 72]        ; vector (int)
    mov  rsi, [rsp + 80]        ; error_code
    mov  rdx, [rsp + 88]        ; rip (faulting address)
    mov  rcx, [rsp + 96]        ; cs
    mov  r8,  [rsp + 112]       ; old_rsp (RSP at exception time; in 64-bit
                                ;  mode the CPU always saves RSP/SS even for
                                ;  same-privilege faults)
    mov  r9,  rsp               ; frame pointer: &saved_r11[0] on the stack

    ; Stack alignment: original RSP was 16-byte aligned.  CPU pushed 24 bytes
    ; (RFLAGS/CS/RIP, no privilege change), stub pushed 16 bytes, 9 reg pushes
    ; = 72 bytes.  Total shift = 112 bytes ≡ 0 (mod 16).  So before this CALL
    ; RSP % 16 == 0 → ABI-correct.
    call exception_handler_c

    ; If the C handler returns (shouldn't happen), halt.
.spin:
    cli
    hlt
    jmp .spin

; Non-executable stack note
section .note.GNU-stack noalloc noexec nowrite progbits
