#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "doom_compat.h"
#include "heap.h"
#include "pmm.h"
#include "vfs.h"

typedef struct _iobuf FILE;

#ifndef EOF
#define EOF (-1)
#endif

#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif

#define DOOM_STDOUT_HANDLE ((FILE *)(uintptr_t)1u)
#define DOOM_STDERR_HANDLE ((FILE *)(uintptr_t)2u)
#define DOOM_STDIN_HANDLE  ((FILE *)(uintptr_t)3u)
#define DOOM_FILE_WRITABLE 1u
#define DOOM_FILE_APPEND   2u

/* Large allocations (> DOOM_HEAP_MAX bytes) are satisfied from the physical
 * memory manager rather than the single-page heap. */
#define DOOM_HEAP_MAX    4000u
#define DOOM_PMM_MAGIC   0x504D4D41u  /* "PMMA" */

typedef struct {
    size_t   size;      /* requested size */
    uint32_t magic;     /* DOOM_PMM_MAGIC if PMM-backed */
    uint32_t n_pages;   /* pages allocated (PMM only) */
} doom_alloc_header_t;

typedef struct {
    uint32_t magic;
    int node_idx;
    size_t pos;
    size_t size;
    size_t cap;
    unsigned flags;
    int eof;
    unsigned char *buffer;
    const unsigned char *ro_buffer;
    char path[128];
} doom_file_t;

void *malloc(size_t size);
void free(void *ptr);
void *calloc(size_t count, size_t size);
void *realloc(void *ptr, size_t size);
int vsnprintf(char *buffer, size_t buflen, const char *fmt, va_list args);
size_t fwrite(const void *ptr, size_t size, size_t count, FILE *stream);

FILE *stdin = DOOM_STDIN_HANDLE;
FILE *stdout = DOOM_STDOUT_HANDLE;
FILE *stderr = DOOM_STDERR_HANDLE;

static int dc_strlen(const char *s)
{
    int n = 0;
    while (s && s[n])
        n++;
    return n;
}

