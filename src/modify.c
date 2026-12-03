#include "fat32.h"
#include <stdlib.h>
#include <string.h>

/* Undo records preserve the original image on recoverable write failures. */
typedef struct Undo {
    struct Undo *next;
    uint64_t offset;
    size_t size;
    uint32_t cluster, value;
    unsigned char bytes[];
} Undo;

typedef struct {
    Fat32 *fs;
    Undo *head;
    bool fat_changed;
} Change;

static void error(const char *message)
{
    fprintf(stderr, "Error: %s.\n", message);
}

static size_t cluster_bytes(const Fat32 *fs)
{
    return (size_t)fs->bytes_per_sector * fs->sectors_per_cluster;
}

static bool change_bytes(Change *tx, uint64_t offset, const void *data, size_t size)
{
    if (!size) return true;
    Undo *u = malloc(sizeof *u + size);
    if (!u) { error("out of memory"); return false; }
    if (!fat32_read(tx->fs, offset, u->bytes, size)) { free(u); return false; }
    u->offset = offset;
    u->size = size;
    u->cluster = 0;
    u->next = tx->head;
    tx->head = u;
    return fat32_write(tx->fs, offset, data, size);
}

static bool change_fat(Change *tx, uint32_t cluster, uint32_t value)
{
    Undo *u = malloc(sizeof *u);
    if (!u) { error("out of memory"); return false; }
    if (!fat32_next_cluster(tx->fs, cluster, &u->value)) { free(u); return false; }
    u->cluster = cluster;
    u->next = tx->head;
    tx->head = u;
    tx->fat_changed = true;
    return fat32_set_cluster(tx->fs, cluster, value);
}

static void finish(Change *tx, bool success)
{
    bool restored = true;
    while (tx->head) {
        Undo *u = tx->head;
        tx->head = u->next;
        if (!success) {
            bool ok = u->cluster ? fat32_set_cluster(tx->fs, u->cluster, u->value) :
                      fat32_write(tx->fs, u->offset, u->bytes, u->size);
            if (!ok) restored = false;
        }
        free(u);
    }
    if (!restored) error("rollback failed; inspect the image before continuing");
    if (tx->fat_changed && (success || !restored)) fat32_invalidate_hints(tx->fs);
}

/* Read and validate an entire FAT chain before changing it. */
typedef struct {
    uint32_t *items;
    size_t count, capacity;
} Chain;

static bool append(Chain *chain, uint32_t cluster)
{
    if (chain->count == chain->capacity) {
        size_t cap = chain->capacity ? chain->capacity * 2 : 16;
        if (cap > SIZE_MAX / sizeof *chain->items) return false;
        uint32_t *p = realloc(chain->items, cap * sizeof *p);
        if (!p) { error("out of memory"); return false; }
        chain->items = p;
        chain->capacity = cap;
    }
    chain->items[chain->count++] = cluster;
    return true;
}

static bool load_chain(Fat32 *fs, uint32_t cluster, Chain *chain)
{
    if (!cluster) return true; /* zero-length file */
    unsigned char *seen = calloc(((size_t)fs->total_clusters + 7) / 8, 1);
    if (!seen) { error("out of memory"); return false; }
    bool ok = false;
    for (;;) {
        if (!fat32_valid_cluster(fs, cluster)) break;
        uint32_t i = cluster - 2;
        unsigned char mask = (unsigned char)(1U << (i % 8));
        if (seen[i / 8] & mask) break;
        seen[i / 8] |= mask;
        if (!append(chain, cluster)) break;
        uint32_t next;
        if (!fat32_next_cluster(fs, cluster, &next)) break;
        if (next >= FAT32_EOC) { ok = true; break; }
        cluster = next;
    }
    free(seen);
    if (!ok) error("invalid FAT cluster chain");
    return ok;
}

