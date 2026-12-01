#include "read.h"

#include <string.h>
#include <stdlib.h>
#include <errno.h>

/* ------------------------------------------------------------------ helpers */

int lookup_in_cwd(const char *name, DirEntry *entry, long *entry_offset)
{
    uint8_t fat_name[FAT_NAME_LEN];
    if (!fs_format_name(name, fat_name))
        return LOOKUP_BAD_NAME;
    if (!fs_find_entry(fs_cwd_cluster, fat_name, entry, entry_offset))
        return LOOKUP_NOT_FOUND;
    return LOOKUP_OK;
}

DirEntry read_entry_at(long entry_offset)
{
    DirEntry entry;
    long saved = ftell(fs_img);
    fseek(fs_img, entry_offset, SEEK_SET);
    if (fread(&entry, sizeof(DirEntry), 1, fs_img) != 1)
        memset(&entry, 0, sizeof(entry));
    fseek(fs_img, saved, SEEK_SET);
    return entry;
}

bool parse_uint32(const char *text, uint32_t *out)
{
    if (text[0] < '0' || text[0] > '9')         /* rejects "", "-5", "+5" */
        return false;
    char *end;
    errno = 0;
    unsigned long value = strtoul(text, &end, 10);
    if (*end != '\0' || errno == ERANGE || value > UINT32_MAX)
        return false;
    *out = (uint32_t)value;
    return true;
}

/* Prints an error for a failed lookup_in_cwd() call. */
static void report_lookup_error(int result, const char *name)
{
    if (result == LOOKUP_BAD_NAME)
        fs_error("'%s' is not a valid name", name);
    else
        fs_error("'%s' does not exist", name);
}

/* Flag text for lsof. -rw and -wr mean the same thing, so both show as -rw. */
static const char *mode_string(int mode)
{
    if (mode == (MODE_READ | MODE_WRITE)) return "-rw";
    if (mode == MODE_READ)                return "-r";
    return "-w";
}

/* Appends src to dst (size MAX_PATH_LEN), cutting it off if it won't fit. */
static void append(char *dst, const char *src)
{
    size_t used = strlen(dst);
    size_t i = 0;
    while (src[i] != '\0' && used + 1 < MAX_PATH_LEN)
        dst[used++] = src[i++];
    dst[used] = '\0';
}

/* Builds the lsof path for the cwd: "fat32.img/" or "fat32.img/RED/BLUE/". */
static void build_path(char out[MAX_PATH_LEN])
{
    out[0] = '\0';
    append(out, fs_image_name);
    append(out, "/");
    if (fs_cwd_path[0] != '\0') {
        append(out, fs_cwd_path);
        append(out, "/");
    }
}

/* --------------------------------------------------- table queries (public) */

int fs_find_open_file(const char *name, uint32_t dir_cluster)
{
    uint8_t want[FAT_NAME_LEN], have[FAT_NAME_LEN];
    if (!fs_format_name(name, want))
        return -1;

    for (int i = 0; i < MAX_OPEN_FILES; i++) {
        OpenFile *f = &fs_open_files[i];
        if (!f->in_use || f->dir_cluster != dir_cluster)
            continue;
        /* Compare in FAT form so "foo" and "FOO" are the same file. */
        if (fs_format_name(f->name, have) && memcmp(want, have, FAT_NAME_LEN) == 0)
            return i;
    }
    return -1;
}

bool fs_is_open(const char *name, uint32_t dir_cluster)
{
    return fs_find_open_file(name, dir_cluster) != -1;
}

bool fs_any_open_in_dir(uint32_t dir_cluster)
{
    for (int i = 0; i < MAX_OPEN_FILES; i++)
        if (fs_open_files[i].in_use && fs_open_files[i].dir_cluster == dir_cluster)
            return true;
    return false;
}

/* ----------------------------------------------------------------- commands */

