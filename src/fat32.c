#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include "fat32.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

static uint16_t read16(const unsigned char *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool fat32_read(Fat32 *fs, uint64_t offset, void *buffer, size_t size)
{
    if (offset > fs->image_size || size > fs->image_size - offset ||
        fseeko(fs->image, (off_t)offset, SEEK_SET) != 0 ||
        fread(buffer, 1, size, fs->image) != size) {
        fprintf(stderr, "Error: unable to read image at byte %" PRIu64 ".\n", offset);
        return false;
    }
    return true;
}

bool fat32_write(Fat32 *fs, uint64_t offset, const void *buffer, size_t size)
{
    if (offset > fs->image_size || size > fs->image_size - offset ||
        fseeko(fs->image, (off_t)offset, SEEK_SET) != 0 ||
        fwrite(buffer, 1, size, fs->image) != size || fflush(fs->image) != 0) {
        fprintf(stderr, "Error: unable to write image at byte %" PRIu64 ".\n", offset);
        return false;
    }
    return true;
}

bool fat32_valid_cluster(const Fat32 *fs, uint32_t cluster)
{
    return cluster >= 2 && cluster <= fs->total_clusters + 1U && cluster < 0x0FFFFFF0U;
}

uint64_t fat32_cluster_offset(const Fat32 *fs, uint32_t cluster)
{
    return (fs->first_data_sector + (uint64_t)(cluster - 2) *
            fs->sectors_per_cluster) * fs->bytes_per_sector;
}

bool fat32_next_cluster(Fat32 *fs, uint32_t cluster, uint32_t *next)
{
    unsigned char raw[4];
    if (!fat32_valid_cluster(fs, cluster)) {
        fprintf(stderr, "Error: invalid cluster number.\n");
        return false;
    }
    uint64_t fat_start = (fs->reserved_sectors + (uint64_t)fs->active_fat *
                          fs->fat_size) * fs->bytes_per_sector;
    if (!fat32_read(fs, fat_start + (uint64_t)cluster * 4, raw, sizeof raw))
        return false;
    *next = read32(raw) & 0x0FFFFFFFU;
    return true;
}

bool fat32_mount(Fat32 *fs, const char *filename)
{
    unsigned char boot[512];
    memset(fs, 0, sizeof *fs);
    fs->image = fopen(filename, "r+b");
    if (!fs->image) {
        perror(filename);
        return false;
    }
    if (fseeko(fs->image, 0, SEEK_END) != 0) goto invalid;
    off_t length = ftello(fs->image);
    if (length < 512) goto invalid;
    fs->image_size = (uint64_t)length;
    if (!fat32_read(fs, 0, boot, sizeof boot)) goto invalid;

    fs->bytes_per_sector = read16(boot + 11);
    fs->sectors_per_cluster = boot[13];
    fs->reserved_sectors = read16(boot + 14);
    fs->num_fats = boot[16];
    fs->total_sectors = read32(boot + 32);
    fs->fat_size = read32(boot + 36);
    uint16_t flags = read16(boot + 40);
    fs->active_fat = (flags & 0x80) ? (flags & 0x0F) : 0;
    fs->mirror_fats = !(flags & 0x80);
    fs->fsinfo_sector = read16(boot + 48);
    fs->backup_boot = read16(boot + 50);
    fs->root_cluster = read32(boot + 44);

    uint16_t bps = fs->bytes_per_sector;
    uint8_t spc = fs->sectors_per_cluster;
    if (boot[510] != 0x55 || boot[511] != 0xAA ||
        (bps != 512 && bps != 1024 && bps != 2048 && bps != 4096) ||
        !spc || spc > 128 || (spc & (spc - 1)) ||
        !fs->reserved_sectors || !fs->num_fats || !fs->fat_size ||
        fs->active_fat >= fs->num_fats || read16(boot + 17) != 0 ||
        read16(boot + 19) != 0 || read16(boot + 22) != 0 ||
        read16(boot + 42) != 0) goto invalid;

    fs->first_data_sector = fs->reserved_sectors + (uint64_t)fs->num_fats * fs->fat_size;
    if (fs->first_data_sector >= fs->total_sectors ||
        (uint64_t)fs->total_sectors * bps > fs->image_size) goto invalid;
    fs->total_clusters = (uint32_t)((fs->total_sectors - fs->first_data_sector) / spc);
    fs->fat_entries = (uint64_t)fs->fat_size * bps / 4;
    if (fs->total_clusters < 65525 || fs->total_clusters > 0x0FFFFFEEU ||
        fs->fat_entries < (uint64_t)fs->total_clusters + 2 ||
        !fat32_valid_cluster(fs, fs->root_cluster)) goto invalid;

    fs->path = malloc(2);
    if (!fs->path) {
        fprintf(stderr, "Error: out of memory.\n");
        fat32_close(fs);
        return false;
    }
    strcpy(fs->path, "/");
    fs->current_cluster = fs->root_cluster;
    return true;

invalid:
    fprintf(stderr, "Error: invalid or truncated FAT32 image.\n");
    fat32_close(fs);
    return false;
}

void fat32_close(Fat32 *fs)
{
    for (size_t i = 0; i < MAX_OPEN_FILES; ++i) {
        free(fs->open_files[i].path);
        fs->open_files[i].path = NULL;
        fs->open_files[i].used = false;
    }
    if (fs->image) fclose(fs->image);
    free(fs->path);
    fs->image = NULL;
    fs->path = NULL;
}

void command_info(const Fat32 *fs)
{
    printf("Root cluster: %" PRIu32 "\n", fs->root_cluster);
    printf("Bytes per sector: %u\n", (unsigned)fs->bytes_per_sector);
    printf("Sectors per cluster: %u\n", (unsigned)fs->sectors_per_cluster);
    printf("Total clusters in data region: %" PRIu32 "\n", fs->total_clusters);
    printf("Entries in one FAT: %" PRIu64 "\n", fs->fat_entries);
    printf("Size of image (bytes): %" PRIu64 "\n", fs->image_size);
}