static bool grow_chain(Change *tx, Chain *chain, size_t needed)
{
    Fat32 *fs = tx->fs;
    size_t old_count = chain->count;
    if (needed <= old_count) return true;
    if (needed > fs->total_clusters) { error("not enough free clusters"); return false; }
    /* Find all the space first, so a full disk never partially changes a file. */
    for (uint32_t c = 2; c <= fs->total_clusters + 1 && chain->count < needed; ++c) {
        uint32_t value;
        if (!fat32_next_cluster(fs, c, &value)) return false;
        if (!value && !append(chain, c)) return false;
    }
    if (chain->count < needed) { error("not enough free clusters"); return false; }
    size_t cs = cluster_bytes(fs);
    unsigned char *zero = calloc(cs, 1);
    if (!zero) { error("out of memory"); return false; }
    bool ok = true;
    for (size_t i = old_count; i < needed && ok; ++i) {
        uint32_t c = chain->items[i];
        ok = change_fat(tx, c, 0x0FFFFFFFU) &&
             change_bytes(tx, fat32_cluster_offset(fs, c), zero, cs);
        if (ok && i) ok = change_fat(tx, chain->items[i - 1], c);
    }
    free(zero);
    return ok;
}

static void put_cluster(unsigned char raw[32], uint32_t cluster)
{
    raw[20] = (unsigned char)(cluster >> 16);
    raw[21] = (unsigned char)((raw[21] & 0xF0) | ((cluster >> 24) & 0x0F));
    raw[26] = (unsigned char)cluster;
    raw[27] = (unsigned char)(cluster >> 8);
}

static void put_size(unsigned char raw[32], uint32_t size)
{
    for (unsigned i = 0; i < 4; ++i) raw[28 + i] = (unsigned char)(size >> (8 * i));
}

static bool lookup(Fat32 *fs, const char *name, DirEntry *entry)
{
    int found = fat32_find(fs, fs->current_cluster, name, entry);
    if (found == 0) fprintf(stderr, "Error: '%s' does not exist.\n", name);
    return found == 1;
}

static bool special(const char *name)
{
    return strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
}

/* Remove adjacent long-name metadata when removing or renaming a short entry.
 * Long names are not supported by this shell; leaving stale ones is unsafe. */
static bool discard_lfn(Change *tx, uint64_t entry_offset)
{
    Fat32 *fs = tx->fs;
    Chain chain = {0};
    uint64_t offsets[20];
    size_t count = 0, cs = cluster_bytes(fs);
    unsigned char *buf = malloc(cs);
    bool ok = false;
    if (!buf) { error("out of memory"); return false; }
    if (!load_chain(fs, fs->current_cluster, &chain)) goto done;
    for (size_t i = 0; i < chain.count; ++i) {
        uint64_t base = fat32_cluster_offset(fs, chain.items[i]);
        if (!fat32_read(fs, base, buf, cs)) goto done;
        for (size_t j = 0; j < cs; j += 32) {
            unsigned char *raw = buf + j;
            if (base + j == entry_offset) {
                unsigned char deleted = 0xE5;
                ok = true;
                for (size_t k = 0; k < count && ok; ++k)
                    ok = change_bytes(tx, offsets[k], &deleted, 1);
                goto done;
            }
            if (!raw[0]) goto done;
            if (raw[0] != 0xE5 && raw[11] == 0x0F) {
                if (count < 20) offsets[count++] = base + j;
                else { error("invalid long-name sequence"); goto done; }
            } else count = 0;
        }
    }
done:
    free(buf);
    free(chain.items);
    if (!ok) error("unable to update directory name metadata");
    return ok;
}

