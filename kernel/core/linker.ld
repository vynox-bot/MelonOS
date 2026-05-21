/*
 * linker.ld — MelonOS kernel linker script
 *
 * Links a flat 64-bit binary starting at physical/virtual address 0x100000
 * (1 MiB).  Placing the kernel above the 1 MiB mark keeps all BSS in
 * normal extended RAM and avoids the ISA legacy VGA hole (0xA0000–0xBFFFF)
 * where writes are silently discarded by the VGA adapter.
 *
 * Stage 2 identity-maps 0–4 GiB with 2 MiB huge pages, so 0x100000 is
 * accessible immediately after entering long mode.
 */

ENTRY(_start)

SECTIONS
{
    . = 0x100000;

    /* Entry stub must be the very first bytes so the bootloader
       can jump to 0x100000 and land on _start directly.         */
    .text : {
        *(.text.start)
        *(.text*)
    }

    .rodata : { *(.rodata*) *(.rdata*) }

    .data : { *(.data*) }

    .bss : {
        _bss_start = .;
        *(.bss*)
        *(COMMON)
    }

    _kernel_end = .;    /* exported symbol: first free byte after the kernel */

    /* Windows MinGW emits SEH unwind metadata; discard it — the bare-metal
       kernel has no PE exception handler infrastructure.                   */
    /DISCARD/ : {
        *(.pdata*)
        *(.xdata*)
        *(.eh_frame*)
        *(.rela*)
        *(.rel*)
    }
}