static void dc_copy(char *dst, const char *src, int maxlen)
{
    int i = 0;
    if (maxlen <= 0)
        return;
    while (src && src[i] && i < maxlen - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void dc_append(char *dst, int *len, int maxlen, const char *src)
{
    while (*src && *len < maxlen - 1)
        dst[(*len)++] = *src++;
    dst[*len] = '\0';
}

static int dc_streq(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b)
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static char dc_tolower(char ch)
{
    if (ch >= 'A' && ch <= 'Z')
        return (char)(ch - 'A' + 'a');
    return ch;
}

static int dc_is_space(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v';
}

static int dc_is_digit(char ch)
{
    return ch >= '0' && ch <= '9';
}

static int dc_hex_value(char ch)
{
    if (ch >= '0' && ch <= '9')
        return ch - '0';
    if (ch >= 'a' && ch <= 'f')
        return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F')
        return ch - 'A' + 10;
    return -1;
}

static doom_file_t *dc_as_file(FILE *stream)
{
    doom_file_t *file = (doom_file_t *)stream;
    if (!file || stream == DOOM_STDOUT_HANDLE || stream == DOOM_STDERR_HANDLE || stream == DOOM_STDIN_HANDLE)
        return (doom_file_t *)0;
    return file->magic == 0x444F4F4Du ? file : (doom_file_t *)0;
}

static void *dc_memcpy_impl(void *dest, const void *src, size_t len)
{
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;
    for (size_t i = 0; i < len; i++)
        d[i] = s[i];
    return dest;
}

static void *dc_memmove_impl(void *dest, const void *src, size_t len)
{
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;
    if (d == s || len == 0)
        return dest;
    if (d < s)
        return dc_memcpy_impl(dest, src, len);
    while (len > 0) {
        len--;
        d[len] = s[len];
    }
    return dest;
}

static void *dc_memset_impl(void *dest, int value, size_t len)
{
    unsigned char *d = (unsigned char *)dest;
    for (size_t i = 0; i < len; i++)
        d[i] = (unsigned char)value;
    return dest;
}

static int dc_memcmp_impl(const void *lhs, const void *rhs, size_t len)
{
    const unsigned char *a = (const unsigned char *)lhs;
    const unsigned char *b = (const unsigned char *)rhs;
    for (size_t i = 0; i < len; i++) {
        if (a[i] != b[i])
            return (int)a[i] - (int)b[i];
    }
    return 0;
}

static void dc_normalize_path(const char *path, char *out, int maxlen)
{
    int len = 0;
    out[0] = '\0';
    if (!path || !*path)
        return;
    if (path[0] == '/') {
        dc_copy(out, path, maxlen);
        return;
    }
    dc_append(out, &len, maxlen, "/home/user/");
    dc_append(out, &len, maxlen, path);
}

static int dc_split_parent(const char *path, char *dir_out, int dir_max,
                           char *name_out, int name_max)
{
    int last = -1;
    int len = dc_strlen(path);
    for (int i = 0; i < len; i++) {
        if (path[i] == '/')
            last = i;
    }
    if (last < 0 || last == len - 1)
        return -1;
    if (last == 0) {
        dc_copy(dir_out, "/", dir_max);
    } else {
        int copy_len = last < dir_max - 1 ? last : dir_max - 1;
        for (int i = 0; i < copy_len; i++)
            dir_out[i] = path[i];
        dir_out[copy_len] = '\0';
    }
    dc_copy(name_out, path + last + 1, name_max);
    return 0;
}

static int dc_ensure_vfs_file(const char *path)
{
    char dir[128];
    char name[VFS_NAME_MAX];
    int node_idx = vfs_find_file(path);
    int dir_idx;

    if (node_idx >= 0)
        return node_idx;
    if (dc_split_parent(path, dir, (int)sizeof(dir), name, (int)sizeof(name)) < 0)
        return -1;
    dir_idx = vfs_create_dir(dir);
    if (dir_idx < 0)
        return -1;
    return vfs_create_file_bytes(dir_idx, name, (const uint8_t *)"", 0);
}

static int dc_file_reserve(doom_file_t *file, size_t want)
{
    unsigned char *next;
    size_t new_cap;

    if (want <= file->cap)
        return 1;

    new_cap = file->cap ? file->cap : 64u;
    while (new_cap < want)
        new_cap *= 2u;

    next = (unsigned char *)malloc(new_cap);
    if (!next)
        return 0;

    if (file->buffer && file->size)
        dc_memcpy_impl(next, file->buffer, file->size);
    free(file->buffer);
    file->buffer = next;
    file->cap = new_cap;
    return 1;
}

static int dc_vfs_flush(doom_file_t *file)
{
    int node_idx;

    if (!file || !(file->flags & DOOM_FILE_WRITABLE))
        return 0;
    node_idx = dc_ensure_vfs_file(file->path);
    if (node_idx < 0)
        return EOF;
    file->node_idx = node_idx;
    if (vfs_write(node_idx, (const char *)file->buffer, (int)file->size) < 0)
        return EOF;
    return 0;
}

static size_t dc_u64_to_text(char *out, size_t maxlen, uint64_t value, unsigned base, int upper)
{
    char tmp[32];
    size_t pos = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";

    if (maxlen == 0)
        return 0;
    if (value == 0) {
        if (maxlen > 1) {
            out[0] = '0';
            out[1] = '\0';
            return 1;
        }
        out[0] = '\0';
        return 0;
    }
    while (value && pos < sizeof(tmp)) {
        tmp[pos++] = digits[value % base];
        value /= base;
    }
    if (pos >= maxlen)
        pos = maxlen - 1;
    for (size_t i = 0; i < pos; i++)
        out[i] = tmp[pos - 1 - i];
    out[pos] = '\0';
    return pos;
}

static int dc_emit_text(char *dst, size_t dst_len, size_t *pos, const char *src)
{
    int written = 0;
    while (src && *src) {
        if (*pos + 1 < dst_len)
            dst[*pos] = *src;
        (*pos)++;
        src++;
        written++;
    }
    return written;
}

/* Prepend '0' digits to numbuf (must have room) until at least min_digits wide. */
static void dc_zero_pad(char *numbuf, int bufsize, int min_digits)
{
    int numlen = 0;
    while (numbuf[numlen]) numlen++;
    while (numlen < min_digits && numlen < bufsize - 2) {
        int k;
        for (k = numlen; k > 0; k--)
            numbuf[k] = numbuf[k - 1];
        numbuf[0] = '0';
        numlen++;
        numbuf[numlen] = '\0';
    }
}

int vsnprintf(char *buffer, size_t buflen, const char *fmt, va_list args)
{
    size_t pos = 0;
    char numbuf[64];

    if (buflen > 0)
        buffer[0] = '\0';

    while (*fmt) {
        if (*fmt != '%') {
            if (pos + 1 < buflen)
                buffer[pos] = *fmt;
            pos++;
            fmt++;
            continue;
        }

        fmt++; /* skip '%' */

        /* Parse flags */
        int flag_minus = 0, flag_zero = 0;
        for (;;) {
            if (*fmt == '-') { flag_minus = 1; fmt++; }
            else if (*fmt == '0') { flag_zero = 1; fmt++; }
            else if (*fmt == '+' || *fmt == ' ' || *fmt == '#') { fmt++; }
            else break;
        }
        (void)flag_minus;

        /* Parse width */
        int width = 0;
        while (*fmt >= '1' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }

        /* Parse precision */
        int has_prec = 0, prec = 0;
        if (*fmt == '.') {
            fmt++;
            has_prec = 1;
            while (*fmt >= '0' && *fmt <= '9') {
                prec = prec * 10 + (*fmt - '0');
                fmt++;
            }
        }

        /* Skip length modifiers */
        while (*fmt == 'l' || *fmt == 'h' || *fmt == 'z' || *fmt == 't') {
            fmt++;
        }

        if (*fmt == '%') {
            if (pos + 1 < buflen)
                buffer[pos] = '%';
            pos++;
            fmt++;
            continue;
        }

        numbuf[0] = '\0';
        switch (*fmt) {
        case 'c': {
            char ch = (char)va_arg(args, int);
            if (pos + 1 < buflen)
                buffer[pos] = ch;
            pos++;
            break;
        }
        case 's': {
            const char *str = va_arg(args, const char *);
            if (!str)
                str = "(null)";
            dc_emit_text(buffer, buflen, &pos, str);
            break;
        }
        case 'd':
        case 'i': {
            int value = va_arg(args, int);
            uint64_t mag = value < 0 ? (uint64_t)(-(int64_t)value) : (uint64_t)value;
            dc_u64_to_text(numbuf, sizeof(numbuf), mag, 10u, 0);
            if (has_prec)
                dc_zero_pad(numbuf, (int)sizeof(numbuf), prec);
            else if (flag_zero && width > 0)
                dc_zero_pad(numbuf, (int)sizeof(numbuf), width);
            if (value < 0)
                dc_emit_text(buffer, buflen, &pos, "-");
            dc_emit_text(buffer, buflen, &pos, numbuf);
            break;
        }
        case 'u': {
            unsigned value = va_arg(args, unsigned);
            dc_u64_to_text(numbuf, sizeof(numbuf), value, 10u, 0);
            if (has_prec)
                dc_zero_pad(numbuf, (int)sizeof(numbuf), prec);
            else if (flag_zero && width > 0)
                dc_zero_pad(numbuf, (int)sizeof(numbuf), width);
            dc_emit_text(buffer, buflen, &pos, numbuf);
            break;
        }
        case 'x':
        case 'X': {
            unsigned value = va_arg(args, unsigned);
            dc_u64_to_text(numbuf, sizeof(numbuf), value, 16u, *fmt == 'X');
            if (has_prec)
                dc_zero_pad(numbuf, (int)sizeof(numbuf), prec);
            else if (flag_zero && width > 0)
                dc_zero_pad(numbuf, (int)sizeof(numbuf), width);
            dc_emit_text(buffer, buflen, &pos, numbuf);
            break;
        }
        case 'p': {
            uintptr_t value = (uintptr_t)va_arg(args, void *);
            dc_emit_text(buffer, buflen, &pos, "0x");
            dc_u64_to_text(numbuf, sizeof(numbuf), value, 16u, 0);
            dc_emit_text(buffer, buflen, &pos, numbuf);
            break;
        }
        case 'f': {
            dc_emit_text(buffer, buflen, &pos, "0");
            break;
        }
        default:
            dc_emit_text(buffer, buflen, &pos, "?");
            break;
        }

        if (*fmt)
            fmt++;
    }

    if (buflen > 0) {
        if (pos >= buflen)
            pos = buflen - 1;
        buffer[pos] = '\0';
    }

    return (int)pos;
}

int snprintf(char *buffer, size_t buflen, const char *fmt, ...)
{
    va_list args;
    int result;
    va_start(args, fmt);
    result = vsnprintf(buffer, buflen, fmt, args);
    va_end(args);
    return result;
}

int vfprintf(FILE *stream, const char *fmt, va_list args)
{
    char buffer[512];
    doom_file_t *file;
    int len = vsnprintf(buffer, sizeof(buffer), fmt, args);
    file = dc_as_file(stream);
    if (file)
        fwrite(buffer, 1, (size_t)len, stream);
    return len;
}

int fprintf(FILE *stream, const char *fmt, ...)
{
    va_list args;
    int result;
    va_start(args, fmt);
    result = vfprintf(stream, fmt, args);
    va_end(args);
    return result;
}

int printf(const char *fmt, ...)
{
    va_list args;
    char buffer[512];
    int result;
    va_start(args, fmt);
    result = vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    return result;
}

int puts(const char *s)
{
    return dc_strlen(s);
}

int putchar(int c)
{
    return c;
}

int fflush(FILE *stream)
{
    doom_file_t *file = dc_as_file(stream);
    if (!file)
        return 0;
    return dc_vfs_flush(file);
}

FILE *fopen(const char *path, const char *mode)
{
    doom_file_t *file;
    char full_path[128];
    const vfs_node_t *node;
    int node_idx;

    if (!path || !mode)
        return (FILE *)0;

    dc_normalize_path(path, full_path, (int)sizeof(full_path));
    node_idx = vfs_find_file(full_path);
    file = (doom_file_t *)malloc(sizeof(doom_file_t));
    if (!file)
        return (FILE *)0;

    dc_memset_impl(file, 0, sizeof(*file));
    file->magic = 0x444F4F4Du;
    file->node_idx = node_idx;
    dc_copy(file->path, full_path, (int)sizeof(file->path));

    if (mode[0] == 'r') {
        if (node_idx < 0) {
            free(file);
            return (FILE *)0;
        }
        /* Load from disk now if this is a lazy disk reference (e.g. WAD). */
        vfs_ensure_loaded(node_idx);
        node = vfs_node(node_idx);
        if (node && node->is_ro_ref) {
            file->ro_buffer = node->ro_data;
        } else {
            file->ro_buffer = node ? node->data : (const unsigned char *)0;
        }
        file->size = node ? node->size : 0u;
    } else if (mode[0] == 'w') {
        file->flags = DOOM_FILE_WRITABLE;
        file->node_idx = dc_ensure_vfs_file(full_path);
        if (file->node_idx < 0 || !dc_file_reserve(file, 1u)) {
            free(file);
            return (FILE *)0;
        }
    } else if (mode[0] == 'a') {
        file->flags = DOOM_FILE_WRITABLE | DOOM_FILE_APPEND;
        file->node_idx = dc_ensure_vfs_file(full_path);
        if (file->node_idx < 0) {
            free(file);
            return (FILE *)0;
        }
        node = vfs_node(file->node_idx);
        if (node && node->size) {
            if (!dc_file_reserve(file, node->size + 1u)) {
                free(file);
                return (FILE *)0;
            }
            dc_memcpy_impl(file->buffer, node->data, node->size);
            file->size = node->size;
            file->pos = node->size;
        } else if (!dc_file_reserve(file, 1u)) {
            free(file);
            return (FILE *)0;
        }
    } else {
        free(file);
        return (FILE *)0;
    }

    return (FILE *)file;
}

int fclose(FILE *stream)
{
    doom_file_t *file = dc_as_file(stream);
    if (!file)
        return 0;
    dc_vfs_flush(file);
    free(file->buffer);
    free(file);
    return 0;
}

size_t fread(void *ptr, size_t size, size_t count, FILE *stream)
{
    doom_file_t *file = dc_as_file(stream);
    const unsigned char *src;
    size_t want;
    size_t avail;
    if (!file || !ptr || size == 0 || count == 0)
        return 0;
    src = (file->flags & DOOM_FILE_WRITABLE) ? file->buffer : file->ro_buffer;
    want = size * count;
    if (file->pos >= file->size) {
        file->eof = 1;
        return 0;
    }
    avail = file->size - file->pos;
    if (want > avail)
        want = avail;
    dc_memcpy_impl(ptr, src + file->pos, want);
    file->pos += want;
    if (file->pos >= file->size)
        file->eof = 1;
    return size ? want / size : 0;
}

size_t fwrite(const void *ptr, size_t size, size_t count, FILE *stream)
{
    doom_file_t *file = dc_as_file(stream);
    size_t want = size * count;
    size_t end;
    if (!file || !(file->flags & DOOM_FILE_WRITABLE) || !ptr)
        return 0;
    end = file->pos + want;
    if (!dc_file_reserve(file, end + 1u))
        return 0;
    dc_memcpy_impl(file->buffer + file->pos, ptr, want);
    file->pos = end;
    if (file->size < end)
        file->size = end;
    return count;
}

int fseek(FILE *stream, long offset, int origin)
{
    doom_file_t *file = dc_as_file(stream);
    long base;
    long next;
    if (!file)
        return -1;
    if (origin == SEEK_SET)
        base = 0;
    else if (origin == SEEK_CUR)
        base = (long)file->pos;
    else
        base = (long)file->size;
    next = base + offset;
    if (next < 0)
        next = 0;
    if ((size_t)next > file->size)
        next = (long)file->size;
    file->pos = (size_t)next;
    file->eof = 0;
    return 0;
}

long ftell(FILE *stream)
{
    doom_file_t *file = dc_as_file(stream);
    if (!file)
        return -1;
    return (long)file->pos;
}

int feof(FILE *stream)
{
    doom_file_t *file = dc_as_file(stream);
    return file ? file->eof : 1;
}

char *fgets(char *str, int num, FILE *stream)
{
    doom_file_t *file = dc_as_file(stream);
    const unsigned char *src;
    int i = 0;
    if (!file || !str || num <= 1)
        return (char *)0;
    src = (file->flags & DOOM_FILE_WRITABLE) ? file->buffer : file->ro_buffer;
    if (file->pos >= file->size) {
        file->eof = 1;
        return (char *)0;
    }
    while (file->pos < file->size && i < num - 1) {
        char ch = (char)src[file->pos++];
        str[i++] = ch;
        if (ch == '\n')
            break;
    }
    str[i] = '\0';
    return str;
}

int remove(const char *path)
{
    char full_path[128];
    int node_idx;
    dc_normalize_path(path, full_path, (int)sizeof(full_path));
    node_idx = vfs_find_file(full_path);
    if (node_idx < 0)
        return -1;
    return vfs_delete(node_idx);
}

int rename(const char *old_path, const char *new_path)
{
    char full_old[128];
    char full_new[128];
    char dir[128];
    char name[VFS_NAME_MAX];
    int node_idx;
    dc_normalize_path(old_path, full_old, (int)sizeof(full_old));
    dc_normalize_path(new_path, full_new, (int)sizeof(full_new));
    if (dc_split_parent(full_new, dir, (int)sizeof(dir), name, (int)sizeof(name)) < 0)
        return -1;
    if (!dc_streq(dir, "/") && vfs_find_dir(dir) < 0)
        return -1;
    node_idx = vfs_find_file(full_old);
    if (node_idx < 0)
        return -1;
    return vfs_rename(node_idx, name);
}

void *malloc(size_t size)
{
    doom_alloc_header_t *header;
    if (size == 0)
        size = 1;

    if (size > DOOM_HEAP_MAX) {
        /* Large allocation — use contiguous physical pages. */
        size_t total = sizeof(*header) + size;
        uint64_t pages = ((uint64_t)total + (uint64_t)(PAGE_SIZE - 1u)) / (uint64_t)PAGE_SIZE;
        header = (doom_alloc_header_t *)pmm_alloc_pages(pages);
        if (!header)
            return (void *)0;
        header->size    = size;
        header->magic   = DOOM_PMM_MAGIC;
        header->n_pages = (uint32_t)pages;
    } else {
        header = (doom_alloc_header_t *)kmalloc(sizeof(*header) + size);
        if (!header)
            return (void *)0;
        header->size    = size;
        header->magic   = 0;
        header->n_pages = 0;
    }
    return (void *)(header + 1);
}

void free(void *ptr)
{
    doom_alloc_header_t *header;
    if (!ptr)
        return;
    header = ((doom_alloc_header_t *)ptr) - 1;
    if (header->magic == DOOM_PMM_MAGIC)
        pmm_free_n_pages(header, (uint64_t)header->n_pages);
    else
        kfree(header);
}

void *calloc(size_t count, size_t size)
{
    void *ptr = malloc(count * size);
    if (ptr)
        dc_memset_impl(ptr, 0, count * size);
    return ptr;
}

void *realloc(void *ptr, size_t size)
{
    doom_alloc_header_t *header;
    void *next;
    size_t copy_len;
    if (!ptr)
        return malloc(size);
    if (size == 0) {
        free(ptr);
        return (void *)0;
    }
    header = ((doom_alloc_header_t *)ptr) - 1;
    next = malloc(size);
    if (!next)
        return (void *)0;
    copy_len = header->size < size ? header->size : size;
    dc_memcpy_impl(next, ptr, copy_len);
    free(ptr);
    return next;
}

void *memcpy(void *dest, const void *src, size_t len) { return dc_memcpy_impl(dest, src, len); }
void *memmove(void *dest, const void *src, size_t len) { return dc_memmove_impl(dest, src, len); }
void *memset(void *dest, int value, size_t len) { return dc_memset_impl(dest, value, len); }
int memcmp(const void *lhs, const void *rhs, size_t len) { return dc_memcmp_impl(lhs, rhs, len); }

size_t strlen(const char *s) { return (size_t)dc_strlen(s); }

int strcmp(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b)
            return (unsigned char)*a - (unsigned char)*b;
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t len)
{
    while (len > 0 && *a && *b) {
        if (*a != *b)
            return (unsigned char)*a - (unsigned char)*b;
        a++;
        b++;
        len--;
    }
    if (len == 0)
        return 0;
    return (unsigned char)*a - (unsigned char)*b;
}

char *strcpy(char *dest, const char *src)
{
    size_t i = 0;
    while (src[i]) {
        dest[i] = src[i];
        i++;
    }
    dest[i] = '\0';
    return dest;
}

char *strncpy(char *dest, const char *src, size_t len)
{
    size_t i = 0;
    while (i < len && src[i]) {
        dest[i] = src[i];
        i++;
    }
    while (i < len)
        dest[i++] = '\0';
    return dest;
}

char *strcat(char *dest, const char *src)
{
    strcpy(dest + strlen(dest), src);
    return dest;
}

char *strchr(const char *s, int ch)
{
    while (*s) {
        if (*s == (char)ch)
            return (char *)s;
        s++;
    }
    return ch == 0 ? (char *)s : (char *)0;
}

char *strrchr(const char *s, int ch)
{
    const char *result = (const char *)0;
    while (*s) {
        if (*s == (char)ch)
            result = s;
        s++;
    }
    if (ch == 0)
        return (char *)s;
    return (char *)result;
}

char *strstr(const char *haystack, const char *needle)
{
    size_t nlen = strlen(needle);
    if (nlen == 0)
        return (char *)haystack;
    while (*haystack) {
        if (strncmp(haystack, needle, nlen) == 0)
            return (char *)haystack;
        haystack++;
    }
    return (char *)0;
}

int strcasecmp(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = dc_tolower(*a);
        char cb = dc_tolower(*b);
        if (ca != cb)
            return (unsigned char)ca - (unsigned char)cb;
        a++;
        b++;
    }
    return (unsigned char)dc_tolower(*a) - (unsigned char)dc_tolower(*b);
}

