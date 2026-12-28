/* Mac only, for bootui/ums_test.c: mounts that always fail. */
#ifndef MAC_SHIM_UMS_H
#define MAC_SHIM_UMS_H
#include <sys/mount.h>
#include <sys/param.h>
#define mount(a, b, c, d, e) ((void)(a), (void)(b), (void)(c), (void)(d), (void)(e), -1)
#define umount2(a, b) (-1)
#define MS_RDONLY 1
#define BLKGETSIZE64 0
#endif
