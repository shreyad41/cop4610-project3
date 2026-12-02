#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "fat32.h"

static const char *BAD_CHARS = "\"*+,./:;<=>?[\\]| ";

bool fs_format_name(const char *in, uint8_t out[FAT_NAME_LEN])
{
    size_t len = strlen(in);
    if (len == 0 || len > MAX_NAME_LEN)
        return false;
    if (strcmp(in, ".") == 0 || strcmp(in, "..") == 0)
        return false;

    memset(out, ' ', FAT_NAME_LEN);
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c < 0x20 || strchr(BAD_CHARS, c) != NULL)
            return false;
        out[i] = (uint8_t)toupper(c);
    }
    return true;
}

void fs_unformat_name(const uint8_t fat_name[FAT_NAME_LEN], char *out)
{
    int n = 0;
    for (int i = 0; i < 8 && fat_name[i] != ' '; i++)
        out[n++] = (char)fat_name[i];
    if (fat_name[8] != ' ') {
        out[n++] = '.';
        for (int i = 8; i < 11 && fat_name[i] != ' '; i++)
            out[n++] = (char)fat_name[i];
    }
    out[n] = '\0';
}

void fs_set_entry_cluster(DirEntry *e, uint32_t cluster)
{
    e->DIR_FstClusHI = (uint16_t)((cluster >> 16) & 0xFFFF);
    e->DIR_FstClusLO = (uint16_t)(cluster & 0xFFFF);
}

#define FSI_LEAD_SIG        0x41615252
#define FSI_STRUC_SIG       0x61417272
#define FSI_STRUC_SIG_OFF   484
#define FSI_FREE_COUNT_OFF  488
#define FSI_UNKNOWN         0xFFFFFFFF

static void fsinfo_adjust_free(int delta)
{
    uint16_t sector = fs_bpb.BPB_FSInfo;
    if (sector == 0 || sector == 0xFFFF)
        return;

    long base = (long)sector * fs_bpb.BPB_BytsPerSec;
    uint32_t lead = 0, struc = 0, count = 0;

    fseek(fs_img, base, SEEK_SET);
    if (fread(&lead, 4, 1, fs_img) != 1 || lead != FSI_LEAD_SIG)
        return;
    fseek(fs_img, base + FSI_STRUC_SIG_OFF, SEEK_SET);
    if (fread(&struc, 4, 1, fs_img) != 1 || struc != FSI_STRUC_SIG)
        return;
    if (fread(&count, 4, 1, fs_img) != 1 || count == FSI_UNKNOWN)
        return;

    count = (uint32_t)((int64_t)count + delta);
    fseek(fs_img, base + FSI_FREE_COUNT_OFF, SEEK_SET);
    fwrite(&count, 4, 1, fs_img);
}

void fs_set_fat(uint32_t cluster, uint32_t value)
{
    long saved = ftell(fs_img);
    bool was_free = false;

    for (uint8_t i = 0; i < fs_bpb.BPB_NumFATs; i++) {
        long off = fs_fat_entry_offset(cluster, i);
        uint32_t old = 0;

        fseek(fs_img, off, SEEK_SET);
        if (fread(&old, FAT_ENTRY_SIZE, 1, fs_img) != 1)
            old = 0;
        if (i == 0)
            was_free = ((old & FAT_MASK) == FAT_FREE);

        uint32_t updated = (old & ~FAT_MASK) | (value & FAT_MASK);
        fseek(fs_img, off, SEEK_SET);   /* required between read and write */
        fwrite(&updated, FAT_ENTRY_SIZE, 1, fs_img);
    }

    bool now_free = ((value & FAT_MASK) == FAT_FREE);
    if (was_free && !now_free)
        fsinfo_adjust_free(-1);
    else if (!was_free && now_free)
        fsinfo_adjust_free(+1);

    fflush(fs_img);
    fseek(fs_img, saved, SEEK_SET);
}

