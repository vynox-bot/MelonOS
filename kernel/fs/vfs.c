#include "vfs.h"
#include "heap.h"
#include "melonfs.h"
#include "ata.h"
#include "pmm.h"

/* ── Static pool ─────────────────────────────────────────────────────────── */
static vfs_node_t s_nodes[VFS_MAX_NODES];

/* ── Small string helpers (no libc) ─────────────────────────────────────── */
static int vfs_streq(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b) return 0;
        a++; b++;
    }
    return *a == *b;
}

static void vfs_scopy(char *dst, const char *src, int maxlen)
{
    int i = 0;
    while (i < maxlen - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static int vfs_slen(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static int vfs_endswith(const char *s, const char *suffix)
{
    int ls = vfs_slen(s);
    int lf = vfs_slen(suffix);
    if (lf > ls) return 0;
    return vfs_streq(s + ls - lf, suffix);
}

static void vfs_copy_bytes(uint8_t *dst, const uint8_t *src, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
        dst[i] = src[i];
}

static vfs_file_kind_t infer_kind_from_name(const char *name)
{
    if (!name || !name[0]) return VFS_KIND_TEXT;
    if (vfs_endswith(name, ".wad"))
        return VFS_KIND_WAD;
    if (vfs_endswith(name, ".cfg") || vfs_endswith(name, ".ini"))
        return VFS_KIND_CONFIG;
    if (vfs_endswith(name, ".app") || vfs_endswith(name, ".exe"))
        return VFS_KIND_APP;
    if (vfs_endswith(name, ".dat") || vfs_endswith(name, ".bin")
        || vfs_endswith(name, ".img"))
        return VFS_KIND_DATA;
    return VFS_KIND_TEXT;
}

static int valid_name(const char *name)
{
    if (!name || !name[0]) return 0;
    if (vfs_streq(name, ".") || vfs_streq(name, "..")) return 0;

    for (int i = 0; name[i]; i++)
        if (name[i] == '/')
            return 0;
    return 1;
}

/* Copy one path component from *pp into out, advancing *pp. */
static int next_component(const char **pp, char *out, int maxlen)
{
    const char *p = *pp;
    int n = 0;

    while (*p == '/') p++;
    if (!*p) {
        *pp = p;
        out[0] = '\0';
        return 0;
    }

    while (*p && *p != '/' && n < maxlen - 1)
        out[n++] = *p++;
    out[n] = '\0';

    while (*p && *p != '/') p++;
    *pp = p;
    return 1;
}

/* ── Node management ─────────────────────────────────────────────────────── */

static void free_file_buffer(vfs_node_t *node)
{
    if (!node) return;
    /* ro_ref / disk_ref nodes do not use the heap buffer — never kfree them */
    if (!node->is_ro_ref && !node->is_disk_ref && node->data) {
        kfree(node->data);
        node->data = NULL;
    }
    node->size      = 0;
    node->capacity  = 0;
    node->ro_data   = (const uint8_t *)0;
    node->is_ro_ref  = 0;
    node->is_disk_ref = 0;
    node->disk_lba   = 0;
}

static int reserve_file_capacity(vfs_node_t *node, uint32_t want)
{
    if (!node || node->type != VFS_FILE) return -1;
    if (want > VFS_FILE_MAX_SIZE) return -1;
    if (want <= node->capacity) return 0;

    uint32_t new_cap = node->capacity ? node->capacity : 64u;
    while (new_cap < want) {
        if (new_cap >= VFS_FILE_MAX_SIZE / 2u) {
            new_cap = VFS_FILE_MAX_SIZE;
            break;
        }
        new_cap *= 2u;
    }

    /*
     * Each heap page provides only PAGE_SIZE - block_header = 4072 bytes of
     * usable space.  If the power-of-2 rounded capacity exceeds that, fall
     * back to an exact (8-byte-aligned) allocation so kmalloc can satisfy it
     * from a single fresh page without spinning forever.
     */
    if (new_cap > 4072u)
        new_cap = (want + 7u) & ~7u;

    uint8_t *new_data = (uint8_t *)kmalloc((size_t)new_cap);
    if (!new_data) return -1;

    if (node->data && node->size)
        vfs_copy_bytes(new_data, node->data, node->size);
    if (node->data)
        kfree(node->data);

    node->data = new_data;
    node->capacity = new_cap;
    return 0;
}

static int set_file_bytes(vfs_node_t *node, const uint8_t *data, uint32_t len)
{
    if (!node || node->type != VFS_FILE) return -1;
    if (len > 0 && !data) return -1;
    if (len > VFS_FILE_MAX_SIZE) return -1;
    if (len > 0 && reserve_file_capacity(node, len) < 0) return -1;

    if (len > 0)
        vfs_copy_bytes(node->data, data, len);
    node->size = len;
    if (node->data && node->capacity > len)
        node->data[len] = 0;
    return 0;
}

static void clear_nodes(void)
{
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        free_file_buffer(&s_nodes[i]);
        s_nodes[i].used   = 0;
        s_nodes[i].type   = VFS_FILE;
        s_nodes[i].file_kind = VFS_KIND_NONE;
        s_nodes[i].name[0] = '\0';
        s_nodes[i].parent = -1;
        s_nodes[i].disk_lba   = 0;
        s_nodes[i].is_disk_ref = 0;
    }
}

static int alloc_node(vfs_type_t type, int parent, const char *name)
{
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        if (!s_nodes[i].used) {
            s_nodes[i].used     = 1;
            s_nodes[i].type     = type;
            s_nodes[i].file_kind = (type == VFS_DIR) ? VFS_KIND_NONE : VFS_KIND_TEXT;
            s_nodes[i].parent   = parent;
            s_nodes[i].data     = (uint8_t *)0;
            s_nodes[i].size     = 0;
            s_nodes[i].capacity = 0;
            s_nodes[i].ro_data  = (const uint8_t *)0;
            s_nodes[i].is_ro_ref = 0;
            s_nodes[i].is_disk_ref = 0;
            s_nodes[i].disk_lba  = 0;
            vfs_scopy(s_nodes[i].name, name, VFS_NAME_MAX);
            return i;
        }
    }
    return -1;
}

static int find_child(int parent, const char *name, vfs_type_t type)
{
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        if (!s_nodes[i].used) continue;
        if (s_nodes[i].parent != parent) continue;
        if (s_nodes[i].type != type) continue;
        if (vfs_streq(s_nodes[i].name, name))
            return i;
    }
    return -1;
}