/* open FILENAME FLAGS */
void cmd_open(tokenlist *tokens)
{
    if (tokens->size != 3) {
        fs_error("usage: open [FILENAME] [-r|-w|-rw|-wr]");
        return;
    }
    const char *name = tokens->items[1];
    const char *flag = tokens->items[2];

    int mode;
    if (strcmp(flag, "-r") == 0)
        mode = MODE_READ;
    else if (strcmp(flag, "-w") == 0)
        mode = MODE_WRITE;
    else if (strcmp(flag, "-rw") == 0 || strcmp(flag, "-wr") == 0)
        mode = MODE_READ | MODE_WRITE;
    else {
        fs_error("invalid mode '%s' (use -r, -w, -rw or -wr)", flag);
        return;
    }

    DirEntry entry;
    long entry_offset;
    int result = lookup_in_cwd(name, &entry, &entry_offset);
    if (result != LOOKUP_OK) {
        report_lookup_error(result, name);
        return;
    }
    if (entry.DIR_Attr & ATTR_DIRECTORY) {
        fs_error("'%s' is a directory", name);
        return;
    }
    if (fs_is_open(name, fs_cwd_cluster)) {
        fs_error("'%s' is already open", name);
        return;
    }

    int slot = -1;
    for (int i = 0; i < MAX_OPEN_FILES && slot == -1; i++)
        if (!fs_open_files[i].in_use)
            slot = i;
    if (slot == -1) {
        fs_error("too many open files (max %d)", MAX_OPEN_FILES);
        return;
    }

    OpenFile *f = &fs_open_files[slot];
    memset(f, 0, sizeof(*f));
    f->in_use = true;
    strncpy(f->name, name, MAX_NAME_LEN);       /* fs_format_name ensured <= 8 */
    f->mode = mode;
    f->offset = 0;
    f->dir_cluster = fs_cwd_cluster;
    f->first_cluster = fs_entry_cluster(&entry);
    f->entry_offset = entry_offset;
    build_path(f->path);
}

/* close FILENAME */
void cmd_close(tokenlist *tokens)
{
    if (tokens->size != 2) {
        fs_error("usage: close [FILENAME]");
        return;
    }
    const char *name = tokens->items[1];

    DirEntry entry;
    long entry_offset;
    int result = lookup_in_cwd(name, &entry, &entry_offset);
    if (result != LOOKUP_OK) {
        report_lookup_error(result, name);
        return;
    }

    int index = fs_find_open_file(name, fs_cwd_cluster);
    if (index == -1) {
        fs_error("'%s' is not open", name);
        return;
    }
    memset(&fs_open_files[index], 0, sizeof(OpenFile));
}

/* lsof: index, name, mode, offset and path of every open file. */
void cmd_lsof(tokenlist *tokens)
{
    if (tokens->size != 1) {
        fs_error("usage: lsof");
        return;
    }

    bool any = false;
    for (int i = 0; i < MAX_OPEN_FILES; i++) {
        OpenFile *f = &fs_open_files[i];
        if (!f->in_use)
            continue;
        if (!any) {
            printf("%-7s%-10s%-6s%-10s%s\n", "INDEX", "NAME", "MODE", "OFFSET", "PATH");
            any = true;
        }
        printf("%-7d%-10s%-6s%-10u%s\n", i, f->name, mode_string(f->mode), f->offset, f->path);
    }
    if (!any)
        printf("No files are currently open.\n");
}

