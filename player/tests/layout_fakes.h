/* layout_fakes.h - the files of the device, as layout-test makes them up. */
#ifndef PLAYER_LAYOUT_FAKES_H
#define PLAYER_LAYOUT_FAKES_H

#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

DIR *layout_opendir(const char *path);
struct dirent *layout_readdir(DIR *d);
int layout_closedir(DIR *d);
int layout_stat(const char *path, struct stat *st);
int layout_access(const char *path, int mode);
FILE *layout_fopen(const char *path, const char *mode);
int layout_uname(struct utsname *u);

#endif