int strncasecmp(const char *a, const char *b, size_t len)
{
    while (len > 0 && *a && *b) {
        char ca = dc_tolower(*a);
        char cb = dc_tolower(*b);
        if (ca != cb)
            return (unsigned char)ca - (unsigned char)cb;
        a++;
        b++;
        len--;
    }
    if (len == 0)
        return 0;
    return (unsigned char)dc_tolower(*a) - (unsigned char)dc_tolower(*b);
}

char *strdup(const char *src)
{
    size_t len = strlen(src) + 1u;
    char *result = (char *)malloc(len);
    if (!result)
        return (char *)0;
    dc_memcpy_impl(result, src, len);
    return result;
}

int atoi(const char *str)
{
    int sign = 1;
    int value = 0;
    while (dc_is_space(*str))
        str++;
    if (*str == '-') {
        sign = -1;
        str++;
    } else if (*str == '+') {
        str++;
    }
    while (dc_is_digit(*str)) {
        value = value * 10 + (*str - '0');
        str++;
    }
    return sign * value;
}

static int dc_vsscanf_impl(const char *str, const char *fmt, va_list args)
{
    unsigned *uout;
    int *iout;
    int sign = 1;
    unsigned value = 0;
    int base = 10;

    while (dc_is_space(*str))
        str++;

    if (dc_streq(fmt, "%x") || dc_streq(fmt, " %x") || dc_streq(fmt, " 0x%x") || dc_streq(fmt, " 0X%x")) {
        uout = va_arg(args, unsigned *);
        while (*str == '0' && (str[1] == 'x' || str[1] == 'X'))
            str += 2;
        base = 16;
        while (dc_hex_value(*str) >= 0) {
            value = value * (unsigned)base + (unsigned)dc_hex_value(*str);
            str++;
        }
        *uout = value;
        return 1;
    }

    if (*str == '-') {
        sign = -1;
        str++;
    } else if (*str == '+') {
        str++;
    }

    if (*str == '0' && (dc_streq(fmt, " %i") || dc_streq(fmt, " %d") || dc_streq(fmt, "%i") || dc_streq(fmt, "%d")))
        base = 8;

    iout = va_arg(args, int *);
    while (*str) {
        int digit = dc_hex_value(*str);
        if (digit < 0 || digit >= base)
            break;
        value = value * (unsigned)base + (unsigned)digit;
        str++;
    }
    *iout = (int)value * sign;
    return 1;
}

