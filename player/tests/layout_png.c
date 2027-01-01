/* layout_png.c - a minimal PNG writer on zlib. */
#include "layout_png.h"

#include <stdio.h>
#include <stdlib.h>
#include <zlib.h>

static void be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static int chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len) {
    uint8_t head[8] = { 0, 0, 0, 0, (uint8_t)type[0], (uint8_t)type[1],
                        (uint8_t)type[2], (uint8_t)type[3] };
    uint8_t tail[4];
    uLong crc = crc32(0, head + 4, 4);
    if (len) crc = crc32(crc, data, len);
    be32(head, len);
    be32(tail, (uint32_t)crc);
    if (fwrite(head, 1, 8, f) != 8) return -1;
    if (len && fwrite(data, 1, len, f) != len) return -1;
    return fwrite(tail, 1, 4, f) == 4 ? 0 : -1;
}

int layout_png_write(const char *path, const uint8_t *bgrx, int w, int h, int stride) {
    static const uint8_t magic[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
    if (!path || !bgrx || w <= 0 || h <= 0 || stride < w * 4) return -1;

    size_t row = (size_t)w * 3 + 1;
    uLongf len = compressBound((uLong)(row * (size_t)h));
    uint8_t *raw = malloc(row * (size_t)h);
    uint8_t *packed = malloc(len);
    FILE *f = NULL;
    int rc = -1;
    if (!raw || !packed) goto done;

    for (int y = 0; y < h; y++) {
        const uint8_t *in = bgrx + (size_t)y * (size_t)stride;
        uint8_t *out = raw + (size_t)y * row;
        *out++ = 0;                                   /* filter: none */
        for (int x = 0; x < w; x++, in += 4) {
            *out++ = in[2];
            *out++ = in[1];
            *out++ = in[0];
        }
    }
    if (compress2(packed, &len, raw, (uLong)(row * (size_t)h), 6) != Z_OK) goto done;

    uint8_t ihdr[13] = { 0 };
    be32(ihdr, (uint32_t)w);
    be32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8;                                      /* bits per channel */
    ihdr[9] = 2;                                      /* RGB */

    f = fopen(path, "wb");
    if (!f) goto done;
    if (fwrite(magic, 1, 8, f) == 8 && !chunk(f, "IHDR", ihdr, 13) &&
        !chunk(f, "IDAT", packed, (uint32_t)len) && !chunk(f, "IEND", NULL, 0))
        rc = 0;
done:
    if (f && fclose(f) != 0) rc = -1;
    free(raw);
    free(packed);
    return rc;
}
