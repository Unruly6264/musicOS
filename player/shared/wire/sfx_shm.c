// SPDX-License-Identifier: MIT
/* wire/sfx_shm.c - see wire/sfx_shm.h (RFC-0001). */
#define _GNU_SOURCE
#include "sfx_shm.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__EMSCRIPTEN__) || defined(MUSICOS_TAP_INPROC)
#include <pthread.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static int sfx_norm_name(const char *name, char *out, size_t cap) {
    if (!name || !name[0] || cap < 3) {
        errno = EINVAL;
        return -1;
    }
    if (!strncmp(name, "/dev/shm/", 9)) name += 8;
    if (name[0] == '/')
        snprintf(out, cap, "%s", name);
    else
        snprintf(out, cap, "/%s", name);
    return 0;
}

#if defined(__EMSCRIPTEN__) || defined(MUSICOS_TAP_INPROC)

/* Emscripten MEMFS does not share memory across independent MAP_SHARED mmaps;
 * mirror tap_shm.c's in-process registry so WASM and in-proc tests share one
 * MusicosSfxShm allocation directly. */
#define INPROC_SFX_SLOTS 8

typedef struct {
    int in_use;
    int unlinked;
    int refcount;
    char name[128];
    MusicosSfxShm *shm;
} InprocSfxSlot;

static pthread_mutex_t g_inproc_mu = PTHREAD_MUTEX_INITIALIZER;
static InprocSfxSlot g_inproc_slots[INPROC_SFX_SLOTS];

typedef struct {
    InprocSfxSlot *slot;
    MusicosSfxShm *map;
    size_t size;
} SfxMap;

struct SfxShm {
    SfxMap m;
};

struct SfxWriter {
    SfxMap m;
    uint32_t expected_epoch;
};

static InprocSfxSlot *inproc_find_locked(const char *norm) {
    for (int i = 0; i < INPROC_SFX_SLOTS; i++) {
        if (g_inproc_slots[i].in_use && !g_inproc_slots[i].unlinked &&
            !strcmp(g_inproc_slots[i].name, norm))
            return &g_inproc_slots[i];
    }
    return NULL;
}

static InprocSfxSlot *inproc_alloc_locked(void) {
    for (int i = 0; i < INPROC_SFX_SLOTS; i++) {
        if (!g_inproc_slots[i].in_use) return &g_inproc_slots[i];
    }
    return NULL;
}

static void inproc_slot_release_locked(InprocSfxSlot *slot) {
    if (!slot || !slot->in_use) return;
    if (slot->refcount <= 0 && slot->unlinked) {
        free(slot->shm);
        memset(slot, 0, sizeof(*slot));
    }
}

static int sfx_map_open(const char *name, int create, SfxMap *out) {
    if (!name || !out) {
        errno = EINVAL;
        return -1;
    }
    memset(out, 0, sizeof(*out));
    char norm[128];
    if (sfx_norm_name(name, norm, sizeof(norm)) != 0) return -1;

    pthread_mutex_lock(&g_inproc_mu);
    InprocSfxSlot *slot = inproc_find_locked(norm);
    if (!slot) {
        if (!create) {
            pthread_mutex_unlock(&g_inproc_mu);
            errno = ENOENT;
            return -1;
        }
        slot = inproc_alloc_locked();
        if (!slot) {
            pthread_mutex_unlock(&g_inproc_mu);
            errno = ENOMEM;
            return -1;
        }
        MusicosSfxShm *shm = calloc(1, sizeof(*shm));
        if (!shm) {
            pthread_mutex_unlock(&g_inproc_mu);
            errno = ENOMEM;
            return -1;
        }
        slot->in_use = 1;
        slot->unlinked = 0;
        slot->refcount = 0;
        snprintf(slot->name, sizeof(slot->name), "%s", norm);
        slot->shm = shm;
    }
    slot->refcount++;
    out->slot = slot;
    out->map = slot->shm;
    out->size = sizeof(MusicosSfxShm);
    pthread_mutex_unlock(&g_inproc_mu);
    return 0;
}

static void sfx_map_close(SfxMap *m) {
    if (!m) return;
    if (m->slot) {
        pthread_mutex_lock(&g_inproc_mu);
        m->slot->refcount--;
        inproc_slot_release_locked(m->slot);
        pthread_mutex_unlock(&g_inproc_mu);
    }
    m->slot = NULL;
    m->map = NULL;
    m->size = 0;
}

void sfx_shm_unlink(const char *name) {
    char norm[128];
    if (sfx_norm_name(name, norm, sizeof(norm)) != 0) return;
    pthread_mutex_lock(&g_inproc_mu);
    InprocSfxSlot *slot = inproc_find_locked(norm);
    if (slot) {
        slot->unlinked = 1;
        inproc_slot_release_locked(slot);
    }
    pthread_mutex_unlock(&g_inproc_mu);
}