static int find_child_any(int parent, const char *name)
{
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        if (!s_nodes[i].used) continue;
        if (s_nodes[i].parent != parent) continue;
        if (vfs_streq(s_nodes[i].name, name))
            return i;
    }
    return -1;
}

static void free_node_recursive(int node_idx)
{
    if (node_idx < 0 || node_idx >= VFS_MAX_NODES) return;
    if (!s_nodes[node_idx].used) return;

    if (s_nodes[node_idx].type == VFS_DIR) {
        for (int i = 0; i < VFS_MAX_NODES; i++)
            if (s_nodes[i].used && s_nodes[i].parent == node_idx)
                free_node_recursive(i);
    }

    free_file_buffer(&s_nodes[node_idx]);
    s_nodes[node_idx].used = 0;
    s_nodes[node_idx].type = VFS_FILE;
    s_nodes[node_idx].file_kind = VFS_KIND_NONE;
    s_nodes[node_idx].name[0] = '\0';
    s_nodes[node_idx].parent = -1;
}

static int mkdir_p(const char *path)
{
    if (!path || path[0] != '/') return -1;
    if (path[1] == '\0') return 0;

    int cur = 0;
    const char *p = path;
    char comp[VFS_NAME_MAX];
    while (next_component(&p, comp, VFS_NAME_MAX)) {
        int child = find_child(cur, comp, VFS_DIR);
        if (child < 0)
            child = alloc_node(VFS_DIR, cur, comp);
        if (child < 0) return -1;
        cur = child;
    }
    return cur;
}

