#include "fat32.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static uint64_t fat_offset(const Fat32 *fs, unsigned fat, uint32_t cluster)
{
    return (fs->reserved_sectors + (uint64_t)fat * fs->fat_size) *
           fs->bytes_per_sector + (uint64_t)cluster * 4;
}

/* Preserve the reserved high nibble and honor FAT mirroring flags. */
bool fat32_set_cluster(Fat32 *fs, uint32_t cluster, uint32_t value)
{
    unsigned char old[256][4], raw[4];
    if (!fat32_valid_cluster(fs, cluster)) return false;
    unsigned start = fs->mirror_fats ? 0 : fs->active_fat;
    unsigned end = fs->mirror_fats ? fs->num_fats : start + 1;
    for (unsigned i = start; i < end; ++i)
        if (!fat32_read(fs, fat_offset(fs, i, cluster), old[i], 4)) return false;
    for (unsigned i = start; i < end; ++i) {
        raw[0] = (unsigned char)value;
        raw[1] = (unsigned char)(value >> 8);
        raw[2] = (unsigned char)(value >> 16);
        raw[3] = (old[i][3] & 0xF0) | ((value >> 24) & 0x0F);
        if (!fat32_write(fs, fat_offset(fs, i, cluster), raw, 4)) {
            for (unsigned j = start; j <= i; ++j)
                fat32_write(fs, fat_offset(fs, j, cluster), old[j], 4);
            return false;
        }
    }
    return true;
}

/* FSInfo fields are advisory; mark cached count and next-free hint unknown. */
static void invalidate_hint(Fat32 *fs, uint32_t sector)
{
    unsigned char raw[512];
    const unsigned char unknown[8] = {255,255,255,255,255,255,255,255};
    if (!sector || sector >= fs->reserved_sectors) return;
    uint64_t offset = (uint64_t)sector * fs->bytes_per_sector;
    if (fat32_read(fs, offset, raw, sizeof raw) &&
        memcmp(raw, "RRaA", 4) == 0 && memcmp(raw + 484, "rrAa", 4) == 0)
        fat32_write(fs, offset + 488, unknown, sizeof unknown);
}

static size_t cluster_size(const Fat32 *fs)
{
    return (size_t)fs->bytes_per_sector * fs->sectors_per_cluster;
}

/* Allocate an empty cluster, or return zero on failure. */
static uint32_t allocate_cluster(Fat32 *fs)
{
    for (uint32_t c = 2; c <= fs->total_clusters + 1; ++c) {
        uint32_t value;
        if (!fat32_next_cluster(fs, c, &value)) return 0;
        if (value) continue;
        unsigned char *zero = calloc(cluster_size(fs), 1);
        if (!zero) { fprintf(stderr, "Error: out of memory.\n"); return 0; }
        bool ok = fat32_write(fs, fat32_cluster_offset(fs, c), zero, cluster_size(fs));
        free(zero);
        if (!ok || !fat32_set_cluster(fs, c, 0x0FFFFFFFU)) return 0;
        invalidate_hint(fs, fs->fsinfo_sector);
        if (fs->backup_boot && fs->backup_boot != 0xFFFF)
            invalidate_hint(fs, (uint32_t)fs->backup_boot + fs->fsinfo_sector);
        return c;
    }
    fprintf(stderr, "Error: no free clusters.\n");
    return 0;
}

/* Make an uppercase, space-padded short name. */
static bool encode_name(const char *name, unsigned char raw[11])
{
    size_t base = 0, ext = 0;
    bool extension = false;
    memset(raw, ' ', 11);
    for (; *name; ++name) {
        unsigned char ch = (unsigned char)*name;
        if (ch == '.' && base && !extension) { extension = true; continue; }
        if (ch <= 32 || ch >= 127 || strchr("\"*+,/:;<=>?[\\]|.", ch)) return false;
        if (extension) {
            if (ext == 3) return false;
            raw[8 + ext++] = (unsigned char)toupper(ch);
        } else {
            if (base == 8) return false;
            raw[base++] = (unsigned char)toupper(ch);
        }
    }
    return base && (!extension || ext);
}

static void make_entry(unsigned char raw[32], const unsigned char name[11],
                       uint8_t attr, uint32_t cluster)
{
    memset(raw, 0, 32);
    memcpy(raw, name, 11);
    raw[11] = attr;
    /* FAT date 1980-01-01; size and times default to zero. */
    raw[16] = raw[18] = raw[24] = 0x21;
    raw[20] = (unsigned char)(cluster >> 16);
    raw[21] = (unsigned char)(cluster >> 24);
    raw[26] = (unsigned char)cluster;
    raw[27] = (unsigned char)(cluster >> 8);
}