#else

typedef struct {
    int fd;
    void *map;
    size_t size;
} SfxMap;

struct SfxShm {
    SfxMap m;
};

struct SfxWriter {
    SfxMap m;
    uint32_t expected_epoch;
};

static int sfx_map_open(const char *name, int create, SfxMap *out) {
    if (!name || !out) {
        errno = EINVAL;
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->fd = -1;
    char norm[128];
    if (sfx_norm_name(name, norm, sizeof(norm)) != 0) return -1;

    int flags = O_RDWR | O_CLOEXEC;
    if (create) flags |= O_CREAT;
    int fd = shm_open(norm, flags, 0600);
    if (fd < 0) return -1;

    size_t size = sizeof(MusicosSfxShm);
    if (create) {
        if (ftruncate(fd, (off_t)size) != 0) {
            close(fd);
            return -1;
        }
    } else {
        struct stat st;
        if (fstat(fd, &st) != 0 || (size_t)st.st_size < size) {
            close(fd);
            errno = EINVAL;
            return -1;
        }
    }
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return -1;
    }
    out->fd = fd;
    out->map = p;
    out->size = size;
    return 0;
}

static void sfx_map_close(SfxMap *m) {
    if (!m) return;
    if (m->map) munmap(m->map, m->size);
    if (m->fd >= 0) close(m->fd);
    m->map = NULL;
    m->fd = -1;
    m->size = 0;
}

void sfx_shm_unlink(const char *name) {
    char norm[128];
    if (sfx_norm_name(name, norm, sizeof(norm)) != 0) return;
    shm_unlink(norm);
}

#endif

SfxShm *sfx_shm_create(const char *name) {
    SfxShm *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    if (sfx_map_open(name, 1, &s->m) != 0) {
        free(s);
        return NULL;
    }
    MusicosSfxShm *hdr = (MusicosSfxShm *)s->m.map;
    memset(hdr, 0, s->m.size);
    hdr->magic = MUSICOS_SFX_MAGIC;
    hdr->version = MUSICOS_SFX_VERSION;
    hdr->sample_rate = MUSICOS_SFX_RATE;
    hdr->channels = MUSICOS_SFX_CHANNELS;
    hdr->ring_frames = MUSICOS_SFX_FRAMES;
    atomic_store_explicit(&hdr->session_epoch, 1u, memory_order_release);
    atomic_store_explicit(&hdr->write_frame, 0u, memory_order_release);
    atomic_store_explicit(&hdr->read_frame, 0u, memory_order_release);
    atomic_store_explicit(&hdr->dropped_writes, 0u, memory_order_release);
    return s;
}

void sfx_shm_destroy(SfxShm *s) {
    if (!s) return;
    sfx_map_close(&s->m);
    free(s);
}

uint32_t sfx_shm_bump_epoch(SfxShm *s) {
    if (!s || !s->m.map) return 0;
    MusicosSfxShm *hdr = (MusicosSfxShm *)s->m.map;
    uint32_t ep = atomic_fetch_add_explicit(&hdr->session_epoch, 1u,
                                            memory_order_acq_rel) + 1u;
    if (ep == 0) {
        ep = atomic_fetch_add_explicit(&hdr->session_epoch, 1u,
                                       memory_order_acq_rel) + 1u;
    }
    uint64_t wf = atomic_load_explicit(&hdr->write_frame, memory_order_acquire);
    atomic_store_explicit(&hdr->read_frame, wf, memory_order_release);
    return ep;
}

uint32_t sfx_shm_epoch(const SfxShm *s) {
    if (!s || !s->m.map) return 0;
    const MusicosSfxShm *hdr = (const MusicosSfxShm *)s->m.map;
    return atomic_load_explicit(&hdr->session_epoch, memory_order_acquire);
}

size_t sfx_shm_available(const SfxShm *s) {
    if (!s || !s->m.map) return 0;
    const MusicosSfxShm *hdr = (const MusicosSfxShm *)s->m.map;
    uint64_t wf = atomic_load_explicit(&hdr->write_frame, memory_order_acquire);
    uint64_t rf = atomic_load_explicit(&hdr->read_frame, memory_order_relaxed);
    if (wf <= rf) return 0;
    uint64_t diff = wf - rf;
    if (diff > MUSICOS_SFX_FRAMES) return MUSICOS_SFX_FRAMES;
    return (size_t)diff;
}

