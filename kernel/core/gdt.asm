; gdt.asm — Install a new GDT with ring-0/ring-3 segments and a 64-bit TSS.
;
; GDT layout (8 entries, 64 bytes):
;   0x00  null
;   0x08  kernel code 64-bit  (DPL=0, L=1, P=1, S=1, type=0xA)
;   0x10  kernel data         (DPL=0)
;   0x18  user code 32-bit    (DPL=3)  ← required slot for 64-bit SYSRET
;   0x20  user data           (DPL=3)
;   0x28  user code 64-bit    (DPL=3, L=1)
;   0x30  TSS low  (filled by tss_init() before gdt_init() is called)
;   0x38  TSS high

BITS 64

global gdt_init
global gdt_tss_slots

section .data
align 8
gdt_start:
    dq 0x0000000000000000   ; 0x00: null
    dq 0x00AF9A000000FFFF   ; 0x08: kernel code 64-bit  (P=1,DPL=0,S=1,L=1,type=0xA)
    dq 0x00CF92000000FFFF   ; 0x10: kernel data          (P=1,DPL=0,S=1,type=0x2,D=1)
    dq 0x00CFFA000000FFFF   ; 0x18: user code 32-bit compat (P=1,DPL=3,type=0xA,D=1)
    dq 0x00CFF2000000FFFF   ; 0x20: user data            (P=1,DPL=3,type=0x2,D=1)
    dq 0x00AFFA000000FFFF   ; 0x28: user code 64-bit     (P=1,DPL=3,L=1,type=0xA)
tss_slot_lo: dq 0           ; 0x30: TSS descriptor low   (filled by tss_init)
tss_slot_hi: dq 0           ; 0x38: TSS descriptor high
gdt_end:

align 2
gdtr:
    dw gdt_end - gdt_start - 1     ; limit
    dq 0                            ; base  (filled at runtime by gdt_init)

section .text

; uint64_t *gdt_tss_slots(void)
; Returns pointer to the two 8-byte TSS descriptor slots at GDT offset 0x30.
gdt_tss_slots:
    lea  rax, [rel tss_slot_lo]
    ret

; void gdt_init(void)
; Fills the GDTR base, loads the GDT, reloads all segment registers, and
; loads the TSS (selector 0x30).
gdt_init:
    ; ── Patch GDTR base with the actual runtime address ─────────────────
    lea  rax, [rel gdt_start]
    lea  rcx, [rel gdtr + 2]
    mov  [rcx], rax

    ; ── Load the new GDT ─────────────────────────────────────────────────
    lgdt [rel gdtr]

    ; ── Reload CS via a far return (the only reliable way in 64-bit mode)
    lea  rax, [rel .flush_cs]
    push 0x08               ; new kernel CS
    push rax
    retfq                   ; far return: pops RIP then CS

.flush_cs:
    ; ── Reload data/stack segment registers ─────────────────────────────
    mov  ax, 0x10           ; kernel data selector
    mov  ds, ax
    mov  es, ax
    mov  ss, ax
    xor  eax, eax           ; FS and GS = 0 (not used for per-CPU data yet)
    mov  fs, ax
    mov  gs, ax

    ; ── Load TSS ─────────────────────────────────────────────────────────
    mov  ax, 0x30
    ltr  ax

    ret

; Non-executable stack marker
section .note.GNU-stack noalloc noexec nowrite progbits
