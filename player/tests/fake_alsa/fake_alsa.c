/* fake_alsa.c - see fake_alsa.h. */
#include "fake_alsa.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

struct snd_ctl { int card; };
struct snd_pcm { int card; snd_pcm_state_t state; int buffer, period; };
struct fake_out fake_out;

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
    LIST("jack status btl", 1, "none", "btl"),      /* would be wrong: there is no such jack */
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

static struct snd_pcm *opened;
_Atomic int fake_sleeps;
int fake_pcm_told;
_Atomic(fake_hook) fake_before_write, fake_before_trylock, fake_before_delay;
_Atomic int fake_stale;
/* Everybody reads the time under it, and only sleep writes.  Taken after `lock`.
 * Readers do not wait for each other, so ThreadSanitizer still sees their races. */
static pthread_rwlock_t awake = PTHREAD_RWLOCK_INITIALIZER;
static _Atomic long long g_wall_ms, g_boot_ms;
int fake_boottime_works;
_Atomic int fake_clock_slow_ms;

int fake_clock(int id, struct timespec *ts) {
    if (fake_clock_slow_ms) usleep((useconds_t)fake_clock_slow_ms * 1000);
    pthread_rwlock_rdlock(&awake);
    long long ahead = id == CLOCK_MONOTONIC ? 0 : id == CLOCK_REALTIME ? 1767000000000 + g_wall_ms : g_boot_ms;
    int rc = clock_gettime(CLOCK_MONOTONIC, ts);
    pthread_rwlock_unlock(&awake);
    ts->tv_sec += ahead / 1000;
    ts->tv_nsec += ahead % 1000 * 1000000;
    return rc;
}
void fake_clock_set(long ms) { g_wall_ms += ms; }

int fake_trylock(pthread_mutex_t *m) {
    fake_hook hook = atomic_exchange(&fake_before_trylock, NULL);
    if (hook) hook();
    return pthread_mutex_trylock(m);
}

/* Instead of the one of the C library, for the player as well. */
static _Thread_local long long t_slept_us;
int usleep(useconds_t us) {
    struct timespec ts = { us / 1000000, (long)(us % 1000000) * 1000 };
    t_slept_us += us;
    int rc = nanosleep(&ts, NULL);
    pthread_rwlock_rdlock(&awake);
    pthread_rwlock_unlock(&awake);
    return rc;
}
long fake_slept_ms(void) { return (long)(t_slept_us / 1000); }

