; stage2.asm -- MelonOS Stage 2 Bootloader
;
; Loaded at 0x7E00 by stage1.
; Performs: A20, VBE mode setup, 32-bit PM entry,
;           ATA PIO kernel load, page tables, LM entry.
;
; Disk layout:
;   LBA  0      : stage1 (1 sector)
;   LBA  1..8   : stage2 (8 sectors)
;   LBA  9..N   : kernel

BITS 16
ORG  0x7E00

; -- GDT segment selectors ------------------------------------------
CODE32          equ 0x08
DATA32          equ 0x10
CODE64          equ 0x18

; -- Page-table physical addresses ----------------------------------
PML4            equ 0x1000
PDPT            equ 0x2000
PD0             equ 0x3000
PD1             equ 0x4000
PD2             equ 0x5000
PD3             equ 0x6000

; -- Boot info / VBE buffer addresses ------------------------------
BOOT_INFO       equ 0x7000
MODE_INFO_BUF   equ 0x9000

; -- VBE mode candidates (tried in order) --------------------------
VBE_MODE_1      equ 0x115       ; 800x600x24
VBE_MODE_2      equ 0x118       ; 1024x768x24
VBE_MODE_3      equ 0x114       ; 800x600x16 (fallback)

; -- Kernel layout -------------------------------------------------
KERNEL_ADDR     equ 0x100000
KERNEL_LBA      equ 9
%include "kernel_load.inc"

; -- ATA Primary IDE controller ports ------------------------------
ATA_DATA        equ 0x1F0
ATA_SECT_CNT    equ 0x1F2
ATA_LBA_LO      equ 0x1F3
ATA_LBA_MID     equ 0x1F4
ATA_LBA_HI      equ 0x1F5
ATA_DRIVE       equ 0x1F6
ATA_CMD         equ 0x1F7       ; write=command read=status

; ==================================================================
;  16-bit Real Mode entry
; ==================================================================
    cli
    xor  ax, ax
    mov  ds, ax
    mov  es, ax
    mov  ss, ax
    mov  sp, 0x7000
    sti

    mov  [boot_drive], dl

    ; -- Fast A20 (Port 0x92) ------------------------------------
    in   al, 0x92
    or   al, 0x02
    and  al, 0xFE
    out  0x92, al

    ; -- VBE: try modes in order ---------------------------------
    mov  word [vbe_chosen], VBE_MODE_1
.try_vbe:
    mov  ax, 0x4F01
    mov  cx, [vbe_chosen]
    mov  di, MODE_INFO_BUF
    int  0x10
    cmp  ax, 0x004F
    jne  .next_mode

    ; confirm linear-framebuffer bit (bit 7 of ModeAttributes at +0)
    test byte [MODE_INFO_BUF], 0x80
    jz   .next_mode

    ; activate with linear FB flag (bit 14)
    mov  ax, 0x4F02
    mov  bx, [vbe_chosen]
    or   bx, 0x4000
    int  0x10
    cmp  ax, 0x004F
    je   .vbe_ok

.next_mode:
    cmp  word [vbe_chosen], VBE_MODE_1
    jne  .try2
    mov  word [vbe_chosen], VBE_MODE_2
    jmp  .try_vbe
.try2:
    cmp  word [vbe_chosen], VBE_MODE_2
    jne  vbe_error
    mov  word [vbe_chosen], VBE_MODE_3
    jmp  .try_vbe

.vbe_ok:
    ; -- Copy ModeInfoBlock -> boot_info @ 0x7000 ----------------
    mov  eax, [MODE_INFO_BUF + 0x28]
    mov  [BOOT_INFO + 0x00], eax        ; fb_phys low 32 bits
    mov  dword [BOOT_INFO + 0x04], 0    ; fb_phys high 32 bits

    movzx eax, word [MODE_INFO_BUF + 0x12]
    mov  [BOOT_INFO + 0x08], eax        ; fb_width

    movzx eax, word [MODE_INFO_BUF + 0x14]
    mov  [BOOT_INFO + 0x0C], eax        ; fb_height

    movzx eax, word [MODE_INFO_BUF + 0x10]
    mov  [BOOT_INFO + 0x10], eax        ; fb_pitch

    movzx eax, byte [MODE_INFO_BUF + 0x19]
    mov  [BOOT_INFO + 0x14], eax        ; fb_bpp

    ; -- Enter 32-bit protected mode. Kernel loaded from there. --
    cli
    lgdt [gdt.desc]
    mov  eax, cr0
    or   al, 1
    mov  cr0, eax
    jmp  CODE32:pm_entry

; -- Error handlers -----------------------------------------------
vbe_error:
    mov  si, msg_vbe
    call print16
.hang:
    hlt
    jmp  .hang

print16:
    lodsb
    test al, al
    jz   .done
    mov  ah, 0x0E
    int  0x10
    jmp  print16
.done:
    ret

; -- Data ---------------------------------------------------------
msg_vbe     db  "ERROR: VBE not available", 0x0D, 0x0A, 0
boot_drive  db  0
vbe_chosen  dw  0

; -- GDT ----------------------------------------------------------
align 8
gdt:
.null:   dq 0
.code32: dq 0x00CF9A000000FFFF
.data32: dq 0x00CF92000000FFFF
.code64: dq 0x00AF9A000000FFFF
.end:
.desc:
    dw .end - gdt - 1
    dd gdt


