/* asoundlib.h - the part of ALSA that the NW-A55 tests need, made up.
 *
 * Declarations as in alsa-lib; what the calls do is in ../fake_alsa.c.  Tests
 * put tests/fake_alsa before the system's folders, so that a real libasound
 * header on the computer is not used. */
#ifndef FAKE_ALSA_ASOUNDLIB_H
#define FAKE_ALSA_ASOUNDLIB_H

#include <alloca.h>
#include <errno.h>
#include <string.h>

/* Only Linux has these two. */
#ifndef EBADFD
#define EBADFD 77
#endif
#ifndef ESTRPIPE
#define ESTRPIPE 86
#endif

/* ---- control ------------------------------------------------------------- */
typedef enum { SND_CTL_ELEM_IFACE_CARD = 0, SND_CTL_ELEM_IFACE_MIXER = 2 } snd_ctl_elem_iface_t;
typedef enum {
    SND_CTL_ELEM_TYPE_NONE = 0,
    SND_CTL_ELEM_TYPE_BOOLEAN,
    SND_CTL_ELEM_TYPE_INTEGER,
    SND_CTL_ELEM_TYPE_ENUMERATED
} snd_ctl_elem_type_t;

typedef struct snd_ctl snd_ctl_t;
typedef struct { snd_ctl_elem_iface_t iface; char name[44]; } snd_ctl_elem_id_t;
typedef struct {
    snd_ctl_elem_id_t id;
    snd_ctl_elem_type_t type;
    unsigned count, items, item;
    char item_name[64];
} snd_ctl_elem_info_t;
typedef struct { snd_ctl_elem_id_t id; long value[2]; } snd_ctl_elem_value_t;

#define fake_alloca(p) (*(p) = alloca(sizeof(**(p))), (void)memset(*(p), 0, sizeof(**(p))))
#define snd_ctl_elem_id_alloca(p) fake_alloca(p)
#define snd_ctl_elem_info_alloca(p) fake_alloca(p)
#define snd_ctl_elem_value_alloca(p) fake_alloca(p)

int snd_ctl_open(snd_ctl_t **ctl, const char *name, int mode);
int snd_ctl_close(snd_ctl_t *ctl);
int snd_ctl_elem_info(snd_ctl_t *ctl, snd_ctl_elem_info_t *info);
int snd_ctl_elem_read(snd_ctl_t *ctl, snd_ctl_elem_value_t *value);
int snd_ctl_elem_write(snd_ctl_t *ctl, snd_ctl_elem_value_t *value);

void snd_ctl_elem_id_set_interface(snd_ctl_elem_id_t *id, snd_ctl_elem_iface_t iface);
void snd_ctl_elem_id_set_name(snd_ctl_elem_id_t *id, const char *name);
void snd_ctl_elem_info_set_id(snd_ctl_elem_info_t *info, const snd_ctl_elem_id_t *id);
void snd_ctl_elem_info_set_item(snd_ctl_elem_info_t *info, unsigned item);
snd_ctl_elem_type_t snd_ctl_elem_info_get_type(const snd_ctl_elem_info_t *info);
unsigned snd_ctl_elem_info_get_count(const snd_ctl_elem_info_t *info);
unsigned snd_ctl_elem_info_get_items(const snd_ctl_elem_info_t *info);
const char *snd_ctl_elem_info_get_item_name(const snd_ctl_elem_info_t *info);
void snd_ctl_elem_value_set_id(snd_ctl_elem_value_t *value, const snd_ctl_elem_id_t *id);
long snd_ctl_elem_value_get_integer(const snd_ctl_elem_value_t *value, unsigned i);
unsigned snd_ctl_elem_value_get_enumerated(const snd_ctl_elem_value_t *value, unsigned i);
void snd_ctl_elem_value_set_integer(snd_ctl_elem_value_t *value, unsigned i, long v);
void snd_ctl_elem_value_set_enumerated(snd_ctl_elem_value_t *value, unsigned i, unsigned v);

