#include "melonfs.h"
#include "vfs.h"
#include "ata.h"

/* ── On-disk structures (must match tools/mkmelonfs.c) ─────────────────── */

typedef struct __attribute__((packed)) {
    char     magic[8];       /* "MELONFS\0" */
    uint32_t version;
    uint32_t file_count;
    uint8_t  reserved[496];
} melonfs_header_t;          /* 512 bytes   */

typedef struct __attribute__((packed)) {
    char     path[48];       /* "system/desktop.cfg" (no leading slash) */
    uint32_t data_lba;       /* absolute LBA of file content            */
    uint32_t size;           /* bytes                                   */
    uint8_t  kind;           /* reserved — kernel infers from extension */
    uint8_t  reserved[7];
} melonfs_entry_t;           /* 64 bytes    */

/* ── Static scratch buffers (BSS) ──────────────────────────────────────── */

static uint8_t s_hdr_buf[512];
static uint8_t s_dir_buf[MELONFS_DIR_SECTORS * 512];
static uint8_t s_flush_pad[512];  /* zero-pad buffer for partial final sector */

/*
 * Static read buffer for loading file content.  Using a static buffer avoids
 * heap allocation for files whose sector-rounded size would exceed a single
 * heap page's usable capacity (PAGE_SIZE - block_header = 4072 bytes).
 * Maximum file size loadable at boot = MELONFS_LOAD_BUF_SECTORS * 512 bytes.
 */
#define MELONFS_LOAD_BUF_SECTORS  16u   /* 8 KB — covers all current assets */
static uint8_t s_load_buf[MELONFS_LOAD_BUF_SECTORS * 512u];

/* ── Helpers ────────────────────────────────────────────────────────────── */

static int magic_ok(const char *m)
{
    /* "MELONFS\0" */
    const char ref[8] = {'M','E','L','O','N','F','S','\0'};
    for (int i = 0; i < 8; i++)
        if (m[i] != ref[i]) return 0;
    return 1;
}

static void load_entry(const melonfs_entry_t *e)
{
    char path[64];
    uint32_t sectors;

    if (!e->path[0] || !e->size) return;

    sectors = (e->size + 511u) / 512u;

    /* Prepend '/' to the relative path stored on disk */
    path[0] = '/';
    int i = 0;
    while (i < 62 && e->path[i]) { path[i + 1] = e->path[i]; i++; }
    path[i + 1] = '\0';

    if (sectors > MELONFS_LOAD_BUF_SECTORS) {
        /* Large file — register a lazy disk reference; data read on first open. */
        char dir[64];
        char name[VFS_NAME_MAX];
        int last = -1;
        int plen = i + 1; /* length of path including leading '/' */
        for (int j = 0; j < plen; j++)
            if (path[j] == '/') last = j;
        if (last <= 0) {
            dir[0] = '/'; dir[1] = '\0';
        } else {
            int dl = last < 63 ? last : 62;
            for (int j = 0; j < dl; j++) dir[j] = path[j];
            dir[dl] = '\0';
        }
        int ni = 0;
        for (int j = last + 1; j < plen && j - last - 1 < VFS_NAME_MAX - 1; j++)
            name[ni++] = path[j];
        name[ni] = '\0';
        int dir_idx = vfs_create_dir(dir);
        if (dir_idx >= 0)
            vfs_create_file_disk_ref(dir_idx, name, e->data_lba, e->size);
        return;
    }

    ata_read_sectors(e->data_lba, sectors, s_load_buf);
    vfs_load_file(path, s_load_buf, e->size);
}

/* ── Public API ─────────────────────────────────────────────────────────── */

