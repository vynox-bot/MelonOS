/*
 * mkmelonfs.c — Host tool: packages a directory tree into a MelonFS image
 *               embedded inside melon.img at a fixed LBA.
 *
 * Usage: mkmelonfs <disk.img> <fs_dir> <base_lba>
 *
 * Format:
 *   Sector 0          : 512-byte header  (magic + file count)
 *   Sectors 1..16     : directory table  (128 entries × 64 bytes = 8192 bytes)
 *   Sectors 17..end   : packed file data (one entry per file, sector-aligned)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include <dirent.h>

/* ── On-disk structures (must match kernel/fs/melonfs.h) ───────────────── */

#define MELONFS_MAGIC        "MELONFS\0"
#define MELONFS_VERSION      1u
#define MELONFS_MAX_FILES    128u
#define MELONFS_DIR_SECTORS  16u   /* 16 sectors = 128 × 64-byte entries */
#define MELONFS_DATA_OFFSET  17u   /* sectors after base: 1 header + 16 dir */

#pragma pack(push, 1)

typedef struct {
    char     magic[8];       /* "MELONFS\0" */
    uint32_t version;        /* 1           */
    uint32_t file_count;
    uint8_t  reserved[496];  /* pad to 512  */
} melonfs_header_t;

typedef struct {
    char     path[48];       /* "system/desktop.cfg" (no leading slash) */
    uint32_t data_lba;       /* absolute LBA of file content */
    uint32_t size;           /* bytes */
    uint8_t  kind;           /* 0 = infer from extension in kernel */
    uint8_t  reserved[7];    /* pad to 64 bytes */
} melonfs_entry_t;

#pragma pack(pop)

/* ── File collection ───────────────────────────────────────────────────── */

typedef struct {
    char     host_path[512];
    char     vfs_path[48];
    uint32_t size;
} file_info_t;

static file_info_t s_files[MELONFS_MAX_FILES];
static unsigned    s_file_count = 0;

/* ── Recursive directory scanner ───────────────────────────────────────── */

static void scan_dir(const char *host_dir, const char *vfs_prefix)
{
    DIR *d = opendir(host_dir);
    if (!d) {
        fprintf(stderr, "warning: cannot open %s\n", host_dir);
        return;
    }

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        /* Skip hidden / . / .. */
        if (ent->d_name[0] == '.') continue;

        char host_path[512];
        snprintf(host_path, sizeof(host_path), "%s/%s", host_dir, ent->d_name);

        char vfs_path[48];
        if (vfs_prefix[0])
            snprintf(vfs_path, sizeof(vfs_path), "%s/%s", vfs_prefix, ent->d_name);
        else
            snprintf(vfs_path, sizeof(vfs_path), "%s", ent->d_name);

        struct stat st;
        if (stat(host_path, &st) != 0) continue;

        if (S_ISDIR(st.st_mode)) {
            scan_dir(host_path, vfs_path);
        } else if (S_ISREG(st.st_mode)) {
            if (s_file_count >= MELONFS_MAX_FILES) {
                fprintf(stderr, "warning: too many files, skipping %s\n", host_path);
                continue;
            }
            strncpy(s_files[s_file_count].host_path, host_path, 511);
            strncpy(s_files[s_file_count].vfs_path,  vfs_path,  47);
            s_files[s_file_count].size = (uint32_t)st.st_size;
            s_file_count++;
        }
    }

    closedir(d);
}

/* ── Entry point ───────────────────────────────────────────────────────── */

int main(int argc, char *argv[])
{
    if (argc != 4) {
        fprintf(stderr, "Usage: %s <disk.img> <fs_dir> <base_lba>\n", argv[0]);
        return 1;
    }

    const char *disk_path = argv[1];
    const char *fs_dir    = argv[2];
    uint32_t    base_lba  = (uint32_t)strtoul(argv[3], NULL, 0);

    /* Scan the source directory */
    scan_dir(fs_dir, "");
    if (s_file_count == 0) {
        fprintf(stderr, "warning: no files found in %s\n", fs_dir);
    }

    /* Assign LBAs: data starts MELONFS_DATA_OFFSET sectors after base */
    uint32_t current_lba = base_lba + MELONFS_DATA_OFFSET;

    /* Build directory table */
    melonfs_entry_t dir_table[MELONFS_MAX_FILES];
    memset(dir_table, 0, sizeof(dir_table));

    for (unsigned i = 0; i < s_file_count; i++) {
        strncpy(dir_table[i].path, s_files[i].vfs_path, 47);
        dir_table[i].data_lba = current_lba;
        dir_table[i].size     = s_files[i].size;
        dir_table[i].kind     = 0;
        current_lba += (s_files[i].size + 511u) / 512u;
    }

    /* Build header */
    melonfs_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, MELONFS_MAGIC, 8);
    hdr.version    = MELONFS_VERSION;
    hdr.file_count = s_file_count;

    /* Open disk image */
    FILE *disk = fopen(disk_path, "r+b");
    if (!disk) {
        fprintf(stderr, "error: cannot open %s\n", disk_path);
        return 1;
    }

    if (fseek(disk, (long)base_lba * 512L, SEEK_SET) != 0) {
        fprintf(stderr, "error: fseek failed\n");
        fclose(disk);
        return 1;
    }

    /* Write header (1 sector) */
    fwrite(&hdr, 1, sizeof(hdr), disk);

    /* Write directory table (16 sectors = 8192 bytes) */
    uint8_t dir_buf[MELONFS_DIR_SECTORS * 512];
    memset(dir_buf, 0, sizeof(dir_buf));
    memcpy(dir_buf, dir_table, s_file_count * sizeof(melonfs_entry_t));
    fwrite(dir_buf, 1, sizeof(dir_buf), disk);

    /* Write file data */
    for (unsigned i = 0; i < s_file_count; i++) {
        FILE *f = fopen(s_files[i].host_path, "rb");
        if (!f) {
            fprintf(stderr, "warning: cannot open %s\n", s_files[i].host_path);
            continue;
        }

        uint32_t sectors = (s_files[i].size + 511u) / 512u;
        uint8_t *buf = (uint8_t *)calloc(sectors * 512u, 1u);
        if (!buf) { fclose(f); continue; }

        fread(buf, 1u, s_files[i].size, f);
        fclose(f);

        fwrite(buf, 1u, sectors * 512u, disk);
        free(buf);

        printf("  [%u] %-40s -> LBA %-6u (%u bytes)\n",
               i, s_files[i].vfs_path, dir_table[i].data_lba, s_files[i].size);
    }

    fclose(disk);
    printf("MelonFS: %u file(s) written at LBA %u\n", s_file_count, base_lba);
    return 0;
}
