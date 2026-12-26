/* core/tap_shm.c - see core/tap_shm.h. */
#define _GNU_SOURCE
#include "tap_shm.h"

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

#if defined(__EMSCRIPTEN__) || defined(MUSICOS_TAP_INPROC)

/* Emscripten's MEMFS does not share memory across two MAP_SHARED mmaps of the
 * same /dev/shm file (each mmap allocates an independent copy on the WASM
 * heap), so the daemon's writes never reach the frontend reader.  WASM runs
 * daemon and frontend in the same address space, so back named rings with an
 * in-process registry sharing one MusicosTapShm allocation directly. */
#define INPROC_TAP_SLOTS 8

typedef struct {
    int in_use;
    int unlinked;
    int refcount;
    char name[128];
    MusicosTapShm *shm;
} InprocTapSlot;

static pthread_mutex_t g_inproc_mu = PTHREAD_MUTEX_INITIALIZER;
static InprocTapSlot g_inproc_slots[INPROC_TAP_SLOTS];

typedef struct {
    InprocTapSlot *slot;
    MusicosTapShm *map;
    size_t size;
} TapMap;

struct TapShm {
    TapMap m;
};

struct TapReader {
    TapMap m;
};

static int tap_norm_name(const char *name, char *out, size_t cap) {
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

static InprocTapSlot *inproc_find_locked(const char *norm) {
    for (int i = 0; i < INPROC_TAP_SLOTS; i++) {
        if (g_inproc_slots[i].in_use && !g_inproc_slots[i].unlinked &&
            !strcmp(g_inproc_slots[i].name, norm))
            return &g_inproc_slots[i];
    }
    return NULL;
}

static InprocTapSlot *inproc_alloc_locked(void) {
    for (int i = 0; i < INPROC_TAP_SLOTS; i++) {
        if (!g_inproc_slots[i].in_use) return &g_inproc_slots[i];
    }
    return NULL;
}

static void inproc_slot_release_locked(InprocTapSlot *slot) {
    if (!slot || !slot->in_use) return;
    if (slot->refcount <= 0 && slot->unlinked) {
        free(slot->shm);
        memset(slot, 0, sizeof(*slot));
    }
}

static int tap_map_open(const char *name, int writable, TapMap *out) {
    if (!name || !out) {
        errno = EINVAL;
        return -1;
    }
    memset(out, 0, sizeof(*out));
    char norm[128];
    if (tap_norm_name(name, norm, sizeof(norm)) != 0) return -1;

    pthread_mutex_lock(&g_inproc_mu);
    InprocTapSlot *slot = inproc_find_locked(norm);
    if (!slot) {
        if (!writable) {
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
        MusicosTapShm *shm = calloc(1, sizeof(*shm));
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
    out->size = sizeof(MusicosTapShm);
    pthread_mutex_unlock(&g_inproc_mu);
    return 0;
}

static void tap_map_close(TapMap *m) {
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

void tap_shm_unlink(const char *name) {
    char norm[128];
    if (tap_norm_name(name, norm, sizeof(norm)) != 0) return;
    pthread_mutex_lock(&g_inproc_mu);
    InprocTapSlot *slot = inproc_find_locked(norm);
    if (slot) {
        slot->unlinked = 1;
        inproc_slot_release_locked(slot);
    }
    pthread_mutex_unlock(&g_inproc_mu);
}

#else

/* One mapping, wrapped differently by the two sides. */
typedef struct {
    int fd;
    void *map;
    size_t size;
} TapMap;

struct TapShm {
    TapMap m;
};

struct TapReader {
    TapMap m;
};

static int tap_map_open(const char *name, int writable, TapMap *out) {
    if (!name || !out) return -1;
    memset(out, 0, sizeof(*out));
    out->fd = -1;
    /* The snapshot advertises the POSIX filesystem path (/dev/shm/name);
     * shm_open() only accepts the SHM name (/name).  Accept both so tap and
     * scope readers can use the advertised path unchanged. */
    if (!strncmp(name, "/dev/shm/", 9)) name += 8;
    int fd = shm_open(name, (writable ? (O_CREAT | O_RDWR) : O_RDONLY) | O_CLOEXEC,
                      0660);
    if (fd < 0) return -1;   /* errno is the caller's diagnostic: this layer
                              * does not link the daemon logger (ADR-0100 D1) */
    size_t size = sizeof(MusicosTapShm);
    if (writable && ftruncate(fd, (off_t)size) != 0) {
        close(fd);
        return -1;
    }
    if (!writable) {
        /* A stale/short object (daemon died mid-create, or an old layout)
         * must be rejected; mapping sizeof(MusicosTapShm) over a smaller
         * shm object faults on first touch (2026-12-03 review P1-13). */
        struct stat st;
        if (fstat(fd, &st) != 0 || (size_t)st.st_size < size) {
            close(fd);
            return -1;
        }
    }
    void *p = mmap(NULL, size, writable ? (PROT_READ | PROT_WRITE) : PROT_READ,
                   MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return -1;
    }
    out->fd = fd;
    out->map = p;
    out->size = size;
    return 0;
}

static void tap_map_close(TapMap *m) {
    if (!m) return;
    if (m->map) munmap(m->map, m->size);
    if (m->fd >= 0) close(m->fd);
    m->map = NULL;
    m->fd = -1;
    m->size = 0;
}

void tap_shm_unlink(const char *name) {
    if (name) shm_unlink(name);
}

#endif

TapShm *tap_shm_create(const char *name) {
    TapShm *t = calloc(1, sizeof(*t));
    if (!t) return NULL;
    if (tap_map_open(name, 1, &t->m) != 0) {
        free(t);
        return NULL;
    }
    MusicosTapShm *s = t->m.map;
    if (s->magic != MUSICOS_TAP_MAGIC || s->version != MUSICOS_TAP_VERSION ||
        s->ring_frames != MUSICOS_TAP_FRAMES) {
        /* A stale object from an older build: reset header and payload. */
        memset(s, 0, t->m.size);
        s->magic = MUSICOS_TAP_MAGIC;
        s->version = MUSICOS_TAP_VERSION;
        s->channels = 2;
        s->ring_frames = MUSICOS_TAP_FRAMES;
    }
    atomic_store_explicit(&s->write_frame, 0, memory_order_release);
    return t;
}

void tap_shm_destroy(TapShm *t) {
    if (!t) return;
    tap_map_close(&t->m);
    free(t);
}

void tap_shm_note_clip(TapShm *t) {
    if (!t || !t->m.map) return;
    MusicosTapShm *s = t->m.map;
    atomic_fetch_add_explicit(&s->clip_seq, 1u, memory_order_release);
}

void tap_shm_publish(TapShm *t, const int16_t *pcm, int frames, int rate,
                     unsigned active_sources) {
    if (!t || !t->m.map) return;
    MusicosTapShm *s = t->m.map;
    s->active_sources = active_sources;
    if (frames <= 0) return;
    if (frames > (int)MUSICOS_TAP_FRAMES) frames = (int)MUSICOS_TAP_FRAMES;
    uint64_t wf = atomic_load_explicit(&s->write_frame, memory_order_relaxed);
    int peak_l = 0, peak_r = 0;
    for (int i = 0; i < frames; i++) {
        size_t slot = (size_t)((wf + (uint64_t)i) % MUSICOS_TAP_FRAMES);
        int16_t l = pcm[i * 2 + 0];
        int16_t r = pcm[i * 2 + 1];
        s->pcm[slot * 2 + 0] = l;
        s->pcm[slot * 2 + 1] = r;
        int al = l < 0 ? -l : l;
        int ar = r < 0 ? -r : r;
        if (al > peak_l) peak_l = al;
        if (ar > peak_r) peak_r = ar;
    }
    s->sample_rate = (uint32_t)rate;
    s->channels = 2;
    s->peak_l = (int16_t)(peak_l > 32767 ? 32767 : peak_l);
    s->peak_r = (int16_t)(peak_r > 32767 ? 32767 : peak_r);
    atomic_store_explicit(&s->write_frame, wf + (uint64_t)frames,
                          memory_order_release);
}

TapReader *tap_reader_open(const char *name) {
    TapReader *r = calloc(1, sizeof(*r));
    if (!r) return NULL;
    if (tap_map_open(name, 0, &r->m) != 0) {
        free(r);
        return NULL;
    }
    const MusicosTapShm *s = r->m.map;
    if (r->m.size < sizeof(MusicosTapShm) || s->magic != MUSICOS_TAP_MAGIC ||
        s->version != MUSICOS_TAP_VERSION) {
        tap_map_close(&r->m);
        free(r);
        return NULL;
    }
    return r;
}

void tap_reader_close(TapReader *r) {
    if (!r) return;
    tap_map_close(&r->m);
    free(r);
}

int tap_reader_read(TapReader *r, int16_t *dst, int frames, int *rate,
                    int *active_sources) {
    if (!r || !dst || frames <= 0) return 0;
    const MusicosTapShm *s = r->m.map;
    if (frames > (int)MUSICOS_TAP_FRAMES) frames = (int)MUSICOS_TAP_FRAMES;
    /* The writer may lap the reader while it copies; retry once with the
     * window it reports afterwards (a 16.7 ms consumer against a 341 ms ring
     * never needs the second attempt in practice). */
    for (int attempt = 0; attempt < 2; attempt++) {
        uint64_t before = atomic_load_explicit(&s->write_frame,
                                               memory_order_acquire);
        if (before == 0) return 0;
        if ((uint64_t)frames > before) frames = (int)before;
        uint64_t start = before - (uint64_t)frames;
        for (int i = 0; i < frames; i++) {
            size_t slot = (size_t)((start + (uint64_t)i) % MUSICOS_TAP_FRAMES);
            dst[i * 2 + 0] = s->pcm[slot * 2 + 0];
            dst[i * 2 + 1] = s->pcm[slot * 2 + 1];
        }
        uint64_t after = atomic_load_explicit(&s->write_frame,
                                              memory_order_acquire);
        if (after - start <= MUSICOS_TAP_FRAMES) {
            if (rate) *rate = (int)s->sample_rate;
            if (active_sources) *active_sources = (int)s->active_sources;
            return frames;
        }
    }
    return 0;
}

int tap_reader_meter(TapReader *r, uint64_t *last_wf, uint32_t *last_clip_seq,
                     int *peak_out, int *clipped_out) {
    if (peak_out) *peak_out = 0;
    if (clipped_out) *clipped_out = 0;
    if (!r || !r->m.map) return -1;
    const MusicosTapShm *s = r->m.map;
    if (last_clip_seq) {
        uint32_t cseq = atomic_load_explicit(&s->clip_seq, memory_order_acquire);
        if (*last_clip_seq == UINT32_MAX) {
            *last_clip_seq = cseq;
        } else if (cseq != *last_clip_seq) {
            *last_clip_seq = cseq;
            if (clipped_out) *clipped_out = 1;
        }
    }
    uint64_t wf = atomic_load_explicit(&s->write_frame, memory_order_acquire);
    if (wf == 0) return 0;
    uint64_t prev = last_wf ? *last_wf : 0;
    if (last_wf && wf == prev) return 0;
    uint64_t span = (prev > 0 && wf > prev) ? (wf - prev) : 1024u;
    if (span > 2048u) span = 2048u;
    if (span > wf) span = wf;
    if (span > MUSICOS_TAP_FRAMES) span = MUSICOS_TAP_FRAMES;
    uint64_t start = wf - span;
    int peak = 0;
    for (uint64_t i = 0; i < span; i++) {
        size_t slot = (size_t)((start + i) % MUSICOS_TAP_FRAMES);
        int al = s->pcm[slot * 2 + 0];
        int ar = s->pcm[slot * 2 + 1];
        if (al < 0) al = -al;
        if (ar < 0) ar = -ar;
        if (al > peak) peak = al;
        if (ar > peak) peak = ar;
    }
    if (last_wf) *last_wf = wf;
    if (peak_out) *peak_out = peak;
    return 1;
}
