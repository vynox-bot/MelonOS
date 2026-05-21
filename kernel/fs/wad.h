#pragma once

#include <stdint.h>

typedef struct {
    int      valid;
    char     magic[5];
    uint32_t lump_count;
    uint32_t directory_offset;
    uint32_t directory_size;
    uint32_t file_size;
    int      truncated_directory;
} wad_info_t;

typedef struct {
    uint32_t offset;
    uint32_t size;
    char     name[9];
} wad_lump_t;

int wad_read_info(int node_idx, wad_info_t *out_info);
int wad_read_lump(int node_idx, uint32_t lump_index, wad_lump_t *out_lump);