void fake_reset(void) {
    opened = NULL;
    fake_before_write = fake_before_trylock = fake_before_delay = NULL;
    fake_stale = 0;
    fake_pcm_told = fake_boottime_works = 0;
    fake_clock_slow_ms = 0;
    memcpy(controls, k_first, sizeof(controls));
    memset(&fake_out, 0, sizeof(fake_out));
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
/* check_active() of the driver. */
static int active(void) {
    return fake_value("output device") != 0 || fake_value("analog input device") != 0 || fake_pcm_open;
}
static void idle(void) { if (!active()) fake_control("standby")->value = 1; }

void fake_sleep(long ms, int pcm_tells, void (*meanwhile)(void)) {
    pthread_mutex_lock(&lock);
    pthread_rwlock_wrlock(&awake);
    fake_control("standby")->value = 1;
    fake_pcm_told = pcm_tells;
    if (pcm_tells && opened) opened->state = SND_PCM_STATE_SUSPENDED;
    g_wall_ms += ms;
    if (fake_boottime_works) g_boot_ms += ms;
    fake_sleeps++;
    if (meanwhile) meanwhile();
    pthread_rwlock_unlock(&awake);
    pthread_mutex_unlock(&lock);
}

void fake_wake(void) {
    pthread_mutex_lock(&lock);
    if (active()) fake_control("standby")->value = 0;
    pthread_mutex_unlock(&lock);
}

/* What writing a control does, with the lock held. */
static void put(struct fake_control *c, long value) {
    int output = !strcmp(c->name, "output device");
    if (!strcmp(c->name, "standby")) {
        if (value && !fake_pcm_open) c->value = 1;
        if (value || !asleep() || !active()) return;
        watch("wakes", c->name, fake_value("output device"));
        c->value = 0;
        return;
    }
    if (output && asleep()) {
        if (value == 0) return;
        fake_control("standby")->value = 0;
    }
    c->value = value;
    if (output) idle();
}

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
    if (c && !rc && !c->deaf) put(c, value->value[0]);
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
/* What this call has to fail with, or 0.  With the lock held. */
static int fails(const snd_pcm_t *pcm, const char *call) {
    if (pcm && pcm->card != card) return -ENODEV;
    /* Looking at the queue does not tell, and preparing ends it. */
    if (pcm && pcm->state == SND_PCM_STATE_SUSPENDED && strcmp(call, "drop") &&
        strcmp(call, "avail_update") && strcmp(call, "prepare")) return -ESTRPIPE;
    if (!fake_out.fail || strcmp(fake_out.fail, call)) return 0;
    if (fake_out.after > 0) { fake_out.after--; return 0; }
    if (fake_out.times <= 0) return 0;
    fake_out.times--;
    return fake_out.rc;
}

int snd_pcm_open(snd_pcm_t **pcm, const char *name, snd_pcm_stream_t stream, int mode) {
    int rc = -ENODEV;
    pthread_mutex_lock(&lock);
    watch("pcm_open", name, 0);
    if (fake_card_gone) card++;
    else if (fake_pcm_open) rc = -EBUSY;
    else if ((rc = fails(NULL, "open")) == 0 && (*pcm = calloc(1, sizeof(**pcm))) != NULL) {
        (*pcm)->card = card;
        fake_pcm_open = 1;
        fake_out.opened++;
        opened = *pcm;
        fake_out.queued = 0;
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
    opened = NULL;
    idle();
    free(pcm);
    pthread_mutex_unlock(&lock);
    return 0;
}

int snd_pcm_hw_params(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw) {
    pthread_mutex_lock(&lock);
    watch("pcm_hw_params", "", 0);
    for (size_t i = 0; i < CONTROLS; i++)
        if (controls[i].on_hw_params) controls[i].value = controls[i].then;
    int rc = fails(pcm, "hw_params");
    if (rc == 0) {
        fake_out.format = hw->format;
        fake_out.channels = (int)hw->channels;
        fake_out.rate = (int)hw->rate;
        pcm->buffer = hw->rate ? (int)hw->rate / 10 : 4800;
        pcm->period = pcm->buffer / 5;
        pcm->state = SND_PCM_STATE_PREPARED;
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

/* With the lock held. */
static int prepare(snd_pcm_t *pcm) {
    watch("pcm_prepare", "", 0);
    for (size_t i = 0; i < CONTROLS; i++)
        if (controls[i].on_prepare) controls[i].value = controls[i].then;
    int rc = fails(pcm, "prepare");
    if (rc == 0) {
        pcm->state = SND_PCM_STATE_PREPARED;
        fake_out.queued = 0;
        fake_out.prepared++;
    }
    return rc;
}

/* A call that only may fail, or does what is in `then`. */
#define CALL(name, then) \
    pthread_mutex_lock(&lock); \
    int rc = fails(pcm, name); \
    if (rc == 0) { then; } \
    pthread_mutex_unlock(&lock); \
    return rc
#define SEEN(name, then) \
    pthread_mutex_lock(&lock); \
    watch("pcm_" name, "", 0); \
    int rc = fails(pcm, name); \
    if (rc == 0) { then; } \
    pthread_mutex_unlock(&lock); \
    return rc

int snd_pcm_nonblock(snd_pcm_t *pcm, int nonblock) { CALL("nonblock", ); }
int snd_pcm_hw_params_any(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw) { CALL("hw_params_any", hw->format = -1); }
int snd_pcm_hw_params_set_access(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, snd_pcm_access_t access) {
    CALL("hw_params_set_access", hw->access = access);
}
int snd_pcm_hw_params_set_channels(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, unsigned channels) {
    CALL("hw_params_set_channels", hw->channels = channels);
}
int snd_pcm_hw_params_set_rate(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, unsigned rate, int dir) {
    CALL("hw_params_set_rate", hw->rate = rate);
}
int snd_pcm_hw_params_set_rate_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, unsigned *rate, int *dir) {
    CALL("hw_params_set_rate_near", hw->rate = *rate);
}
int snd_pcm_hw_params_test_format(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, snd_pcm_format_t format) {
    CALL("hw_params_test_format", if (fake_out.only_s16 && format != SND_PCM_FORMAT_S16_LE) rc = -EINVAL);
}
int snd_pcm_hw_params_set_format(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, snd_pcm_format_t format) {
    CALL("hw_params_set_format", hw->format = format);
}
int snd_pcm_hw_params_set_buffer_time_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, unsigned *us, int *dir) {
    CALL("hw_params_set_buffer_time_near", );
}
int snd_pcm_hw_params_set_period_time_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *hw, unsigned *us, int *dir) {
    CALL("hw_params_set_period_time_near", );
}
int snd_pcm_hw_params_get_rate(const snd_pcm_hw_params_t *hw, unsigned *rate, int *dir) { *rate = hw->rate; return 0; }
int snd_pcm_hw_params_can_pause(const snd_pcm_hw_params_t *hw) { return 1; }
int snd_pcm_hw_params_get_buffer_size(const snd_pcm_hw_params_t *hw, snd_pcm_uframes_t *frames) {
    *frames = hw->rate / 10;
    return 0;
}
int snd_pcm_hw_params_get_period_size(const snd_pcm_hw_params_t *hw, snd_pcm_uframes_t *frames, int *dir) {
    *frames = hw->rate / 50;
    return 0;
}

int snd_pcm_sw_params_current(snd_pcm_t *pcm, snd_pcm_sw_params_t *sw) { CALL("sw_params_current", ); }
int snd_pcm_sw_params_set_start_threshold(snd_pcm_t *pcm, snd_pcm_sw_params_t *sw, snd_pcm_uframes_t frames) {
    CALL("sw_params_set_start_threshold", sw->start = frames);
}
int snd_pcm_sw_params_set_stop_threshold(snd_pcm_t *pcm, snd_pcm_sw_params_t *sw, snd_pcm_uframes_t frames) {
    CALL("sw_params_set_stop_threshold", sw->stop = frames);
}
int snd_pcm_sw_params_set_silence_threshold(snd_pcm_t *pcm, snd_pcm_sw_params_t *sw, snd_pcm_uframes_t frames) {
    CALL("sw_params_set_silence_threshold", );
}
int snd_pcm_sw_params(snd_pcm_t *pcm, snd_pcm_sw_params_t *sw) { CALL("sw_params", ); }

int snd_pcm_prepare(snd_pcm_t *pcm) {
    pthread_mutex_lock(&lock);
    int rc = prepare(pcm);
    pthread_mutex_unlock(&lock);
    return rc;
}

int snd_pcm_start(snd_pcm_t *pcm) {
    CALL("start", watch("pcm_start", "", 0); pcm->state = SND_PCM_STATE_RUNNING);
}
int snd_pcm_drop(snd_pcm_t *pcm) {
    SEEN("drop", pcm->state = SND_PCM_STATE_SETUP; fake_out.queued = 0; fake_out.dropped++);
}
/* As with SND_PCM_NONBLOCK: "again" until nothing is left. */
int snd_pcm_drain(snd_pcm_t *pcm) {
    SEEN("drain", if (fake_out.queued > 0) { pcm->state = SND_PCM_STATE_DRAINING; rc = -EAGAIN; }
         else { pcm->state = SND_PCM_STATE_SETUP; fake_out.drained++; });
}
int snd_pcm_pause(snd_pcm_t *pcm, int enable) {
    SEEN("pause", pcm->state = enable ? SND_PCM_STATE_PAUSED : SND_PCM_STATE_RUNNING; fake_out.paused = enable);
}

int snd_pcm_wait(snd_pcm_t *pcm, int timeout_ms) {
    CALL("wait", if (!fake_out.stands_still) {
        fake_out.queued -= fake_out.rate / 1000 * timeout_ms;
        if (fake_out.queued < 0) fake_out.queued = 0;
        rc = 1;
    });
}

/* As in alsa-lib: only these three are something to recover from. */
int snd_pcm_recover(snd_pcm_t *pcm, int err, int silent) {
    if (err != -EINTR && err != -EPIPE && err != -ESTRPIPE) return err;
    pthread_mutex_lock(&lock);
    int rc = fails(pcm, "recover");
    if (rc == 0) {
        fake_out.recovered++;
        if (err != -EINTR) rc = prepare(pcm);
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int snd_pcm_delay(snd_pcm_t *pcm, snd_pcm_sframes_t *frames) {
    fake_hook hook = atomic_exchange(&fake_before_delay, NULL);
    if (hook) hook();
    pthread_mutex_lock(&lock);
    int rc = pcm == opened ? fails(pcm, "delay") : -ENODEV;
    if (pcm != opened) fake_stale++;
    if (rc == 0) *frames = fake_out.queued;
    pthread_mutex_unlock(&lock);
    return rc;
}

snd_pcm_state_t snd_pcm_state(snd_pcm_t *pcm) {
    pthread_mutex_lock(&lock);
    snd_pcm_state_t state = pcm->state;
    pthread_mutex_unlock(&lock);
    return state;
}

snd_pcm_sframes_t snd_pcm_avail_update(snd_pcm_t *pcm) {
    CALL("avail_update", rc = pcm->buffer - fake_out.queued);
}

snd_pcm_sframes_t snd_pcm_writei(snd_pcm_t *pcm, const void *data, snd_pcm_uframes_t frames) {
    fake_hook hook = atomic_exchange(&fake_before_write, NULL);
    if (hook) hook();
    pthread_mutex_lock(&lock);
    int rc = fails(pcm, "writei"), room = pcm->buffer - fake_out.queued;
    if (rc == 0 && pcm->state != SND_PCM_STATE_PREPARED && pcm->state != SND_PCM_STATE_RUNNING) rc = -EBADFD;
    if (rc == 0) rc = room <= 0 ? -EAGAIN : (int)frames < room ? (int)frames : room;
    if (rc > 0) {
        watch("pcm_writei", "", rc);
        fake_out.last = fake_out.format == SND_PCM_FORMAT_S16_LE ? *(const short *)data : *(const int *)data;
        fake_out.queued += rc;
        fake_out.frames += rc;
        if (fake_out.queued >= pcm->period) pcm->state = SND_PCM_STATE_RUNNING;
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

const char *snd_pcm_format_name(snd_pcm_format_t format) {
    return format == SND_PCM_FORMAT_S16_LE ? "S16_LE" : format == SND_PCM_FORMAT_S24_LE ? "S24_LE"
         : format == SND_PCM_FORMAT_S32_LE ? "S32_LE" : "?";
}

const char *snd_strerror(int err) { return strerror(err < 0 ? -err : err); }
