/* duck_bus.c -- see duck_bus.h. */
#include "duck_bus.h"
#include <stdatomic.h>
#include <string.h>
#include <time.h>
#if DUCK_BUS_SHARED
#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

typedef struct {
    _Atomic uint32_t owner;                 /* 0 = free, else the sender's instance id */
    _Atomic int32_t bus;
    _Atomic uint32_t seq;                   /* blocks published; the newest is ring index (seq - 1) % DUCK_BUS_RING */
    _Atomic uint32_t last_us;               /* when the newest was published */
    _Atomic uint32_t stamp[DUCK_BUS_RING];  /* each block's cycle stamp */
    _Atomic int32_t frames[DUCK_BUS_RING];
    float l[DUCK_BUS_RING][CTRL_BLOCK], r[DUCK_BUS_RING][CTRL_BLOCK];
} slot_t;

/* (1.1.7) the whole link in one block, so other CTRL plugins (CTRL EQ's DUCK sidechain) can share it: each plugin is its own library
 * with its own statics, so a static link is seen by CTRL Duck alone. DUCK_BUS_SHARED (the MPC builds): the block is a file mapped by
 * every library that uses the link (DUCK_BUS_PATHS), one per MPC process (its pid inside: a new MPC run clears what an old one left);
 * otherwise (desktop, host tests) process-wide statics as before. Its layout is DUCK_BUS_ABI: change that whenever slot_t or this
 * struct changes, so two builds that disagree never read each other's block. */
#define DUCK_BUS_MAGIC 0x4B435544u          /* "DUCK" */
typedef struct {
    _Atomic uint32_t magic, abi, size, pid;
    _Atomic uint32_t next_id;
    _Atomic int live;
    _Atomic uint32_t cycle_us;
    slot_t slot[DUCK_BUS_SLOTS];
} link_t;

static link_t g_static = { .next_id = 1 };
static link_t *_Atomic g_link = NULL;       /* the shared block once mapped (DUCK_BUS_SHARED), else NULL = g_static */

static link_t *L(void)
{
    link_t *k = atomic_load_explicit(&g_link, memory_order_acquire);
    return k ? k : &g_static;
}

#if DUCK_BUS_SHARED
#ifdef DUCK_BUS_TEST_PATH                   /* host tests: their own file, never a real link's */
static const char *const DUCK_BUS_PATHS[] = { DUCK_BUS_TEST_PATH };
#else
static const char *const DUCK_BUS_PATHS[] = { "/dev/shm/ctrl-duck-link-" DUCK_BUS_ABI_TEXT, "/tmp/ctrl-duck-link-" DUCK_BUS_ABI_TEXT };
#endif

static link_t *map_link(const char *path)
{
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
    if (fd < 0) return NULL;
    link_t *k = NULL;
    if (flock(fd, LOCK_EX) == 0) {                        /* one library at a time sets the block up (flock: per open, so also
                                                           * between two libraries of the same process) */
        struct stat st;
        if (fstat(fd, &st) == 0 && (st.st_size >= (off_t)sizeof(link_t) || ftruncate(fd, (off_t)sizeof(link_t)) == 0)) {
            void *m = mmap(NULL, sizeof(link_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (m != MAP_FAILED) {
                k = m;
                const uint32_t pid = (uint32_t)getpid();
                if (atomic_load(&k->magic) != DUCK_BUS_MAGIC || atomic_load(&k->abi) != DUCK_BUS_ABI
                    || atomic_load(&k->size) != (uint32_t)sizeof(link_t) || atomic_load(&k->pid) != pid) {
                    memset(m, 0, sizeof(link_t));         /* new, another layout, or left by an earlier MPC run */
                    atomic_store(&k->next_id, 1);
                    atomic_store(&k->abi, DUCK_BUS_ABI);
                    atomic_store(&k->size, (uint32_t)sizeof(link_t));
                    atomic_store(&k->pid, pid);
                    atomic_store(&k->magic, DUCK_BUS_MAGIC);
                }
            }
        }
        flock(fd, LOCK_UN);
    }
    close(fd);                                            /* the mapping stays */
    return k;
}
#endif

int duck_bus_attach(void)
{
#if DUCK_BUS_SHARED
    if (atomic_load(&g_link)) return 1;
    for (size_t i = 0; i < sizeof DUCK_BUS_PATHS / sizeof DUCK_BUS_PATHS[0]; i++) {
        link_t *k = map_link(DUCK_BUS_PATHS[i]);
        if (!k) continue;
        link_t *none = NULL;
        if (!atomic_compare_exchange_strong(&g_link, &none, k)) munmap(k, sizeof(link_t));   /* another instance got there first */
        return 1;
    }
    return 0;                                             /* no file: this library's own link (CTRL Duck alone still works) */
#else
    return 0;
#endif
}

int duck_bus_shared(void) { return atomic_load(&g_link) != NULL; }

static uint32_t clock_mono_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u);
}

static uint32_t (*g_clock)(void) = clock_mono_us;
uint32_t duck_bus_now_us(void) { return g_clock(); }
void duck_bus_set_clock(uint32_t (*fn)(void)) { g_clock = fn ? fn : clock_mono_us; }

uint32_t duck_bus_instance_add(void)
{
    duck_bus_attach();                                    /* (1.1.7) the shared link, when there is one */
    link_t *k = L();
    atomic_fetch_add(&k->live, 1);
    uint32_t id = atomic_fetch_add(&k->next_id, 1);
    return id ? id : atomic_fetch_add(&k->next_id, 1);   /* never 0 (0 marks a free slot), even after a wrap */
}
void duck_bus_instance_remove(void) { atomic_fetch_sub(&L()->live, 1); }
int duck_bus_instances(void) { return atomic_load(&L()->live); }

