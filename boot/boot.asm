; boot.asm — MelonOS x86_64 bootloader
;
; Transition: 16-bit Real Mode → load kernel → 32-bit Protected Mode
;             → 64-bit Long Mode → jump to C kernel at 0x10000
;
; Build:  nasm -f bin -o build/boot.bin boot/boot.asm
; Run:    qemu-system-x86_64 -drive format=raw,file=melon.img

BITS 16
ORG  0x7C00

; ── GDT segment selectors ───────────────────────────────────────
CODE32          equ 0x08
DATA32          equ 0x10
CODE64          equ 0x18

; ── Page-table physical addresses (4 KiB-aligned) ──────────────
;    PML4 + PDPT + PD0..PD3 = 6 pages (0x1000–0x6FFF)
PML4            equ 0x1000
PDPT            equ 0x2000
PD0             equ 0x3000         ; covers 0 GiB – 1 GiB
PD1             equ 0x4000         ; covers 1 GiB – 2 GiB
PD2             equ 0x5000         ; covers 2 GiB – 3 GiB
PD3             equ 0x6000         ; covers 3 GiB – 4 GiB

; ── Boot info passed to the kernel (just after page tables) ─────
BOOT_INFO       equ 0x7000         ; boot_info_t struct lives here
MODE_INFO_BUF   equ 0x8000         ; temporary VBE ModeInfoBlock buffer

; ── VBE graphics mode ────────────────────────────────────────────
VBE_MODE        equ 0x115          ; 800×600×24 bpp (VESA standard mode)

; ── Kernel load target: physical 0x10000 (ES:BX = 0x1000:0x0000)
KERNEL_SEG      equ 0x1000
KERNEL_OFF      equ 0x0000
KERNEL_ADDR     equ 0x10000        ; identity-mapped virtual address

; ── How many 512-byte sectors to read for the kernel ────────────
KERNEL_SECTORS  equ 64             ; 32 KiB — room for kernel + memory manager

; ════════════════════════════════════════════════════════════════
;  16-bit Real Mode entry
; ════════════════════════════════════════════════════════════════
    ; Initialise segment registers to 0 FIRST so that all memory
    ; references below use the correct DS=0 base.
    cli
    xor  ax, ax
    mov  ds, ax
    mov  es, ax
    mov  ss, ax
    mov  sp, 0x7C00             ; stack grows down from bootloader load address

    ; Safe to store boot drive now that DS=0
    mov  [boot_drive], dl

    mov  si, msg_boot
    call print16

    ; ── Fast A20 gate (Port 0x92) ─────────────────────────────
    in   al, 0x92
    or   al, 0x02
    and  al, 0xFE               ; bit 0 = reset line; keep clear
    out  0x92, al

    ; ── VBE: query mode info into MODE_INFO_BUF (ES:DI) ──────────
    ;    ES is already 0; DI = MODE_INFO_BUF (0x8000)
    mov  ax, 0x4F01             ; GET VBE MODE INFO
    mov  cx, VBE_MODE
    mov  di, MODE_INFO_BUF
    int  0x10
    cmp  ax, 0x004F             ; AL=4F: function supported; AH=00: success
    jne  vbe_error

    ; ── VBE: activate mode (bit 14 of BX = use linear framebuffer) ──
    mov  ax, 0x4F02
    mov  bx, VBE_MODE | 0x4000
    int  0x10
    cmp  ax, 0x004F
    jne  vbe_error

    ; ── Copy relevant ModeInfoBlock fields to boot_info @ BOOT_INFO ─
    ;    ModeInfoBlock offsets (VBE 2.0):
    ;      +0x10  BytesPerScanLine  (word)
    ;      +0x12  XResolution       (word)
    ;      +0x14  YResolution       (word)
    ;      +0x19  BitsPerPixel      (byte)
    ;      +0x28  PhysBasePtr       (dword) — linear framebuffer base
    ;
    ;    boot_info layout at BOOT_INFO:
    ;      +0x00  fb_phys  (qword)
    ;      +0x08  fb_width  (dword)
    ;      +0x0C  fb_height (dword)
    ;      +0x10  fb_pitch  (dword)
    ;      +0x14  fb_bpp    (dword)

    mov  eax, [MODE_INFO_BUF + 0x28]   ; PhysBasePtr
    mov  [BOOT_INFO + 0x00], eax
    mov  dword [BOOT_INFO + 0x04], 0   ; high 32 bits = 0

    movzx eax, word [MODE_INFO_BUF + 0x12]
    mov  [BOOT_INFO + 0x08], eax       ; fb_width

    movzx eax, word [MODE_INFO_BUF + 0x14]
    mov  [BOOT_INFO + 0x0C], eax       ; fb_height

    movzx eax, word [MODE_INFO_BUF + 0x10]
    mov  [BOOT_INFO + 0x10], eax       ; fb_pitch

    movzx eax, byte [MODE_INFO_BUF + 0x19]
    mov  [BOOT_INFO + 0x14], eax       ; fb_bpp

    ; ── Reset drive controller before reading ─────────────────
    xor  ah, ah
    mov  dl, [boot_drive]
    int  0x13

    ; ── Load kernel via INT 13h AH=42h (LBA extended read) ────
    ;    LBA avoids CHS geometry assumptions entirely and works
    ;    correctly with QEMU's virtual disk for any image size.
    mov  si, dap                ; DS:SI → Disk Address Packet
    mov  ah, 0x42
    mov  dl, [boot_drive]
    int  0x13
    jc   disk_error             ; CF=1 on error

    xor  ax, ax                 ; restore ES = 0
    mov  es, ax

    ; ── Load GDT and enter 32-bit protected mode ──────────────
    lgdt [gdt.desc]

    mov  eax, cr0
    or   al,  1                 ; CR0.PE = 1
    mov  cr0, eax

    jmp  CODE32:pm_entry        ; far jump flushes instruction pipeline

