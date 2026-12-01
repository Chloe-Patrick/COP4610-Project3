#include "fat32.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static void decode_entry(const unsigned char *raw, uint64_t offset, DirEntry *entry)
{
    size_t base = 8, ext = 3, length = 0;
    while (base && raw[base - 1] == ' ') --base;
    while (ext && raw[8 + ext - 1] == ' ') --ext;
    for (size_t i = 0; i < base; ++i)
        entry->name[length++] = (char)((i == 0 && raw[i] == 0x05) ? 0xE5 : raw[i]);
    if (ext) {
        entry->name[length++] = '.';
        for (size_t i = 0; i < ext; ++i) entry->name[length++] = (char)raw[8 + i];
    }
    entry->name[length] = '\0';
    entry->attributes = raw[11];
    entry->first_cluster = (((uint32_t)raw[21] << 24) | ((uint32_t)raw[20] << 16) |
                            ((uint32_t)raw[27] << 8) | raw[26]) & 0x0FFFFFFFU;
    entry->size = (uint32_t)raw[28] | ((uint32_t)raw[29] << 8) |
                  ((uint32_t)raw[30] << 16) | ((uint32_t)raw[31] << 24);
    entry->offset = offset;
}

/* Shared traversal: name == NULL lists entries, otherwise searches for a name. */
static int scan_directory(Fat32 *fs, uint32_t cluster, const char *name, DirEntry *result)
{
    size_t cluster_size = (size_t)fs->bytes_per_sector * fs->sectors_per_cluster;
    unsigned char *buffer = malloc(cluster_size);
    /* One bit per data cluster detects cycles in corrupt FAT chains. */
    unsigned char *visited = calloc(((size_t)fs->total_clusters + 7) / 8, 1);
    int status = -1;
    if (!buffer || !visited) {
        fprintf(stderr, "Error: out of memory.\n");
        goto done;
    }
    for (;;) {
        if (!fat32_valid_cluster(fs, cluster)) {
            fprintf(stderr, "Error: invalid directory cluster chain.\n");
            break;
        }
        uint32_t index = cluster - 2;
        if (visited[index / 8] & (1U << (index % 8))) {
            fprintf(stderr, "Error: cycle in directory cluster chain.\n");
            break;
        }
        visited[index / 8] |= (unsigned char)(1U << (index % 8));
        uint64_t offset = fat32_cluster_offset(fs, cluster);
        if (!fat32_read(fs, offset, buffer, cluster_size)) break;
        for (size_t i = 0; i < cluster_size; i += 32) {
            const unsigned char *raw = buffer + i;
            if (raw[0] == 0) { status = 0; goto done; }
            /* Skip deleted entries, long-name metadata and volume labels. */
            if (raw[0] == 0xE5 || (raw[11] & 0x08)) continue;
            DirEntry entry;
            decode_entry(raw, offset + i, &entry);
            if (!name) puts(entry.name);
            else if (strcasecmp(entry.name, name) == 0) {
                *result = entry;
                status = 1;
                goto done;
            }
        }
        uint32_t next;
        if (!fat32_next_cluster(fs, cluster, &next)) break;
        if (next >= FAT32_EOC) { status = 0; break; }
        cluster = next;
    }
done:
    free(buffer);
    free(visited);
    return status;
}

int fat32_find(Fat32 *fs, uint32_t directory, const char *name, DirEntry *result)
{
    return scan_directory(fs, directory, name, result);
}

void command_ls(Fat32 *fs)
{
    scan_directory(fs, fs->current_cluster, NULL, NULL);
}

void command_cd(Fat32 *fs, const char *name)
{
    if (strcmp(name, ".") == 0) return;
    if (strcmp(name, "/") == 0) {
        fs->current_cluster = fs->root_cluster;
        strcpy(fs->path, "/");
        return;
    }
    bool parent = strcmp(name, "..") == 0;
    if (parent && fs->current_cluster == fs->root_cluster) return;
    DirEntry entry;
    int found = fat32_find(fs, fs->current_cluster, name, &entry);
    if (found < 0) return;
    if (!found) {
        fprintf(stderr, "Error: '%s' does not exist.\n", name);
        return;
    }
    if (!(entry.attributes & FAT32_DIRECTORY)) {
        fprintf(stderr, "Error: '%s' is not a directory.\n", name);
        return;
    }
    uint32_t target = entry.first_cluster;
    if (parent && target == 0) target = fs->root_cluster;
    if (!fat32_valid_cluster(fs, target)) {
        fprintf(stderr, "Error: '%s' has an invalid directory cluster.\n", name);
        return;
    }
    if (parent) {
        if (target == fs->root_cluster) strcpy(fs->path, "/");
        else {
            size_t length = strlen(fs->path);
            if (length > 1) {
                --length;
                while (length > 0 && fs->path[length - 1] != '/') --length;
                fs->path[length] = '\0';
            }
        }
    } else {
        size_t length = strlen(fs->path), extra = strlen(entry.name);
        char *path = realloc(fs->path, length + extra + 2);
        if (!path) {
            fprintf(stderr, "Error: out of memory.\n");
            return;
        }
        fs->path = path;
        memcpy(path + length, entry.name, extra);
        path[length + extra] = '/';
        path[length + extra + 1] = '\0';
    }
    fs->current_cluster = target;
}