typedef struct {
    uint64_t offset, next_offset;
    uint32_t tail, tail_value;
    bool extend, end_marker, has_next;
} Slot;

/* Reuse deleted entries, stop at end marker, or request directory growth. */
static bool find_slot(Fat32 *fs, Slot *slot)
{
    size_t size = cluster_size(fs);
    unsigned char *buf = malloc(size);
    if (!buf) { fprintf(stderr, "Error: out of memory.\n"); return false; }
    uint32_t c = fs->current_cluster;
    bool ok = false;
    memset(slot, 0, sizeof *slot);
    for (uint32_t count = 0; count < fs->total_clusters; ++count) {
        if (!fat32_valid_cluster(fs, c)) break;
        uint64_t offset = fat32_cluster_offset(fs, c);
        if (!fat32_read(fs, offset, buf, size)) break;
        for (size_t i = 0; i < size; i += 32) {
            if (buf[i] == 0xE5 || buf[i] == 0) {
                slot->offset = offset + i;
                slot->end_marker = buf[i] == 0;
                if (slot->end_marker) {
                    if (i + 32 < size) {
                        slot->has_next = true;
                        slot->next_offset = offset + i + 32;
                    } else {
                        uint32_t next;
                        if (!fat32_next_cluster(fs, c, &next)) goto done;
                        if (next < FAT32_EOC) {
                            if (!fat32_valid_cluster(fs, next)) goto done;
                            slot->has_next = true;
                            slot->next_offset = fat32_cluster_offset(fs, next);
                        }
                    }
                }
                ok = true;
                goto done;
            }
        }
        uint32_t next;
        if (!fat32_next_cluster(fs, c, &next)) break;
        if (next >= FAT32_EOC) {
            slot->extend = true;
            slot->tail = c;
            slot->tail_value = next;
            ok = true;
            break;
        }
        c = next;
    }
done:
    free(buf);
    if (!ok) fprintf(stderr, "Error: unable to locate a directory slot.\n");
    return ok;
}

static bool init_directory(Fat32 *fs, uint32_t cluster)
{
    unsigned char entries[64];
    make_entry(entries, (const unsigned char *)".          ", FAT32_DIRECTORY, cluster);
    uint32_t parent = fs->current_cluster == fs->root_cluster ? 0 : fs->current_cluster;
    make_entry(entries + 32, (const unsigned char *)"..         ", FAT32_DIRECTORY, parent);
    return fat32_write(fs, fat32_cluster_offset(fs, cluster), entries, sizeof entries);
}

static void create_entry(Fat32 *fs, const char *name, bool directory)
{
    unsigned char short_name[11], raw[32];
    DirEntry existing;
    if (!encode_name(name, short_name)) {
        fprintf(stderr, "Error: invalid short FAT32 name '%s'.\n", name);
        return;
    }
    int found = fat32_find(fs, fs->current_cluster, name, &existing);
    if (found < 0) return;
    if (found) { fprintf(stderr, "Error: '%s' already exists.\n", name); return; }
    Slot slot;
    if (!find_slot(fs, &slot)) return;
    uint32_t child = 0, growth = 0;
    if (directory) {
        child = allocate_cluster(fs);
        if (!child) return;
        if (!init_directory(fs, child)) goto fail;
    }
    if (slot.extend) {
        growth = allocate_cluster(fs);
        if (!growth) goto fail;
        slot.offset = fat32_cluster_offset(fs, growth);
        if (!fat32_set_cluster(fs, slot.tail, growth)) goto fail;
    }
    /* Preserve the logical end of the directory when consuming its marker. */
    if (slot.end_marker && slot.has_next) {
        unsigned char zero = 0;
        if (!fat32_write(fs, slot.next_offset, &zero, 1)) goto fail;
    }
    make_entry(raw, short_name, directory ? FAT32_DIRECTORY : 0x20, child);
    if (fat32_write(fs, slot.offset, raw, sizeof raw)) return;
fail:
    if (growth) {
        if (fat32_set_cluster(fs, slot.tail, slot.tail_value))
            fat32_set_cluster(fs, growth, 0);
    }
    if (child) fat32_set_cluster(fs, child, 0);
}

void command_mkdir(Fat32 *fs, const char *name)
{
    create_entry(fs, name, true);
}

void command_creat(Fat32 *fs, const char *name)
{
    create_entry(fs, name, false);
}
