#ifndef NAVIGATION_H
#define NAVIGATION_H

#include "filesystem.h"

int navigation_cd(Filesystem *fs, const char *dirname);
int navigation_ls(Filesystem *fs);

#endif