uint32_t fs_alloc_cluster(void)
{
    long saved = ftell(fs_img);
    uint32_t last = fs_total_data_clusters() + 1;   /* valid: 2 .. N+1 */
    uint32_t found = 0;

    for (uint32_t c = 2; c <= last; c++) {
        if (fs_next_cluster(c) == FAT_FREE) {
            found = c;
            break;
        }
    }
    if (found == 0) {
        fseek(fs_img, saved, SEEK_SET);
        return 0;
    }

    uint32_t size = fs_bytes_per_cluster();
    uint8_t *zeros = calloc(size, 1);
    if (zeros == NULL) {
        fseek(fs_img, saved, SEEK_SET);
        return 0;
    }
    fseek(fs_img, fs_cluster_offset(found), SEEK_SET);
    fwrite(zeros, 1, size, fs_img);
    free(zeros);

    fs_set_fat(found, FAT_EOC_WRITE);   /* claims it in every FAT copy */

    fflush(fs_img);
    fseek(fs_img, saved, SEEK_SET);
    return found;
}

uint32_t fs_extend_chain(uint32_t first_cluster)
{
    long saved = ftell(fs_img);
    uint32_t new_clus = fs_alloc_cluster();

    if (new_clus != 0 && first_cluster >= 2) {
        uint32_t limit = fs_total_data_clusters();   /* guards against loops */
        uint32_t c = first_cluster;
        uint32_t next = fs_next_cluster(c);

        for (uint32_t steps = 0; !FAT_IS_EOC(next) && next >= 2 && steps < limit;
             steps++) {
            c = next;
            next = fs_next_cluster(c);
        }
        fs_set_fat(c, new_clus);
    }

    fseek(fs_img, saved, SEEK_SET);
    return new_clus;
}

void fs_free_chain(uint32_t first_cluster)
{
    long saved = ftell(fs_img);
    uint32_t last = fs_total_data_clusters() + 1;
    uint32_t c = first_cluster;

    for (uint32_t steps = 0; c >= 2 && c <= last && steps < last; steps++) {
        uint32_t next = fs_next_cluster(c);   /* read BEFORE freeing */
        fs_set_fat(c, FAT_FREE);
        if (FAT_IS_EOC(next))
            break;
        c = next;
    }

    fseek(fs_img, saved, SEEK_SET);
}

long fs_find_free_slot(uint32_t dir_cluster)
{
    long saved = ftell(fs_img);
    uint32_t csize = fs_bytes_per_cluster();
    uint32_t limit = fs_total_data_clusters();
    uint32_t c = dir_cluster;
    long result = -1;
    bool found = false;

    for (uint32_t steps = 0; !found && steps < limit; steps++) {
        long base = fs_cluster_offset(c);

        for (uint32_t off = 0; off < csize; off += DIR_ENTRY_SIZE) {
            uint8_t first = 0;
            fseek(fs_img, base + off, SEEK_SET);
            if (fread(&first, 1, 1, fs_img) != 1)
                break;
            if (first == ENTRY_END || first == ENTRY_DELETED) {
                result = base + off;
                found = true;
                break;
            }
        }
        if (found)
            break;

        uint32_t next = fs_next_cluster(c);
        if (FAT_IS_EOC(next) || next < 2)
            break;
        c = next;
    }

    if (!found) {
        uint32_t new_clus = fs_extend_chain(dir_cluster);
        if (new_clus != 0)
            result = fs_cluster_offset(new_clus);
    }

    fseek(fs_img, saved, SEEK_SET);
    return result;
}

void fs_write_entry(long entry_offset, const DirEntry *e)
{
    long saved = ftell(fs_img);

    fseek(fs_img, entry_offset, SEEK_SET);
    fwrite(e, DIR_ENTRY_SIZE, 1, fs_img);
    fflush(fs_img);

    fseek(fs_img, saved, SEEK_SET);
}
