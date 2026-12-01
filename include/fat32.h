/*
 * fat32.h - Shared contract for COP 4610 Project 3 (FAT32 image shell)
 *
 * Every struct, global, constant and helper that more than one part uses is
 * declared HERE and only here. Do not redefine any of these in your own files.
 *
 * Ownership (who implements each helper):
 *   [L] Leyla Dibra    - Part 1 (mount, info, exit) + Part 4 (open-file table, read)
 *   [S] Sophia Arenas  - Part 2 (cd, ls)            + Part 5 (write, mv)
 *   [H] Shreya Dangol  - Part 3 (mkdir, creat)      + Part 6 (rm, rmdir)
 *
 * Conventions everyone follows:
 *   - Every helper saves ftell(fs_img) on entry and fseeks back before returning.
 *   - Call fflush(fs_img) after any write to the image.
 *   - On ANY error, a command prints with fs_error() and returns WITHOUT writing.
 *   - Directory names are compared in 11-byte FAT form (see fs_format_name).
 */
#pragma once

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include "lexer.h"

/* Boot sector / BIOS Parameter Block - first 90 bytes of the image. */
typedef struct __attribute__((packed))
{
    uint8_t  BS_jmpBoot[3];
    uint8_t  BS_OEMName[8];
    uint16_t BPB_BytsPerSec;
    uint8_t  BPB_SecPerClus;
    uint16_t BPB_RsvdSecCnt;
    uint8_t  BPB_NumFATs;
    uint16_t BPB_RootEntCnt;    /* 0 on FAT32 */
    uint16_t BPB_TotSec16;      /* 0 on FAT32 */
    uint8_t  BPB_Media;
    uint16_t BPB_FATSz16;       /* 0 on FAT32 */
    uint16_t BPB_SecPerTrk;
    uint16_t BPB_NumHeads;
    uint32_t BPB_HiddSec;
    uint32_t BPB_TotSec32;
    uint32_t BPB_FATSz32;       /* sectors per FAT */
    uint16_t BPB_ExtFlags;
    uint16_t BPB_FSVer;
    uint32_t BPB_RootClus;      /* first cluster of root directory (usually 2) */
    uint16_t BPB_FSInfo;
    uint16_t BPB_BkBootSec;
    uint8_t  BPB_Reserved[12];
    uint8_t  BS_DrvNum;
    uint8_t  BS_Reserved1;
    uint8_t  BS_BootSig;
    uint32_t BS_VolID;
    uint8_t  BS_VolLab[11];
    uint8_t  BS_FilSysType[8];
} BPB;

/* Short-name directory entry - 32 bytes. */
typedef struct __attribute__((packed))
{
    uint8_t  DIR_Name[11];      /* 8 name + 3 ext, space padded, uppercase */
    uint8_t  DIR_Attr;
    uint8_t  DIR_NTRes;
    uint8_t  DIR_CrtTimeTenth;
    uint16_t DIR_CrtTime;
    uint16_t DIR_CrtDate;
    uint16_t DIR_LstAccDate;
    uint16_t DIR_FstClusHI;
    uint16_t DIR_WrtTime;
    uint16_t DIR_WrtDate;
    uint16_t DIR_FstClusLO;
    uint32_t DIR_FileSize;      /* 0 for directories */
} DirEntry;

/* Compile-time size checks (C99-compatible): build fails if padding sneaks in. */
typedef char bpb_size_check[(sizeof(BPB) == 90) ? 1 : -1];
typedef char dirent_size_check[(sizeof(DirEntry) == 32) ? 1 : -1];

/* ---------------------------------------------------------------------------
 * Constants
 * ------------------------------------------------------------------------- */

#define DIR_ENTRY_SIZE   32
#define FAT_ENTRY_SIZE   4
#define FAT_NAME_LEN     11       /* bytes in DIR_Name */
#define MAX_NAME_LEN     8        /* agreed max user-typed name (no extensions) */