uint32_t duck_bus_cycle(uint32_t now, uint32_t period_us)
{
    for (int tries = 0; tries < 4; tries++) {
        uint32_t start = atomic_load(&L()->cycle_us);
        if ((uint32_t)(now - start) < period_us / 2) return start;              /* this cycle already has a stamp */
        if (atomic_compare_exchange_strong(&L()->cycle_us, &start, now)) return now; /* the first one here: stamp it */
        /* another instance stamped it meanwhile: read it again */
    }
    return atomic_load(&L()->cycle_us);
}

int duck_bus_claim(uint32_t id)
{
    for (int i = 0; i < DUCK_BUS_SLOTS; i++) {
        uint32_t free_ = 0;
        slot_t *s = &L()->slot[i];
        if (atomic_compare_exchange_strong(&s->owner, &free_, id)) {
            atomic_store(&s->seq, 0);
            atomic_store(&s->last_us, 0);
            return i;
        }
    }
    return -1;
}

void duck_bus_release(int slot)
{
    if (slot >= 0 && slot < DUCK_BUS_SLOTS) atomic_store(&L()->slot[slot].owner, 0);
}

void duck_bus_publish(int slot, int bus, const float *l, const float *r, int n, uint32_t stamp, uint32_t now)
{
    if (slot < 0 || slot >= DUCK_BUS_SLOTS) return;
    slot_t *s = &L()->slot[slot];
    if (n > CTRL_BLOCK) n = CTRL_BLOCK;
    uint32_t seq = atomic_load_explicit(&s->seq, memory_order_relaxed);
    int k = (int)(seq % DUCK_BUS_RING);
    memcpy(s->l[k], l, (size_t)n * sizeof(float));
    memcpy(s->r[k], r, (size_t)n * sizeof(float));
    atomic_store_explicit(&s->frames[k], n, memory_order_relaxed);
    atomic_store_explicit(&s->stamp[k], stamp, memory_order_relaxed);
    atomic_store_explicit(&s->bus, bus, memory_order_relaxed);
    atomic_store_explicit(&s->last_us, now, memory_order_relaxed);
    atomic_store_explicit(&s->seq, seq + 1, memory_order_release);           /* published */
}

duck_bus_stat_t duck_bus_read(int bus, uint32_t *last_seq, float *l, float *r, int n, uint32_t cycle, uint32_t now,
                              uint32_t period_us, uint32_t wait_us)
{
    duck_bus_stat_t st = {0, 0, 0, 0, 0};
    if (n > CTRL_BLOCK) n = CTRL_BLOCK;
    memset(l, 0, (size_t)n * sizeof(float));
    memset(r, 0, (size_t)n * sizeof(float));
    uint32_t waited = 0;
    link_t *lk = L();
    for (int i = 0; i < DUCK_BUS_SLOTS; i++) {
        slot_t *s = &lk->slot[i];
        if (!atomic_load_explicit(&s->owner, memory_order_acquire)) { last_seq[i] = 0; continue; }
        uint32_t seq = atomic_load_explicit(&s->seq, memory_order_acquire);
        if (!seq || atomic_load_explicit(&s->bus, memory_order_relaxed) != bus) continue;
        if ((uint32_t)(now - atomic_load_explicit(&s->last_us, memory_order_relaxed)) > DUCK_BUS_ACTIVE_US) continue;
        st.senders++;
        uint32_t stamp = atomic_load_explicit(&s->stamp[(seq - 1) % DUCK_BUS_RING], memory_order_relaxed);
        int saved = 0;
        if (stamp != cycle && waited < wait_us) {           /* the link test's WAIT: the sender may be running right now */
            const uint32_t t0 = duck_bus_now_us(), budget = wait_us - waited;   /* one budget per block, all senders */
            long spins = 0;
            for (;;) {
                uint32_t s2 = atomic_load_explicit(&s->seq, memory_order_acquire);
                if (s2 != seq) {
                    seq = s2;
                    stamp = atomic_load_explicit(&s->stamp[(seq - 1) % DUCK_BUS_RING], memory_order_relaxed);
                    if (stamp == cycle) { saved = 1; break; }
                }
                if ((uint32_t)(duck_bus_now_us() - t0) >= budget || ++spins > 2000000) break;   /* spins: if the clock stalls */
            }
            waited += (uint32_t)(duck_bus_now_us() - t0);
        }
        if (seq == last_seq[i]) st.none++;
        else if (stamp == cycle) { st.same++; st.saved += saved; }
        else st.late++;
        (void)period_us;
        last_seq[i] = seq;
        /* add the newest block; drop it if the sender overwrote that ring entry while it was being copied */
        int k = (int)((seq - 1) % DUCK_BUS_RING), m = atomic_load_explicit(&s->frames[k], memory_order_relaxed);
        if (m > n) m = n;
        float tl[CTRL_BLOCK], tr[CTRL_BLOCK];
        memcpy(tl, s->l[k], (size_t)m * sizeof(float));
        memcpy(tr, s->r[k], (size_t)m * sizeof(float));
        if ((uint32_t)(atomic_load_explicit(&s->seq, memory_order_acquire) - seq) >= DUCK_BUS_RING - 1) continue;
        for (int j = 0; j < m; j++) { l[j] += tl[j]; r[j] += tr[j]; }
    }
    return st;
}
