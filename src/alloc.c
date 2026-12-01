#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "fat32.h"

static const char *BAD_CHARS = "\"*+,./:;<=>?[\\]| ";

/* ------------------------------------------------------------------------
 * Names
 * ---------------------------------------------------------------------- */

/* "foo" -> "FOO        " (11 bytes, space padded, uppercase).
 * Returns false if empty, too long, "." / "..", or has a bad char.
 * Prints nothing; the calling command prints its own error. */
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

/* "FOO        " -> "FOO". An existing entry with an extension
 * ("README  TXT") becomes "README.TXT". out needs 13 bytes. */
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

/* Stores a cluster number in an entry's split HI/LO fields. */
void fs_set_entry_cluster(DirEntry *e, uint32_t cluster)
{
    e->DIR_FstClusHI = (uint16_t)((cluster >> 16) & 0xFFFF);
    e->DIR_FstClusLO = (uint16_t)(cluster & 0xFFFF);
}

/* ------------------------------------------------------------------------
 * FAT updates
 * ---------------------------------------------------------------------- */

/* Writes value into cluster's entry in EVERY FAT copy.
 * Only the low 28 bits are ours; the top 4 reserved bits are kept as-is. */
void fs_set_fat(uint32_t cluster, uint32_t value)
{
    long saved = ftell(fs_img);

    for (uint8_t i = 0; i < fs_bpb.BPB_NumFATs; i++) {
        long off = fs_fat_entry_offset(cluster, i);
        uint32_t old = 0;

        fseek(fs_img, off, SEEK_SET);
        if (fread(&old, FAT_ENTRY_SIZE, 1, fs_img) != 1)
            old = 0;

        uint32_t updated = (old & ~FAT_MASK) | (value & FAT_MASK);
        fseek(fs_img, off, SEEK_SET);   /* required between read and write */
        fwrite(&updated, FAT_ENTRY_SIZE, 1, fs_img);
    }

    fflush(fs_img);
    fseek(fs_img, saved, SEEK_SET);
}

/* ------------------------------------------------------------------------
 * Cluster allocation and freeing
 * ---------------------------------------------------------------------- */

/* Finds the first free cluster, zeroes its data, and marks it end-of-chain.
 * Returns the cluster number, or 0 if the image is full (caller prints). */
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

    /* Zero the data first: a new directory must start with all entries free. */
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

/* Allocates a new cluster and links it after the last cluster of the chain
 * starting at first_cluster. If first_cluster < 2 (empty file), the new
 * cluster is just returned; the caller stores it in the DirEntry.
 * Returns the new cluster, or 0 if the image is full. */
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

/* Sets every FAT entry in the chain to FAT_FREE (in all FAT copies).
 * No-op if first_cluster < 2 (e.g. a size-0 file made by creat). */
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

/* ------------------------------------------------------------------------
 * Directory entries
 * ---------------------------------------------------------------------- */

/* Returns the byte offset of the first free 32-byte slot (first byte 0x00 or
 * 0xE5) in the directory's cluster chain. If every cluster is full, grows the
 * directory by one zeroed cluster and returns its first slot.
 * Returns -1 if the image is full. */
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

/* Writes one 32-byte directory entry at entry_offset and flushes. */
void fs_write_entry(long entry_offset, const DirEntry *e)
{
    long saved = ftell(fs_img);

    fseek(fs_img, entry_offset, SEEK_SET);
    fwrite(e, DIR_ENTRY_SIZE, 1, fs_img);
    fflush(fs_img);

    fseek(fs_img, saved, SEEK_SET);
}