/* DIR_Attr values */
#define ATTR_READ_ONLY   0x01
#define ATTR_HIDDEN      0x02
#define ATTR_SYSTEM      0x04
#define ATTR_VOLUME_ID   0x08     /* volume label - ls skips it */
#define ATTR_DIRECTORY   0x10
#define ATTR_ARCHIVE     0x20     /* set on regular files created by creat */
#define ATTR_LONG_NAME   0x0F     /* long-name entry - always skip */

/* DIR_Name[0] markers */
#define ENTRY_END        0x00     /* this and all later entries are free */
#define ENTRY_DELETED    0xE5     /* this entry is free */

/* FAT entry values */
#define FAT_MASK         0x0FFFFFFF  /* top 4 bits are reserved - mask on read */
#define FAT_FREE         0x00000000
#define FAT_EOC_WRITE    0x0FFFFFFF  /* value WRITTEN to end a chain */
#define FAT_EOC_MIN      0x0FFFFFF8  /* value READ >= this means end of chain */
#define FAT_IS_EOC(v)    (((v) & FAT_MASK) >= FAT_EOC_MIN)

/* A ".." entry whose cluster is 0 means "parent is root" (FAT spec). */
#define ROOT_PARENT_CLUSTER 0

/* ---------------------------------------------------------------------------
 * Open-file table (Part 4)
 * ------------------------------------------------------------------------- */

#define MAX_OPEN_FILES   10
#define MAX_PATH_LEN     256

#define MODE_READ        0x1
#define MODE_WRITE       0x2      /* -rw and -wr are both MODE_READ | MODE_WRITE */

typedef struct {
    bool     in_use;
    char     name[MAX_NAME_LEN + 1];  /* as typed, NUL-terminated (for lsof) */
    int      mode;                    /* MODE_READ and/or MODE_WRITE */
    uint32_t offset;                  /* byte offset for read/write/lseek */
    char     path[MAX_PATH_LEN];      /* cwd path when opened (for lsof) */
    uint32_t dir_cluster;             /* parent directory's first cluster */
    uint32_t first_cluster;           /* 0 until the file has data */
    long     entry_offset;            /* byte offset of its DirEntry in image */
} OpenFile;

/* A file is identified by (name, dir_cluster), NOT name alone. */

/* ---------------------------------------------------------------------------
 * Global state - defined once in src/fat32.c [L]
 * ------------------------------------------------------------------------- */

extern FILE    *fs_img;                        /* opened with "r+b" */
extern BPB      fs_bpb;
extern char     fs_image_name[MAX_PATH_LEN];   /* e.g. "fat32.img" for prompt */
extern uint32_t fs_cwd_cluster;                /* starts at fs_bpb.BPB_RootClus */
extern char     fs_cwd_path[MAX_PATH_LEN];     /* "" at root, "RED", "RED/BLUE" */
extern OpenFile fs_open_files[MAX_OPEN_FILES];

/* ---------------------------------------------------------------------------
 * Part 1 helpers [L] - image geometry
 * ------------------------------------------------------------------------- */

bool     fs_mount(const char *image_path);     /* fopen r+b, read BPB, init cwd */
void     fs_unmount(void);                     /* fclose, free everything */
uint32_t fs_bytes_per_cluster(void);           /* BytsPerSec * SecPerClus */
uint32_t fs_first_data_sector(void);           /* Rsvd + NumFATs * FATSz32 */
long     fs_cluster_offset(uint32_t cluster);  /* byte offset of cluster in image */
long     fs_fat_entry_offset(uint32_t cluster, uint8_t fat_index);
uint32_t fs_total_data_clusters(void);         /* valid clusters: 2 .. N+1 */
void     fs_print_prompt(void);                /* "[IMAGE]/[PATH]/>" */
void     fs_error(const char *fmt, ...);       /* prints "Error: ..." + newline */

/* ---------------------------------------------------------------------------
 * Part 2 helpers [S] - traversal and lookup
 * ------------------------------------------------------------------------- */

/* Next cluster in chain (masked). Use FAT_IS_EOC() on the result. */
uint32_t fs_next_cluster(uint32_t cluster);

