#include "update.h"
#include "read.h"

#include <string.h>

/* Marks an entry at entry_offset as deleted, along with preceding LFN entries in the cluster. */
static void erase_dir_slot(long entry_offset)
{
    long saved = ftell(fs_img);
    long data_start = fs_cluster_offset(2);
    long csize = (long)fs_bytes_per_cluster();
    uint8_t mark = ENTRY_DELETED;

    if (fseek(fs_img, entry_offset, SEEK_SET) == 0)
        fwrite(&mark, 1, 1, fs_img);

    long off = entry_offset;
    while (csize > 0 && (off - data_start) % csize != 0)
    {
        off -= DIR_ENTRY_SIZE;
        DirEntry prev;
        if (fseek(fs_img, off, SEEK_SET) != 0 ||
            fread(&prev, DIR_ENTRY_SIZE, 1, fs_img) != 1)
        {
            break;
        }
        if (prev.DIR_Attr != ATTR_LONG_NAME || prev.DIR_Name[0] == ENTRY_DELETED)
            break;
        if (fseek(fs_img, off, SEEK_SET) == 0)
            fwrite(&mark, 1, 1, fs_img);
    }

    fflush(fs_img);
    if (saved >= 0)
        fseek(fs_img, saved, SEEK_SET);
}

/* Returns true if ancestor_cluster is equal to start_cluster or an ancestor of it. */
static bool is_same_or_ancestor_dir(uint32_t start_cluster, uint32_t ancestor_cluster)
{
    uint32_t cur = start_cluster;
    uint32_t limit = fs_total_data_clusters();
    uint8_t dotdot[FAT_NAME_LEN];

    memset(dotdot, ' ', sizeof(dotdot));
    dotdot[0] = '.';
    dotdot[1] = '.';

    for (uint32_t steps = 0; steps <= limit; steps++)
    {
        if (cur == ancestor_cluster)
            return true;

        if (cur == fs_bpb.BPB_RootClus || cur < 2)
            break;

        DirEntry parent_entry;
        if (!fs_find_entry(cur, dotdot, &parent_entry, NULL))
            break;

        cur = fs_resolve_parent(fs_entry_cluster(&parent_entry));
    }

    return false;
}

/* Write a string to an open file at its current offset. */
void cmd_write(tokenlist *tokens)
{
    if (tokens->size != 3)
    {
        fs_error("Use write FILENAME STRING");
        return;
    }

    const char *name = tokens->items[1];
    const char *string = tokens->items[2];

    uint8_t fat_name[FAT_NAME_LEN];
    DirEntry entry;
    long entry_offset;

    if (!fs_format_name(name, fat_name))
    {
        fs_error("'%s' is not a valid name", name);
        return;
    }

    if (!fs_find_entry(fs_cwd_cluster, fat_name, &entry, &entry_offset))
    {
        fs_error("'%s' does not exist", name);
        return;
    }

    if (entry.DIR_Attr & ATTR_DIRECTORY)
    {
        fs_error("'%s' is a directory", name);
        return;
    }

    int index = fs_find_open_file(name, fs_cwd_cluster);
    if (index == -1)
    {
        fs_error("'%s' is not open", name);
        return;
    }

    OpenFile *file = &fs_open_files[index];
    if (!(file->mode & MODE_WRITE))
    {
        fs_error("'%s' is not opened for writing", name);
        return;
    }

    uint32_t length = (uint32_t)strlen(string);
    if (length == 0)
        return;

    if (file->offset > UINT32_MAX - length)
    {
        fs_error("file is too large");
        return;
    }

    entry = read_entry_at(entry_offset);
    uint32_t first = fs_entry_cluster(&entry);
    bool newly_allocated = false;

    if (first < 2)
    {
        first = fs_alloc_cluster();
        if (first == 0)
        {
            fs_error("no space left on image");
            return;
        }
        fs_set_entry_cluster(&entry, first);
        newly_allocated = true;
    }

    uint32_t cluster_size = fs_bytes_per_cluster();
    uint32_t cluster_index = file->offset / cluster_size;
    uint32_t within = file->offset % cluster_size;
    uint32_t cluster = first;

    /* Find or extend the chain to the cluster containing file->offset. */
    for (uint32_t i = 0; i < cluster_index; i++)
    {
        uint32_t next = fs_next_cluster(cluster);
        if (FAT_IS_EOC(next) || next < 2)
        {
            next = fs_extend_chain(first);
            if (next == 0)
            {
                if (newly_allocated)
                    fs_write_entry(entry_offset, &entry);
                file->first_cluster = first;
                fs_error("no space left on image");
                return;
            }
        }
        cluster = next;
    }

    uint32_t remaining = length;
    uint32_t written = 0;
    long saved = ftell(fs_img);

    /* Write the string, extending the cluster chain when necessary. */
    while (remaining > 0)
    {
        uint32_t chunk = cluster_size - within;
        if (chunk > remaining)
            chunk = remaining;

        long target_off = fs_cluster_offset(cluster) + (long)within;
        if (target_off < 0 || fseek(fs_img, target_off, SEEK_SET) != 0)
            break;

        size_t count = fwrite(string + written, 1, chunk, fs_img);
        written += (uint32_t)count;
        remaining -= (uint32_t)count;

        if (count != chunk)
            break;

        within = 0;

        if (remaining > 0)
        {
            uint32_t next = fs_next_cluster(cluster);
            if (FAT_IS_EOC(next) || next < 2)
            {
                next = fs_extend_chain(first);
                if (next == 0)
                    break;
            }
            cluster = next;
        }
    }

    fflush(fs_img);
    if (saved >= 0)
        fseek(fs_img, saved, SEEK_SET);

    if (written != length)
    {
        fs_error("could not write the entire string (disk may be full)");
    }

    file->offset += written;
    file->first_cluster = first;

    if (file->offset > entry.DIR_FileSize)
        entry.DIR_FileSize = file->offset;

    fs_write_entry(entry_offset, &entry);
}

