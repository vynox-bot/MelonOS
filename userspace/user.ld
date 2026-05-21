/* user.ld — Linker script for MelonOS user-space ELF64 static executables
 *
 * Load address 0x10000000 (256 MiB) — well past the kernel binary
 * (~1–30 MiB) and the PMM bitmap.  The bootloader identity-maps 0–4 GiB,
 * so virtual == physical for all addresses used here.
 */

ENTRY(_start)

SECTIONS
{
    . = 0x10000000;

    .text   : { *(.text*)   }
    .rodata : { *(.rodata*) }

    . = ALIGN(4096);
    .data   : { *(.data*)   }

    .bss : {
        _bss_start = .;
        *(.bss*)
        *(COMMON)
        _bss_end = .;
    }

    . = ALIGN(4096);
    _end = .;

    /* Discard debug info and exception tables */
    /DISCARD/ : {
        *(.eh_frame*)
        *(.note*)
        *(.comment*)
    }
}
