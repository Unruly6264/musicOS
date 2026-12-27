# RFC-0002: Third-Party Frontend Custom Settings & Declarative Schema

- **Status**: Implemented (host/ARM build, ASan/UBSan, `webd` tests & NW-WM1A real-device verified; NW-ZX300A check pending)
- **Date**: 2026-12-27
- **Scope**: `player/daemon/core/`, `player/daemon/rpc/`, `player/sdk/` (MIT), `player/frontends/classic/`, `webd/`, `webui/`, `docs/frontend-protocol.md`

## 1. Context

musicOS supports pluggable frontends (`musicos-shell`, `musicos-ui-classic`, and third-party frontends built against the MIT-licensed `libmusicos_frontend.a` SDK). While `musicosd` already exposes a data-driven core settings registry (`settings.schema` / `settings.get` / `settings.set`), that registry is intentionally static and owns **hardware/device-wide** controls (high gain, loudness normalization, channel balance, UI SFX routes).

Frontends also have **UI-specific preferences** that do not belong in daemon hardware config—for example:
- `musicos-ui-classic`'s silver vs. black metallic casing theme (previously held only in process memory and lost on restart or frontend hot-switch) and its Click Wheel clicker preset (`off` / `wired` / `wired_bt` / `all`).
- A third-party frontend's custom layout density, accent color, font scale, or gesture bindings.

Under musicOS architectural boundaries (**A13/A14**), frontends should not invent ad-hoc config directories or duplicate atomic persistence logic on `/opt3/musicOS/data/`, and remote control surfaces (`musicos-webd` / Web UI / `musicos-ctl`) should be able to inspect and modify active frontend preferences live without hardcoding every frontend's options.

## 2. Goals & Non-Goals

### Goals
1. **Namespaced daemon-owned persistence**: Store per-frontend preferences atomically under `<config-dir>/frontends/<namespace>.json` via `fsutil_write_atomic()`, working identically on Walkman hardware, desktop host builds, and WASM.
2. **Declarative schema registration**: Frontends register their setting descriptors (`bool`, `int`, `enum`, `string`) at startup so `musicosd` validates writes and `webui` / `musicos-ctl` can render controls automatically.
3. **Live push updates**: Mutating a frontend's preferences from any authorized client (`primary`, `controller`, or `webd`) broadcasts a `frontend.prefs_changed` event so the running frontend applies changes immediately.
4. **Strict resource & security bounds**: Strict namespace/key allowlist (preventing path traversal), bounded key count and JSON file size (16 KiB), and zero `JsonVal` leakage into public MIT SDK headers (C99-clean typed API).

### Non-Goals
- Storing binary blobs, cover art, or large user databases in frontend preferences.
- Allowing `observer` clients to mutate preferences or allowing `webd` to forge/overwrite a frontend's schema definition.
- Replacing structured device configs (`power.conf`, `display.conf`, `region.conf`, hardware PEQ profiles).

## 3. Storage & Validation Contract

- **Namespace grammar**: `^[a-z0-9][a-z0-9_-]{0,31}$` (1–32 chars; rejects `/`, `..`, whitespace, uppercase, and control bytes).
- **Key grammar**: `^[a-zA-Z0-9][a-zA-Z0-9._-]{0,47}$` (1–48 chars).
- **File path**: `<music_config_dir()>/frontends/<namespace>.json` (flat JSON object mapping keys to scalar `bool`, integer `int`, or UTF-8 `string` values up to 128 bytes).
- **Bounds**:
  - Max registered namespaces in memory: `8`
  - Max settings/keys per namespace: `32`
  - Max enum choices per setting: `8`
  - Max serialized JSON file size: `16384` bytes (16 KiB)
- **Failure handling**: Missing file yields schema defaults (or `{}` when unregistered). Corrupted JSON logs a warning and falls back to defaults without crashing `musicosd`.

## 4. Control-Plane Protocol Additions

### Methods
1. **`frontend.settings_register`** (`W`; `primary` / `controller` only; rejected for `observer` and `webd`):
   - Params: `namespace`, optional `title`, `settings` array of descriptors:
     `{key, title, group?, type ("bool"|"int"|"enum"|"string"), default, min?, max?, values?, labels?}`.
   - Validates every descriptor (rejecting duplicates, invalid types, `min > max`, or out-of-range defaults with `BAD_PARAMS`).
   - Loads `<config-dir>/frontends/<namespace>.json`, overlays valid persisted values onto schema defaults, and returns `{namespace, title, registered: true, settings: [...with current "value"...], values: {...}}`.
