#pragma once
#include <stdint.h>

/*
 * boot_info.h — framebuffer parameters filled in by the bootloader
 *
 * The bootloader stores this struct at physical address BOOT_INFO_PHYS
 * immediately after calling INT 10h/AX=4F01h (VBE Get Mode Info) and
 * INT 10h/AX=4F02h (VBE Set Mode).  Since the full 0–4 GiB physical
 * range is identity-mapped by the time the kernel runs, the kernel
 * can read the struct and dereference fb_phys directly.
 *
 * Memory layout (at BOOT_INFO_PHYS = 0x7000):
 *   +0x00  fb_phys   uint64_t  physical base address of linear framebuffer
 *   +0x08  fb_width  uint32_t  horizontal resolution in pixels
 *   +0x0C  fb_height uint32_t  vertical resolution in pixels
 *   +0x10  fb_pitch  uint32_t  bytes per scanline (≥ width × bpp/8)
 *   +0x14  fb_bpp    uint32_t  bits per pixel (24 for VBE mode 0x115)
 */

#define BOOT_INFO_PHYS  0x7000UL

typedef struct __attribute__((packed)) {
    uint64_t fb_phys;
    uint32_t fb_width;
    uint32_t fb_height;
    uint32_t fb_pitch;
    uint32_t fb_bpp;
} boot_info_t;

static inline const boot_info_t *get_boot_info(void)
{
    return (const boot_info_t *)BOOT_INFO_PHYS;
}
