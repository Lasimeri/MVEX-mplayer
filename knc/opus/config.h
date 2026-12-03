#ifndef OPUS_KNC_CONFIG_H
#define OPUS_KNC_CONFIG_H

#define OPUS_BUILD         1
#define FIXED_POINT        1
#define DISABLE_FLOAT_API  1
#define VAR_ARRAYS         1
#define OPUS_HAVE_RTCD     0
#define PACKAGE_VERSION    "1.5.2-knc-mvex"

/* Freestanding KNC zero-libc shims */
#include <stdint.h>
#include <stddef.h>
#include "knc_rt.h"

extern void *memcpy(void *dst, const void *src, size_t n);
extern void *memmove(void *dst, const void *src, size_t n);
extern void *memset(void *dst, int c, size_t n);

#define HAVE_LRINTF 1
#define HAVE_LRINT  1

#define OVERRIDE_OPUS_ALLOC        1
#define OVERRIDE_OPUS_ALLOC_SCRATCH 1
#define OVERRIDE_OPUS_FREE         1
#define OVERRIDE_OPUS_COPY         1
#define OVERRIDE_OPUS_MOVE         1
#define OVERRIDE_OPUS_CLEAR        1

static inline void *opus_alloc(size_t size) { return knc_vram_alloc_perm(size); }
static inline void *opus_alloc_scratch(size_t size) { return knc_vram_alloc_perm(size); }
static inline void opus_free(void *ptr) { (void)ptr; }

#define OPUS_COPY(dst, src, n)  (knc_memcpy_small((dst), (src), (size_t)(n) * sizeof(*(dst))))
#define OPUS_MOVE(dst, src, n)  (memmove((dst), (src), (size_t)(n) * sizeof(*(dst))))
#define OPUS_CLEAR(dst, n)      (knc_memzero((dst), (size_t)(n) * sizeof(*(dst))))

#endif /* OPUS_KNC_CONFIG_H */