static int mkfile_bytes(const char *path, const uint8_t *content, uint32_t len)
{
    if (!path || path[0] != '/') return -1;

    const char *slash = path;
    const char *last  = path;
    while (*slash) {
        if (*slash == '/') last = slash;
        slash++;
    }
    if (last == path && path[1] == '\0') return -1;

    char dir[128];
    int i = 0;
    while (path + i < last && i < (int)sizeof(dir) - 1) {
        dir[i] = path[i];
        i++;
    }
    if (i == 0) dir[i++] = '/';
    dir[i] = '\0';

    int parent = mkdir_p(dir);
    if (parent < 0) return -1;

    char name[VFS_NAME_MAX];
    vfs_scopy(name, last + 1, VFS_NAME_MAX);
    if (!name[0]) return -1;

    int idx = find_child(parent, name, VFS_FILE);
    if (idx < 0)
        idx = alloc_node(VFS_FILE, parent, name);
    if (idx < 0) return -1;

    s_nodes[idx].file_kind = infer_kind_from_name(name);
    if (set_file_bytes(&s_nodes[idx], content, len) < 0)
        return -1;
    return idx;
}

/* ── Public API ──────────────────────────────────────────────────────────── */

void vfs_init(void)
{
    clear_nodes();

    /* Root directory */
    s_nodes[0].used   = 1;
    s_nodes[0].type   = VFS_DIR;
    s_nodes[0].name[0] = '/';
    s_nodes[0].name[1] = '\0';
    s_nodes[0].parent = -1;

    /* Standard directory structure */
    mkdir_p("/apps");
    mkdir_p("/docs");
    mkdir_p("/home");
    mkdir_p("/home/user");
    mkdir_p("/system");
    mkdir_p("/wads");

    /* Load files from disk (MelonFS at MELONFS_BASE_LBA) */
    melonfs_init();
}

int vfs_find_dir(const char *path)
{
    if (!path || path[0] != '/') return -1;
    if (path[1] == '\0') return 0;

    int cur = 0;
    const char *p = path;
    char comp[VFS_NAME_MAX];
    while (next_component(&p, comp, VFS_NAME_MAX)) {
        cur = find_child(cur, comp, VFS_DIR);
        if (cur < 0) return -1;
    }
    return cur;
}

int vfs_create_dir(const char *path)
{
    return mkdir_p(path);
}

int vfs_list(int dir_idx, int *out_indices, int max_out)
{
    if (dir_idx < 0 || dir_idx >= VFS_MAX_NODES) return -1;
    if (!s_nodes[dir_idx].used || s_nodes[dir_idx].type != VFS_DIR) return -1;

    int count = 0;
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        if (!s_nodes[i].used) continue;
        if (s_nodes[i].parent != dir_idx) continue;
        if (count < max_out)
            out_indices[count] = i;
        count++;
    }
    return count;
}

int vfs_create_file(int dir_idx, const char *name, const char *content)
{
    if (dir_idx < 0 || dir_idx >= VFS_MAX_NODES) return -1;
    if (!s_nodes[dir_idx].used || s_nodes[dir_idx].type != VFS_DIR) return -1;
    if (!valid_name(name)) return -1;
    if (find_child_any(dir_idx, name) >= 0) return -1;

    int idx = alloc_node(VFS_FILE, dir_idx, name);
    if (idx < 0) return -1;

    s_nodes[idx].file_kind = infer_kind_from_name(name);

    if (!content) content = "";
    uint32_t len = (uint32_t)vfs_slen(content);
    if (set_file_bytes(&s_nodes[idx], (const uint8_t *)content, len) < 0) {
        free_node_recursive(idx);
        return -1;
    }
    melonfs_flush();
    return idx;
}

