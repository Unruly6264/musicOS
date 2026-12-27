// SPDX-License-Identifier: GPL-3.0-or-later
/* daemon/audio/sfx.h - daemon-side consumer & mixer for MusicosSfxShm (RFC-0001).
 *
 * Consumes 48 kHz stereo S16 UI sound effects written by the active primary
 * frontend and mixes them into wired audio output via libswresample:
 *   - Exclusive local playback: called from writer.c before ops->write().
 *   - Active mix session: registered via mix_set_sfx_sink().
 *   - Idle/stopped state: on-demand 48 kHz DAC keepalive pump (2.5 s hold)
 *     that immediately yields to primary playback, mix, external input, or
 *     suspend via audio_sfx_idle_preempt().
 *
 * Fast path: when disabled or the ring and resampler tail are empty,
 * audio_sfx_mix_into() returns after atomic checks without touching PCM
 * buffers (bit-perfect passthrough).
 */
#ifndef PLAYER_AUDIO_SFX_H
#define PLAYER_AUDIO_SFX_H

#include "daemon/audio/audio_settings.h"

#include <stddef.h>
#include <stdint.h>

/* Create the `<tap_name>-sfx` SHM object and register the mix callback.
 * Writes the `/dev/shm/<name>` endpoint into path_out if non-NULL.
 * Returns 0 on success, -1 if SHM could not be created. */
int audio_sfx_open(const char *tap_name, char *path_out, size_t path_cap);

/* Preempt any idle pump, free resampler state, unlink and destroy the ring. */
void audio_sfx_close(void);

/* Bump session_epoch and drop stale frames on primary frontend switch. */
uint32_t audio_sfx_bump_epoch(void);
uint32_t audio_sfx_epoch(void);

/* Mix queued SFX frames into an interleaved full-scale int32 output chunk
 * at (out_rate, out_channels) for the specified output route. Discards frames
 * without modifying PCM when UI SFX or the route gate is disabled. */
void audio_sfx_mix_route(int32_t *out, size_t frames, int out_rate,
                         int out_channels, AudioSfxRoute route);

/* Convenience wrapper for AUDIO_SFX_ROUTE_WIRED. */
void audio_sfx_mix_into(int32_t *out, size_t frames, int out_rate,
                        int out_channels);

/* Drop any queued SFX frames and reset resampler tail (e.g. AirPlay / BT). */
void audio_sfx_discard(void);

/* 1 when UI SFX is enabled for `route` and frames or resampler tail are pending. */
int audio_sfx_pending(AudioSfxRoute route);

/* Synchronously stop and close the idle DAC keepalive pump if running.
 * Must be called before primary playback, mix, external output, or suspend
 * acquires audio_out_ops. Fast lock-free no-op when not running. */
void audio_sfx_idle_preempt(void);

/* Periodic daemon poll hook: starts the idle keepalive pump when the device
 * is idle, SFX is enabled, wired headphones are present, and frames are queued;
 * reaps finished idle threads and discards frames when disabled/suspended. */
void audio_sfx_tick(int volume, int suspended);

#endif /* PLAYER_AUDIO_SFX_H */
