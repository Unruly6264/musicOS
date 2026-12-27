// SPDX-License-Identifier: GPL-3.0-or-later
/* frontends/classic/classic_sfx.h - synthesized Click Wheel SFX over RFC-0001 SHM.
 *
 * Uses only libmusicos_frontend.a (`mf_sfx_write_pcm`): zero ALSA or daemon
 * header dependency (A13/A14).
 */
#ifndef CLASSIC_SFX_H
#define CLASSIC_SFX_H

#include "musicos_frontend/mf.h"

#include <stdint.h>

/* Emit one crisp 3.5 ms click impulse (48 kHz stereo) when rate limit allows.
 * Safe no-op if `mf` is NULL, SFX is disabled on the daemon, or the SHM ring
 * is unavailable. */
void classic_sfx_click(MfClient *mf, uint32_t now_ms);

#endif /* CLASSIC_SFX_H */
