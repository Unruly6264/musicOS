/* layout_png.h - screenshots of layout-test. */
#ifndef PLAYER_LAYOUT_PNG_H
#define PLAYER_LAYOUT_PNG_H

#include <stdint.h>

/* Write a 32 bit B,G,R,X picture (LVGL's XRGB8888 in memory) as an RGB PNG.
 * `stride` is in bytes.  Returns 0, or -1 on failure. */
int layout_png_write(const char *path, const uint8_t *bgrx, int w, int h, int stride);

#endif