2. **`frontend.prefs_get`** (`R`; allowed for all roles including `webd`):
   - With `namespace`: returns `{namespace, title, registered, settings, values}` (reading persisted disk values even if the frontend is not currently running).
   - Without `namespace`: returns `{frontends: [{namespace, title, registered, settings, values}, ...]}` for all currently registered frontend schemas.
3. **`frontend.prefs_set`** (`W`; allowed for `primary`, `controller`, and `webd`; rejected for `observer`):
   - Params: `{namespace, values: {key: scalar, ...}}`.
   - When a schema is registered for `namespace`, validates every key and value against its schema descriptor (unknown key or invalid type/range/enum fails with `BAD_PARAMS`). When unregistered, accepts valid scalar keys within bounds.
   - Merges into the namespace store, persists atomically to `<config-dir>/frontends/<namespace>.json`, emits `frontend.prefs_changed`, and returns `{namespace, values}`.

### Events
- **`frontend.prefs_changed`**: Broadcast after any successful `frontend.prefs_set` with payload `{"namespace":"...","values":{...}}`.

## 5. MIT Frontend SDK (`libmusicos_frontend.a`)

Adds pure-C99 public header `sdk/include/musicos_frontend/mf_prefs.h` (included by `mf.h`):
- Typed descriptors (`MfPrefType`, `MfPrefValue`, `MfPrefItemDesc`, `MfPrefEntry`, `MfPrefSnapshot`).
- Event `MF_EV_FRONTEND_PREFS` (`MfEventFrontendPrefs { char ns[32]; }`).
- Commands & accessors:
  - `mf_cmd_frontend_settings_register()`
  - `mf_frontend_prefs_get()`
  - `mf_cmd_frontend_prefs_set()`
  - `mf_frontend_prefs_view()`, `mf_pref_get_bool()`, `mf_pref_get_int()`, `mf_pref_get_str()`

## 6. Reference Consumer: `musicos-ui-classic`

`musicos-ui-classic` registers namespace `"classic"` on connect/resync with:
1. `theme` (`enum`: `"silver"` | `"black"`, default `"silver"`): persists metallic appearance across restarts and frontend switches (CLI `--theme` still overrides for screenshot/dump runs).
2. `clicker` (`enum`: `"off"` | `"wired"` | `"wired_bt"` | `"all"`, default `"off"`): controls Click Wheel feedback across wired headphones, Bluetooth A2DP, and AirPlay 2, synchronizing with `musicosd`'s `sound.ui_sfx*` route settings (RFC-0001) and updating live when edited from Web UI.

## 7. Web UI & `musicos-webd`

- `musicos-webd` allows `frontend.prefs_get` and `frontend.prefs_set` on its `webd` RPC allowlist, includes `frontends` in `GET /api/v1/settings`, and exposes `PATCH /api/v1/settings/frontend/{ns}`.
- `webui` `SettingsPage` dynamically renders a settings card for each registered frontend (`bool` toggle, `enum` select, `int` slider, `string` input) alongside device settings.

## 8. Verification Plan

1. **ASan/LSan/UBSan unit & RPC tests (`frontend-prefs-test`)**:
   - Namespace/key validation and path traversal rejection (`../x`, `/etc`, uppercase, over-length).
   - Schema validation (invalid types, range bounds, unknown keys, enum mismatch).
   - Atomic persistence reload across store reset / simulated daemon restart.
   - End-to-end MIT SDK `mf_cmd_frontend_settings_register`, `mf_cmd_frontend_prefs_set`, `mf_frontend_prefs_get`, and live `MF_EV_FRONTEND_PREFS` push between two clients (`primary` + `controller`).
2. **Architecture, audit & build gates**:
   - `make -C player lint` (A1–A16 including A10 ≤ 600 lines, A11/A12 C99 MIT SDK purity, A13/A14 zero daemon leakage, A15 protocol doc parity).
   - `make -C player host daemon-host ui-classic daemon shell-dev ui-classic-dev` + `shell-audit` + `classic-audit`.
   - `cargo test` in `webd/` and i18n parity check in `webui/`.
