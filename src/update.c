#include "update.h"

#include <string.h>

/* Read a directory entry at a specific image offset. */
static DirEntry read_entry(long offset)
{
    DirEntry entry;

    long saved = ftell(fs_img);

    fseek(fs_img, offset, SEEK_SET);

    if (fread(&entry, sizeof(entry), 1, fs_img) != 1)
        memset(&entry, 0, sizeof(entry));

    fseek(fs_img, saved, SEEK_SET);

    return entry;
}

/* Write a string to an open file at its current offset. */
void cmd_write(tokenlist *tokens)
{
    if (tokens->size != 3)
    {
        fs_error("usage: write FILENAME STRING");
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

    if (!fs_find_entry(fs_cwd_cluster, fat_name,
                       &entry, &entry_offset))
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
        fs_error("write: file is too large");
        return;
    }

    entry = read_entry(entry_offset);

    uint32_t first = fs_entry_cluster(&entry);

    if (first < 2)
    {
        first = fs_alloc_cluster();

        if (first == 0)
        {
            fs_error("write: no space left on image");
            return;
        }

        fs_set_entry_cluster(&entry, first);
    }

    uint32_t cluster_size = fs_bytes_per_cluster();

    uint32_t cluster_index = file->offset / cluster_size;
    uint32_t within = file->offset % cluster_size;

    uint32_t cluster = first;

    /* Find the cluster containing the current file offset. */
    for (uint32_t i = 0; i < cluster_index; i++)
    {
        uint32_t next = fs_next_cluster(cluster);

        if (FAT_IS_EOC(next) || next < 2)
        {
            next = fs_extend_chain(first);

            if (next == 0)
            {
                fs_error("write: no space left on image");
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

        fseek(fs_img,
              fs_cluster_offset(cluster) + within,
              SEEK_SET);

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
    fseek(fs_img, saved, SEEK_SET);

    if (written != length)
    {
        fs_error("write: could not write the entire string "
                 "(disk may be full)");
    }

    file->offset += written;

    if (file->offset > entry.DIR_FileSize)
        entry.DIR_FileSize = file->offset;

    fs_write_entry(entry_offset, &entry);

    file->first_cluster = first;
}

/* Move a file or directory into another directory. */
void cmd_mv(tokenlist *tokens)
{
    if (tokens->size != 3)
    {
        fs_error("usage: mv FILENAME/DIRNAME /DIRECTORY");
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

    if (!fs_find_entry(fs_cwd_cluster, source_name,
                       &entry, &source_offset))
    {
        fs_error("mv: '%s' does not exist", source);
        return;
    }

    if (fs_is_open(source, fs_cwd_cluster))
    {
        fs_error("mv: '%s' is open. Must be closed before moving", source);
        return;
    }

    /* Check whether the destination already exists. */
    if (!fs_format_name(destination, dest_name))
    {
        fs_error("mv: invalid destination name '%s'", destination);
        return;
    }

    if (fs_find_entry(fs_cwd_cluster, dest_name,
                      &dest_entry, NULL))
    {
        /* If destination is a directory, move the source into it. */
        if (dest_entry.DIR_Attr & ATTR_DIRECTORY)
        {
            uint32_t target_dir = fs_entry_cluster(&dest_entry);

            if (target_dir == fs_cwd_cluster)
            {
                fs_error("mv: source and destination are the same directory");
                return;
            }

            if (fs_find_entry(target_dir, source_name, NULL, NULL))
            {
                fs_error("mv: '%s' already exists in destination directory",
                         source);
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

                if (!fs_find_entry(fs_entry_cluster(&entry),
                                   dotdot, &parent_entry, &dotdot_offset))
                {
                    fs_error("mv: could not find '..' directory parent entry");
                    return;
                }

                uint32_t parent = (target_dir == fs_bpb.BPB_RootClus)
                                      ? ROOT_PARENT_CLUSTER
                                      : target_dir;

                fs_set_entry_cluster(&parent_entry, parent);
            }

            /* Move the directory entry to the destination. */
            fs_write_entry(target_offset, &entry);

            /* Update the ".." entry if the moved item is a directory. */
            if (dotdot_offset >= 0)
            {
                fs_write_entry(dotdot_offset, &parent_entry);
            }

            /* Mark the old directory entry as deleted. */
            uint8_t deleted = ENTRY_DELETED;

            long saved = ftell(fs_img);

            fseek(fs_img, source_offset, SEEK_SET);
            fwrite(&deleted, 1, 1, fs_img);

            fflush(fs_img);

            fseek(fs_img, saved, SEEK_SET);
        }
        else
        {
            fs_error("mv: destination '%s' is a file", destination);
        }

        return;
    }

    /* If destination does not exist, rename the source. */
    memcpy(entry.DIR_Name, dest_name, FAT_NAME_LEN);

    fs_write_entry(source_offset, &entry);

    /*
    Destination must be an existing directory.

    if (!fs_format_name(destination, dest_name) ||
        !fs_find_entry(fs_cwd_cluster, dest_name,
                       &dest_entry, NULL))
    {
        fs_error("mv: destination '%s' is not an existing directory", destination);
        return;
    }

    if (!(dest_entry.DIR_Attr & ATTR_DIRECTORY))
    {
        fs_error("mv: destination '%s' is not a directory", destination);
        return;
    }

    uint32_t target_dir = fs_entry_cluster(&dest_entry);

    if (target_dir == fs_cwd_cluster)
    {
        fs_error("mv: source and destination are the same directory");
        return;
    }

    if (fs_find_entry(target_dir, source_name, NULL, NULL))
    {
        fs_error("mv: '%s' already exists in destination directory",
                 source);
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

        if (!fs_find_entry(fs_entry_cluster(&entry),
                           dotdot, &parent_entry, &dotdot_offset))
        {
            fs_error("mv: could not find '..' directory parent entry");
            return;
        }

        uint32_t parent = (target_dir == fs_bpb.BPB_RootClus)
                              ? ROOT_PARENT_CLUSTER
                              : target_dir;

        fs_set_entry_cluster(&parent_entry, parent);
    }

    /* Move the directory entry to the destination.
    fs_write_entry(target_offset, &entry);

    /* Update the ".." entry if the moved item is a directory.
    if (dotdot_offset >= 0)
    {
        fs_write_entry(dotdot_offset, &parent_entry);
    }

    /* Mark the old directory entry as deleted.
    uint8_t deleted = ENTRY_DELETED;

    long saved = ftell(fs_img);

    fseek(fs_img, source_offset, SEEK_SET);
    fwrite(&deleted, 1, 1, fs_img);

    fflush(fs_img);

    fseek(fs_img, saved, SEEK_SET);
    */
}
