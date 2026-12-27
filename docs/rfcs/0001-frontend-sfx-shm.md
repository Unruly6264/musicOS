# RFC-0001: Generic Frontend SFX PCM SHM Channel

- **Status**: Implemented (host/ARM build, ASan/LSan/UBSan & NW-WM1A real-device verified; NW-ZX300A check pending)
- **Date**: 2026-12-27
- **Scope**: `player/shared/wire/` (MIT), `player/sdk/` (MIT), `player/daemon/audio/`, `player/daemon/core/`, `player/frontends/classic/`

## 1. Context

`musicos-ui-classic` simulates an iPod Classic Click Wheel, where tactile scroll feedback traditionally pairs with a crisp short click sound. On Sony NW-ZX300A and NW-WM1A hardware:

- There is **no built-in piezo buzzer or chassis speaker**, so UI sound effects can only be played through audio outputs (primarily wired 3.5 mm / 4.4 mm headphones, analogous to *Clicker: Headphones*).
- Under musicOS architectural boundaries (**A13/A14**), frontends must **never** open ALSA directly; `musicosd` exclusively owns all audio devices and mixing.

Rather than adding a Clicker-only RPC in `musicosd`, this RFC defines a **generic frontend-to-daemon SFX PCM shared-memory ring** symmetric to `MusicosTapShm` (`wire/tap_shm.h`). Any frontend (`musicos-ui-classic`, `musicos-shell`, or third-party MIT SDK clients) can synthesize or decode arbitrary short UI sound effects (wheel ticks, touch clicks, keyboard taps, confirmation chimes) and write PCM frames directly into SHM for `musicosd` to mix seamlessly.

## 2. Goals & Non-Goals

### Goals
1. **Frontend-agnostic PCM input**: Frontends choose their own waveforms (synthesized impulse, sampled click, touch/typing SFX) and write raw PCM without touching ALSA.
2. **Zero UI stall**: Writes into SHM are lock-free and strictly non-blocking so 60 fps rendering and touch input never stall.
3. **Bit-perfect idle overhead**: When no SFX frames are queued, the local playback hot path executes a single atomic load and leaves music samples bit-for-bit untouched.
4. **Coexistence with all playback modes**: Works during local exclusive playback (`writer.c`), active multi-source mix sessions (`mix.c`), and paused/idle DAC-off state via an on-demand keepalive session.
5. **Cross-target parity**: Works on Linux/Walkman (POSIX `shm_open`), desktop `make host`, and `make wasm` (reusing the in-process SHM registry pattern from `tap_shm.c`).

### Non-Goals
- Long-form background music, streaming media, or multi-track mixing from frontends (bounded short SFX only).
- Chassis speaker / piezo buzzer emulation (hardware absent on ZX300A / WM1A).
- Guaranteed low-latency SFX over high-latency wireless sinks (Bluetooth A2DP ~150–250 ms and AirPlay 2 ~2 s playback buffer are off by default; users may opt in per route for active playback streams, while idle DAC keepalive stays wired-only).

## 3. Wire & SHM Contract (`wire/sfx_shm.h`, MIT)

Add a symmetric header `player/shared/wire/include/wire/sfx_shm.h` (backing implementation in `player/shared/wire/sfx_shm.c`, compiled into `libmusicos_wire.a`):

```c
#define MUSICOS_SFX_MAGIC       0x4D534658u  /* "MSFX" */
#define MUSICOS_SFX_VERSION     1u
#define MUSICOS_SFX_RATE        48000u       /* fixed wire sample rate (Hz) */
#define MUSICOS_SFX_CHANNELS    2u           /* interleaved stereo */
#define MUSICOS_SFX_FRAMES      8192u        /* ~170.7 ms @ 48 kHz (32 KiB payload) */
```

### Layout (`MusicosSfxShm`)

```c
typedef struct {
    uint32_t magic;                  /* MUSICOS_SFX_MAGIC */
    uint32_t version;                /* MUSICOS_SFX_VERSION */
    uint32_t sample_rate;            /* 48000 */
    uint32_t channels;               /* 2 */
    uint32_t ring_frames;            /* 8192 (power of two) */
    _Atomic uint32_t session_epoch;  /* bumped by daemon on primary frontend switch */
    _Atomic uint64_t write_frame;    /* monotonic frames written by primary frontend */
    _Atomic uint64_t read_frame;     /* monotonic frames consumed by daemon */
    _Atomic uint32_t dropped_writes; /* frontend counter when ring has insufficient space */
    uint32_t reserved[7];
    int16_t pcm[MUSICOS_SFX_FRAMES * MUSICOS_SFX_CHANNELS];
} MusicosSfxShm;
```