int sscanf(const char *str, const char *fmt, ...)
{
    va_list args;
    int result;

    va_start(args, fmt);
    result = dc_vsscanf_impl(str, fmt, args);
    va_end(args);
    return result;
}

char *getenv(const char *name)
{
    (void)name;
    return (char *)0;
}

int system(const char *command)
{
    (void)command;
    return -1;
}

int fileno(FILE *stream)
{
    (void)stream;
    return -1;
}

int isatty(int fd)
{
    (void)fd;
    return 0;
}

int melonos_strcasecmp(const char *a, const char *b)
{
    return strcasecmp(a, b);
}

int melonos_strncasecmp(const char *a, const char *b, size_t len)
{
    return strncasecmp(a, b, len);
}

int melonos_toupper(int ch)
{
    if (ch >= 'a' && ch <= 'z')
        return ch - 'a' + 'A';
    return ch;
}

int melonos_tolower(int ch)
{
    if (ch >= 'A' && ch <= 'Z')
        return ch - 'A' + 'a';
    return ch;
}

int toupper(int ch)
{
    return melonos_toupper(ch);
}

int tolower(int ch)
{
    return melonos_tolower(ch);
}

int stricmp(const char *a, const char *b)
{
    return strcasecmp(a, b);
}

int strnicmp(const char *a, const char *b, size_t len)
{
    return strncasecmp(a, b, len);
}

