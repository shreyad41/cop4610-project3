/*
 * filesystem.c - Part 1 [L]: mounting the image, geometry helpers, prompt,
 * error printing, and the info command.
 */
#include "filesystem.h"

#include <stdarg.h>
#include <string.h>

/* Opens the image read/write, loads the boot sector into fs_bpb and puts the
 * shell at the root directory. Prints an error and returns false on failure. */
bool fs_mount(const char *image_path)
{
    fs_img = fopen(image_path, "r+b");          /* r+b: teammates write to it */
    if (fs_img == NULL) {
        fs_error("image file '%s' does not exist or cannot be opened", image_path);
        return false;
    }

    if (fread(&fs_bpb, sizeof(BPB), 1, fs_img) != 1) {
        fs_error("could not read the boot sector of '%s'", image_path);
        fclose(fs_img);
        fs_img = NULL;
        return false;
    }

    /* A FAT32 image always has these set; anything else is not FAT32. */
    if (fs_bpb.BPB_BytsPerSec == 0 || fs_bpb.BPB_SecPerClus == 0
        || fs_bpb.BPB_FATSz32 == 0) {
        fs_error("'%s' is not a FAT32 image", image_path);
        fclose(fs_img);
        fs_img = NULL;
        return false;
    }

    /* Prompt shows only the file name, not the directories before it. */
    const char *slash = strrchr(image_path, '/');
    strncpy(fs_image_name, slash ? slash + 1 : image_path, MAX_PATH_LEN - 1);
    fs_image_name[MAX_PATH_LEN - 1] = '\0';

    fs_cwd_cluster = fs_bpb.BPB_RootClus;
    fs_cwd_path[0] = '\0';
    memset(fs_open_files, 0, sizeof(fs_open_files));
    return true;
}

/* Closes every open file entry and the image itself. Used by exit. */
void fs_unmount(void)
{
    memset(fs_open_files, 0, sizeof(fs_open_files));
    if (fs_img != NULL) {
        fclose(fs_img);
        fs_img = NULL;
    }
}

/* Number of bytes in one cluster. */
uint32_t fs_bytes_per_cluster(void)
{
    return (uint32_t)fs_bpb.BPB_BytsPerSec * fs_bpb.BPB_SecPerClus;
}

/* First sector of the data region: reserved sectors + all FAT copies. */
uint32_t fs_first_data_sector(void)
{
    return fs_bpb.BPB_RsvdSecCnt + fs_bpb.BPB_NumFATs * fs_bpb.BPB_FATSz32;
}

/* Byte offset in the image where a data cluster starts (clusters start at 2). */
long fs_cluster_offset(uint32_t cluster)
{
    long sector = (long)(cluster - 2) * fs_bpb.BPB_SecPerClus + fs_first_data_sector();
    return sector * fs_bpb.BPB_BytsPerSec;
}

/* Byte offset of a cluster's 4-byte entry inside FAT copy fat_index. */
long fs_fat_entry_offset(uint32_t cluster, uint8_t fat_index)
{
    long fat_start = (long)(fs_bpb.BPB_RsvdSecCnt
                            + (long)fat_index * fs_bpb.BPB_FATSz32) * fs_bpb.BPB_BytsPerSec;
    return fat_start + (long)cluster * FAT_ENTRY_SIZE;
}

/* Number of clusters in the data region (RootDirSectors is 0 on FAT32). */
uint32_t fs_total_data_clusters(void)
{
    uint32_t data_sectors = fs_bpb.BPB_TotSec32 - fs_first_data_sector();
    return data_sectors / fs_bpb.BPB_SecPerClus;
}

/* Prints "[IMAGE]/[PATH]/>", e.g. "fat32.img/>" or "fat32.img/RED/BLUE/>". */
void fs_print_prompt(void)
{
    if (fs_cwd_path[0] == '\0')
        printf("%s/>", fs_image_name);
    else
        printf("%s/%s/>", fs_image_name, fs_cwd_path);
    fflush(stdout);
}

/* printf-style error message: "Error: <message>\n". */
void fs_error(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    printf("Error: ");
    vprintf(fmt, args);
    printf("\n");
    va_end(args);
}

/* info: prints the boot-sector values the spec asks for, one per line. */
void cmd_info(tokenlist *tokens)
{
    if (tokens->size != 1) {
        fs_error("usage: info");
        return;
    }

    long saved = ftell(fs_img);
    fseek(fs_img, 0, SEEK_END);
    long image_size = ftell(fs_img);
    fseek(fs_img, saved, SEEK_SET);

    /* One FAT holds FATSz32 sectors of 4-byte entries. This is larger than the
     * cluster count: entries 0 and 1 are reserved and the last sector is padded. */
    uint32_t fat_entries = fs_bpb.BPB_FATSz32 * fs_bpb.BPB_BytsPerSec / FAT_ENTRY_SIZE;

    printf("Position of root cluster: %u\n", fs_bpb.BPB_RootClus);
    printf("Bytes per sector: %u\n", fs_bpb.BPB_BytsPerSec);
    printf("Sectors per cluster: %u\n", fs_bpb.BPB_SecPerClus);
    printf("Total # of clusters in data region: %u\n", fs_total_data_clusters());
    printf("# of entries in one FAT: %u\n", fat_entries);
    printf("Size of image (in bytes): %ld\n", image_size);
}