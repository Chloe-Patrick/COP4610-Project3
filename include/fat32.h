#ifndef FAT32_H
#define FAT32_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>

#define FAT32_DIRECTORY 0x10
#define FAT32_EOC 0x0FFFFFF8U

typedef struct {
    FILE *image;
    uint16_t bytes_per_sector, reserved_sectors;
    uint8_t sectors_per_cluster, num_fats, active_fat;
    uint32_t fat_size, total_sectors, root_cluster, total_clusters;
    uint64_t first_data_sector, fat_entries, image_size;
    uint32_t current_cluster;
    char *path;
} Fat32;

typedef struct {
    char name[13];                 /* 8.3 name plus terminator */
    uint8_t attributes;
    uint32_t first_cluster, size;
    uint64_t offset;               /* location of the directory entry */
} DirEntry;

bool fat32_mount(Fat32 *fs, const char *filename);
void fat32_close(Fat32 *fs);
void command_info(const Fat32 *fs);
void command_cd(Fat32 *fs, const char *name);
void command_ls(Fat32 *fs);
bool fat32_valid_cluster(const Fat32 *fs, uint32_t cluster);
uint64_t fat32_cluster_offset(const Fat32 *fs, uint32_t cluster);
bool fat32_read(Fat32 *fs, uint64_t offset, void *buffer, size_t size);
bool fat32_next_cluster(Fat32 *fs, uint32_t cluster, uint32_t *next);
/* 1 = found, 0 = absent, -1 = read/structure error */
int fat32_find(Fat32 *fs, uint32_t directory, const char *name, DirEntry *result);

#endif
