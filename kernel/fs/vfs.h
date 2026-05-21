#pragma once
#include <stdint.h>
#include <stddef.h>

/*
 * vfs.h — Tiny virtual filesystem for MelonOS
 *
 * Provides a flat, in-memory tree of files and directories.
 * File data now lives in heap-backed buffers so binary assets can grow
 * beyond the old inline-file limit.
 *
 * Limits:
 *   VFS_MAX_NODES     — total files + dirs
 *   VFS_NAME_MAX      — max bytes in a single name component
 *   VFS_DATA_MAX      — convenient small stack buffer size for previews/config
 *   VFS_FILE_MAX_SIZE — hard per-file cap for heap-backed file storage
 */

#define VFS_MAX_NODES  64
#define VFS_NAME_MAX   32
#define VFS_DATA_MAX   512
#define VFS_FILE_MAX_SIZE  (8u * 1024u * 1024u)

typedef enum {
    VFS_FILE = 0,
    VFS_DIR  = 1,
} vfs_type_t;

typedef enum {
    VFS_KIND_NONE = 0,
    VFS_KIND_TEXT,
    VFS_KIND_CONFIG,
    VFS_KIND_APP,
    VFS_KIND_DATA,
    VFS_KIND_WAD,
} vfs_file_kind_t;

typedef struct vfs_node_s {
    int         used;                   /* slot occupied?                */
    vfs_type_t  type;
    vfs_file_kind_t file_kind;          /* file metadata for UI/behavior */
    char        name[VFS_NAME_MAX];     /* filename or dir name          */
    int         parent;                 /* index of parent dir, -1=root  */
    /* File-only fields */
    uint8_t    *data;                   /* heap-backed file data         */
    uint32_t    size;                   /* used bytes in data/ro_data    */
    uint32_t    capacity;               /* allocated bytes in data       */
    /* Read-only reference (no heap copy — used for large embedded assets) */
    const uint8_t *ro_data;             /* points into .rodata; never freed */
    int            is_ro_ref;           /* 1 = use ro_data, data is NULL */
    /* Disk reference — lazy-loaded from ATA on first fopen() */
    uint32_t disk_lba;                  /* starting ATA sector (if is_disk_ref) */
    uint8_t  is_disk_ref;               /* 1 = not yet loaded from disk */
} vfs_node_t;

/* ── Lifecycle ────────────────────────────────────────────────────────────── */

/* Initialise filesystem and populate default content. */
void vfs_init(void);

/* ── Directory operations ─────────────────────────────────────────────────── */

/*
 * Return the node index of a directory by absolute path
 * (e.g. "/home", "/home/user").  Returns -1 if not found.
 */
int vfs_find_dir(const char *path);

/* Ensure a directory path exists, creating intermediate directories. */
int vfs_create_dir(const char *path);

/*
 * List children of directory node at index dir_idx.
 * Fills out_indices[0..] with node indices of direct children.
 * Returns the number of children found (at most max_out).
 */
int vfs_list(int dir_idx, int *out_indices, int max_out);

/*
 * Create a new empty file under directory dir_idx.
 * Returns the new node index, or -1 on error.
 */
int vfs_create_file(int dir_idx, const char *name, const char *content);

/*
 * Create a binary file under directory dir_idx from raw bytes.
 * Returns the new node index, or -1 on error.
 */
int vfs_create_file_bytes(int dir_idx, const char *name, const uint8_t *data,
                          uint32_t len);

/*
 * Register a large read-only asset (e.g. embedded WAD in .rodata) in the VFS
 * WITHOUT copying the data.  The caller must ensure the pointer remains valid
 * for the lifetime of the VFS node.
 * Returns the new node index, or -1 on error.
 */
int vfs_create_file_ro_ref(int dir_idx, const char *name,
                           const uint8_t *data, uint32_t len);

/*
 * Register a large file as a disk reference — no data is read at registration
 * time. The file is loaded from disk on the first fopen() call.
 * Returns the new node index, or -1 on error.
 */
int vfs_create_file_disk_ref(int dir_idx, const char *name,
                             uint32_t lba, uint32_t size);

/*
 * Ensure a file's data is loaded into memory. If the node has is_disk_ref=1
 * the sectors are read from ATA now and the node is promoted to an ro_ref.
 * Returns 1 on success (or if already loaded), 0 on failure.
 */
int vfs_ensure_loaded(int node_idx);

/*
 * Update the stored file kind metadata of a file node.
 * Returns 0 on success, -1 on error.
 */
int vfs_set_file_kind(int node_idx, vfs_file_kind_t kind);

/*
 * Rename a file or directory node in place.
 * Returns 0 on success, -1 on error.
 */
int vfs_rename(int node_idx, const char *new_name);

/*
 * Delete a file or directory node. Directory deletion is recursive.
 * Returns 0 on success, -1 on error.
 */
int vfs_delete(int node_idx);

/* ── File operations ──────────────────────────────────────────────────────── */

/*
 * Find a file by absolute path (e.g. "/home/user/notes.txt").
 * Returns node index, or -1 if not found.
 */
int vfs_find_file(const char *path);

/*
 * Read up to len bytes of file content into buf.
 * Returns bytes actually copied, or -1 on error.
 */
int vfs_read(int node_idx, char *buf, int len);

/*
 * Write (overwrite) file content from buf[0..len).
 * Returns len on success, -1 on error (e.g. node not found, too large).
 */
int vfs_write(int node_idx, const char *buf, int len);

/* ── Node accessor ────────────────────────────────────────────────────────── */

/* Return pointer to node by index (NULL if out-of-range or unused). */
const vfs_node_t *vfs_node(int idx);

/* Return the root directory node index (always 0). */
int vfs_root(void);

/*
 * Load a file from raw bytes into the VFS at an absolute path, creating
 * intermediate directories automatically.  Used by melonfs_init().
 * File kind is inferred from the filename extension.
 * Returns node index on success, -1 on error.
 */
int vfs_load_file(const char *path, const uint8_t *data, uint32_t size);

/*
 * Build the absolute path of a node (e.g. "/home/user/hello.txt") into buf.
 * Returns 0 on success, -1 if node is invalid or buf is too small.
 */
int vfs_build_path(int node_idx, char *buf, int maxlen);