/* lseek FILENAME OFFSET */
void cmd_lseek(tokenlist *tokens)
{
    if (tokens->size != 3) {
        fs_error("usage: lseek [FILENAME] [OFFSET]");
        return;
    }
    const char *name = tokens->items[1];

    uint32_t new_offset;
    if (!parse_uint32(tokens->items[2], &new_offset)) {
        fs_error("'%s' is not a valid offset", tokens->items[2]);
        return;
    }

    DirEntry entry;
    long entry_offset;
    int result = lookup_in_cwd(name, &entry, &entry_offset);
    if (result != LOOKUP_OK) {
        report_lookup_error(result, name);
        return;
    }

    int index = fs_find_open_file(name, fs_cwd_cluster);
    if (index == -1) {
        fs_error("'%s' is not open", name);
        return;
    }

    OpenFile *f = &fs_open_files[index];
    uint32_t size = read_entry_at(f->entry_offset).DIR_FileSize;   /* current size */
    if (new_offset > size) {
        fs_error("offset %u is larger than the size of '%s' (%u bytes)",
                 new_offset, name, size);
        return;
    }
    f->offset = new_offset;
}

/* read FILENAME SIZE: prints up to SIZE bytes starting at the file's offset,
 * stopping at end of file, then moves the offset forward by what was read. */
void cmd_read(tokenlist *tokens)
{
    if (tokens->size != 3) {
        fs_error("usage: read [FILENAME] [SIZE]");
        return;
    }
    const char *name = tokens->items[1];

    uint32_t size;
    if (!parse_uint32(tokens->items[2], &size)) {
        fs_error("'%s' is not a valid size", tokens->items[2]);
        return;
    }

    DirEntry entry;
    long entry_offset;
    int result = lookup_in_cwd(name, &entry, &entry_offset);
    if (result == LOOKUP_BAD_NAME) {
        fs_error("'%s' is not a valid name", name);
        return;
    }
    if (result == LOOKUP_NOT_FOUND) {
        fs_error("'%s' does not exist", name);
        return;
    }
    if (entry.DIR_Attr & ATTR_DIRECTORY) {
        fs_error("'%s' is a directory", name);
        return;
    }

    int index = fs_find_open_file(name, fs_cwd_cluster);
    if (index == -1) {
        fs_error("'%s' is not open", name);
        return;
    }
    OpenFile *f = &fs_open_files[index];
    if (!(f->mode & MODE_READ)) {
        fs_error("'%s' is not opened for reading", name);
        return;
    }

    /* Re-read the entry: write may have changed the size or first cluster. */
    entry = read_entry_at(f->entry_offset);
    uint32_t file_size = entry.DIR_FileSize;
    if (f->offset >= file_size) {               /* already at end of file */
        printf("\n");
        return;
    }

    uint32_t to_read = size;
    if (to_read > file_size - f->offset)
        to_read = file_size - f->offset;        /* stop at end of file */

    uint32_t cluster_bytes = fs_bytes_per_cluster();
    uint32_t cluster = fs_entry_cluster(&entry);

    /* Skip the clusters that lie completely before the offset. */
    for (uint32_t i = 0; i < f->offset / cluster_bytes && cluster >= 2
                         && !FAT_IS_EOC(cluster); i++)
        cluster = fs_next_cluster(cluster);

    uint32_t pos_in_cluster = f->offset % cluster_bytes;
    uint32_t remaining = to_read;
    unsigned char *buf = malloc(cluster_bytes);
    if (buf == NULL) {
        fs_error("out of memory");
        return;
    }

    long saved = ftell(fs_img);
    while (remaining > 0 && cluster >= 2 && !FAT_IS_EOC(cluster)) {
        uint32_t chunk = cluster_bytes - pos_in_cluster;
        if (chunk > remaining)
            chunk = remaining;

        fseek(fs_img, fs_cluster_offset(cluster) + pos_in_cluster, SEEK_SET);
        size_t got = fread(buf, 1, chunk, fs_img);
        fwrite(buf, 1, got, stdout);            /* raw bytes: not NUL-terminated */
        if (got != chunk)
            break;

        remaining -= chunk;
        pos_in_cluster = 0;
        if (remaining > 0)
            cluster = fs_next_cluster(cluster);
    }
    fseek(fs_img, saved, SEEK_SET);
    printf("\n");
    free(buf);

    f->offset += to_read - remaining;           /* = offset + SIZE, or end of file */
}