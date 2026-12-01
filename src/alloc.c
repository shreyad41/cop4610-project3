#include <ctype.h>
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
