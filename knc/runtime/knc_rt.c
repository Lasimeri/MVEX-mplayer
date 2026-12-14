/*
 * knc_rt.c -- Zero-x87 KNC Runtime: Clocks, Logging, 12 GiB GDDR5 Arena,
 *             and Multi-Core Worker Pool (60 cores / 120 threads).
 */
#include "knc_rt.h"

/* MVEX bulk memory routines in knc/asm/mvex_mem.S */
extern void mvex_memset_zero(void *dst, size_t bytes);
extern void mvex_memcpy_aligned(void *dst, const void *src, size_t bytes);

uint64_t knc_now_ns(void) {
    struct knc_timespec ts;
    knc_sys_clock_gettime(KNC_CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

uint64_t knc_now_us(void) {
    return knc_now_ns() / 1000ULL;
}

void knc_sleep_us(uint64_t us) {
    struct knc_timespec ts;
    ts.tv_sec  = (int64_t)(us / 1000000ULL);
    ts.tv_nsec = (int64_t)((us % 1000000ULL) * 1000ULL);
    knc_sys_nanosleep(&ts, (struct knc_timespec *)0);
}

size_t knc_strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

void knc_strncpy_z(char *dst, const char *src, size_t cap) {
    if (!cap) return;
    size_t i = 0;
    while (i + 1 < cap && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void knc_memzero(void *dst, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    if ((((uintptr_t)p & 63U) == 0) && (n >= 64U)) {
        size_t vec_n = n & ~(size_t)63U;
        mvex_memset_zero(p, vec_n);
        p += vec_n;
        n -= vec_n;
    }
    for (size_t i = 0; i < n; i++) p[i] = 0;
}

void knc_memcpy_small(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if ((((uintptr_t)d & 63U) == 0) && (((uintptr_t)s & 63U) == 0) && (n >= 64U)) {
        size_t vec_n = n & ~(size_t)63U;
        mvex_memcpy_aligned(d, s, vec_n);
        d += vec_n;
        s += vec_n;
        n -= vec_n;
    }
    for (size_t i = 0; i < n; i++) d[i] = s[i];
}

int knc_memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    for (size_t i = 0; i < n; i++) {
        if (pa[i] != pb[i]) return (int)pa[i] - (int)pb[i];
    }
    return 0;
}

/* Provide freestanding memcpy/memset/memmove symbols if compiler emits calls */
void *memcpy(void *dst, const void *src, size_t n) {
    knc_memcpy_small(dst, src, n);
    return dst;
}
void *memset(void *dst, int c, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    if (c == 0) {
        knc_memzero(dst, n);
        return dst;
    }
    for (size_t i = 0; i < n; i++) p[i] = (uint8_t)c;
    return dst;
}
void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d < s || d >= s + n) {
        knc_memcpy_small(d, s, n);
    } else {
        for (size_t i = n; i > 0; i--) d[i - 1] = s[i - 1];
    }
    return dst;
}

void knc_log_str(const char *s) {
    knc_sys_write(2, s, knc_strlen(s));
}
void knc_log_nl(void) {
    knc_sys_write(2, "\n", 1);
}
void knc_log_u64(uint64_t v) {
    char buf[32];
    int pos = 31;
    buf[pos] = '\0';
    if (v == 0) {
        buf[--pos] = '0';
    } else {
        while (v > 0 && pos > 0) {
            buf[--pos] = (char)('0' + (v % 10ULL));
            v /= 10ULL;
        }
    }
    knc_sys_write(2, buf + pos, (size_t)(31 - pos));
}
void knc_log_i64(int64_t v) {
    if (v < 0) {
        knc_sys_write(2, "-", 1);
        knc_log_u64((uint64_t)(-(v + 1)) + 1ULL);
    } else {
        knc_log_u64((uint64_t)v);
    }
}
void knc_log_hex(uint64_t v) {
    static const char hex[] = "0123456789abcdef";
    char buf[18];
    buf[0] = '0'; buf[1] = 'x';
    for (int i = 0; i < 16; i++) {
        buf[2 + i] = hex[(v >> (60 - i * 4)) & 0xFULL];
    }
    knc_sys_write(2, buf, 18);
}

/* ============================================================================
 * 12 GiB GDDR5 VRAM Arena Allocator
 * ============================================================================ */
static uint8_t *g_vram_base = (uint8_t *)0;
static uint64_t g_vram_cap  = 0;
static uint64_t g_vram_perm_end = 0;
static uint64_t g_vram_cur  = 0;
static uint64_t g_vram_high_water = 0;

int knc_vram_init(uint64_t budget_bytes) {
    void *p = knc_sys_mmap((void *)0, (size_t)budget_bytes,
                           KNC_PROT_READ | KNC_PROT_WRITE,
                           KNC_MAP_PRIVATE | KNC_MAP_ANON | KNC_MAP_NORESERVE,
                           -1, 0);
    if ((int64_t)(uintptr_t)p < 0 && (int64_t)(uintptr_t)p > -4096) {
        return -1;
    }
    g_vram_base = (uint8_t *)p;
    g_vram_cap  = budget_bytes;
    g_vram_perm_end = 0;
    g_vram_cur  = 0;
    g_vram_high_water = 0;
    return 0;
}

static uint64_t align64(uint64_t v) {
    return (v + 63ULL) & ~63ULL;
}

void *knc_vram_alloc_perm(size_t bytes) {
    uint64_t sz = align64((uint64_t)bytes);
    /* Never allow perm allocation once transient media buffers are active! */
    if (!g_vram_base || g_vram_cur > g_vram_perm_end || g_vram_perm_end + sz > g_vram_cap) {
        return (void *)0;
    }
    void *ptr = g_vram_base + g_vram_perm_end;
    g_vram_perm_end += sz;
    g_vram_cur = g_vram_perm_end;
    return ptr;
}

void *knc_vram_alloc_media(size_t bytes) {
    uint64_t sz = align64((uint64_t)bytes);
    if (!g_vram_base || g_vram_cur + sz > g_vram_cap) return (void *)0;
    void *ptr = g_vram_base + g_vram_cur;
    g_vram_cur += sz;
    if (g_vram_cur > g_vram_high_water) g_vram_high_water = g_vram_cur;
    return ptr;
}

void knc_vram_reset_media(void) {
    if (g_vram_base && g_vram_high_water > g_vram_perm_end) {
        uint64_t pg_start = (g_vram_perm_end + 4095ULL) & ~4095ULL;
        uint64_t pg_end   = (g_vram_high_water + 4095ULL) & ~4095ULL;
        if (pg_end > (g_vram_cap & ~4095ULL)) pg_end = g_vram_cap & ~4095ULL;
        if (pg_end > pg_start) {
            knc_sys_madvise(g_vram_base + pg_start, (size_t)(pg_end - pg_start), KNC_MADV_DONTNEED);
        }
    }
    g_vram_cur = g_vram_perm_end;
    g_vram_high_water = g_vram_perm_end;
}

uint64_t knc_vram_used_bytes(void) {
    return g_vram_cur;
}

uint64_t knc_free_gddr5_bytes(void) {
    struct knc_sysinfo si;
    knc_memzero(&si, sizeof(si));
    if (knc_sys_sysinfo(&si) != 0) return 0ULL;
    uint64_t unit = si.mem_unit ? (uint64_t)si.mem_unit : 1ULL;
    return (si.freeram + si.bufferram) * unit;
}

/* ============================================================================
 * Multi-Core KNC Worker Pool (raw clone() + futex + atomic work-stealing)
 * ============================================================================ */
struct knc_pool_state {
    uint32_t num_workers;
    volatile uint32_t shutdown;
    volatile uint32_t epoch;
    volatile uint32_t next_item;
    volatile uint32_t done_workers;
    uint32_t total_items;
    uint32_t grain;
    knc_work_fn fn;
    void *ctx;
} __attribute__((aligned(64)));

static struct knc_pool_state g_pool;
static uint32_t g_worker_ids[KNC_MAX_WORKERS];

static void worker_entry(void *arg) {
    uint32_t tid = *(uint32_t *)arg;

    /* Pin worker threads 2 per physical core starting at core 1 (CPUs 4..243),
     * matching KNC 2-cycle decode dual-thread core saturation without crowding core 0. */
    uint64_t cpuset[4] = {0, 0, 0, 0};
    uint32_t phys_core = 1U + (tid / 2U);
    if (phys_core >= 61U) phys_core = 1U + (phys_core % 60U);
    uint32_t cpu_id = phys_core * 4U + (tid & 1U);
    if (cpu_id < 244U) {
        cpuset[cpu_id >> 6] = 1ULL << (cpu_id & 63U);
        knc_sys_sched_setaffinity(0, sizeof(cpuset), cpuset);
    }

    uint32_t seen_epoch = 0;
    for (;;) {
        uint32_t ep = __atomic_load_n(&g_pool.epoch, __ATOMIC_ACQUIRE);
        while (ep == seen_epoch) {
            if (__atomic_load_n(&g_pool.shutdown, __ATOMIC_ACQUIRE)) {
                knc_sys_exit_thread(0);
            }
            knc_sys_futex(&g_pool.epoch, KNC_FUTEX_WAIT | KNC_FUTEX_PRIVATE_FLAG,
                          seen_epoch, (const struct knc_timespec *)0);
            ep = __atomic_load_n(&g_pool.epoch, __ATOMIC_ACQUIRE);
        }
        seen_epoch = ep;
        if (__atomic_load_n(&g_pool.shutdown, __ATOMIC_ACQUIRE)) {
            knc_sys_exit_thread(0);
        }

        uint32_t total = g_pool.total_items;
        uint32_t grain = g_pool.grain;
        knc_work_fn fn = g_pool.fn;
        void *ctx      = g_pool.ctx;

        for (;;) {
            uint32_t start = __atomic_fetch_add(&g_pool.next_item, grain, __ATOMIC_RELAXED);
            if (start >= total) break;
            uint32_t end = start + grain;
            if (end > total) end = total;
            fn(tid, start, end, ctx);
        }

        uint32_t finished = __atomic_add_fetch(&g_pool.done_workers, 1U, __ATOMIC_RELEASE);
        if (finished == g_pool.num_workers) {
            knc_sys_futex(&g_pool.done_workers, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                          1U, (const struct knc_timespec *)0);
        }
    }
}

int knc_pool_init(uint32_t num_workers) {
    if (num_workers > KNC_MAX_WORKERS) num_workers = KNC_MAX_WORKERS;
    knc_memzero(&g_pool, sizeof(g_pool));
    g_pool.num_workers = num_workers;

    /* Allocate 256 KiB stack per worker in GDDR5 VRAM */
    const size_t stack_sz = 256U * 1024U;
    for (uint32_t i = 0; i < num_workers; i++) {
        uint8_t *stk = (uint8_t *)knc_vram_alloc_perm(stack_sz);
        if (!stk) return -1;
        g_worker_ids[i] = i;
        int64_t tid = knc_sys_clone_thread(worker_entry, stk + stack_sz, &g_worker_ids[i]);
        if (tid < 0) {
            g_pool.num_workers = i;
            return -1;
        }
    }
    return 0;
}

void knc_pool_parallel_for(uint32_t total_items, uint32_t grain, knc_work_fn fn, void *ctx) {
    if (total_items == 0) return;
    if (grain == 0) grain = 1;
    if (g_pool.num_workers == 0 || total_items <= grain) {
        fn(0, 0, total_items, ctx);
        return;
    }

    g_pool.total_items = total_items;
    g_pool.grain       = grain;
    g_pool.fn          = fn;
    g_pool.ctx         = ctx;
    __atomic_store_n(&g_pool.next_item, 0U, __ATOMIC_RELAXED);
    __atomic_store_n(&g_pool.done_workers, 0U, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_pool.epoch, 1U, __ATOMIC_RELEASE);
    knc_sys_futex(&g_pool.epoch, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                  g_pool.num_workers, (const struct knc_timespec *)0);

    /* Main thread participates in work-stealing too */
    for (;;) {
        uint32_t start = __atomic_fetch_add(&g_pool.next_item, grain, __ATOMIC_RELAXED);
        if (start >= total_items) break;
        uint32_t end = start + grain;
        if (end > total_items) end = total_items;
        fn(g_pool.num_workers, start, end, ctx);
    }

    /* Wait for all worker threads */
    for (;;) {
        uint32_t done = __atomic_load_n(&g_pool.done_workers, __ATOMIC_ACQUIRE);
        if (done >= g_pool.num_workers) break;
        /* Brief spin before futex wait for ultra-low frame latency */
        int spins = 0;
        while (spins < 500 &&
               __atomic_load_n(&g_pool.done_workers, __ATOMIC_ACQUIRE) < g_pool.num_workers) {
            __asm__ volatile("nop" ::: "memory");
            spins++;
        }
        done = __atomic_load_n(&g_pool.done_workers, __ATOMIC_ACQUIRE);
        if (done >= g_pool.num_workers) break;
        knc_sys_futex(&g_pool.done_workers, KNC_FUTEX_WAIT | KNC_FUTEX_PRIVATE_FLAG,
                      done, (const struct knc_timespec *)0);
    }
}

void knc_pool_shutdown(void) {
    if (g_pool.num_workers == 0) return;
    __atomic_store_n(&g_pool.shutdown, 1U, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_pool.epoch, 1U, __ATOMIC_RELEASE);
    knc_sys_futex(&g_pool.epoch, KNC_FUTEX_WAKE | KNC_FUTEX_PRIVATE_FLAG,
                  g_pool.num_workers, (const struct knc_timespec *)0);
    knc_sleep_us(20000);
}

uint32_t knc_pool_num_workers(void) {
    return g_pool.num_workers;
}