FILE *__acrt_iob_func(unsigned index)
{
    if (index == 0u)
        return stdin;
    if (index == 1u)
        return stdout;
    return stderr;
}

void *__imp___acrt_iob_func = __acrt_iob_func;
void *__imp__stricmp = stricmp;
void *__imp__strnicmp = strnicmp;
int (*__imp_melonos_toupper)(int) = melonos_toupper;
int (*__imp_melonos_tolower)(int) = melonos_tolower;

int __mingw_printf(const char *fmt, ...)
{
    va_list args;
    int result;
    va_start(args, fmt);
    result = vfprintf(stdout, fmt, args);
    va_end(args);
    return result;
}

int __mingw_fprintf(FILE *stream, const char *fmt, ...)
{
    va_list args;
    int result;
    va_start(args, fmt);
    result = vfprintf(stream, fmt, args);
    va_end(args);
    return result;
}

int __mingw_snprintf(char *buffer, size_t buflen, const char *fmt, ...)
{
    va_list args;
    int result;
    va_start(args, fmt);
    result = vsnprintf(buffer, buflen, fmt, args);
    va_end(args);
    return result;
}

int __mingw_vsnprintf(char *buffer, size_t buflen, const char *fmt, va_list args)
{
    return vsnprintf(buffer, buflen, fmt, args);
}