size_t sfx_shm_read(SfxShm *s, int16_t *dst, size_t max_frames) {
    if (!s || !s->m.map || !dst || max_frames == 0) return 0;
    MusicosSfxShm *hdr = (MusicosSfxShm *)s->m.map;
    uint64_t wf = atomic_load_explicit(&hdr->write_frame, memory_order_acquire);
    uint64_t rf = atomic_load_explicit(&hdr->read_frame, memory_order_relaxed);
    if (wf == rf) return 0;
    /* Defensively clamp corrupted or out-of-range producer cursors. */
    if (wf < rf || (wf - rf) > MUSICOS_SFX_FRAMES) {
        atomic_store_explicit(&hdr->read_frame, wf, memory_order_release);
        return 0;
    }
    size_t avail = (size_t)(wf - rf);
    size_t n = max_frames < avail ? max_frames : avail;
    size_t pos = (size_t)(rf & (MUSICOS_SFX_FRAMES - 1u));
    size_t first = MUSICOS_SFX_FRAMES - pos;
    if (first > n) first = n;
    memcpy(dst, &hdr->pcm[pos * MUSICOS_SFX_CHANNELS],
           first * MUSICOS_SFX_CHANNELS * sizeof(int16_t));
    if (n > first) {
        memcpy(&dst[first * MUSICOS_SFX_CHANNELS], hdr->pcm,
               (n - first) * MUSICOS_SFX_CHANNELS * sizeof(int16_t));
    }
    atomic_store_explicit(&hdr->read_frame, rf + n, memory_order_release);
    return n;
}

void sfx_shm_discard(SfxShm *s) {
    if (!s || !s->m.map) return;
    MusicosSfxShm *hdr = (MusicosSfxShm *)s->m.map;
    uint64_t wf = atomic_load_explicit(&hdr->write_frame, memory_order_acquire);
    atomic_store_explicit(&hdr->read_frame, wf, memory_order_release);
}

uint32_t sfx_shm_dropped(const SfxShm *s) {
    if (!s || !s->m.map) return 0;
    const MusicosSfxShm *hdr = (const MusicosSfxShm *)s->m.map;
    return atomic_load_explicit(&hdr->dropped_writes, memory_order_acquire);
}

SfxWriter *sfx_writer_open(const char *name, uint32_t expected_epoch) {
    if (!name || !name[0] || expected_epoch == 0) return NULL;
    SfxWriter *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
    if (sfx_map_open(name, 0, &w->m) != 0) {
        free(w);
        return NULL;
    }
    const MusicosSfxShm *hdr = (const MusicosSfxShm *)w->m.map;
    if (w->m.size < sizeof(MusicosSfxShm) ||
        hdr->magic != MUSICOS_SFX_MAGIC ||
        hdr->version != MUSICOS_SFX_VERSION ||
        hdr->sample_rate != MUSICOS_SFX_RATE ||
        hdr->channels != MUSICOS_SFX_CHANNELS ||
        hdr->ring_frames != MUSICOS_SFX_FRAMES) {
        sfx_map_close(&w->m);
        free(w);
        return NULL;
    }
    w->expected_epoch = expected_epoch;
    return w;
}

void sfx_writer_close(SfxWriter *w) {
    if (!w) return;
    sfx_map_close(&w->m);
    free(w);
}

size_t sfx_writer_write(SfxWriter *w, const int16_t *pcm, size_t frames) {
    if (!w || !w->m.map || !pcm || frames == 0) return 0;
    MusicosSfxShm *hdr = (MusicosSfxShm *)w->m.map;
    if (atomic_load_explicit(&hdr->session_epoch, memory_order_acquire) !=
        w->expected_epoch) {
        return 0;
    }
    if (frames > MUSICOS_SFX_FRAMES) {
        atomic_fetch_add_explicit(&hdr->dropped_writes, 1u, memory_order_relaxed);
        return 0;
    }
    uint64_t wf = atomic_load_explicit(&hdr->write_frame, memory_order_relaxed);
    uint64_t rf = atomic_load_explicit(&hdr->read_frame, memory_order_acquire);
    uint64_t used = (wf >= rf) ? (wf - rf) : MUSICOS_SFX_FRAMES;
    if (used > MUSICOS_SFX_FRAMES || (MUSICOS_SFX_FRAMES - used) < frames) {
        atomic_fetch_add_explicit(&hdr->dropped_writes, 1u, memory_order_relaxed);
        return 0;
    }
    size_t pos = (size_t)(wf & (MUSICOS_SFX_FRAMES - 1u));
    size_t first = MUSICOS_SFX_FRAMES - pos;
    if (first > frames) first = frames;
    memcpy(&hdr->pcm[pos * MUSICOS_SFX_CHANNELS], pcm,
           first * MUSICOS_SFX_CHANNELS * sizeof(int16_t));
    if (frames > first) {
        memcpy(hdr->pcm, &pcm[first * MUSICOS_SFX_CHANNELS],
               (frames - first) * MUSICOS_SFX_CHANNELS * sizeof(int16_t));
    }
    atomic_store_explicit(&hdr->write_frame, wf + frames, memory_order_release);
    return frames;
}
