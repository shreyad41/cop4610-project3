/*
 * delete.c - Part 6: rm and rmdir.
 *
 * Both commands check everything first and print an error without touching
 * the image if anything is wrong. On success they mark the directory entry
 * deleted FIRST and free its clusters SECOND: if something fails in between,
 * the worst case is a few lost clusters, never an entry pointing at free space.
 */
#include <string.h>
#include "fat32.h"
#include "delete.h"

/* True if any open-file slot refers to the entry at entry_offset.
 * Matching on the entry's position avoids any name/case mismatch. */
static bool entry_is_open(long entry_offset)
{
    for (int i = 0; i < MAX_OPEN_FILES; i++) {
        if (fs_open_files[i].in_use && fs_open_files[i].entry_offset == entry_offset)
            return true;
    }
    return false;
}

/* Sets the first name byte of the entry at offset to ENTRY_DELETED (0xE5). */
static void write_deleted_marker(long offset)
{
    uint8_t mark = ENTRY_DELETED;
    fseek(fs_img, offset, SEEK_SET);
    fwrite(&mark, 1, 1, fs_img);
}

/* Marks the short entry at entry_offset deleted, plus any long-name (LFN)
 * entries directly before it in the same cluster, so a mounted image does
 * not show a leftover long name. */
static void mark_deleted(long entry_offset)
{
    long saved = ftell(fs_img);
    long data_start = fs_cluster_offset(2);
    long csize = (long)fs_bytes_per_cluster();

    write_deleted_marker(entry_offset);

    long off = entry_offset;
    while ((off - data_start) % csize != 0) {        /* stop at cluster start */
        off -= DIR_ENTRY_SIZE;
        DirEntry prev;
        fseek(fs_img, off, SEEK_SET);
        if (fread(&prev, DIR_ENTRY_SIZE, 1, fs_img) != 1)
            break;
        if (prev.DIR_Attr != ATTR_LONG_NAME || prev.DIR_Name[0] == ENTRY_DELETED)
            break;
        write_deleted_marker(off);
    }

    fflush(fs_img);
    fseek(fs_img, saved, SEEK_SET);
}

/* True if the directory starting at dir_cluster holds anything besides
 * ".", "..", deleted entries, and long-name entries. */
static bool dir_is_empty(uint32_t dir_cluster)
{
    long saved = ftell(fs_img);
    uint32_t csize = fs_bytes_per_cluster();
    uint32_t limit = fs_total_data_clusters();
    uint32_t c = dir_cluster;
    bool empty = true;
    bool done = false;

    for (uint32_t steps = 0; c >= 2 && !done && steps < limit; steps++) {
        long base = fs_cluster_offset(c);

        for (uint32_t off = 0; off < csize; off += DIR_ENTRY_SIZE) {
            DirEntry e;
            fseek(fs_img, base + off, SEEK_SET);
            if (fread(&e, DIR_ENTRY_SIZE, 1, fs_img) != 1) {
                done = true;
                break;
            }
            if (e.DIR_Name[0] == ENTRY_END) {            /* nothing after this */
                done = true;
                break;
            }
            if (e.DIR_Name[0] == ENTRY_DELETED || e.DIR_Attr == ATTR_LONG_NAME)
                continue;
            if (memcmp(e.DIR_Name, ".          ", FAT_NAME_LEN) == 0 ||
                memcmp(e.DIR_Name, "..         ", FAT_NAME_LEN) == 0)
                continue;
            empty = false;
            done = true;
            break;
        }
        if (done)
            break;

        uint32_t next = fs_next_cluster(c);
        if (FAT_IS_EOC(next) || next < 2)
            break;
        c = next;
    }

    fseek(fs_img, saved, SEEK_SET);
    return empty;
}

/* rm FILENAME - removes a file from the cwd and frees its clusters. */
void cmd_rm(tokenlist *tokens)
{
    if (tokens->size != 2) {
        fs_error("usage: rm FILENAME");
        return;
    }

    const char *arg = tokens->items[1];
    if (strcmp(arg, ".") == 0 || strcmp(arg, "..") == 0) {
        fs_error("rm: '%s' is a directory", arg);
        return;
    }

    uint8_t name[FAT_NAME_LEN];
    DirEntry e;
    long entry_offset;
    if (!fs_format_name(arg, name) ||
        !fs_find_entry(fs_cwd_cluster, name, &e, &entry_offset)) {
        fs_error("rm: '%s' does not exist", arg);
        return;
    }
    if (e.DIR_Attr & ATTR_DIRECTORY) {
        fs_error("rm: '%s' is a directory", arg);
        return;
    }
    if (entry_is_open(entry_offset)) {
        fs_error("rm: '%s' is open, close it first", arg);
        return;
    }

    mark_deleted(entry_offset);
    fs_free_chain(fs_entry_cluster(&e));    /* no-op for a 0-byte file */
}

/* rmdir DIRNAME - removes an empty directory from the cwd and frees its
 * clusters. */
void cmd_rmdir(tokenlist *tokens)
{
    if (tokens->size != 2) {
        fs_error("usage: rmdir DIRNAME");
        return;
    }

    const char *arg = tokens->items[1];
    if (strcmp(arg, ".") == 0 || strcmp(arg, "..") == 0) {
        fs_error("rmdir: cannot remove '%s'", arg);
        return;
    }

    uint8_t name[FAT_NAME_LEN];
    DirEntry e;
    long entry_offset;
    if (!fs_format_name(arg, name) ||
        !fs_find_entry(fs_cwd_cluster, name, &e, &entry_offset)) {
        fs_error("rmdir: '%s' does not exist", arg);
        return;
    }
    if (!(e.DIR_Attr & ATTR_DIRECTORY)) {
        fs_error("rmdir: '%s' is not a directory", arg);
        return;
    }

    uint32_t target = fs_entry_cluster(&e);
    if (!dir_is_empty(target)) {
        fs_error("rmdir: '%s' is not empty", arg);
        return;
    }
    if (fs_any_open_in_dir(target)) {
        fs_error("rmdir: a file in '%s' is open, close it first", arg);
        return;
    }

    mark_deleted(entry_offset);
    fs_free_chain(target);
}