int __printf_chk(int flag, const char *fmt, ...)
{
    va_list args;
    int result;
    (void)flag;
    va_start(args, fmt);
    result = vfprintf(stdout, fmt, args);
    va_end(args);
    return result;
}

int __fprintf_chk(FILE *stream, int flag, const char *fmt, ...)
{
    va_list args;
    int result;
    (void)flag;
    va_start(args, fmt);
    result = vfprintf(stream, fmt, args);
    va_end(args);
    return result;
}

int __snprintf_chk(char *buffer, size_t buflen, int flag, size_t dstlen, const char *fmt, ...)
{
    va_list args;
    int result;
    (void)flag;
    if (buflen > dstlen)
        buflen = dstlen;
    va_start(args, fmt);
    result = vsnprintf(buffer, buflen, fmt, args);
    va_end(args);
    return result;
}

int __vsnprintf_chk(char *buffer, size_t buflen, int flag, size_t dstlen, const char *fmt, va_list args)
{
    (void)flag;
    if (buflen > dstlen)
        buflen = dstlen;
    return vsnprintf(buffer, buflen, fmt, args);
}

void *__memset_chk(void *dest, int value, size_t len, size_t dstlen)
{
    if (len > dstlen)
        len = dstlen;
    return memset(dest, value, len);
}

