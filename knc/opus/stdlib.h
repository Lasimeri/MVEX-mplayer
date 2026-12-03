#ifndef KNC_OPUS_STDLIB_H
#define KNC_OPUS_STDLIB_H
#include <stddef.h>
#include "knc_rt.h"
static inline int abs(int x) { return x < 0 ? -x : x; }
static inline void *malloc(size_t n) { return knc_vram_alloc_perm(n); }
static inline void *calloc(size_t c, size_t n) {
    size_t tot = c * n;
    void *p = knc_vram_alloc_perm(tot);
    if (p) knc_memzero(p, tot);
    return p;
}
static inline void *realloc(void *p, size_t n) { (void)p; return knc_vram_alloc_perm(n); }
static inline void free(void *p) { (void)p; }
#endif
