/* asoundlib.h - the part of ALSA that the NW-A55 tests need, made up.
 *
 * Declarations as in alsa-lib; what the calls do is in ../fake_alsa.c.  Tests
 * put tests/fake_alsa before the system's folders, so that a real libasound
 * header on the computer is not used. */
#ifndef FAKE_ALSA_ASOUNDLIB_H
#define FAKE_ALSA_ASOUNDLIB_H

#include <alloca.h>
#include <string.h>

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
typedef struct { int set; } snd_pcm_hw_params_t;
#define snd_pcm_hw_params_alloca(p) fake_alloca(p)

int snd_pcm_open(snd_pcm_t **pcm, const char *name, snd_pcm_stream_t stream, int mode);
int snd_pcm_close(snd_pcm_t *pcm);
int snd_pcm_hw_params(snd_pcm_t *pcm, snd_pcm_hw_params_t *params);
int snd_pcm_prepare(snd_pcm_t *pcm);

const char *snd_strerror(int err);

#endif /* FAKE_ALSA_ASOUNDLIB_H */