/* First cluster stored in an entry: (HI << 16) | LO. */
uint32_t fs_entry_cluster(const DirEntry *e);

/* Search a directory's whole chain for an 11-byte FAT name.
 * Skips deleted, long-name and volume-label entries. Stops at ENTRY_END.
 * On success fills *out and *out_offset (either may be NULL). */
bool     fs_find_entry(uint32_t dir_cluster, const uint8_t fat_name[FAT_NAME_LEN],
                       DirEntry *out, long *out_offset);

/* Resolve ".." cluster: returns BPB_RootClus when the stored value is 0. */
uint32_t fs_resolve_parent(uint32_t stored_cluster);

/* ---------------------------------------------------------------------------
 * Part 3/6 helpers [H] - names, allocation, freeing
 * ------------------------------------------------------------------------- */

/* "foo" -> "FOO        ". Returns false (and prints nothing) if empty,
 * longer than MAX_NAME_LEN, or "." / "..". Callers print the error. */
bool     fs_format_name(const char *in, uint8_t out[FAT_NAME_LEN]);

/* FAT name -> printable C string ("FOO        " -> "FOO"). out needs 13 bytes. */
void     fs_unformat_name(const uint8_t fat_name[FAT_NAME_LEN], char *out);

void     fs_set_entry_cluster(DirEntry *e, uint32_t cluster);  /* sets HI and LO */

/* Writes value into EVERY FAT copy, preserving the reserved top 4 bits. */
void     fs_set_fat(uint32_t cluster, uint32_t value);

/* Finds a free cluster, marks it FAT_EOC_WRITE, zeroes its data.
 * Returns 0 if the image is full. */
uint32_t fs_alloc_cluster(void);

/* Allocates a cluster and links it after the last cluster of a chain.
 * Returns the new cluster, or 0 if full. (Used by write to grow files.) */
uint32_t fs_extend_chain(uint32_t first_cluster);

/* Sets every FAT entry in the chain to FAT_FREE. No-op if first < 2. */
void     fs_free_chain(uint32_t first_cluster);

/* Byte offset of a free entry slot in the directory; grows the directory by
 * one cluster if needed. Returns -1 if the image is full. */
long     fs_find_free_slot(uint32_t dir_cluster);

/* fseek + fwrite 32 bytes + fflush. */
void     fs_write_entry(long entry_offset, const DirEntry *e);

/* ---------------------------------------------------------------------------
 * Part 4 helpers [L] - open-file table queries
 * ------------------------------------------------------------------------- */

int      fs_find_open_file(const char *name, uint32_t dir_cluster); /* index or -1 */
bool     fs_is_open(const char *name, uint32_t dir_cluster);
bool     fs_any_open_in_dir(uint32_t dir_cluster);                  /* for rmdir */

/* ---------------------------------------------------------------------------
 * Command handlers - tokens->items[0] is the command name.
 * Each checks tokens->size itself and prints fs_error() on bad arguments.
 * ------------------------------------------------------------------------- */

void cmd_info(tokenlist *tokens);    /* [L] */
void cmd_cd(tokenlist *tokens);      /* [S] */
void cmd_ls(tokenlist *tokens);      /* [S] */
void cmd_mkdir(tokenlist *tokens);   /* [H] */
void cmd_creat(tokenlist *tokens);   /* [H] */
void cmd_open(tokenlist *tokens);    /* [L] */
void cmd_close(tokenlist *tokens);   /* [L] */
void cmd_lsof(tokenlist *tokens);    /* [L] */
void cmd_lseek(tokenlist *tokens);   /* [L] */
void cmd_read(tokenlist *tokens);    /* [L] */
void cmd_write(tokenlist *tokens);   /* [S] updates DIR_FileSize in the entry */
void cmd_mv(tokenlist *tokens);      /* [S] fixes ".." when moving a directory */
void cmd_rm(tokenlist *tokens);      /* [H] */
void cmd_rmdir(tokenlist *tokens);   /* [H] */
/* exit is handled in main's loop: fs_unmount() then break. [L] */