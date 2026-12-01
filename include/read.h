#pragma once

#include "fat32.h"

/* Results of looking up a name in the current working directory. */
#define LOOKUP_OK         0
#define LOOKUP_BAD_NAME  -1
#define LOOKUP_NOT_FOUND -2

/* Finds name in the cwd. On LOOKUP_OK fills *entry and *entry_offset. */
int lookup_in_cwd(const char *name, DirEntry *entry, long *entry_offset);

/* Re-reads the 32-byte entry at entry_offset (sizes can change after write). */
DirEntry read_entry_at(long entry_offset);

/* Parses a non-negative decimal number that fits in 32 bits. */
bool parse_uint32(const char *text, uint32_t *out);