/* fake_alsa.c - see fake_alsa.h. */
#include "fake_alsa.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

struct snd_ctl { int card; };
struct snd_pcm { int card; };

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int card;                /* changes when the card was gone */
int fake_card_gone, fake_deep_sleep, fake_ctl_handles, fake_pcm_open, fake_writes;
void (*fake_watch)(const char *what, const char *name, long value);

#define LIST(n, v, ...) { .name = n, .list = 1, .items = { __VA_ARGS__ }, .value = v, .count = 1 }
#define NUMBER(n, v) { .name = n, .value = v, .count = 1 }
static const struct fake_control k_first[] = {
    LIST("output device", 0, "off", "headphone", "line", "speaker", "fixedline"),
    LIST("analog input device", 1, "off", "tuner", "mic", "line", "directmic"),
    LIST("headphone amp", 0, "normal", "smaster-se", "smaster-btl"),
    LIST("headphone smaster se gain mode", 1, "normal", "high"),
    LIST("headphone smaster btl gain mode", 1, "normal", "high"),
    LIST("noise cancel mode", 2, "off", "airplane", "train", "office", "ainc", "ambient1", "ambient2", "ambient3"),
    LIST("playback latency", 1, "normal", "low"),
    LIST("jack status se", 1, "none", "3pin", "4pin", "5pin", "antenna"),
    NUMBER("sound effect", 1),
    NUMBER("master volume", 77),
    NUMBER("l balance volume", 9),
    NUMBER("r balance volume", 8),
    NUMBER("playback mute", 0),
    NUMBER("analog playback mute", 0),
    NUMBER("standby", 0),
};
#define CONTROLS (sizeof(k_first) / sizeof(k_first[0]))
static struct fake_control controls[CONTROLS];

struct fake_control *fake_control(const char *name) {
    for (size_t i = 0; i < CONTROLS; i++)
        if (!strcmp(controls[i].name, name)) return &controls[i];
    return NULL;
}

long fake_value(const char *name) { return fake_control(name)->value; }

int fake_item(const char *name, const char *item) {
    struct fake_control *c = fake_control(name);
    for (int i = 0; c && c->items[i]; i++)
        if (!strcmp(c->items[i], item)) return i;
    return -1;
}

void fake_reset(void) {
    memcpy(controls, k_first, sizeof(controls));
    fake_card_gone = fake_deep_sleep = fake_ctl_handles = fake_pcm_open = fake_writes = 0;
}

static void watch(const char *what, const char *name, long value) {
    if (fake_watch) fake_watch(what, name, value);
}

