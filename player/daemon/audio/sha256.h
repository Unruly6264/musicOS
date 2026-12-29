/* sha256.h - SHA-256 (FIPS 180-4) of one buffer in memory.
 *
 * Only for the DAC table check of NW-A55 (daemon/audio/dac_guard.c); the
 * daemon has no other user and links no crypto library.  No state, no I/O. */
#ifndef PLAYER_AUDIO_SHA256_H
#define PLAYER_AUDIO_SHA256_H

#include <stddef.h>
#include <stdint.h>

#define SHA256_SIZE 32

void sha256(const void *data, size_t size, uint8_t out[SHA256_SIZE]);

#endif /* PLAYER_AUDIO_SHA256_H */
