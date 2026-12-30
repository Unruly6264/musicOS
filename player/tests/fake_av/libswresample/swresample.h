/* swresample.h - see ../libavutil/channel_layout.h.  Takes the nearest sample
 * and keeps nothing back. */
#ifndef FAKE_AV_SWRESAMPLE_H
#define FAKE_AV_SWRESAMPLE_H

#include <libavutil/channel_layout.h>
#include <stdint.h>
#include <stdlib.h>

enum AVSampleFormat { AV_SAMPLE_FMT_S16 = 1, AV_SAMPLE_FMT_S32 = 2 };
struct SwrContext { int in_ch, out_ch, in_rate, out_rate, s16; };

static inline int swr_alloc_set_opts2(struct SwrContext **s, const AVChannelLayout *out_ch, enum AVSampleFormat out_fmt,
                                      int out_rate, const AVChannelLayout *in_ch, enum AVSampleFormat in_fmt, int in_rate,
                                      int log_offset, void *log_ctx) {
    (void)log_offset; (void)log_ctx;
    if (out_fmt != AV_SAMPLE_FMT_S32 || !(*s = (struct SwrContext *)calloc(1, sizeof(**s)))) return -1;
    **s = (struct SwrContext){ in_ch->nb_channels, out_ch->nb_channels, in_rate, out_rate, in_fmt == AV_SAMPLE_FMT_S16 };
    return 0;
}
static inline int swr_init(struct SwrContext *s) { return s->in_rate > 0 && s->out_rate > 0 ? 0 : -1; }
static inline void swr_free(struct SwrContext **s) { free(*s); *s = NULL; }
static inline int64_t swr_get_delay(struct SwrContext *s, int64_t base) { (void)s; (void)base; return 0; }
static inline int swr_set_compensation(struct SwrContext *s, int delta, int distance) {
    (void)s; (void)delta; (void)distance;
    return 0;
}
static inline int swr_get_out_samples(struct SwrContext *s, int in) {
    return (int)((int64_t)in * s->out_rate / s->in_rate) + 1;
}
static inline int swr_convert(struct SwrContext *s, uint8_t *const *out, int out_max, const uint8_t *const *in, int count) {
    int n = in ? (int)((int64_t)count * s->out_rate / s->in_rate) : 0;
    if (n > out_max) n = out_max;
    for (int i = 0; i < n; i++)
        for (int c = 0; c < s->out_ch; c++) {
            int64_t at = (int64_t)i * s->in_rate / s->out_rate * s->in_ch + c % s->in_ch;
            ((int32_t *)out[0])[i * s->out_ch + c] =
                s->s16 ? ((const int16_t *)in[0])[at] * 65536 : ((const int32_t *)in[0])[at];
        }
    return n;
}

#endif /* FAKE_AV_SWRESAMPLE_H */