void *__memcpy_chk(void *dest, const void *src, size_t len, size_t dstlen)
{
    if (len > dstlen)
        len = dstlen;
    return memcpy(dest, src, len);
}

char *__strncpy_chk(char *dest, const char *src, size_t len, size_t dstlen)
{
    if (len > dstlen)
        len = dstlen;
    return strncpy(dest, src, len);
}

int __isoc99_sscanf(const char *str, const char *fmt, ...)
{
    va_list args;
    int result;
    va_start(args, fmt);
    result = dc_vsscanf_impl(str, fmt, args);
    va_end(args);
    return result;
}

int __mingw_sscanf(const char *str, const char *fmt, ...)
{
    va_list args;
    int result;
    va_start(args, fmt);
    result = dc_vsscanf_impl(str, fmt, args);
    va_end(args);
    return result;
}

int melonos_printf(const char *fmt, ...)
{
    va_list args;
    int result;
    va_start(args, fmt);
    result = vfprintf(stdout, fmt, args);
    va_end(args);
    return result;
}

int melonos_fprintf(void *stream, const char *fmt, ...)
{
    va_list args;
    int result;
    va_start(args, fmt);
    result = vfprintf((FILE *)stream, fmt, args);
    va_end(args);
    return result;
}

int melonos_vsnprintf(char *buffer, size_t buflen, const char *fmt, va_list args)
{
    return vsnprintf(buffer, buflen, fmt, args);
}