; ==================================================================
;  32-bit Protected Mode
;  1. Load kernel via ATA PIO (primary IDE, LBA28, single-sector)
;  2. Build identity page tables (2 MiB huge pages, 0-4 GiB)
;  3. Enable long mode and jump to kernel at KERNEL_ADDR
; ==================================================================
BITS 32
pm_entry:
    mov  ax, DATA32
    mov  ds, ax
    mov  es, ax
    mov  fs, ax
    mov  gs, ax
    mov  ss, ax
    mov  esp, 0x90000

    ; -- Clear VBE framebuffer to black --------------------------
    ;    Done BEFORE the ATA PIO load so the ~2-second kernel-load
    ;    window shows a clean black screen instead of VRAM noise.
    ;    fb_phys is at BOOT_INFO+0x00 (0x7000), pitch at +0x10,
    ;    height at +0x0C — all written by the real-mode VBE code.
    cld
    mov  edi, [0x7000]          ; fb_phys (low 32 bits)
    test edi, edi
    jz   .skip_fb_clear
    mov  ecx, [0x7010]          ; fb_pitch (bytes per scanline)
    mov  eax, [0x700C]          ; fb_height (rows)
    imul ecx, eax               ; total bytes = pitch * height
    shr  ecx, 2                 ; convert to dword count
    xor  eax, eax
    rep  stosd                  ; zero the framebuffer (DF=0 from CLD above)
.skip_fb_clear:

    ; -- ATA PIO kernel load -------------------------------------
    ;    Uses primary IDE (ports 0x1F0-0x1F7), LBA28 mode.
    ;    Reads KERNEL_SECTORS sectors from LBA KERNEL_LBA
    ;    directly to physical KERNEL_ADDR.
    ;    rep insw writes to ES:[EDI]; ES = DATA32 (flat 4 GiB).
    mov  esi, KERNEL_LBA
    mov  edi, KERNEL_ADDR
    mov  ecx, KERNEL_SECTORS
    cld

.ata_next:
    ; Poll BSY=0 (status bit 7)
    mov  dx, ATA_CMD
.bsy_poll:
    in   al, dx
    test al, 0x80
    jnz  .bsy_poll

    ; Select master drive, LBA mode, LBA bits [27:24]
    mov  eax, esi
    shr  eax, 24
    and  al, 0x0F
    or   al, 0xE0              ; LBA mode, drive 0
    mov  dx, ATA_DRIVE
    out  dx, al

    ; Sector count = 1
    mov  dx, ATA_SECT_CNT
    mov  al, 1
    out  dx, al

    ; LBA[7:0]
    mov  eax, esi
    mov  dx, ATA_LBA_LO
    out  dx, al
    ; LBA[15:8]
    shr  eax, 8
    mov  dx, ATA_LBA_MID
    out  dx, al
    ; LBA[23:16]
    shr  eax, 8
    mov  dx, ATA_LBA_HI
    out  dx, al

    ; Issue READ SECTORS command (0x20)
    mov  dx, ATA_CMD
    mov  al, 0x20
    out  dx, al

    ; Poll until BSY=0 and DRQ=1
.drq_poll:
    in   al, dx
    test al, 0x80              ; BSY still set?
    jnz  .drq_poll
    test al, 0x08              ; DRQ set?
    jz   .drq_poll

    ; Read 256 words (512 bytes) from ATA data port -> ES:[EDI]
    ; Use EBP to save the outer sector counter instead of the stack.
    ; The stack at 0x90000 would be overwritten when the ATA PIO loop
    ; loads sector 511 to 0x8FE00-0x8FFFF, clobbering [0x8FFFC].
    mov  ebp, ecx
    mov  ecx, 256
    mov  dx, ATA_DATA
    rep  insw
    mov  ecx, ebp

    inc  esi                   ; advance LBA
    dec  ecx
    jnz  .ata_next

    ; -- Zero 6 page-table pages (PML4+PDPT+PD0..PD3) -----------
    mov  edi, PML4
    xor  eax, eax
    mov  ecx, (0x6000 >> 2)
    rep  stosd

    ; -- Wire PML4 -> PDPT -> PD0..PD3 (P|RW|U/S at every level) ------
    mov  dword [PML4], PDPT | 0x07

    mov  dword [PDPT + 0*8], PD0 | 0x07
    mov  dword [PDPT + 1*8], PD1 | 0x07
    mov  dword [PDPT + 2*8], PD2 | 0x07
    mov  dword [PDPT + 3*8], PD3 | 0x07

    ; -- Identity-map 0-4 GiB with 2 MiB huge pages (P|RW|U/S|PS) -----
    xor  ebx, ebx
    mov  edi, PD0
    mov  ecx, 2048
.fill_pd:
    mov  eax, ebx
    or   eax, 0x87             ; P | RW | U/S | PS
    mov  [edi],     eax
    mov  dword [edi+4], 0
    add  edi, 8
    add  ebx, 0x200000
    loop .fill_pd

    ; -- Enable PAE (CR4 bit 5) ----------------------------------
    mov  eax, cr4
    or   eax, (1 << 5)
    mov  cr4, eax

    ; -- CR3 = PML4 ----------------------------------------------
    mov  eax, PML4
    mov  cr3, eax

    ; -- EFER.LME = 1 (MSR 0xC0000080 bit 8) --------------------
    mov  ecx, 0xC0000080
    rdmsr
    or   eax, (1 << 8)
    wrmsr

    ; -- CR0.PG = 1 -> activate long mode -----------------------
    mov  eax, cr0
    or   eax, (1 << 31)
    mov  cr0, eax

    jmp  CODE64:lm_entry

; ==================================================================
;  64-bit Long Mode -> jump to C kernel
; ==================================================================
BITS 64
lm_entry:
    xor  ax, ax
    mov  ds, ax
    mov  es, ax
    mov  ss, ax
    mov  fs, ax
    mov  gs, ax

    mov  rax, KERNEL_ADDR
    jmp  rax

; -- Pad entire stage2 to exactly 8 sectors ----------------------
times 8*512 - ($ - $$) db 0
