/* platform.h - per-target capability switches.
 *
 * The player has three targets:
 *   - device: the NW-ZX300A build (player/Makefile default), NW-WM1A or NW-A55
 *   - host:   a plain single-window desktop App (player/Makefile `host`,
 *             compiled with -DMUSICOS_HOST)
 *   - wasm:   the browser experience build (player/Makefile `wasm`), which is
 *             a host-like port with the device storage layout.  ADR-0059.
 *
 * Everything that needs a kernel driver or a device-only helper is listed
 * here so the UI can degrade honestly instead of pretending it worked.  The
 * host build keeps the media library, playback and UI; features that need
 * the Sony kernel (hardware volume, USB DAC gadget, Bluetooth transport,
 * SD-card mount helpers, adb, WDT) are unavailable or emulated in software.
 */
#ifndef PLAYER_PLATFORM_H
#define PLAYER_PLATFORM_H

/* 4.4 mm balanced output.  A property of the player model, not of the target:
 * player/Makefile passes 0 for DEVICE=a55 to the device, host and wasm builds.
 * The RPC protocol and saved calibration keys do not depend on it. */
#ifndef MUSICOS_FEATURE_BALANCED
#define MUSICOS_FEATURE_BALANCED    1
#endif

/* High gain and the volume calibration.  Also a property of the player model: 0
 * hides them, the daemon refuses both, and what audio.conf or a calibration
 * file says about them is ignored. */
#ifndef MUSICOS_FEATURE_HIGH_GAIN
#define MUSICOS_FEATURE_HIGH_GAIN   1
#endif

/* Bluetooth, Wi-Fi, AirPlay and Web entries in the UI.  Also a property of the
 * player model: 0 hides them (and what only works over Wi-Fi: SSH, NTP), the
 * pages, the daemon and the RPC protocol stay compiled in. */
#ifndef MUSICOS_FEATURE_WIRELESS
#define MUSICOS_FEATURE_WIRELESS    1
#endif

/* Equalizer entry in the UI.  The EQ is hardware only (CXD3778GF tone RAM, set
 * up by S89eq); 0 hides its home tile on a model whose image has no S89eq. */
#ifndef MUSICOS_FEATURE_EQ
#define MUSICOS_FEATURE_EQ          1
#endif

/* Trial start: the image restarts into Sony's system after 5 minutes unless the
 * user confirms on the screen that musicOS works (br2-external/board/musicos/
 * a55/S00a55-trial, daemon/core/trial.h).  Only for DEVICE=a55. */
#ifndef MUSICOS_FEATURE_TRIAL
#define MUSICOS_FEATURE_TRIAL       0
#endif

/* USB storage only while nothing uses p29, not even the image the system runs
 * from (daemon/storage/ums_policy.h), and then all of it: no read-only export
 * and no SD card alone.  Only for DEVICE=a55. */
#ifndef MUSICOS_FEATURE_UMS_STRICT
#define MUSICOS_FEATURE_UMS_STRICT  0
#endif

/* Polish as the third language, shared/i18n/pl/.  Only for DEVICE=a55. */
#ifndef MUSICOS_FEATURE_POLISH
#define MUSICOS_FEATURE_POLISH      0
#endif

/* No sound without a verified volume table: every output goes through
 * daemon/audio/dac_guard.h.  Only for DEVICE=a55, and only on the device: the
 * host and wasm builds of that model have no codec to guard. */
#if defined(MUSICOS_SIM) || defined(MUSICOS_HOST) || defined(MUSICOS_WASM)
#undef MUSICOS_FEATURE_DAC_GUARD
#endif
#ifndef MUSICOS_FEATURE_DAC_GUARD
#define MUSICOS_FEATURE_DAC_GUARD   0
#endif

/* Volume, on the 0..120 axis of the volume table.  Behind the DAC guard nobody
 * has measured yet how loud a step is: every start of the daemon begins with 5,
 * whatever was saved, and 40 is the end for the keys, the screen, RPC and all
 * trims together (dac_guard_set_volume() has the last word). */
#if MUSICOS_FEATURE_DAC_GUARD
#define MUSICOS_VOLUME_MAX          40
#define MUSICOS_VOLUME_START        5
#else
#define MUSICOS_VOLUME_MAX          120
#define MUSICOS_VOLUME_START        42
#endif

#if defined(MUSICOS_SIM)
/* Virtual device (ADR-0059): the capability exists, the backend is a state
 * machine in sim/ instead of a kernel interface.  Host and wasm both use this
 * profile so the two demo entries behave the same. */
#define MUSICOS_FEATURE_HW_VOLUME   0  /* software volume in audio.c */
#define MUSICOS_FEATURE_USBDAC      1  /* sim state machine in usbdac/sim.c */
#define MUSICOS_FEATURE_BLUETOOTH   1  /* sim state machine in bt/sim.c */
#define MUSICOS_FEATURE_BTSINK      1  /* sim state machine in btsink/sim.c */
#define MUSICOS_FEATURE_SDCARD      0  /* no mount, the demo has one root */
#define MUSICOS_FEATURE_ADB         0
#define MUSICOS_FEATURE_WDT         0
#define MUSICOS_FEATURE_BATTERY     1  /* sim battery: drains and charges */

#elif defined(MUSICOS_HOST)

#define MUSICOS_FEATURE_HW_VOLUME   0  /* software volume in audio.c */
#define MUSICOS_FEATURE_USBDAC      0  /* no UAC gadget / audio bridge */
#define MUSICOS_FEATURE_BLUETOOTH   0  /* no MTK Blueangel/STP stack */
#define MUSICOS_FEATURE_SDCARD      0  /* no exfat mount / mmc hotplug */
#define MUSICOS_FEATURE_ADB         0
#define MUSICOS_FEATURE_WDT         0
#define MUSICOS_FEATURE_BATTERY     0  /* /sys/class/power_supply absent */

#else

#define MUSICOS_FEATURE_HW_VOLUME   1
#define MUSICOS_FEATURE_USBDAC      1
#define MUSICOS_FEATURE_BLUETOOTH   1
#define MUSICOS_FEATURE_SDCARD      1
#define MUSICOS_FEATURE_ADB         1
#define MUSICOS_FEATURE_WDT         1
#define MUSICOS_FEATURE_BATTERY     1

#endif

#endif /* PLAYER_PLATFORM_H */