### Key Wire Invariants
- **Fixed 48 kHz / S16_LE / stereo format**: Frontends never track or chase track sample rates (44.1 / 48 / 88.2 / 96 / 192 kHz). `musicosd` handles rate adaptation on the consumer side.
- **SPSC ownership**: `musicosd` creates and unlinks the POSIX SHM object (derived from `--tap`, e.g., `<tap>-sfx` → `/dev/shm/musicos-tap-sfx`, mode `0600`). Only the current `primary` frontend may open it read-write and advance `write_frame`; `observer` and `controller` clients receive an empty path and must not write.
- **Hot-switch safety (`session_epoch`)**: When `musicos-launcher` switches the `primary` frontend, `musicosd` increments `session_epoch` and advances `read_frame = write_frame`, discarding stale frames from the exiting frontend. A writer checks `session_epoch` against its handshake epoch and closes/ignores writes on mismatch.
- **Memory ordering**: Writer writes PCM payload first, then stores `write_frame` with `memory_order_release`. Reader loads `write_frame` with `memory_order_acquire`, reads PCM, then stores `read_frame` with `memory_order_release`.
- **Non-blocking overflow policy**: If `ring_frames - (write_frame - read_frame) < frames`, the writer either drops the whole burst (preferred for short atomic clicks so partial clicks do not pop) and increments `dropped_writes`. It never sleeps or blocks.

## 4. Control-Plane & SDK Additions

### Protocol (`docs/frontend-protocol.md` updates on implementation)
- **`session.hello` / `system.info`**: Add optional string field `shm_sfx_path` (populated for `primary` role when SFX channel is available; empty otherwise) and `sfx_epoch` (matching `MusicosSfxShm.session_epoch`).
- **Core settings**: Add `sound.ui_sfx` (bool, default `0` / master switch), per-route switches `sound.ui_sfx_wired` (default `1`), `sound.ui_sfx_bt` (default `0`), `sound.ui_sfx_airplay` (default `0`), and `sound.ui_sfx_gain_db` (int, range `-24..0`, default `-12` dB) via existing `settings.set` / `settings.schema` so `musicos-shell`, `musicos-ui-classic`, third-party frontends, and `webui` can configure SFX per output route without adding bespoke RPC methods.

### MIT Frontend SDK (`libmusicos_frontend.a`)
Expose a minimal helper in `mf_client.h`:

```c
/* Write interleaved S16 stereo 48 kHz SFX PCM frames to the daemon SHM ring.
 * Lazily maps hello.shm_sfx_path, re-opens on daemon/session generation change,
 * and never blocks. Returns frames accepted (0 if disabled, unavailable, or full). */
size_t mf_sfx_write_pcm(MfClient *c, const int16_t *pcm, size_t frames);
```

## 5. Daemon Mixing & DAC Keepalive Design (`musicosd`)

`musicosd` exposes an internal lock-free consumer module `daemon/audio/sfx.c` (`audio_sfx_mix_into()`) that drains `MusicosSfxShm` and feeds into three runtime states:

### State A: Exclusive Local Playback (`writer_thread` owns `audio_out_ops`)
- Immediately before `ops->write(out, n)` in `daemon/audio/writer.c` (chunks are ~10 ms `int32_t` full-scale interleaved stereo), call:
  ```c
  audio_sfx_mix_into(out, n, (int)spec.rate, channels);
  ```
- **Fast path**: If `!sfx_enabled` or `write_frame == read_frame` (and no pending resampler tail), return immediately with zero buffer modification.
- **Resampling & summing**:
  - When `spec.rate == 48000 && channels == 2`: direct 1:1 S16 → S32 scaling (no resampler context needed).
  - Otherwise: lazily create and reuse an FFmpeg `libswresample` `SwrContext` (`AV_SAMPLE_FMT_S16 @ 48000 Hz stereo` → `AV_SAMPLE_FMT_S32 @ spec.rate Hz channels`), draining any buffered filter tail (`swr_get_delay() > 0`) when the ring empties so short click tails are never truncated.
  - Scale by Q15 gain derived from `sound.ui_sfx_gain_db` and sum into `int32_t` with `INT32_MIN..INT32_MAX` saturation.
- **Route gating**:
  - `writer.c` passes the active `AudioSfxRoute` (`AUDIO_SFX_ROUTE_WIRED`, `AUDIO_SFX_ROUTE_BT`, or `AUDIO_SFX_ROUTE_AIRPLAY`) into `audio_sfx_mix_route()`.
  - When the active route is enabled in `audio.conf` (`sound.ui_sfx_wired` default `1`, `sound.ui_sfx_bt` default `0`, `sound.ui_sfx_airplay` default `0`), SFX frames are resampled via `libswresample` to the stream's output rate (e.g., 44.1 kHz for AirPlay, negotiated A2DP rate for Bluetooth, 44.1–192 kHz for wired) and mixed before `ops->write()`.
  - When disabled for the active route, `audio_sfx_mix_route()` discards queued frames and returns without modifying music PCM (bit-exact passthrough).
  - Idle DAC keepalive (State C) applies only to wired headphones (`sound.ui_sfx_wired == 1`); BT and AirPlay SFX mix during active playback streams without keeping wireless links open while idle.

