/* stub.c - the Bluetooth receiver of a player that has none (NW-A55).
 *
 * The real backend (backend.c, buffer.c) opens the codec's PCM itself, past
 * daemon/audio/dac_guard.h, so it is not part of that player at all.
 */
#include "daemon/btsink/backend.h"

#include <string.h>

int btsink_backend_available(void) { return 0; }
int btsink_backend_activate(void) { return -1; }
int btsink_backend_deactivate(void) { return 0; }
int btsink_backend_forget(const char *address) { (void)address; return -1; }

int btsink_backend_read_scope(int32_t *dst, int max_frames,
                              int *rate, int *channels) {
    (void)dst; (void)max_frames; (void)rate; (void)channels;
    return 0;
}

void btsink_backend_get_status(BtSinkStatus *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->state = BT_SINK_IDLE;
}
