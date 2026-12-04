#include "navigation.h"

#include <stdio.h>
#include <string.h>

/* Returns the next cluster in a FAT chain. */
uint32_t fs_next_cluster(uint32_t cluster)
{
    uint32_t max_cluster = fs_total_data_clusters() + 1;

    if (cluster < 2 || cluster > max_cluster || fs_img == NULL)
        return FAT_EOC_WRITE;

    long saved = ftell(fs_img);
    uint32_t value = FAT_EOC_WRITE;
    long offset = fs_fat_entry_offset(cluster, 0);

    if (offset >= 0 && fseek(fs_img, offset, SEEK_SET) == 0)
    {
        if (fread(&value, sizeof(value), 1, fs_img) != 1)
            value = FAT_EOC_WRITE;
    }

    if (saved >= 0)
        fseek(fs_img, saved, SEEK_SET);

    return value & FAT_MASK;
}

/* Combines the high and low parts of a directory entry's cluster number. */
uint32_t fs_entry_cluster(const DirEntry *entry)
{
    return ((uint32_t)entry->DIR_FstClusHI << 16) | entry->DIR_FstClusLO;
}

/* Finds an entry in a directory by its 11-byte FAT name. */
bool fs_find_entry(uint32_t dir_cluster,
                   const uint8_t fat_name[FAT_NAME_LEN],
                   DirEntry *out,
                   long *out_offset)
{
    if (fs_img == NULL)
        return false;

    long saved = ftell(fs_img);
    uint32_t cluster = dir_cluster;
    uint32_t cluster_limit = fs_total_data_clusters();
    uint32_t cluster_size = fs_bytes_per_cluster();
    bool found = false;

    if (cluster < 2 || cluster > cluster_limit + 1 || cluster_size < DIR_ENTRY_SIZE)
        goto finished;

    for (uint32_t steps = 0; cluster >= 2 && steps < cluster_limit; steps++)
    {
        long base = fs_cluster_offset(cluster);
        if (base < 0)
            goto finished;

        for (uint32_t off = 0; off + DIR_ENTRY_SIZE <= cluster_size; off += DIR_ENTRY_SIZE)
        {
            DirEntry entry;

            if (fseek(fs_img, base + (long)off, SEEK_SET) != 0)
                goto finished;

            if (fread(&entry, sizeof(entry), 1, fs_img) != 1)
                goto finished;

            if (entry.DIR_Name[0] == ENTRY_END)
                goto finished;

            if (entry.DIR_Name[0] == ENTRY_DELETED ||
                entry.DIR_Attr == ATTR_LONG_NAME ||
                (entry.DIR_Attr & ATTR_VOLUME_ID))
            {
                continue;
            }

            if (memcmp(entry.DIR_Name, fat_name, FAT_NAME_LEN) == 0)
            {
                if (out != NULL)
                    *out = entry;

                if (out_offset != NULL)
                    *out_offset = base + (long)off;

                found = true;
                goto finished;
            }
        }

        uint32_t next = fs_next_cluster(cluster);

        if (FAT_IS_EOC(next) || next < 2 || next > cluster_limit + 1)
            break;

        cluster = next;
    }

finished:
    if (saved >= 0)
        fseek(fs_img, saved, SEEK_SET);
    return found;
}

/* A stored parent cluster of 0 means the root directory. */
uint32_t fs_resolve_parent(uint32_t stored_cluster)
{
    if (stored_cluster == ROOT_PARENT_CLUSTER)
        return fs_bpb.BPB_RootClus;

    return stored_cluster;
}