void melonfs_init(void)
{
    melonfs_header_t *hdr;
    uint32_t i;

    /* Read and validate header */
    ata_read_sectors(MELONFS_BASE_LBA, 1u, s_hdr_buf);
    hdr = (melonfs_header_t *)s_hdr_buf;
    if (!magic_ok(hdr->magic)) return;
    if (hdr->version != MELONFS_VERSION) return;
    if (hdr->file_count == 0u || hdr->file_count > MELONFS_MAX_FILES) return;

    /* Read directory table */
    ata_read_sectors(MELONFS_BASE_LBA + 1u, MELONFS_DIR_SECTORS, s_dir_buf);

    /* Load each file into the VFS */
    for (i = 0u; i < hdr->file_count; i++) {
        const melonfs_entry_t *e =
            (const melonfs_entry_t *)(s_dir_buf + i * sizeof(melonfs_entry_t));
        load_entry(e);
    }
}

static void mem_zero(uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) p[i] = 0;
}

static void mem_copy(uint8_t *dst, const uint8_t *src, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) dst[i] = src[i];
}

void melonfs_flush(void)
{
    melonfs_header_t *hdr;
    uint32_t file_count = 0;
    /* File data starts immediately after header (1) + dir table (16) sectors */
    uint32_t cur_lba = MELONFS_BASE_LBA + 1u + MELONFS_DIR_SECTORS;

    mem_zero(s_hdr_buf, sizeof(s_hdr_buf));
    mem_zero(s_dir_buf, sizeof(s_dir_buf));

    /* Walk all VFS nodes and build directory entries + write file data */
    for (int i = 1; i < VFS_MAX_NODES; i++) {
        const vfs_node_t *n = vfs_node(i);
        if (!n) continue;
        if (n->type != VFS_FILE) continue;
        if (n->is_ro_ref) continue;           /* skip embedded ro assets */
        if (n->file_kind == VFS_KIND_WAD) continue; /* skip large WADs */
        if (file_count >= MELONFS_MAX_FILES) break;

        /* Build absolute path, then strip leading '/' for on-disk entry */
        char abspath[64];
        if (vfs_build_path(i, abspath, sizeof(abspath)) < 0) continue;
        const char *rel = (abspath[0] == '/') ? abspath + 1 : abspath;
        if (!rel[0]) continue;

        /* Fill directory entry */
        melonfs_entry_t *e =
            (melonfs_entry_t *)(s_dir_buf + file_count * sizeof(melonfs_entry_t));
        mem_zero((uint8_t *)e, sizeof(melonfs_entry_t));
        int pi = 0;
        while (pi < 47 && rel[pi]) { e->path[pi] = rel[pi]; pi++; }
        e->data_lba = cur_lba;
        e->size     = n->size;
        e->kind     = (uint8_t)n->file_kind;

        /* Write file data (sector-aligned; zero-pad final partial sector) */
        const uint8_t *src     = n->data;
        uint32_t full_sectors  = n->size / 512u;
        uint32_t remainder     = n->size % 512u;
        uint32_t total_sectors = full_sectors + (remainder > 0u ? 1u : 0u);
        if (total_sectors == 0u) total_sectors = 1u;

        if (full_sectors > 0u && src)
            ata_write_sectors(cur_lba, full_sectors, src);

        if (remainder > 0u || total_sectors == 1u) {
            mem_zero(s_flush_pad, 512u);
            if (remainder > 0u && src)
                mem_copy(s_flush_pad, src + full_sectors * 512u, remainder);
            ata_write_sectors(cur_lba + full_sectors, 1u, s_flush_pad);
        }

        cur_lba += total_sectors;
        file_count++;
    }

    /* Write directory table */
    ata_write_sectors(MELONFS_BASE_LBA + 1u, MELONFS_DIR_SECTORS, s_dir_buf);

    /* Write header */
    hdr = (melonfs_header_t *)s_hdr_buf;
    const char magic[8] = {'M','E','L','O','N','F','S','\0'};
    for (int i = 0; i < 8; i++) hdr->magic[i] = magic[i];
    hdr->version    = MELONFS_VERSION;
    hdr->file_count = file_count;
    ata_write_sectors(MELONFS_BASE_LBA, 1u, s_hdr_buf);
}
