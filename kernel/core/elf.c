#include "elf.h"
#include "vfs.h"
#include <stdint.h>

/* ── ELF64 structures ─────────────────────────────────────────────────────── */

typedef struct __attribute__((packed)) {
    uint8_t  e_ident[16];   /* magic, class, data, version, OS/ABI         */
    uint16_t e_type;        /* ET_EXEC=2, ET_DYN=3                         */
    uint16_t e_machine;     /* EM_X86_64=0x3E                              */
    uint32_t e_version;
    uint64_t e_entry;       /* virtual entry point                         */
    uint64_t e_phoff;       /* program-header table file offset            */
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} elf64_hdr_t;

typedef struct __attribute__((packed)) {
    uint32_t p_type;    /* PT_LOAD=1          */
    uint32_t p_flags;   /* PF_X|PF_R|PF_W     */
    uint64_t p_offset;  /* offset in file      */
    uint64_t p_vaddr;   /* virtual address     */
    uint64_t p_paddr;   /* physical (ignored)  */
    uint64_t p_filesz;  /* bytes in file       */
    uint64_t p_memsz;   /* bytes in memory     */
    uint64_t p_align;
} elf64_phdr_t;

#define PT_LOAD     1u
#define ET_EXEC     2u
#define ET_DYN      3u
#define EM_X86_64   0x3Eu
#define ELFCLASS64  2u
#define ELFDATA2LSB 1u

/* ── Freestanding helpers ─────────────────────────────────────────────────── */
static void elf_memcpy(void *dst, const void *src, uint64_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
}
static void elf_memset(void *dst, int v, uint64_t n)
{
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = (uint8_t)v;
}

/* ── elf_load ─────────────────────────────────────────────────────────────── */
int elf_load(const char *vfs_path, elf_image_t *out)
{
    /* Find and (lazy-)load the file from VFS */
    int idx = vfs_find_file(vfs_path);
    if (idx < 0)
        return 0;
    if (!vfs_ensure_loaded(idx))
        return 0;

    const vfs_node_t *node = vfs_node(idx);
    if (!node || !node->used)
        return 0;

    const uint8_t *data = node->is_ro_ref ? node->ro_data : node->data;
    uint32_t       size = node->size;

    if (!data || size < sizeof(elf64_hdr_t))
        return 0;

    /* Validate ELF header */
    const elf64_hdr_t *hdr = (const elf64_hdr_t *)data;
    if (hdr->e_ident[0] != 0x7F || hdr->e_ident[1] != 'E' ||
        hdr->e_ident[2] != 'L'  || hdr->e_ident[3] != 'F')
        return 0;
    if (hdr->e_ident[4] != ELFCLASS64)   return 0;
    if (hdr->e_ident[5] != ELFDATA2LSB)  return 0;
    if (hdr->e_machine  != EM_X86_64)    return 0;
    if (hdr->e_type != ET_EXEC && hdr->e_type != ET_DYN)
        return 0;
    if (hdr->e_phnum == 0 || hdr->e_phentsize < sizeof(elf64_phdr_t))
        return 0;

    uint64_t ph_end = hdr->e_phoff + (uint64_t)hdr->e_phnum * hdr->e_phentsize;
    if (ph_end > size)
        return 0;

    out->entry     = hdr->e_entry;
    out->load_base = UINT64_MAX;
    out->load_end  = 0;

    /* Process PT_LOAD segments */
    for (uint16_t i = 0; i < hdr->e_phnum; i++) {
        const elf64_phdr_t *ph = (const elf64_phdr_t *)
            (data + hdr->e_phoff + (uint64_t)i * hdr->e_phentsize);

        if (ph->p_type != PT_LOAD || ph->p_memsz == 0)
            continue;

        /* Reject segments that overlap with the kernel (below 32 MiB). */
        if (ph->p_vaddr < 0x02000000ULL)
            return 0;

        /* File data must fit within the on-disk image. */
        if (ph->p_offset + ph->p_filesz > size)
            return 0;

        /* Copy file bytes, zero the rest (BSS). */
        void *dst = (void *)(uintptr_t)ph->p_vaddr;
        elf_memset(dst, 0, ph->p_memsz);
        if (ph->p_filesz > 0)
            elf_memcpy(dst, data + ph->p_offset, ph->p_filesz);

        if (ph->p_vaddr < out->load_base)
            out->load_base = ph->p_vaddr;
        uint64_t seg_end = ph->p_vaddr + ph->p_memsz;
        if (seg_end > out->load_end)
            out->load_end = seg_end;
    }

    if (out->load_base == UINT64_MAX)
        return 0;

    return 1;
}
