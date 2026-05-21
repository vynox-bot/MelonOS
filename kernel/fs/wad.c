#include "wad.h"

#include "vfs.h"

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0]
        | ((uint32_t)p[1] << 8)
        | ((uint32_t)p[2] << 16)
        | ((uint32_t)p[3] << 24);
}

static int is_wad_magic(const uint8_t *data)
{
    return (data[0] == 'I' || data[0] == 'P')
        && data[1] == 'W'
        && data[2] == 'A'
        && data[3] == 'D';
}

static void copy_lump_name(char *dst, const uint8_t *src)
{
    int i = 0;
    while (i < 8 && src[i]) {
        dst[i] = (char)src[i];
        i++;
    }
    dst[i] = '\0';
}

int wad_read_info(int node_idx, wad_info_t *out_info)
{
    const vfs_node_t *node = vfs_node(node_idx);
    if (!out_info || !node || node->type != VFS_FILE) return -1;

    out_info->valid = 0;
    out_info->magic[0] = '\0';
    out_info->lump_count = 0;
    out_info->directory_offset = 0;
    out_info->directory_size = 0;
    out_info->file_size = node->size;
    out_info->truncated_directory = 1;

    if (!node->data || node->size < 12u) return -1;
    if (!is_wad_magic(node->data)) return -1;

    out_info->magic[0] = (char)node->data[0];
    out_info->magic[1] = 'W';
    out_info->magic[2] = 'A';
    out_info->magic[3] = 'D';
    out_info->magic[4] = '\0';
    out_info->lump_count = read_le32(node->data + 4);
    out_info->directory_offset = read_le32(node->data + 8);
    out_info->directory_size = out_info->lump_count * 16u;

    if (out_info->directory_offset <= node->size
        && out_info->directory_size <= node->size - out_info->directory_offset)
        out_info->truncated_directory = 0;

    out_info->valid = 1;
    return 0;
}

int wad_read_lump(int node_idx, uint32_t lump_index, wad_lump_t *out_lump)
{
    wad_info_t info;
    const vfs_node_t *node = vfs_node(node_idx);
    if (!out_lump || !node) return -1;
    if (wad_read_info(node_idx, &info) < 0) return -1;
    if (!info.valid || info.truncated_directory) return -1;
    if (lump_index >= info.lump_count) return -1;

    uint32_t off = info.directory_offset + lump_index * 16u;
    const uint8_t *entry = node->data + off;

    out_lump->offset = read_le32(entry + 0);
    out_lump->size = read_le32(entry + 4);
    copy_lump_name(out_lump->name, entry + 8);
    return 0;
}