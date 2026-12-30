/* channel_layout.h - as much of FFmpeg as mix.c, sfx.c and decoder.c need in
 * audio_guard_test.c, so that it builds where FFmpeg is not installed.  Not
 * FFmpeg: samples are copied or repeated, not filtered. */
#ifndef FAKE_AV_CHANNEL_LAYOUT_H
#define FAKE_AV_CHANNEL_LAYOUT_H

typedef struct { int nb_channels; } AVChannelLayout;
static inline void av_channel_layout_default(AVChannelLayout *ch, int n) { ch->nb_channels = n; }
static inline void av_channel_layout_uninit(AVChannelLayout *ch) { ch->nb_channels = 0; }

#endif /* FAKE_AV_CHANNEL_LAYOUT_H */