/* ---- pcm ----------------------------------------------------------------- */
typedef struct snd_pcm snd_pcm_t;
typedef enum { SND_PCM_STREAM_PLAYBACK = 0, SND_PCM_STREAM_CAPTURE } snd_pcm_stream_t;
typedef enum { SND_PCM_ACCESS_RW_INTERLEAVED = 3 } snd_pcm_access_t;
typedef enum {
    SND_PCM_FORMAT_UNKNOWN = -1,
    SND_PCM_FORMAT_S16_LE = 2,
    SND_PCM_FORMAT_S24_LE = 6,
    SND_PCM_FORMAT_S32_LE = 10
} snd_pcm_format_t;
typedef enum {
    SND_PCM_STATE_OPEN = 0,
    SND_PCM_STATE_SETUP,
    SND_PCM_STATE_PREPARED,
    SND_PCM_STATE_RUNNING,
    SND_PCM_STATE_XRUN,
    SND_PCM_STATE_DRAINING,
    SND_PCM_STATE_PAUSED,
    SND_PCM_STATE_SUSPENDED
} snd_pcm_state_t;
typedef unsigned long snd_pcm_uframes_t;
typedef long snd_pcm_sframes_t;
#define SND_PCM_NONBLOCK 1

typedef struct { int access, format; unsigned channels, rate; } snd_pcm_hw_params_t;
typedef struct { snd_pcm_uframes_t start, stop; } snd_pcm_sw_params_t;
#define snd_pcm_hw_params_alloca(p) fake_alloca(p)
#define snd_pcm_sw_params_alloca(p) fake_alloca(p)

int snd_pcm_open(snd_pcm_t **pcm, const char *name, snd_pcm_stream_t stream, int mode);
int snd_pcm_close(snd_pcm_t *pcm);
int snd_pcm_nonblock(snd_pcm_t *pcm, int nonblock);

int snd_pcm_hw_params_any(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw);
int snd_pcm_hw_params_set_access(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, snd_pcm_access_t access);
int snd_pcm_hw_params_set_channels(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, unsigned channels);
int snd_pcm_hw_params_set_rate(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, unsigned rate, int dir);
int snd_pcm_hw_params_set_rate_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, unsigned *rate, int *dir);
int snd_pcm_hw_params_test_format(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, snd_pcm_format_t format);
int snd_pcm_hw_params_set_format(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, snd_pcm_format_t format);
int snd_pcm_hw_params_set_buffer_time_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, unsigned *us, int *dir);
int snd_pcm_hw_params_set_period_time_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, unsigned *us, int *dir);
int snd_pcm_hw_params(snd_pcm_t *pcm, snd_pcm_hw_params_t *params);
int snd_pcm_hw_params_get_rate(const snd_pcm_hw_params_t *hw, unsigned *rate, int *dir);
int snd_pcm_hw_params_can_pause(const snd_pcm_hw_params_t *hw);
int snd_pcm_hw_params_get_buffer_size(const snd_pcm_hw_params_t *hw, snd_pcm_uframes_t *frames);
int snd_pcm_hw_params_get_period_size(const snd_pcm_hw_params_t *hw, snd_pcm_uframes_t *frames, int *dir);

int snd_pcm_sw_params_current(snd_pcm_t *pcm, snd_pcm_sw_params_t *sw);
int snd_pcm_sw_params_set_start_threshold(snd_pcm_t *pcm, snd_pcm_sw_params_t *sw, snd_pcm_uframes_t frames);
int snd_pcm_sw_params_set_stop_threshold(snd_pcm_t *pcm, snd_pcm_sw_params_t *sw, snd_pcm_uframes_t frames);
int snd_pcm_sw_params_set_silence_threshold(snd_pcm_t *pcm, snd_pcm_sw_params_t *sw, snd_pcm_uframes_t frames);
int snd_pcm_sw_params(snd_pcm_t *pcm, snd_pcm_sw_params_t *sw);

int snd_pcm_prepare(snd_pcm_t *pcm);
int snd_pcm_start(snd_pcm_t *pcm);
int snd_pcm_drop(snd_pcm_t *pcm);
int snd_pcm_drain(snd_pcm_t *pcm);
int snd_pcm_pause(snd_pcm_t *pcm, int enable);
int snd_pcm_wait(snd_pcm_t *pcm, int timeout_ms);
int snd_pcm_recover(snd_pcm_t *pcm, int err, int silent);
int snd_pcm_delay(snd_pcm_t *pcm, snd_pcm_sframes_t *frames);
snd_pcm_state_t snd_pcm_state(snd_pcm_t *pcm);
snd_pcm_sframes_t snd_pcm_avail_update(snd_pcm_t *pcm);
snd_pcm_sframes_t snd_pcm_writei(snd_pcm_t *pcm, const void *data, snd_pcm_uframes_t frames);
const char *snd_pcm_format_name(snd_pcm_format_t format);

const char *snd_strerror(int err);

#endif /* FAKE_ALSA_ASOUNDLIB_H */
