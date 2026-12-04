
#pragma once

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include "lexer.h"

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


typedef struct __attribute__((packed))
{
    uint8_t  DIR_Name[11];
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
    uint32_t DIR_FileSize;
} DirEntry;

typedef char bpb_size_check[(sizeof(BPB) == 90) ? 1 : -1];
typedef char dirent_size_check[(sizeof(DirEntry) == 32) ? 1 : -1];

#define DIR_ENTRY_SIZE   32
#define FAT_ENTRY_SIZE   4
#define FAT_NAME_LEN     11       /* bytes in DIR_Name */
#define MAX_NAME_LEN     8        /* agreed max user-typed name (no extensions) */

#define ATTR_READ_ONLY   0x01
#define ATTR_HIDDEN      0x02
#define ATTR_SYSTEM      0x04
#define ATTR_VOLUME_ID   0x08     /* volume label - ls skips it */
#define ATTR_DIRECTORY   0x10
#define ATTR_ARCHIVE     0x20     /* set on regular files created by creat */
#define ATTR_LONG_NAME   0x0F     /* long-name entry - always skip */

#define ENTRY_END        0x00     /* this and all later entries are free */
#define ENTRY_DELETED    0xE5     /* this entry is free */

#define FAT_MASK         0x0FFFFFFF  /* top 4 bits are reserved - mask on read */
#define FAT_FREE         0x00000000
#define FAT_EOC_WRITE    0x0FFFFFFF  /* value WRITTEN to end a chain */
#define FAT_EOC_MIN      0x0FFFFFF8  /* value READ >= this means end of chain */
#define FAT_IS_EOC(v)    (((v) & FAT_MASK) >= FAT_EOC_MIN)

#define ROOT_PARENT_CLUSTER 0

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

extern FILE    *fs_img;                        /* opened with "r+b" */
extern BPB      fs_bpb;
extern char     fs_image_name[MAX_PATH_LEN];   /* e.g. "fat32.img" for prompt */
extern uint32_t fs_cwd_cluster;                /* starts at fs_bpb.BPB_RootClus */
extern char     fs_cwd_path[MAX_PATH_LEN];     /* "" at root, "RED", "RED/BLUE" */
extern OpenFile fs_open_files[MAX_OPEN_FILES];

bool     fs_mount(const char *image_path);     /* fopen r+b, read BPB, init cwd */
void     fs_unmount(void);                     /* fclose, free everything */
uint32_t fs_bytes_per_cluster(void);           /* BytsPerSec * SecPerClus */
uint32_t fs_first_data_sector(void);           /* Rsvd + NumFATs * FATSz32 */
long     fs_cluster_offset(uint32_t cluster);  /* byte offset of cluster in image */
long     fs_fat_entry_offset(uint32_t cluster, uint8_t fat_index);
uint32_t fs_total_data_clusters(void);         /* valid clusters: 2 .. N+1 */
void     fs_print_prompt(void);                /* "[IMAGE]/[PATH]/>" */
void     fs_error(const char *fmt, ...);       /* prints "Error: ..." + newline */

/* Next cluster in chain (masked). Use FAT_IS_EOC() on the result. */
uint32_t fs_next_cluster(uint32_t cluster);

/* First cluster stored in an entry: (HI << 16) | LO. */
uint32_t fs_entry_cluster(const DirEntry *e);

/* Search a directory's whole chain for an 11-byte FAT name. */
bool     fs_find_entry(uint32_t dir_cluster, const uint8_t fat_name[FAT_NAME_LEN],
                       DirEntry *out, long *out_offset);

/* Resolve ".." cluster: returns BPB_RootClus when the stored value is 0. */
uint32_t fs_resolve_parent(uint32_t stored_cluster);

bool     fs_format_name(const char *in, uint8_t out[FAT_NAME_LEN]);

void     fs_unformat_name(const uint8_t fat_name[FAT_NAME_LEN], char *out);

void     fs_set_entry_cluster(DirEntry *e, uint32_t cluster);  /* sets HI and LO */

void     fs_set_fat(uint32_t cluster, uint32_t value);

uint32_t fs_alloc_cluster(void);

uint32_t fs_extend_chain(uint32_t first_cluster);

void     fs_free_chain(uint32_t first_cluster);

long     fs_find_free_slot(uint32_t dir_cluster);

void     fs_write_entry(long entry_offset, const DirEntry *e);

int      fs_find_open_file(const char *name, uint32_t dir_cluster); 
bool     fs_is_open(const char *name, uint32_t dir_cluster);
bool     fs_any_open_in_dir(uint32_t dir_cluster);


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
