// SPDX-License-Identifier: MIT
/* wire/sfx_shm.h - generic frontend-to-daemon SFX PCM ring in POSIX SHM (RFC-0001).
 *
 * Symmetric to wire/tap_shm.h, in the opposite direction:
 *   - `musicosd` owns the SHM object (`<tap>-sfx`), consumes queued 48 kHz
 *     interleaved S16 stereo frames, and mixes them into wired audio output.
 *   - The active `primary` frontend opens the mapping read-write and pushes
 *     short UI sound effects (Click Wheel ticks, touch/keyboard clicks)
 *     without ever blocking or touching ALSA.
 *
 * Wire invariants:
 *   - Fixed 48000 Hz, 2-channel interleaved int16_t PCM.
 *   - Single-producer (primary frontend), single-consumer (musicosd).
 *   - `session_epoch` is bumped by the daemon on primary frontend switch so
 *     stale frames from an exiting frontend are rejected and discarded.
 */
#ifndef PLAYER_WIRE_SFX_SHM_H
#define PLAYER_WIRE_SFX_SHM_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#define MUSICOS_SFX_MAGIC    0x4D534658u  /* "MSFX" */
#define MUSICOS_SFX_VERSION  1u
#define MUSICOS_SFX_RATE     48000u
#define MUSICOS_SFX_CHANNELS 2u
#define MUSICOS_SFX_FRAMES   8192u        /* ~170.7 ms @ 48 kHz (32 KiB) */
#define MUSICOS_SFX_NAME     "/musicos-tap-sfx"

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t sample_rate;
    uint32_t channels;
    uint32_t ring_frames;
    _Atomic uint32_t session_epoch;
    _Atomic uint64_t write_frame;
    _Atomic uint64_t read_frame;
    _Atomic uint32_t dropped_writes;
    uint32_t reserved[7];
    int16_t pcm[MUSICOS_SFX_FRAMES * MUSICOS_SFX_CHANNELS];
} MusicosSfxShm;

typedef struct SfxShm SfxShm;        /* consumer/owner (daemon) */
typedef struct SfxWriter SfxWriter;  /* producer (primary frontend) */

/* Daemon side: create/reset the SHM ring. Returns NULL if SHM unavailable. */
SfxShm *sfx_shm_create(const char *name);
void sfx_shm_destroy(SfxShm *s);
void sfx_shm_unlink(const char *name);

/* Increment session_epoch and drop any unread frames from the previous
 * primary frontend. Returns the new epoch. */
uint32_t sfx_shm_bump_epoch(SfxShm *s);
uint32_t sfx_shm_epoch(const SfxShm *s);

/* Lock-free check of frames currently queued (0 when empty or invalid). */
size_t sfx_shm_available(const SfxShm *s);

/* Consume up to max_frames interleaved S16 stereo frames into dst.
 * Clamps corrupt/overflowing write_frame defensively. Returns frames read. */
size_t sfx_shm_read(SfxShm *s, int16_t *dst, size_t max_frames);

/* Discard all currently queued frames (e.g. disabled, AirPlay, suspend). */
void sfx_shm_discard(SfxShm *s);

/* Frontend side: open existing ring read-write for the given session_epoch.
 * Accepts both `/dev/shm/name` and `/name`. Returns NULL on mismatch/error. */
SfxWriter *sfx_writer_open(const char *name, uint32_t expected_epoch);
void sfx_writer_close(SfxWriter *w);

/* Non-blocking atomic burst write: accepts all `frames` or drops the whole
 * burst (incrementing dropped_writes) when space is insufficient or the
 * session_epoch has changed. Returns frames written (0 or `frames`). */
size_t sfx_writer_write(SfxWriter *w, const int16_t *pcm, size_t frames);

/* Diagnostic counter exposed for tests. */
uint32_t sfx_shm_dropped(const SfxShm *s);

#endif /* PLAYER_WIRE_SFX_SHM_H */