/* Move or rename a file or directory. */
void cmd_mv(tokenlist *tokens)
{
    if (tokens->size != 3)
    {
        fs_error("Use mv [FILENAME]/[DIRNAME] [NEWFILENAME]/[DIRECTORY]");
        return;
    }

    const char *source = tokens->items[1];
    const char *destination = tokens->items[2];

    uint8_t source_name[FAT_NAME_LEN];
    uint8_t dest_name[FAT_NAME_LEN];
    DirEntry entry;
    DirEntry dest_entry;
    long source_offset;

    if (!fs_format_name(source, source_name))
    {
        fs_error("mv: invalid source name '%s'", source);
        return;
    }

    if (!fs_find_entry(fs_cwd_cluster, source_name, &entry, &source_offset))
    {
        fs_error("mv: '%s' does not exist", source);
        return;
    }

    if (fs_is_open(source, fs_cwd_cluster))
    {
        fs_error("mv: '%s' is open. Must be closed before moving", source);
        return;
    }

    if (!fs_format_name(destination, dest_name))
    {
        fs_error("mv: invalid destination name '%s'", destination);
        return;
    }

    if (fs_find_entry(fs_cwd_cluster, dest_name, &dest_entry, NULL))
    {
        if (dest_entry.DIR_Attr & ATTR_DIRECTORY)
        {
            uint32_t target_dir = fs_entry_cluster(&dest_entry);
            uint32_t max_cluster = fs_total_data_clusters() + 1;

            if (target_dir < 2 || target_dir > max_cluster)
            {
                fs_error("mv: destination directory '%s' does not exist", destination);
                return;
            }

            if (target_dir == fs_cwd_cluster)
            {
                fs_error("mv: source and destination are the same directory");
                return;
            }

            uint32_t src_cluster = fs_entry_cluster(&entry);
            if (entry.DIR_Attr & ATTR_DIRECTORY)
            {
                if (src_cluster < 2 || src_cluster > max_cluster)
                {
                    fs_error("mv: source directory '%s' does not exist", source);
                    return;
                }
                if (is_same_or_ancestor_dir(target_dir, src_cluster))
                {
                    fs_error("mv: cannot move a directory into itself or its subdirectory");
                    return;
                }
            }

            if (fs_find_entry(target_dir, source_name, NULL, NULL))
            {
                fs_error("mv: '%s' already exists in destination directory", source);
                return;
            }

            long target_offset = fs_find_free_slot(target_dir);
            if (target_offset < 0)
            {
                fs_error("mv: no space left in destination directory");
                return;
            }

            long dotdot_offset = -1;
            DirEntry parent_entry;

            if (entry.DIR_Attr & ATTR_DIRECTORY)
            {
                uint8_t dotdot[FAT_NAME_LEN];
                memset(dotdot, ' ', sizeof(dotdot));
                dotdot[0] = '.';
                dotdot[1] = '.';

                if (!fs_find_entry(src_cluster, dotdot, &parent_entry, &dotdot_offset))
                {
                    fs_error("mv: directory '%s' does not exist or does not have a parent", source);
                    return;
                }

                uint32_t parent = (target_dir == fs_bpb.BPB_RootClus)
                                      ? ROOT_PARENT_CLUSTER
                                      : target_dir;
                fs_set_entry_cluster(&parent_entry, parent);
            }

            fs_write_entry(target_offset, &entry);

            if (dotdot_offset >= 0)
                fs_write_entry(dotdot_offset, &parent_entry);

            erase_dir_slot(source_offset);
        }
        else
        {
            fs_error("mv: destination '%s' is a file", destination);
        }
        return;
    }

    memcpy(entry.DIR_Name, dest_name, FAT_NAME_LEN);
    fs_write_entry(source_offset, &entry);
}