### State B: Active Multi-Source Mix Session (`mix_is_open()`)
- In `daemon/audio/mix.c`, invoke the exact same `audio_sfx_mix_into()` on the post-sum output buffer right before `ops->write()`.
- Keeps `MIX_SRC_LOCAL` / `MIX_SRC_EXTERNAL` drift correction, per-source faders, and overload metering completely untouched.

### State C: Idle / Paused State (DAC Closed)
When no playback or mix session holds the output device, the CXD3778GF DAC is powered down for battery life. Opening and closing ALSA on every wheel detent would cause audible relay/POP transients and high latency.

- **Paused playback**: When local playback is paused while holding the PCM open (`writer_thread` waiting in `pause_applied == 1`), `audio_sfx_tick()` wakes `writer_thread` via `audio_sfx_wake_paused()`. `writer_thread` drops any buffered paused music frames (`pause_dropped = 1`, so resume cleanly re-seeks to `pause_pos`), prepares/starts the already-open PCM, and pumps silence + `audio_sfx_mix_route()` for up to `2500 ms` while yielding within ≤ 10 ms to resume, seek, stop, or handover.
- **On-demand idle keepalive (`sfx_idle_pump`)**:
  - Guarded by `sound.ui_sfx == 1`, wired jack connected (`audio_jack_connected()`), and not suspending.
  - Checked at `musicosd`'s existing poll cadence (≤ 10–15 ms latency, or optional lightweight wakeup) when `write_frame > read_frame`.
  - Opens `audio_out_ops` at `48000 Hz / S32_LE / 2ch`, applies current hardware volume (`hw_volume_set`), writes SFX frames directly (1:1 rate, no resampling), and writes silence while keeping the stream alive for **`SFX_IDLE_HOLD_MS = 2500`** after the last non-empty SFX frame.
  - After 2.5 s of silence, fades out cleanly (10 ms zero tail) and closes `audio_out_ops` to restore DAC power savings.
- **Immediate preemption**: Starting local playback, entering a mix session (USB DAC / BT Sink), unplugging headphones, or receiving `suspend` immediately tears down `sfx_idle_pump` under the existing output handover lock before opening the primary audio stream. `sfx_idle_pump` must never block or fail primary playback startup.

### Reference Consumer: `musicos-ui-classic` Clicker
- Synthesizes a 3.5 ms (168 frames @ 48 kHz) damped high-passed impulse click table once at startup (~672 bytes).
- On each Click Wheel detent step (rate-limited to ≥ 15 ms minimum interval during fast spin), calls `mf_sfx_write_pcm(mf, click_pcm, 168)`.
- Exposes a simple `Clicker: Headphones / Off` toggle in Classic `Settings` backed by `sound.ui_sfx`.

## 6. Security, Resource & Failure Modes

- **Malicious/buggy writer**: `musicosd` clamps `(write_frame - read_frame)` to `ring_frames`; if a writer jumps `write_frame` backwards or by more than `ring_frames`, daemon resets `read_frame = write_frame` and drops the burst cleanly without out-of-bounds access.
- **Unbounded memory**: Fixed 32 KiB SHM object, zero heap allocations on the audio real-time thread.
- **Suspend/resume**: Before `mem` suspend, `musicosd` closes `sfx_idle_pump` and drains pending SFX frames so stale ticks do not fire on wake.

## 7. Verification Plan

1. **Unit & Sanitizer tests**:
   - New `sfx-shm-test` (`SANITIZE=1` ASan + UBSan): wrap-around across `MUSICOS_SFX_FRAMES`, overflow drop semantics, `session_epoch` invalidation, corrupted/huge `write_frame` clamping, and 48 kHz → 44.1/96/192 kHz `libswresample` mixing & tail draining.
2. **Architecture & audit gates**:
   - `make -C player lint` (A11/A12 MIT SDK purity, A13/A14 zero daemon leakage, A15 protocol parity, A10 ≤ 600 lines).
   - `make -C player shell-audit classic-audit` (confirm frontends still carry zero ALSA dependency).
3. **Host & WASM verification**:
   - `make -C player host` + `musicos-ui-classic-host`: verify audible click over SDL3 both during playback and while idle, and confirm bit-exact passthrough when SFX ring is empty.
   - `make -C player wasm`: verify in-process SFX SHM compiles and does not break Web Audio Worklet output.
4. **On-device verification (NW-ZX300A & NW-WM1A)**:
   - Play 44.1 kHz, 96 kHz, and 192 kHz tracks over 3.5 mm / 4.4 mm and spin the Classic Click Wheel: verify crisp low-latency clicks, no audible glitches or xruns, and clean preemption on track switch.
   - Spin the wheel while paused/idle: inspect for DAC open/close POP noise, verify 2.5 s keepalive window and automatic DAC power-down, and confirm instant preemption when pressing Play or plugging USB DAC.
   - Verify hot-switching `musicos-ui-classic` ↔ `musicos-shell` bumps `session_epoch` with no stale audio burst.
