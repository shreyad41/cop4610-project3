#ifndef UPDATE_H
#define UPDATE_H

#include "filesystem.h"

int update_write(Filesystem *fs, const char *filename, const char *string);
int update_mv(Filesystem *fs, const char *old_path, const char *new_path);

#endif