int vfs_create_file_bytes(int dir_idx, const char *name, const uint8_t *data,
                          uint32_t len)
{
    if (dir_idx < 0 || dir_idx >= VFS_MAX_NODES) return -1;
    if (!s_nodes[dir_idx].used || s_nodes[dir_idx].type != VFS_DIR) return -1;
    if (!valid_name(name)) return -1;
    if (find_child_any(dir_idx, name) >= 0) return -1;
    if (len > 0 && !data) return -1;

    int idx = alloc_node(VFS_FILE, dir_idx, name);
    if (idx < 0) return -1;

    s_nodes[idx].file_kind = infer_kind_from_name(name);

    if (set_file_bytes(&s_nodes[idx], data, len) < 0) {
        free_node_recursive(idx);
        return -1;
    }
    melonfs_flush();
    return idx;
}

int vfs_create_file_ro_ref(int dir_idx, const char *name,
                           const uint8_t *data, uint32_t len)
{
    if (dir_idx < 0 || dir_idx >= VFS_MAX_NODES) return -1;
    if (!s_nodes[dir_idx].used || s_nodes[dir_idx].type != VFS_DIR) return -1;
    if (!valid_name(name)) return -1;
    if (find_child_any(dir_idx, name) >= 0) return -1;
    if (!data && len > 0) return -1;

    int idx = alloc_node(VFS_FILE, dir_idx, name);
    if (idx < 0) return -1;

    s_nodes[idx].file_kind  = infer_kind_from_name(name);
    s_nodes[idx].ro_data    = data;
    s_nodes[idx].is_ro_ref  = 1;
    s_nodes[idx].size       = len;
    s_nodes[idx].data       = (uint8_t *)0;
    s_nodes[idx].capacity   = 0;
    return idx;
}

int vfs_create_file_disk_ref(int dir_idx, const char *name, uint32_t lba, uint32_t size)
{
    if (dir_idx < 0 || dir_idx >= VFS_MAX_NODES) return -1;
    if (!s_nodes[dir_idx].used || s_nodes[dir_idx].type != VFS_DIR) return -1;
    if (!valid_name(name)) return -1;
    if (find_child_any(dir_idx, name) >= 0) return -1;

    int idx = alloc_node(VFS_FILE, dir_idx, name);
    if (idx < 0) return -1;

    s_nodes[idx].file_kind   = infer_kind_from_name(name);
    s_nodes[idx].size        = size;
    s_nodes[idx].disk_lba    = lba;
    s_nodes[idx].is_disk_ref = 1;
    return idx;
}

int vfs_ensure_loaded(int node_idx)
{
    if (node_idx < 0 || node_idx >= VFS_MAX_NODES) return 0;
    vfs_node_t *n = &s_nodes[node_idx];
    if (!n->used || n->type != VFS_FILE) return 0;
    if (!n->is_disk_ref) return 1; /* already in memory */

    uint32_t sectors = (n->size + 511u) / 512u;
    uint64_t pages   = (sectors + 7u) / 8u;
    uint8_t *buf = (uint8_t *)pmm_alloc_pages(pages);
    if (!buf) return 0;

    ata_read_sectors(n->disk_lba, sectors, buf);
    n->ro_data    = buf;
    n->is_ro_ref  = 1;
    n->is_disk_ref = 0;
    return 1;
}

int vfs_set_file_kind(int node_idx, vfs_file_kind_t kind)
{
    if (node_idx < 0 || node_idx >= VFS_MAX_NODES) return -1;
    if (!s_nodes[node_idx].used || s_nodes[node_idx].type != VFS_FILE) return -1;
    s_nodes[node_idx].file_kind = kind;
    return 0;
}

int vfs_rename(int node_idx, const char *new_name)
{
    if (node_idx <= 0 || node_idx >= VFS_MAX_NODES) return -1;
    if (!s_nodes[node_idx].used) return -1;
    if (!valid_name(new_name)) return -1;

    int sibling = find_child_any(s_nodes[node_idx].parent, new_name);
    if (sibling >= 0 && sibling != node_idx) return -1;

    vfs_scopy(s_nodes[node_idx].name, new_name, VFS_NAME_MAX);
    if (s_nodes[node_idx].type == VFS_FILE)
        s_nodes[node_idx].file_kind = infer_kind_from_name(new_name);
    melonfs_flush();
    return 0;
}