; ── 16-bit BIOS teletype print — null-terminated string in SI ───
print16:
    lodsb
    test al, al
    jz   .done
    mov  ah, 0x0E
    int  0x10
    jmp  print16
.done:
    ret

; ── Disk error: print message and hang ──────────────────────────
disk_error:
    mov  si, msg_err
    call print16
.hang:
    hlt
    jmp  .hang

; ── VBE error: print message and hang ───────────────────────────
vbe_error:
    mov  si, msg_vbe_err
    call print16
.hang:
    hlt
    jmp  .hang

msg_boot     db 'MelonOS booting...', 0x0D, 0x0A, 0
msg_err      db 'ERROR: disk read failed', 0x0D, 0x0A, 0
msg_vbe_err  db 'ERROR: VBE mode not available', 0x0D, 0x0A, 0
boot_drive   db 0

; ── Disk Address Packet for INT 13h AH=42h (LBA extended read) ─
;    Must be in the boot sector so DS:SI can point to it in RM.
align 2
dap:
    db  0x10                ; packet size = 16 bytes
    db  0x00                ; reserved
    dw  KERNEL_SECTORS      ; number of 512-byte sectors to read
    dw  KERNEL_OFF          ; destination buffer offset  (0x0000)
    dw  KERNEL_SEG          ; destination buffer segment (→ 0x10000)
    dq  1                   ; LBA of first sector to read
                            ; (LBA 0 = MBR, LBA 1 = first kernel sector)

; ════════════════════════════════════════════════════════════════
;  Global Descriptor Table  (Intel SDM Vol. 3A §3.4.5)
; ════════════════════════════════════════════════════════════════
align 8
gdt:
.null:   dq 0                       ; required null descriptor
.code32: dq 0x00CF9A000000FFFF      ; 32-bit code  ring-0  G=1 D=1
.data32: dq 0x00CF92000000FFFF      ; 32-bit data  ring-0  G=1 D=1
.code64: dq 0x00AF9A000000FFFF      ; 64-bit code  ring-0  G=1 L=1 D=0
.end:

.desc:
    dw .end - gdt - 1               ; limit = table byte size − 1
    dd gdt                          ; base  = linear address of gdt

; ════════════════════════════════════════════════════════════════
;  32-bit Protected Mode
; ════════════════════════════════════════════════════════════════
BITS 32
pm_entry:
    mov  ax, DATA32
    mov  ds, ax
    mov  es, ax
    mov  fs, ax
    mov  gs, ax
    mov  ss, ax
    mov  esp, 0x90000               ; stack above our code & page tables

    ; ── Zero all 6 page-table pages: PML4+PDPT+PD0..PD3 ────────
    ;    0x1000..0x6FFF = 0x6000 bytes = 0x1800 dwords
    mov  edi, PML4
    xor  eax, eax
    mov  ecx, (0x6000 >> 2)
    rep  stosd

    ; ── PML4[0] → PDPT ──────────────────────────────────────────
    mov  dword [PML4], PDPT | 0x03

    ; ── PDPT[0..3] → PD0..PD3 (each covers 1 GiB) ──────────────
    mov  dword [PDPT + 0*8], PD0 | 0x03
    mov  dword [PDPT + 1*8], PD1 | 0x03
    mov  dword [PDPT + 2*8], PD2 | 0x03
    mov  dword [PDPT + 3*8], PD3 | 0x03

    ; ── Fill PD0..PD3 with 2048 consecutive 2 MiB huge pages ────
    ;    This identity-maps the entire 0–4 GiB physical range so
    ;    any VBE framebuffer address (wherever the BIOS placed it)
    ;    is accessible without further page-table work.
    xor  ebx, ebx                   ; physical base (increments by 2 MiB)
    mov  edi, PD0                   ; first PD entry
    mov  ecx, 2048                  ; 4 PDs × 512 entries
.fill_pd:
    mov  eax, ebx
    or   eax, 0x83                  ; P | RW | PS (2 MiB huge page)
    mov  [edi],   eax
    mov  dword [edi+4], 0           ; address < 4 GiB, so high dword = 0
    add  edi, 8
    add  ebx, 0x200000              ; advance to next 2 MiB region
    loop .fill_pd

    ; ── Enable PAE ──────────────────────────────────────────────
    mov  eax, cr4
    or   eax, (1 << 5)              ; CR4.PAE = 1
    mov  cr4, eax

    ; ── CR3 = PML4 physical address ─────────────────────────────
    mov  eax, PML4
    mov  cr3, eax

    ; ── EFER.LME = 1 ────────────────────────────────────────────
    mov  ecx, 0xC0000080
    rdmsr
    or   eax, (1 << 8)
    wrmsr

    ; ── CR0.PG = 1 → activates long mode ────────────────────────
    mov  eax, cr0
    or   eax, (1 << 31)
    mov  cr0, eax

    jmp  CODE64:lm_entry

; ════════════════════════════════════════════════════════════════
;  64-bit Long Mode — hand off to C kernel
; ════════════════════════════════════════════════════════════════
BITS 64
lm_entry:
    xor  ax, ax
    mov  ds, ax
    mov  es, ax
    mov  ss, ax
    mov  fs, ax
    mov  gs, ax

    ; Jump to kernel entry point loaded at physical/virtual 0x10000
    mov  rax, KERNEL_ADDR
    jmp  rax

; ════════════════════════════════════════════════════════════════
;  Pad to 510 bytes and append MBR boot signature
; ════════════════════════════════════════════════════════════════
times 510 - ($ - $$) db 0
dw 0xAA55
