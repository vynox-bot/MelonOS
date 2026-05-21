/*
 * embed_audio.c — host-side tool
 *
 * Writes a raw audio file into a disk image at a specific LBA offset.
 * Used by the Makefile to place startup2.raw into melon.img after
 * the kernel binary, at a fixed LBA the kernel can read at runtime.
 *
 * Usage: embed_audio <disk_image> <audio_raw> <lba>
 */
#include <stdio.h>
#include <stdlib.h>

#define SECTOR_SIZE 512u

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: %s <disk_image> <audio.raw> <lba>\n", argv[0]);
        return 1;
    }

    long lba = atol(argv[3]);
    if (lba < 0) {
        fprintf(stderr, "embed_audio: lba must be non-negative\n");
        return 1;
    }

    FILE *img = fopen(argv[1], "r+b");
    if (!img) { perror(argv[1]); return 1; }

    FILE *raw = fopen(argv[2], "rb");
    if (!raw) { perror(argv[2]); fclose(img); return 1; }

    if (fseek(img, (long)(lba * SECTOR_SIZE), SEEK_SET) != 0) {
        perror("fseek");
        fclose(img); fclose(raw);
        return 1;
    }

    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), raw)) > 0) {
        if (fwrite(buf, 1, n, img) != n) {
            perror("fwrite");
            fclose(img); fclose(raw);
            return 1;
        }
    }

    fclose(img);
    fclose(raw);
    return 0;
}
