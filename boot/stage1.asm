; stage1.asm — MelonOS Stage 1 Bootloader (MBR, exactly 512 bytes)
;
; Sole job: load stage2 from LBA 1 into 0x7E00 and jump to it.
; All VBE / protected-mode / long-mode work lives in stage2.
;
; Disk layout:
;   LBA  0        : stage1 (this file, 1 sector)
;   LBA  1 .. 8   : stage2 (8 sectors = 4 KiB)
;   LBA  9 .. N   : kernel (sector count generated at build time)

BITS 16
ORG  0x7C00

STAGE2_SEG      equ 0x07E0         ; segment for  0x07E0:0x0000 = 0x7E00
STAGE2_OFF      equ 0x0000
STAGE2_SECTORS  equ 8

; ── Set up segments and stack ────────────────────────────────────
    cli
    xor  ax, ax
    mov  ds, ax
    mov  es, ax
    mov  ss, ax
    mov  sp, 0x7000             ; stack below 0x7E00 where stage2 will live
    sti

    mov  [boot_drive], dl       ; DS=0, safe to store now

    ; ── Reset disk controller ────────────────────────────────────
    xor  ah, ah
    int  0x13

    ; ── Load stage2 via INT 13h AH=42h (LBA read) ───────────────
    mov  si, dap
    mov  ah, 0x42
    mov  dl, [boot_drive]
    int  0x13
    jc   .err

    ; ── Transfer control to stage2 (far jump to 0x0000:0x7E00) ──
    mov  dl, [boot_drive]       ; pass boot drive in DL
    jmp  0x0000:0x7E00

.err:
    mov  si, msg_err
.print:
    lodsb
    test al, al
    jz   .hang
    mov  ah, 0x0E
    int  0x10
    jmp  .print
.hang:
    hlt
    jmp  .hang

; ── Data ─────────────────────────────────────────────────────────
msg_err     db 'Stage1: disk error', 0x0D, 0x0A, 0
boot_drive  db 0

align 2
dap:
    db  0x10                    ; packet size
    db  0x00                    ; reserved
    dw  STAGE2_SECTORS          ; sectors to read
    dw  STAGE2_OFF              ; destination offset
    dw  STAGE2_SEG              ; destination segment
    dq  1                       ; LBA start (right after MBR)

; ── Pad to 510 bytes + boot signature ────────────────────────────
times 510 - ($ - $$) db 0
dw 0xAA55
