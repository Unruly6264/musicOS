/* layout_pages.c - layout-test: the pages with the rows and the files of the
 * device.  Included here, so their objects stay out of the link. */
#include "frontends/lvgl/settings/internal.h"
#include "frontends/lvgl/browser/internal.h"
#include "layout_fakes.h"

#include <stdlib.h>
#include <string.h>

/* The desktop build leaves the device's rows out of these pages.  internal.h
 * is already in, so SettingsUI keeps the layout of the other objects. */
#undef MUSICOS_HOST

#define access(path, mode)  layout_access(path, mode)
#include "frontends/lvgl/settings/page_system.c"
#undef access

#include "frontends/lvgl/settings/page_storage.c"

/* From here on the paths of the device are answered by layout_hooks.c. */
#define opendir(path)       layout_opendir(path)
#define readdir(d)          layout_readdir(d)
#define closedir(d)         layout_closedir(d)
#define stat(path, st)      layout_stat(path, st)
#define fopen(path, mode)   layout_fopen(path, mode)
#define uname(u)            layout_uname(u)
#include "frontends/lvgl/settings/status.c"
#include "frontends/lvgl/settings/page_logs.c"
#define access(path, mode)  layout_access(path, mode)
#include "frontends/lvgl/browser/files.c"
