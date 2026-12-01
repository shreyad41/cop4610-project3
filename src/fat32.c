#include "fat32.h"

FILE    *fs_img = NULL;
BPB      fs_bpb;
char     fs_image_name[MAX_PATH_LEN] = "";
uint32_t fs_cwd_cluster = 0;
char     fs_cwd_path[MAX_PATH_LEN] = "";
OpenFile fs_open_files[MAX_OPEN_FILES];