/* PART 5: write quoted data, preserving bytes outside the requested range. */
void command_write(Fat32 *fs, const char *name, const char *quoted)
{
    DirEntry entry;
    if (!lookup(fs, name, &entry)) return;
    if (entry.attributes & FAT32_DIRECTORY) { error("cannot write to a directory"); return; }
    OpenFile *file = fat32_open_entry(fs, entry.offset);
    if (!file || !file->writable) { error("file is not open for writing"); return; }
    size_t length = strlen(quoted);
    if (length < 2 || quoted[0] != '"' || quoted[length - 1] != '"') {
        error("write requires a string enclosed in double quotes"); return;
    }
    length -= 2;
    if (file->offset > entry.size || length > UINT32_MAX - file->offset) {
        error("invalid offset or file size exceeds FAT32 limit"); return;
    }
    if (!length) return;
    uint32_t end = file->offset + (uint32_t)length;
    uint32_t new_size = end > entry.size ? end : entry.size;
    size_t cs = cluster_bytes(fs);
    size_t needed = (size_t)(((uint64_t)new_size + cs - 1) / cs);
    Chain chain = {0};
    Change tx = {fs, NULL, false};
    bool ok = false;
    unsigned char raw[32];
    if (!load_chain(fs, entry.first_cluster, &chain)) goto done;
    if ((uint64_t)chain.count * cs < entry.size) { error("truncated file chain"); goto done; }
    if (!fat32_read(fs, entry.offset, raw, sizeof raw)) goto done;
    if (!grow_chain(&tx, &chain, needed)) goto done;
    size_t pos = file->offset, remaining = length;
    const char *data = quoted + 1;
    while (remaining) {
        size_t within = pos % cs;
        size_t chunk = cs - within;
        if (chunk > remaining) chunk = remaining;
        uint64_t offset = fat32_cluster_offset(fs, chain.items[pos / cs]) + within;
        if (!change_bytes(&tx, offset, data, chunk)) goto done;
        pos += chunk;
        data += chunk;
        remaining -= chunk;
    }
    put_cluster(raw, chain.items[0]);
    put_size(raw, new_size);
    ok = change_bytes(&tx, entry.offset, raw, sizeof raw);
    if (ok) file->offset = end;
done:
    finish(&tx, ok);
    free(chain.items);
}

/* Determine whether a directory or one of its descendants contains an open file. */
static bool open_under(Fat32 *fs, const DirEntry *entry)
{
    size_t parent = strlen(fs->path), name = strlen(entry->name);
    for (size_t i = 0; i < MAX_OPEN_FILES; ++i) {
        OpenFile *f = &fs->open_files[i];
        if (f->used && (f->directory == entry->first_cluster ||
            (f->path && strlen(f->path) > parent + name &&
             !strncmp(f->path, fs->path, parent) &&
             !strncmp(f->path + parent, entry->name, name) &&
             f->path[parent + name] == '/'))) return true;
    }
    return false;
}

/* Insert the existing raw directory entry without changing its data chain. */
static bool insert_entry(Change *tx, uint32_t dir, const unsigned char raw[32])
{
    Fat32 *fs = tx->fs;
    Fat32Slot slot;
    if (!fat32_find_slot(fs, dir, &slot)) return false;
    if (slot.extend) {
        Chain chain = {0};
        bool ok = append(&chain, slot.tail) && grow_chain(tx, &chain, 2);
        if (ok) slot.offset = fat32_cluster_offset(fs, chain.items[1]);
        free(chain.items);
        if (!ok) return false;
    }
    if (slot.end_marker && slot.has_next) {
        unsigned char zero = 0;
        if (!change_bytes(tx, slot.next_offset, &zero, 1)) return false;
    }
    return change_bytes(tx, slot.offset, raw, 32);
}

