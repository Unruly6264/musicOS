/* mathematics.h - see channel_layout.h. */
#ifndef FAKE_AV_MATHEMATICS_H
#define FAKE_AV_MATHEMATICS_H

#include <stdint.h>

enum AVRounding { AV_ROUND_UP = 3 };
static inline int64_t av_rescale_rnd(int64_t a, int64_t b, int64_t c, enum AVRounding rnd) {
    (void)rnd;
    return (a * b + c - 1) / c;
}

#endif /* FAKE_AV_MATHEMATICS_H */