/* Changes the current working directory. */
void cmd_cd(tokenlist *tokens)
{
    if (tokens->size != 2)
    {
        fs_error("usage: cd DIRNAME");
        return;
    }

    const char *arg = tokens->items[1];
    uint32_t max_cluster = fs_total_data_clusters() + 1;

    if (strcmp(arg, ".") == 0)
        return;

    if (strcmp(arg, "..") == 0)
    {
        if (fs_cwd_cluster == fs_bpb.BPB_RootClus)
            return;

        uint8_t dotdot[FAT_NAME_LEN];
        DirEntry entry;

        memset(dotdot, ' ', FAT_NAME_LEN);
        dotdot[0] = '.';
        dotdot[1] = '.';

        if (!fs_find_entry(fs_cwd_cluster, dotdot, &entry, NULL))
        {
            fs_error("cd: cannot find parent directory");
            return;
        }

        uint32_t parent_cluster = fs_resolve_parent(fs_entry_cluster(&entry));
        if (parent_cluster < 2 || parent_cluster > max_cluster)
        {
            fs_error("cd: invalid parent directory cluster");
            return;
        }

        fs_cwd_cluster = parent_cluster;

        char *slash = strrchr(fs_cwd_path, '/');
        if (slash != NULL)
            *slash = '\0';
        else
            fs_cwd_path[0] = '\0';

        return;
    }

    uint8_t name[FAT_NAME_LEN];
    DirEntry entry;

    if (!fs_format_name(arg, name))
    {
        fs_error("cd: invalid directory name '%s'", arg);
        return;
    }

    if (!fs_find_entry(fs_cwd_cluster, name, &entry, NULL))
    {
        fs_error("cd: '%s' does not exist", arg);
        return;
    }

    if (!(entry.DIR_Attr & ATTR_DIRECTORY))
    {
        fs_error("cd: '%s' is not a directory", arg);
        return;
    }

    uint32_t target_cluster = fs_entry_cluster(&entry);
    if (target_cluster < 2 || target_cluster > max_cluster)
    {
        fs_error("cd: '%s' has an invalid cluster", arg);
        return;
    }

    size_t used = strlen(fs_cwd_path);
    size_t need = strlen(arg) + (used > 0 ? 1 : 0);

    if (used + need >= MAX_PATH_LEN)
    {
        fs_error("cd: path is too long");
        return;
    }

    if (used > 0)
        strcat(fs_cwd_path, "/");

    strcat(fs_cwd_path, arg);
    fs_cwd_cluster = target_cluster;
}

/* Lists files and directories in the current working directory. */
void cmd_ls(tokenlist *tokens)
{
    if (tokens->size != 1)
    {
        fs_error("usage: ls");
        return;
    }

    if (fs_img == NULL)
    {
        fs_error("ls: no image mounted");
        return;
    }

    long saved = ftell(fs_img);
    uint32_t cluster = fs_cwd_cluster;
    uint32_t cluster_limit = fs_total_data_clusters();
    uint32_t cluster_size = fs_bytes_per_cluster();

    for (uint32_t steps = 0; cluster >= 2 && steps < cluster_limit; steps++)
    {
        long base = fs_cluster_offset(cluster);
        if (base < 0)
        {
            fs_error("ls: could not read directory");
            goto finished;
        }

        for (uint32_t off = 0; off + DIR_ENTRY_SIZE <= cluster_size; off += DIR_ENTRY_SIZE)
        {
            DirEntry entry;

            if (fseek(fs_img, base + (long)off, SEEK_SET) != 0 ||
                fread(&entry, sizeof(entry), 1, fs_img) != 1)
            {
                fs_error("ls: could not read directory");
                goto finished;
            }

            if (entry.DIR_Name[0] == ENTRY_END)
                goto finished;

            if (entry.DIR_Name[0] == ENTRY_DELETED ||
                entry.DIR_Attr == ATTR_LONG_NAME ||
                (entry.DIR_Attr & ATTR_VOLUME_ID))
            {
                continue;
            }

            char name[13] = {0};
            fs_unformat_name(entry.DIR_Name, name);

            if (entry.DIR_Attr & ATTR_DIRECTORY)
                printf("%s/\n", name);
            else
                printf("%s\n", name);
        }

        uint32_t next = fs_next_cluster(cluster);

        if (FAT_IS_EOC(next) || next < 2 || next > cluster_limit + 1)
            break;

        cluster = next;
    }

finished:
    if (saved >= 0)
        fseek(fs_img, saved, SEEK_SET);
}