int melonos_snprintf(char *buffer, size_t buflen, const char *fmt, ...)
{
    va_list args;
    int result;
    va_start(args, fmt);
    result = vsnprintf(buffer, buflen, fmt, args);
    va_end(args);
    return result;
}

int melonos_sscanf(const char *str, const char *fmt, ...)
{
    va_list args;
    int result;

    va_start(args, fmt);
    result = dc_vsscanf_impl(str, fmt, args);
    va_end(args);
    return result;
}

long strtol(const char *str, char **endptr, int base)
{
    int sign = 1;
    long value = 0;

    while (dc_is_space(*str))
        str++;

    if (*str == '-') {
        sign = -1;
        str++;
    } else if (*str == '+') {
        str++;
    }

    if ((base == 0 || base == 16) && str[0] == '0' && (str[1] == 'x' || str[1] == 'X')) {
        base = 16;
        str += 2;
    } else if (base == 0 && str[0] == '0') {
        base = 8;
        str++;
    } else if (base == 0) {
        base = 10;
    }

    while (*str) {
        int digit = dc_hex_value(*str);
        if (digit < 0 || digit >= base)
            break;
        value = value * (long)base + (long)digit;
        str++;
    }

    if (endptr)
        *endptr = (char *)str;

    return value * sign;
}

static int dc_ctype_toupper_table[384];
static int dc_ctype_tolower_table[384];
static const int *dc_ctype_toupper_ptr = dc_ctype_toupper_table + 128;
static const int *dc_ctype_tolower_ptr = dc_ctype_tolower_table + 128;
static int dc_ctype_tables_ready = 0;

static void dc_init_ctype_tables(void)
{
    if (dc_ctype_tables_ready)
        return;

    for (int i = -128; i < 256; i++) {
        unsigned char ch = (unsigned char)i;
        dc_ctype_toupper_table[i + 128] = melonos_toupper((int)ch);
        dc_ctype_tolower_table[i + 128] = melonos_tolower((int)ch);
    }

    dc_ctype_tables_ready = 1;
}

const int **__ctype_toupper_loc(void)
{
    dc_init_ctype_tables();
    return &dc_ctype_toupper_ptr;
}

const int **__ctype_tolower_loc(void)
{
    dc_init_ctype_tables();
    return &dc_ctype_tolower_ptr;
}

void exit(int code)
{
    (void)code;
    for (;;)
        __asm__ volatile ("pause");
}

void abort(void)
{
    exit(1);
}

int abs(int value) { return value < 0 ? -value : value; }