void command_mv(Fat32 *fs, const char *name, const char *destination)
{
    DirEntry source, target, dotdot;
    if (special(name)) { error("cannot move . or .."); return; }
    if (!lookup(fs, name, &source)) return;
    bool is_dir = (source.attributes & FAT32_DIRECTORY) != 0;
    if (fat32_open_entry(fs, source.offset) || (is_dir && open_under(fs, &source))) {
        error("close open files before moving"); return;
    }
    int found = fat32_find(fs, fs->current_cluster, destination, &target);
    if (found < 0) return;
    unsigned char raw[32], new_name[11];
    if (!fat32_read(fs, source.offset, raw, sizeof raw)) return;
    Change tx = {fs, NULL, false};
    bool ok = false;
    if (!found) {
        if (!fat32_encode_name(destination, new_name)) { error("invalid destination name"); return; }
        memcpy(raw, new_name, 11);
        raw[12] &= (unsigned char)~0x18; /* clear old short-name case flags */
        ok = discard_lfn(&tx, source.offset) &&
             change_bytes(&tx, source.offset, raw, sizeof raw);
        goto done;
    }
    if (!(target.attributes & FAT32_DIRECTORY)) { error("destination is an existing file"); return; }
    uint32_t dir = target.first_cluster;
    if (!dir && !strcmp(destination, "..")) dir = fs->root_cluster;
    if (!fat32_valid_cluster(fs, dir) || dir == fs->current_cluster ||
        (is_dir && dir == source.first_cluster)) {
        error("invalid move destination"); return;
    }
    DirEntry collision;
    found = fat32_find(fs, dir, source.name, &collision);
    if (found < 0) return;
    if (found) { error("destination already contains that name"); return; }
    unsigned char parent_raw[32];
    if (is_dir) {
        if (fat32_find(fs, source.first_cluster, "..", &dotdot) != 1 ||
            !fat32_read(fs, dotdot.offset, parent_raw, sizeof parent_raw)) {
            error("directory has no valid parent entry"); return;
        }
        put_cluster(parent_raw, dir == fs->root_cluster ? 0 : dir);
    }
    if (!insert_entry(&tx, dir, raw)) goto done;
    if (is_dir && !change_bytes(&tx, dotdot.offset, parent_raw, sizeof parent_raw)) goto done;
    unsigned char deleted = 0xE5;
    ok = discard_lfn(&tx, source.offset) &&
         change_bytes(&tx, source.offset, &deleted, 1);
done:
    finish(&tx, ok);
}

/* PART 6: a directory is empty only when all live short entries are . or ... */
static bool empty_directory(Fat32 *fs, const Chain *chain)
{
    size_t cs = cluster_bytes(fs);
    unsigned char *buf = malloc(cs);
    if (!buf) { error("out of memory"); return false; }
    bool empty = true;
    for (size_t i = 0; i < chain->count; ++i) {
        if (!fat32_read(fs, fat32_cluster_offset(fs, chain->items[i]), buf, cs)) {
            empty = false; break;
        }
        for (size_t j = 0; j < cs; j += 32) {
            unsigned char *raw = buf + j;
            if (!raw[0]) goto done;
            if (raw[0] == 0xE5 || (raw[11] & 0x08)) continue;
            if (!memcmp(raw, ".          ", 11) || !memcmp(raw, "..         ", 11)) continue;
            empty = false;
            goto done;
        }
    }
done:
    free(buf);
    return empty;
}

static void remove_entry(Fat32 *fs, const char *name, bool directory)
{
    DirEntry entry;
    if (special(name)) { error("cannot remove . or .."); return; }
    if (!lookup(fs, name, &entry)) return;
    if (((entry.attributes & FAT32_DIRECTORY) != 0) != directory) {
        error(directory ? "not a directory" : "cannot rm a directory"); return;
    }
    if (fat32_open_entry(fs, entry.offset) || (directory && open_under(fs, &entry))) {
        error("cannot remove an open file or directory containing open files"); return;
    }
    if (directory && (!fat32_valid_cluster(fs, entry.first_cluster) ||
        entry.first_cluster == fs->root_cluster || entry.first_cluster == fs->current_cluster)) {
        error("invalid directory cluster"); return;
    }
    Chain chain = {0};
    Change tx = {fs, NULL, false};
    bool ok = false;
    if (!load_chain(fs, entry.first_cluster, &chain)) goto done;
    if (!directory && (uint64_t)chain.count * cluster_bytes(fs) < entry.size) {
        error("truncated file chain"); goto done;
    }
    if (directory && !empty_directory(fs, &chain)) { error("directory is not empty"); goto done; }
    unsigned char deleted = 0xE5;
    if (!discard_lfn(&tx, entry.offset) ||
        !change_bytes(&tx, entry.offset, &deleted, 1)) goto done;
    for (size_t i = 0; i < chain.count; ++i)
        if (!change_fat(&tx, chain.items[i], 0)) goto done;
    ok = true;
done:
    finish(&tx, ok);
    free(chain.items);
}

void command_rm(Fat32 *fs, const char *name)
{
    remove_entry(fs, name, false);
}

void command_rmdir(Fat32 *fs, const char *name)
{
    remove_entry(fs, name, true);
}