/* ---- control ------------------------------------------------------------- */
int snd_ctl_open(snd_ctl_t **ctl, const char *name, int mode) {
    int rc = -ENODEV;
    pthread_mutex_lock(&lock);
    watch("ctl", name, 0);
    if (fake_card_gone) card++;
    else if (!strcmp(name, "hw:0") && (*ctl = malloc(sizeof(**ctl))) != NULL) {
        (*ctl)->card = card;
        fake_ctl_handles++;
        rc = 0;
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int snd_ctl_close(snd_ctl_t *ctl) {
    pthread_mutex_lock(&lock);
    fake_ctl_handles--;
    free(ctl);
    pthread_mutex_unlock(&lock);
    return 0;
}

/* The control, or NULL and *err. */
static struct fake_control *find(snd_ctl_t *ctl, const snd_ctl_elem_id_t *id, int *err) {
    struct fake_control *c = fake_control(id->name);
    if (fake_card_gone) card++;
    *err = ctl->card != card ? -ENODEV : -ENOENT;
    return ctl->card == card && id->iface == SND_CTL_ELEM_IFACE_MIXER && c && !c->missing ? c : NULL;
}

int snd_ctl_elem_info(snd_ctl_t *ctl, snd_ctl_elem_info_t *info) {
    int rc;
    pthread_mutex_lock(&lock);
    watch("info", info->id.name, 0);
    struct fake_control *c = find(ctl, &info->id, &rc);
    if (c) {
        int list = c->wrong_type ? !c->list : c->list;
        info->type = list ? SND_CTL_ELEM_TYPE_ENUMERATED : SND_CTL_ELEM_TYPE_INTEGER;
        info->count = (unsigned)c->count;
        for (info->items = 0; c->items[info->items]; info->items++) {}
        if (info->item >= info->items) info->item = info->items ? info->items - 1 : 0;
        snprintf(info->item_name, sizeof(info->item_name), "%s", info->items ? c->items[info->item] : "");
        rc = 0;
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

static int asleep(void) { return fake_control("standby")->value != 0; }

int snd_ctl_elem_read(snd_ctl_t *ctl, snd_ctl_elem_value_t *value) {
    int rc;
    pthread_mutex_lock(&lock);
    watch("read", value->id.name, 0);
    struct fake_control *c = find(ctl, &value->id, &rc);
    if (c) rc = c->read_error ? -EIO : 0;
    if (c && !rc) {
        value->value[0] = value->value[1] = c->value;
        /* Whatever it will be after waking up. */
        if (asleep() && !strcmp(c->name, "output device")) value->value[0] = 0;
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int snd_ctl_elem_write(snd_ctl_t *ctl, snd_ctl_elem_value_t *value) {
    int rc;
    pthread_mutex_lock(&lock);
    watch("write", value->id.name, value->value[0]);
    fake_writes++;
    struct fake_control *c = find(ctl, &value->id, &rc);
    if (c) rc = c->write_error ? -EIO : 0;
    if (c && !rc && !c->deaf &&
        !(asleep() && !strcmp(c->name, "output device")))
        c->value = value->value[0];
    if (c && !rc && !strcmp(c->name, "output device") && c->value == 1)
        for (size_t i = 0; i < CONTROLS; i++)
            if (controls[i].on_headphone) controls[i].value = controls[i].then;
    pthread_mutex_unlock(&lock);
    return rc;
}

void snd_ctl_elem_id_set_interface(snd_ctl_elem_id_t *id, snd_ctl_elem_iface_t iface) { id->iface = iface; }
void snd_ctl_elem_id_set_name(snd_ctl_elem_id_t *id, const char *name) {
    snprintf(id->name, sizeof(id->name), "%s", name);
}
void snd_ctl_elem_info_set_id(snd_ctl_elem_info_t *info, const snd_ctl_elem_id_t *id) { info->id = *id; }
void snd_ctl_elem_info_set_item(snd_ctl_elem_info_t *info, unsigned item) { info->item = item; }
snd_ctl_elem_type_t snd_ctl_elem_info_get_type(const snd_ctl_elem_info_t *info) { return info->type; }
unsigned snd_ctl_elem_info_get_count(const snd_ctl_elem_info_t *info) { return info->count; }
unsigned snd_ctl_elem_info_get_items(const snd_ctl_elem_info_t *info) { return info->items; }
const char *snd_ctl_elem_info_get_item_name(const snd_ctl_elem_info_t *info) { return info->item_name; }
void snd_ctl_elem_value_set_id(snd_ctl_elem_value_t *value, const snd_ctl_elem_id_t *id) { value->id = *id; }
long snd_ctl_elem_value_get_integer(const snd_ctl_elem_value_t *value, unsigned i) { return value->value[i]; }
unsigned snd_ctl_elem_value_get_enumerated(const snd_ctl_elem_value_t *value, unsigned i) { return (unsigned)value->value[i]; }
void snd_ctl_elem_value_set_integer(snd_ctl_elem_value_t *value, unsigned i, long v) { value->value[i] = v; }
void snd_ctl_elem_value_set_enumerated(snd_ctl_elem_value_t *value, unsigned i, unsigned v) { value->value[i] = v; }

/* ---- pcm ----------------------------------------------------------------- */
int snd_pcm_open(snd_pcm_t **pcm, const char *name, snd_pcm_stream_t stream, int mode) {
    int rc = -ENODEV;
    pthread_mutex_lock(&lock);
    watch("pcm_open", name, 0);
    if (fake_card_gone) card++;
    else if (fake_pcm_open) rc = -EBUSY;
    else if ((*pcm = malloc(sizeof(**pcm))) != NULL) {
        (*pcm)->card = card;
        fake_pcm_open = 1;
        rc = 0;
        if (!fake_deep_sleep) fake_control("standby")->value = 0;
        for (size_t i = 0; i < CONTROLS; i++)
            if (controls[i].on_open) controls[i].value = controls[i].then;
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int snd_pcm_close(snd_pcm_t *pcm) {
    pthread_mutex_lock(&lock);
    watch("pcm_close", "", 0);
    fake_pcm_open = 0;
    free(pcm);
    pthread_mutex_unlock(&lock);
    return 0;
}

int snd_pcm_hw_params(snd_pcm_t *pcm, snd_pcm_hw_params_t *params) {
    pthread_mutex_lock(&lock);
    watch("pcm_hw_params", "", 0);
    for (size_t i = 0; i < CONTROLS; i++)
        if (controls[i].on_hw_params) controls[i].value = controls[i].then;
    int rc = pcm->card == card ? 0 : -ENODEV;
    pthread_mutex_unlock(&lock);
    return rc;
}

int snd_pcm_prepare(snd_pcm_t *pcm) {
    pthread_mutex_lock(&lock);
    watch("pcm_prepare", "", 0);
    for (size_t i = 0; i < CONTROLS; i++)
        if (controls[i].on_prepare) controls[i].value = controls[i].then;
    int rc = pcm->card == card ? 0 : -ENODEV;
    pthread_mutex_unlock(&lock);
    return rc;
}

const char *snd_strerror(int err) { return strerror(err < 0 ? -err : err); }
