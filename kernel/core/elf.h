#pragma once
#include <stdint.h>

/*
 * elf.h — Minimal ELF64 static-executable loader
 *
 * Loads all PT_LOAD segments from a VFS file into the current (identity-mapped)
 * address space.  Works because the bootloader identity-maps 0–4 GiB, so
 * virtual == physical for every address we deal with.
 *
 * Only static ELF64 EM_X86_64 executables are supported (ET_EXEC or ET_DYN
 * with no shared libraries).  No relocations are applied for ET_DYN.
 */

typedef struct {
    uint64_t entry;      /* program entry point */
    uint64_t load_base;  /* lowest PT_LOAD p_vaddr */
    uint64_t load_end;   /* highest PT_LOAD p_vaddr + p_memsz */
} elf_image_t;

/*
 * Load a static ELF64 from VFS path into memory.
 * Returns 1 on success (out is populated), 0 on any error.
 */
int elf_load(const char *vfs_path, elf_image_t *out);
