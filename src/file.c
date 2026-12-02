#include "fat32.h"
#include <inttypes.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static bool lookup_file(Fat32 *fs, const char *name, DirEntry *entry)
{
    int found = fat32_find(fs, fs->current_cluster, name, entry);
    if (found < 0) return false;
    if (!found) { fprintf(stderr, "Error: '%s' does not exist.\n", name); return false; }
    if (entry->attributes & FAT32_DIRECTORY) {
        fprintf(stderr, "Error: '%s' is a directory.\n", name);
        return false;
    }
    return true;
}

/* Identify files by their directory entry, not just their basename. */
OpenFile *fat32_open_entry(Fat32 *fs, uint64_t entry_offset)
{
    for (size_t i = 0; i < MAX_OPEN_FILES; ++i)
        if (fs->open_files[i].used && fs->open_files[i].entry_offset == entry_offset)
            return &fs->open_files[i];
    return NULL;
}

static OpenFile *lookup_open(Fat32 *fs, const char *name, DirEntry *entry)
{
    if (!lookup_file(fs, name, entry)) return NULL;
    OpenFile *file = fat32_open_entry(fs, entry->offset);
    if (!file) fprintf(stderr, "Error: '%s' is not open.\n", name);
    return file;
}

void command_open(Fat32 *fs, const char *name, const char *mode)
{
    bool readable = strcmp(mode, "-r") == 0;
    bool writable = strcmp(mode, "-w") == 0;
    if (strcmp(mode, "-rw") == 0 || strcmp(mode, "-wr") == 0)
        readable = writable = true;
    if (!readable && !writable) {
        fprintf(stderr, "Error: invalid mode '%s'.\n", mode);
        return;
    }
    DirEntry entry;
    if (!lookup_file(fs, name, &entry)) return;
    if (fat32_open_entry(fs, entry.offset)) {
        fprintf(stderr, "Error: '%s' is already open.\n", name);
        return;
    }
    OpenFile *file = NULL;
    for (size_t i = 0; i < MAX_OPEN_FILES; ++i)
        if (!fs->open_files[i].used) { file = &fs->open_files[i]; break; }
    if (!file) { fprintf(stderr, "Error: open file limit reached.\n"); return; }
    size_t len = strlen(fs->path) + strlen(entry.name) + 1;
    char *path = malloc(len);
    if (!path) { fprintf(stderr, "Error: out of memory.\n"); return; }
    snprintf(path, len, "%s%s", fs->path, entry.name);
    *file = (OpenFile){0};
    file->used = true;
    file->readable = readable;
    file->writable = writable;
    strcpy(file->name, entry.name);
    strcpy(file->mode, mode);
    file->directory = fs->current_cluster;
    file->entry_offset = entry.offset;
    file->path = path;
}

void command_close(Fat32 *fs, const char *name)
{
    DirEntry entry;
    OpenFile *file = lookup_open(fs, name, &entry);
    if (!file) return;
    free(file->path);
    *file = (OpenFile){0};
}

void command_lsof(Fat32 *fs)
{
    bool any = false;
    for (size_t i = 0; i < MAX_OPEN_FILES; ++i) {
        const OpenFile *file = &fs->open_files[i];
        if (!file->used) continue;
        if (!any) puts("Index Name Mode Offset Path");
        printf("%zu %s %s %" PRIu32 " %s\n", i, file->name,
               file->mode, file->offset, file->path);
        any = true;
    }
    if (!any) puts("No files are open.");
}

static bool parse_number(const char *arg, uint64_t *value)
{
    if (!*arg) return false;
    for (const char *p = arg; *p; ++p)
        if (*p < '0' || *p > '9') return false;
    errno = 0;
    char *end;
    unsigned long long number = strtoull(arg, &end, 10);
    if (errno == ERANGE || *end) return false;
    *value = number;
    return true;
}

void command_lseek(Fat32 *fs, const char *name, const char *offset)
{
    DirEntry entry;
    OpenFile *file = lookup_open(fs, name, &entry);
    uint64_t number;
    if (!file) return;
    if (!parse_number(offset, &number) || number > entry.size) {
        fprintf(stderr, "Error: offset must be between 0 and the file size.\n");
        return;
    }
    file->offset = (uint32_t)number;
}

/* Move to the next cluster, rejecting truncated or cyclic chains. */
static bool visit_cluster(Fat32 *fs, uint32_t cluster, unsigned char *visited)
{
    if (!fat32_valid_cluster(fs, cluster)) return false;
    uint32_t i = cluster - 2;
    unsigned char mask = (unsigned char)(1U << (i % 8));
    if (visited[i / 8] & mask) return false;
    visited[i / 8] |= mask;
    return true;
}

void command_read(Fat32 *fs, const char *name, const char *size)
{
    DirEntry entry;
    OpenFile *file = lookup_open(fs, name, &entry);
    if (!file) return;
    if (!file->readable) {
        fprintf(stderr, "Error: '%s' is not open for reading.\n", name);
        return;
    }
    uint64_t requested;
    if (!parse_number(size, &requested)) {
        fprintf(stderr, "Error: invalid read size.\n");
        return;
    }
    if (file->offset > entry.size) {
        fprintf(stderr, "Error: offset exceeds file size.\n");
        return;
    }
    uint32_t remaining = entry.size - file->offset;
    if (requested < remaining) remaining = (uint32_t)requested;
    if (!remaining) { putchar('\n'); return; }
    uint32_t total = remaining;
    size_t cs = (size_t)fs->bytes_per_sector * fs->sectors_per_cluster;
    unsigned char *buf = malloc(cs);
    unsigned char *visited = calloc(((size_t)fs->total_clusters + 7) / 8, 1);
    if (!buf || !visited) { fprintf(stderr, "Error: out of memory.\n"); goto done; }
    uint32_t cluster = entry.first_cluster;
    if (!visit_cluster(fs, cluster, visited)) goto corrupt;
    for (uint32_t i = 0; i < file->offset / cs; ++i) {
        if (!fat32_next_cluster(fs, cluster, &cluster)) goto done;
        if (!visit_cluster(fs, cluster, visited)) goto corrupt;
    }
    size_t within = file->offset % cs;
    while (remaining) {
        size_t chunk = cs - within;
        if (chunk > remaining) chunk = remaining;
        if (!fat32_read(fs, fat32_cluster_offset(fs, cluster) + within, buf, chunk)) goto done;
        if (fwrite(buf, 1, chunk, stdout) != chunk) {
            fprintf(stderr, "Error: unable to display file data.\n");
            goto done;
        }
        remaining -= (uint32_t)chunk;
        within = 0;
        if (remaining) {
            if (!fat32_next_cluster(fs, cluster, &cluster)) goto done;
            if (!visit_cluster(fs, cluster, visited)) goto corrupt;
        }
    }
    file->offset += total;
    putchar('\n');
    goto done;
corrupt:
    fprintf(stderr, "Error: invalid or truncated file cluster chain.\n");
done:
    free(buf);
    free(visited);
}