int vfs_delete(int node_idx)
{
    if (node_idx <= 0 || node_idx >= VFS_MAX_NODES) return -1;
    if (!s_nodes[node_idx].used) return -1;

    free_node_recursive(node_idx);
    melonfs_flush();
    return 0;
}

int vfs_find_file(const char *path)
{
    if (!path || path[0] != '/') return -1;

    const char *slash = path;
    const char *last  = path;
    while (*slash) {
        if (*slash == '/') last = slash;
        slash++;
    }
    if (last == path && path[1] == '\0') return -1;

    char dir[128];
    int i = 0;
    while (path + i < last && i < (int)sizeof(dir) - 1) {
        dir[i] = path[i];
        i++;
    }
    if (i == 0) dir[i++] = '/';
    dir[i] = '\0';

    int parent = vfs_find_dir(dir);
    if (parent < 0) return -1;

    char name[VFS_NAME_MAX];
    vfs_scopy(name, last + 1, VFS_NAME_MAX);
    return find_child(parent, name, VFS_FILE);
}

int vfs_read(int node_idx, char *buf, int len)
{
    const uint8_t *src;
    int n;
    if (!buf || len <= 0) return -1;
    if (node_idx < 0 || node_idx >= VFS_MAX_NODES) return -1;
    if (!s_nodes[node_idx].used || s_nodes[node_idx].type != VFS_FILE) return -1;

    src = s_nodes[node_idx].is_ro_ref
        ? s_nodes[node_idx].ro_data
        : s_nodes[node_idx].data;
    if (!src) return 0;

    n = (int)s_nodes[node_idx].size;
    if (n > len) n = len;
    for (int i = 0; i < n; i++)
        buf[i] = (char)src[i];
    return n;
}

int vfs_write(int node_idx, const char *buf, int len)
{
    if (len < 0) return -1;
    if (len > 0 && !buf) return -1;
    if (node_idx < 0 || node_idx >= VFS_MAX_NODES) return -1;
    if (!s_nodes[node_idx].used || s_nodes[node_idx].type != VFS_FILE) return -1;

    if (set_file_bytes(&s_nodes[node_idx], (const uint8_t *)buf, (uint32_t)len) < 0)
        return -1;
    melonfs_flush();
    return len;
}

const vfs_node_t *vfs_node(int idx)
{
    if (idx < 0 || idx >= VFS_MAX_NODES) return NULL;
    if (!s_nodes[idx].used) return NULL;
    return &s_nodes[idx];
}

int vfs_root(void)
{
    return 0;
}

int vfs_load_file(const char *path, const uint8_t *data, uint32_t size)
{
    return mkfile_bytes(path, data, size);
}

int vfs_build_path(int node_idx, char *buf, int maxlen)
{
    if (node_idx < 0 || node_idx >= VFS_MAX_NODES) return -1;
    if (!s_nodes[node_idx].used) return -1;
    if (maxlen < 2) return -1;

    /* root itself */
    if (node_idx == 0) {
        buf[0] = '/';
        buf[1] = '\0';
        return 0;
    }

    /* Build the path in reverse into a temporary buffer, then flip */
    char rev[128];
    int rlen = 0;
    int idx = node_idx;

    while (idx > 0) {
        const char *name = s_nodes[idx].name;
        int nlen = vfs_slen(name);
        if (rlen + nlen + 1 > (int)sizeof(rev) - 1) return -1;
        for (int i = nlen - 1; i >= 0; i--)
            rev[rlen++] = name[i];
        rev[rlen++] = '/';
        idx = s_nodes[idx].parent;
    }

    if (rlen >= maxlen) return -1;

    for (int i = 0; i < rlen; i++)
        buf[i] = rev[rlen - 1 - i];
    buf[rlen] = '\0';
    return 0;
}
