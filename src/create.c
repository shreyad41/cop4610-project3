/*
 * create.c - Part 3: mkdir and creat.
 *
 * Both commands check everything first and print an error without touching
 * the image if anything is wrong. mkdir builds the new directory's cluster
 * BEFORE linking it into the parent, so a failure never leaves a broken entry.
 */
#include <string.h>
#include "fat32.h"
#include "create.h"

/* Fills a zeroed 32-byte entry with a name, attribute, and first cluster. */
static void make_entry(DirEntry *e, const uint8_t name[FAT_NAME_LEN],
                       uint8_t attr, uint32_t cluster)
{
    memset(e, 0, sizeof(*e));
    memcpy(e->DIR_Name, name, FAT_NAME_LEN);
    e->DIR_Attr = attr;
    fs_set_entry_cluster(e, cluster);
    e->DIR_FileSize = 0;
}

/* Shared argument check for mkdir and creat: exactly one argument, a valid
 * name, and nothing with that name in the cwd. Fills name on success. */
static bool check_new_name(tokenlist *tokens, const char *cmd,
                           uint8_t name[FAT_NAME_LEN])
{
    if (tokens->size != 2) {
        fs_error("usage: %s NAME", cmd);
        return false;
    }

    const char *arg = tokens->items[1];
    if (strcmp(arg, ".") == 0 || strcmp(arg, "..") == 0) {
        fs_error("%s: '%s' already exists", cmd, arg);
        return false;
    }
    if (!fs_format_name(arg, name)) {
        fs_error("%s: invalid name '%s' (1-%d characters, no '.' or spaces)",
                 cmd, arg, MAX_NAME_LEN);
        return false;
    }
    if (fs_find_entry(fs_cwd_cluster, name, NULL, NULL)) {
        fs_error("%s: '%s' already exists", cmd, arg);
        return false;
    }
    return true;
}

/* creat FILENAME - adds a 0-byte file entry to the cwd.
 * No cluster is allocated: an empty file has first cluster 0, and write
 * allocates its first cluster when data is added. */
void cmd_creat(tokenlist *tokens)
{
    uint8_t name[FAT_NAME_LEN];
    if (!check_new_name(tokens, "creat", name))
        return;

    long slot = fs_find_free_slot(fs_cwd_cluster);
    if (slot < 0) {
        fs_error("creat: no space left on image");
        return;
    }

    DirEntry e;
    make_entry(&e, name, ATTR_ARCHIVE, 0);
    fs_write_entry(slot, &e);
}

/* mkdir DIRNAME - creates a directory in the cwd with "." and ".." entries. */
void cmd_mkdir(tokenlist *tokens)
{
    uint8_t name[FAT_NAME_LEN];
    if (!check_new_name(tokens, "mkdir", name))
        return;

    /* 1. Claim and zero a cluster for the new directory's entries. */
    uint32_t new_clus = fs_alloc_cluster();
    if (new_clus == 0) {
        fs_error("mkdir: no space left on image");
        return;
    }

    /* 2. Write "." (itself) and ".." (parent; 0 means the root, per spec). */
    uint32_t parent = (fs_cwd_cluster == fs_bpb.BPB_RootClus)
                      ? ROOT_PARENT_CLUSTER : fs_cwd_cluster;
    uint8_t dot_name[FAT_NAME_LEN];
    uint8_t dotdot_name[FAT_NAME_LEN];
    memset(dot_name, ' ', FAT_NAME_LEN);
    memset(dotdot_name, ' ', FAT_NAME_LEN);
    dot_name[0] = '.';
    dotdot_name[0] = '.';
    dotdot_name[1] = '.';

    DirEntry dot, dotdot;
    make_entry(&dot, dot_name, ATTR_DIRECTORY, new_clus);
    make_entry(&dotdot, dotdot_name, ATTR_DIRECTORY, parent);

    long base = fs_cluster_offset(new_clus);
    fs_write_entry(base, &dot);
    fs_write_entry(base + DIR_ENTRY_SIZE, &dotdot);

    /* 3. Only now link it into the parent. If that fails, give the cluster
     *    back so the image is left exactly as it was. */
    long slot = fs_find_free_slot(fs_cwd_cluster);
    if (slot < 0) {
        fs_free_chain(new_clus);
        fs_error("mkdir: no space left on image");
        return;
    }

    DirEntry e;
    make_entry(&e, name, ATTR_DIRECTORY, new_clus);
    fs_write_entry(slot, &e);
}
