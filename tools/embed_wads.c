#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MAX_FILES 256

typedef struct {
    char *name;
    char *path;
} wad_file_t;

static int ends_with_wad(const char *name)
{
    size_t len = strlen(name);
    if (len < 4) return 0;
    return (name[len - 4] == '.' || name[len - 4] == '.')
        && (name[len - 3] == 'w' || name[len - 3] == 'W')
        && (name[len - 2] == 'a' || name[len - 2] == 'A')
        && (name[len - 1] == 'd' || name[len - 1] == 'D');
}

static char *dup_string(const char *src)
{
    size_t len = strlen(src);
    char *copy = (char *)malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, src, len + 1);
    return copy;
}

static char *join_path(const char *dir, const char *name)
{
    size_t dir_len = strlen(dir);
    size_t name_len = strlen(name);
    int add_sep = dir_len > 0 && dir[dir_len - 1] != '/' && dir[dir_len - 1] != '\\';
    char *path = (char *)malloc(dir_len + name_len + (size_t)add_sep + 1);
    if (!path) return NULL;

    memcpy(path, dir, dir_len);
    if (add_sep) path[dir_len++] = '/';
    memcpy(path + dir_len, name, name_len);
    path[dir_len + name_len] = '\0';
    return path;
}

static int compare_wad_files(const void *lhs, const void *rhs)
{
    const wad_file_t *a = (const wad_file_t *)lhs;
    const wad_file_t *b = (const wad_file_t *)rhs;
    return strcmp(a->name, b->name);
}

static void free_wad_files(wad_file_t *files, int count)
{
    for (int i = 0; i < count; i++) {
        free(files[i].name);
        free(files[i].path);
    }
}

static int collect_wad_files(const char *dir, wad_file_t *files, int max_files)
{
    DIR *dp = opendir(dir);
    if (!dp) {
        fprintf(stderr, "embed_wads: failed to open %s: %s\n", dir, strerror(errno));
        return -1;
    }

    int count = 0;
    struct dirent *entry;
    while ((entry = readdir(dp)) != NULL) {
        struct stat st;
        char *path;

        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;
        if (!ends_with_wad(entry->d_name))
            continue;
        if (count >= max_files) {
            fprintf(stderr, "embed_wads: too many .wad files (max %d)\n", max_files);
            closedir(dp);
            free_wad_files(files, count);
            return -1;
        }

        path = join_path(dir, entry->d_name);
        if (!path) {
            closedir(dp);
            free_wad_files(files, count);
            return -1;
        }
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
            free(path);
            continue;
        }

        files[count].name = dup_string(entry->d_name);
        files[count].path = path;
        if (!files[count].name) {
            free(path);
            closedir(dp);
            free_wad_files(files, count);
            return -1;
        }
        count++;
    }

    closedir(dp);
    qsort(files, (size_t)count, sizeof(files[0]), compare_wad_files);
    return count;
}

static int write_c_string(FILE *out, const char *text)
{
    if (fputc('"', out) == EOF) return -1;
    while (*text) {
        if (*text == '\\' || *text == '"') {
            if (fputc('\\', out) == EOF) return -1;
        }
        if (fputc((unsigned char)*text, out) == EOF) return -1;
        text++;
    }
    return fputc('"', out) == EOF ? -1 : 0;
}

static int emit_wad_array(FILE *out, const char *var_name, const char *path)
{
    unsigned char buffer[12];
    FILE *in = fopen(path, "rb");
    size_t nread;

    if (!in) {
        fprintf(stderr, "embed_wads: failed to read %s\n", path);
        return -1;
    }

    if (fprintf(out, "static const uint8_t %s[] = {\n", var_name) < 0) {
        fclose(in);
        return -1;
    }

    while ((nread = fread(buffer, 1, sizeof(buffer), in)) > 0) {
        if (fprintf(out, "    ") < 0) {
            fclose(in);
            return -1;
        }
        for (size_t i = 0; i < nread; i++) {
            if (fprintf(out, "0x%02X%s", buffer[i], (i + 1 < nread) ? ", " : "") < 0) {
                fclose(in);
                return -1;
            }
        }
        if (!feof(in) && fprintf(out, ",") < 0) {
            fclose(in);
            return -1;
        }
        if (fprintf(out, "\n") < 0) {
            fclose(in);
            return -1;
        }
    }

    fclose(in);
    return fprintf(out, "};\n\n") < 0 ? -1 : 0;
}

int main(int argc, char **argv)
{
    wad_file_t files[MAX_FILES] = {{0}};
    const char *input_dir;
    const char *output_path;
    FILE *out;
    int count;

    if (argc != 3) {
        fprintf(stderr, "usage: %s <input_dir> <output_file>\n", argv[0]);
        return 1;
    }

    input_dir = argv[1];
    output_path = argv[2];
    count = collect_wad_files(input_dir, files, MAX_FILES);
    if (count < 0)
        return 1;

    out = fopen(output_path, "wb");
    if (!out) {
        fprintf(stderr, "embed_wads: failed to write %s\n", output_path);
        free_wad_files(files, count);
        return 1;
    }

    fprintf(out, "#include <stdint.h>\n");
    fprintf(out, "#include \"vfs.h\"\n\n");

    for (int i = 0; i < count; i++) {
        char var_name[32];
        snprintf(var_name, sizeof(var_name), "g_embedded_wad_%d", i);
        if (emit_wad_array(out, var_name, files[i].path) < 0) {
            fclose(out);
            free_wad_files(files, count);
            return 1;
        }
    }

    fprintf(out, "void embedded_wads_seed(void)\n{\n");
    fprintf(out, "    int wad_dir = vfs_find_dir(\"/wads\");\n");
    fprintf(out, "    if (wad_dir < 0) return;\n");
    for (int i = 0; i < count; i++) {
        fprintf(out, "    vfs_create_file_ro_ref(wad_dir, ");
        if (write_c_string(out, files[i].name) < 0) {
            fclose(out);
            free_wad_files(files, count);
            return 1;
        }
        fprintf(out, ", g_embedded_wad_%d, sizeof(g_embedded_wad_%d));\n", i, i);
    }
    fprintf(out, "}\n");

    fclose(out);
    free_wad_files(files, count);
    return 0;
}