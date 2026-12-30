/* dac_guard_test_config.h - what dac_guard.c has instead of the player's values
 * in tests, only with -DDAC_GUARD_TEST (see dac_guard_test.c).
 *
 * These sums belong to made-up tables.  They must never get into a player:
 * scripts/dac-sums-check.py reads them here and looks for them in musicosd. */
#ifndef DAC_GUARD_TEST_CONFIG_H
#define DAC_GUARD_TEST_CONFIG_H

#define DAC_GUARD_DATA       DAC_GUARD_TEST_DIR "/data/"
#define DAC_GUARD_PROC       DAC_GUARD_TEST_DIR "/proc/"
#define DAC_GUARD_RUN        DAC_GUARD_TEST_DIR "/run"
#define DAC_GUARD_TIMEOUT_MS 4000
/* A Mac has no such clock; the made-up one knows it by any other number. */
#ifndef CLOCK_BOOTTIME
#define CLOCK_BOOTTIME       7
#endif
struct timespec;
int fake_clock(int id, struct timespec *ts);
#define DAC_GUARD_CLOCK(id, ts) fake_clock((int)(id), ts)
/* So that something can happen right before it (fake_before_trylock). */
#include <pthread.h>
int fake_trylock(pthread_mutex_t *m);
#define pthread_mutex_trylock fake_trylock

/* d93b62fb5422e145f28e7847d3d364d40ecd1bef53af29ce42e186c76d659a70 */
#define TEST_OVT_SUM { \
    0xd9, 0x3b, 0x62, 0xfb, 0x54, 0x22, 0xe1, 0x45, 0xf2, 0x8e, 0x78, 0x47, 0xd3, 0xd3, 0x64, 0xd4, \
    0x0e, 0xcd, 0x1b, 0xef, 0x53, 0xaf, 0x29, 0xce, 0x42, 0xe1, 0x86, 0xc7, 0x6d, 0x65, 0x9a, 0x70 }
/* ba20b7b0012b8469bc6d3b869038fd8d36bcf853b6b302ba35e38da904151c8d */
#define TEST_TCT_SUM { \
    0xba, 0x20, 0xb7, 0xb0, 0x01, 0x2b, 0x84, 0x69, 0xbc, 0x6d, 0x3b, 0x86, 0x90, 0x38, 0xfd, 0x8d, \
    0x36, 0xbc, 0xf8, 0x53, 0xb6, 0xb3, 0x02, 0xba, 0x35, 0xe3, 0x8d, 0xa9, 0x04, 0x15, 0x1c, 0x8d }

/* The empty entry in front as on a player without sums. */
#define DAC_GUARD_OVT_SUMS   { { 0 }, TEST_OVT_SUM }
#define DAC_GUARD_TCT_SUMS   { { 0 }, TEST_TCT_SUM }

#endif /* DAC_GUARD_TEST_CONFIG_H */
