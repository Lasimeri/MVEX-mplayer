#include "vp9_loopfilter.h"
#include <stdlib.h>
#ifdef __KNC__
#include <immintrin.h>
#endif

void hvr_vp9_loop_reset(struct hvr_vp9_loop_state *s) {
    s->ref_delta[0] = 1; s->ref_delta[1] = 0; s->ref_delta[2] = -1; s->ref_delta[3] = -1;
    s->mode_delta[0] = s->mode_delta[1] = 0;
}

void hvr_vp9_loop_update(struct hvr_vp9_loop_state *s, const struct hvr_vp9_key_header *h) {
    for (unsigned i = 0; i < 6; i++) {
        if (h->loop_delta_mask & (1u << i)) {
            if (i < 4) s->ref_delta[i] = h->loop_deltas[i];
            else s->mode_delta[i - 4] = h->loop_deltas[i];
        }
    }
}

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int absi(int a) { return a < 0 ? -a : a; }
static inline int divfloor(int a, int b) { int q = a / b, r = a % b; return q - (r < 0); }

static inline int readp(const uint8_t *p, size_t stride, int x, int y, int dx, int dy, int i, int w, int h) {
    int xx = clampi(x + i * dx, 0, w - 1);
    int yy = clampi(y + i * dy, 0, h - 1);
    return p[(size_t)yy * stride + xx];
}

static inline void writep(uint8_t *p, size_t stride, int x, int y, int dx, int dy, int i, int w, int h, int value) {
    int xx = x + i * dx, yy = y + i * dy;
    if (xx >= 0 && xx < w && yy >= 0 && yy < h) p[(size_t)yy * stride + xx] = (uint8_t)value;
}

static void sample(uint8_t *p, size_t stride, int x, int y, int dx, int dy, int w, int h,
                   unsigned size, int limit, int blimit, int thresh,
                   int32_t values[10][16], unsigned lane) {
    int a[8], b[8];
    for (int i = 0; i < 4; i++) { a[i] = values[i][lane]; b[i] = values[4 + i][lane]; }
    if (size == 2) {
        for (int i = 4; i < 8; i++) {
            a[i] = readp(p, stride, x, y, dx, dy, -1 - i, w, h);
            b[i] = readp(p, stride, x, y, dx, dy, i, w, h);
        }
    }
    int same = 1;
    unsigned check = (size == 2) ? 8U : 4U;
    for (unsigned i = 0; i < check; i++) {
        if (a[i] != a[0] || b[i] != a[0]) { same = 0; break; }
    }
    if (same) return;
    int hev = absi(a[1] - a[0]) > thresh || absi(b[1] - b[0]) > thresh;
    for (int i = 1; i < 4; i++) {
        if (absi(a[i] - a[i - 1]) > limit || absi(b[i] - b[i - 1]) > limit) return;
    }
    if (2 * absi(a[0] - b[0]) + absi(a[1] - b[1]) / 2 > blimit) return;
    int flat = 1, flat2 = 1;
    for (int i = 1; i < 4; i++) {
        if (absi(a[i] - a[0]) > 1 || absi(b[i] - b[0]) > 1) flat = 0;
    }
    if (size == 2) {
        for (int i = 4; i < 8; i++) {
            if (absi(a[i] - a[0]) > 1 || absi(b[i] - b[0]) > 1) flat2 = 0;
        }
    }
    if (size == 0 || !flat) {
        int filter = hev ? clampi(a[1] - b[1], -128, 127) : 0;
        filter = clampi(filter + 3 * (b[0] - a[0]), -128, 127);
        int f1 = divfloor(clampi(filter + 4, -128, 127), 8);
        int f2 = divfloor(clampi(filter + 3, -128, 127), 8);
        writep(p, stride, x, y, dx, dy, 0, w, h, clampi(b[0] - 128 - f1, -128, 127) + 128);
        writep(p, stride, x, y, dx, dy, -1, w, h, clampi(a[0] - 128 + f2, -128, 127) + 128);
        if (!hev) {
            int f = divfloor(f1 + 1, 2);
            writep(p, stride, x, y, dx, dy, 1, w, h, clampi(b[1] - 128 - f, -128, 127) + 128);
            writep(p, stride, x, y, dx, dy, -2, w, h, clampi(a[1] - 128 + f, -128, 127) + 128);
        }
    } else {
        int log = (size == 1 || !flat2) ? 3 : 4;
        int n = (1 << (log - 1)) - 1;
        int result[14], samples[16];
        for (int i = -n - 1; i <= n; i++) samples[i + n + 1] = i < 0 ? a[-i - 1] : b[i];
        int sum = 0;
        for (int j = -n; j <= n; j++) sum += samples[clampi(-n + j, -n - 1, n) + n + 1];
        for (int i = -n; i < n; i++) {
            result[i + n] = (sum + samples[i + n + 1] + (1 << (log - 1))) >> log;
            sum -= samples[clampi(i - n, -n - 1, n) + n + 1];
            sum += samples[clampi(i + n + 1, -n - 1, n) + n + 1];
        }
        for (int i = -n; i < n; i++) writep(p, stride, x, y, dx, dy, i, w, h, result[i + n]);
    }
}

struct filter_batch {
    int32_t values[10][16] __attribute__((aligned(64)));
    int x[16], y[16], size[16], limit[16], blimit[16], thresh[16];
    unsigned count;
};

static void flush_batch(struct filter_batch *batch, uint8_t *p, size_t stride,
                        int dx, int dy, int w, int h) {
    if (!batch->count) return;
    int32_t bad[16] __attribute__((aligned(64)));
    int32_t difference[16] __attribute__((aligned(64)));
#ifdef __KNC__
    for (unsigned row = 0; row < 10; row++) {
        for (unsigned i = batch->count; i < 16; i++) batch->values[row][i] = 0;
    }
    __m512i a[4], b[4];
    for (unsigned j = 0; j < 4; j++) {
        a[j] = _mm512_load_epi32(batch->values[j]);
        b[j] = _mm512_load_epi32(batch->values[4 + j]);
    }
    __m512i zero = _mm512_set1_epi32(0);
    __m512i delta = zero;
    for (unsigned j = 1; j < 4; j++) {
        __m512i d = _mm512_sub_epi32(a[j], a[j - 1]);
        d = _mm512_max_epi32(d, _mm512_sub_epi32(zero, d));
        delta = _mm512_max_epi32(delta, d);
        d = _mm512_sub_epi32(b[j], b[j - 1]);
        d = _mm512_max_epi32(d, _mm512_sub_epi32(zero, d));
        delta = _mm512_max_epi32(delta, d);
    }
    __m512i d0 = _mm512_sub_epi32(a[0], b[0]);
    __m512i d1 = _mm512_sub_epi32(a[1], b[1]);
    d0 = _mm512_max_epi32(d0, _mm512_sub_epi32(zero, d0));
    d1 = _mm512_max_epi32(d1, _mm512_sub_epi32(zero, d1));
    __m512i cross = _mm512_add_epi32(_mm512_slli_epi32(d0, 1), _mm512_srai_epi32(d1, 1));
    __m512i over = _mm512_max_epi32(
        _mm512_sub_epi32(delta, _mm512_load_epi32(batch->values[8])),
        _mm512_sub_epi32(cross, _mm512_load_epi32(batch->values[9])));
    _mm512_store_epi32(bad, over);

    __m512i different = zero;
    for (unsigned j = 0; j < 4; j++) {
        __m512i d = _mm512_sub_epi32(a[j], a[0]);
        d = _mm512_max_epi32(d, _mm512_sub_epi32(zero, d));
        different = _mm512_max_epi32(different, d);
        d = _mm512_sub_epi32(b[j], a[0]);
        d = _mm512_max_epi32(d, _mm512_sub_epi32(zero, d));
        different = _mm512_max_epi32(different, d);
    }
    _mm512_store_epi32(difference, different);

    __m512i flatdiff = zero;
    for (unsigned j = 1; j < 4; j++) {
        __m512i d = _mm512_sub_epi32(a[j], a[0]);
        d = _mm512_max_epi32(d, _mm512_sub_epi32(zero, d));
        flatdiff = _mm512_max_epi32(flatdiff, d);
        d = _mm512_sub_epi32(b[j], b[0]);
        d = _mm512_max_epi32(d, _mm512_sub_epi32(zero, d));
        flatdiff = _mm512_max_epi32(flatdiff, d);
    }
    int32_t flatness[16] __attribute__((aligned(64)));
    _mm512_store_epi32(flatness, flatdiff);

    unsigned normal = 0, hev = 0;
    for (unsigned i = 0; i < batch->count; i++) {
        if (bad[i] <= 0 && (difference[i] || batch->size[i] == 2)) {
            if (batch->size[i] == 0 || flatness[i] > 1) normal |= 1u << i;
            if (absi(batch->values[1][i] - batch->values[0][i]) > batch->thresh[i] ||
                absi(batch->values[5][i] - batch->values[4][i]) > batch->thresh[i]) {
                hev |= 1u << i;
            }
        }
    }
    if (normal) {
        __m512i low = _mm512_set1_epi32(-128), high = _mm512_set1_epi32(127), mx = _mm512_set1_epi32(255);
        __m512i f = _mm512_mask_sub_epi32(zero, (__mmask16)hev, a[1], b[1]);
        f = _mm512_min_epi32(_mm512_max_epi32(f, low), high);
        __m512i d = _mm512_sub_epi32(b[0], a[0]);
        f = _mm512_add_epi32(f, _mm512_add_epi32(d, _mm512_slli_epi32(d, 1)));
        f = _mm512_min_epi32(_mm512_max_epi32(f, low), high);
        __m512i f1 = _mm512_srai_epi32(_mm512_min_epi32(_mm512_max_epi32(_mm512_add_epi32(f, _mm512_set1_epi32(4)), low), high), 3);
        __m512i f2 = _mm512_srai_epi32(_mm512_min_epi32(_mm512_max_epi32(_mm512_add_epi32(f, _mm512_set1_epi32(3)), low), high), 3);
        __m512i edge = _mm512_srai_epi32(_mm512_add_epi32(f1, _mm512_set1_epi32(1)), 1);
        int32_t ao[16] __attribute__((aligned(64))), bo[16] __attribute__((aligned(64)));
        int32_t a1[16] __attribute__((aligned(64))), b1[16] __attribute__((aligned(64)));
        _mm512_store_epi32(ao, _mm512_min_epi32(_mm512_max_epi32(_mm512_add_epi32(a[0], f2), zero), mx));
        _mm512_store_epi32(bo, _mm512_min_epi32(_mm512_max_epi32(_mm512_sub_epi32(b[0], f1), zero), mx));
        _mm512_store_epi32(a1, _mm512_min_epi32(_mm512_max_epi32(_mm512_add_epi32(a[1], edge), zero), mx));
        _mm512_store_epi32(b1, _mm512_min_epi32(_mm512_max_epi32(_mm512_sub_epi32(b[1], edge), zero), mx));
        for (unsigned i = 0; i < batch->count; i++) {
            if (normal & (1u << i)) {
                writep(p, stride, batch->x[i], batch->y[i], dx, dy, 0, w, h, bo[i]);
                writep(p, stride, batch->x[i], batch->y[i], dx, dy, -1, w, h, ao[i]);
                if (!(hev & (1u << i))) {
                    writep(p, stride, batch->x[i], batch->y[i], dx, dy, 1, w, h, b1[i]);
                    writep(p, stride, batch->x[i], batch->y[i], dx, dy, -2, w, h, a1[i]);
                }
            }
        }
    }
    for (unsigned i = 0; i < batch->count; i++) {
        if (!(normal & (1u << i)) && bad[i] <= 0 && (difference[i] || batch->size[i] == 2)) {
            sample(p, stride, batch->x[i], batch->y[i], dx, dy, w, h,
                   batch->size[i], batch->limit[i], batch->blimit[i], batch->thresh[i],
                   batch->values, i);
        }
    }
#else
    for (unsigned i = 0; i < batch->count; i++) {
        int delta = 0;
        for (unsigned j = 1; j < 4; j++) {
            int da = absi(batch->values[j][i] - batch->values[j - 1][i]);
            int db = absi(batch->values[4 + j][i] - batch->values[3 + j][i]);
            if (da > delta) delta = da;
            if (db > delta) delta = db;
        }
        int cross = 2 * absi(batch->values[0][i] - batch->values[4][i]) + absi(batch->values[1][i] - batch->values[5][i]) / 2;
        int da = delta - batch->values[8][i], db = cross - batch->values[9][i];
        bad[i] = da > db ? da : db;
        difference[i] = 0;
        for (unsigned j = 0; j < 4; j++) {
            if (batch->values[j][i] != batch->values[0][i] || batch->values[4 + j][i] != batch->values[0][i]) difference[i] = 1;
        }
    }
    for (unsigned i = 0; i < batch->count; i++) {
        if (bad[i] <= 0 && (difference[i] || batch->size[i] == 2)) {
            sample(p, stride, batch->x[i], batch->y[i], dx, dy, w, h,
                   batch->size[i], batch->limit[i], batch->blimit[i], batch->thresh[i],
                   batch->values, i);
        }
    }
#endif
    batch->count = 0;
}

/* Fast cell-granularity single-pass superblock filter (pass=0 vertical, pass=1 horizontal) */
static int filter_sb_pass(uint8_t *p[3], const size_t stride[3],
                          const struct hvr_vp9_key_header *h,
                          const struct hvr_vp9_loop_state *state,
                          const struct hvr_vp9_motion_grid *g,
                          unsigned plane, unsigned row, unsigned col, unsigned pass) {
    unsigned sub = (plane != 0U);
    unsigned len = 64U >> sub;
    unsigned max_edge = 16U >> sub;
    unsigned gw8 = g->width * 8U, gh8 = g->height * 8U;
    int fw = (int)(gw8 >> sub), fh = (int)(gh8 >> sub);
    uint8_t *pl = p[plane];
    size_t st = stride[plane];
    ptrdiff_t step = pass ? (ptrdiff_t)st : 1;
    int dx = !pass, dy = (int)pass;

    /* Fast path: if entire 64x64 superblock is a single skipped inter block, ONLY edge 0 can fire! */
    const struct hvr_vp9_motion_cell *sb0 = &g->cells[(size_t)row * g->width + col];
    if (sb0->valid && sb0->block_width == 64 && sb0->block_height == 64 &&
        sb0->skip && sb0->ref[0] != 4) {
        max_edge = 1U;
    }

    unsigned cell_span = 8U >> sub; /* 8 luma pixels or 4 chroma pixels per motion cell */
    int shift = h->sharpness > 4 ? 2 : h->sharpness ? 1 : 0;

    for (unsigned edge = 0; edge < max_edge; edge++) {
        if (pass) {
            unsigned y = row * 8U + edge * (4U << sub);
            if (y == 0 || y >= gh8) continue;
        } else {
            unsigned x = col * 8U + edge * (4U << sub);
            if (x == 0 || x >= gw8) continue;
        }

        struct filter_batch batch;
        batch.count = 0;

        /* Step by 8x8 motion cells instead of single pixels: 8x fewer grid lookups! */
        for (unsigned ci = 0; ci < len; ci += cell_span) {
            unsigned x0 = col * 8U + (pass ? (ci << sub) : edge * (4U << sub));
            unsigned y0 = row * 8U + (pass ? edge * (4U << sub) : (ci << sub));
            if (x0 >= gw8 || y0 >= gh8) break;

            unsigned lc = ((x0 >> 3) >> sub) << sub;
            unsigned lr = ((y0 >> 3) >> sub) << sub;
            const struct hvr_vp9_motion_cell *c = &g->cells[(size_t)lr * g->width + lc];
            int odd = (int)(pass && sub && (g->width & 1U) && (edge & 1U) && (x0 + 8U >= gw8));

            if (!c->valid || !c->block_width || !c->block_height || c->tx_size > 3) return -1;
            unsigned bw = c->block_width, bh = c->block_height;
            unsigned tx = c->tx_size;
            if (sub) {
                unsigned small = (bw < bh ? bw : bh) / 2U, maxtx = 0;
                while ((4u << (maxtx + 1U)) <= small && maxtx < 3U) maxtx++;
                if (tx > maxtx) tx = maxtx;
            }
            unsigned dim = pass ? (sub && bh < 16U ? 16U : bh) : (sub && bw < 16U ? 16U : bw);
            unsigned block_edge = ((pass ? y0 : x0) & (dim - 1U)) == 0U;
            unsigned tx_edge = (edge & ((1u << tx) - 1U)) == 0U;
            if (odd) tx_edge = 0U;
            int intra = (c->ref[0] == 4);
            if (!block_edge && !(tx_edge && (intra || !c->skip))) continue;

            unsigned size = (tx == 0 && (edge & 7U) == 0U) ? 1U : (tx > 2U ? 2U : tx);
            if (!pass && sub && size == 2U && (x0 >> 3) == g->width - 1U) size = 1U;
            if (pass && sub && size == 2U && (y0 >> 3) == g->height - 1U) size = 1U;

            int lvl = (int)h->loop_filter_level;
            if (h->loop_delta_enabled) {
                unsigned rf = intra ? 0U : (unsigned)(c->ref[0] + 1);
                if (rf > 3U) return -1;
                lvl += (int)state->ref_delta[rf] * (1 << (h->loop_filter_level >> 5));
                if (!intra) lvl += (int)state->mode_delta[c->mode != 0] * (1 << (h->loop_filter_level >> 5));
            }
            lvl = clampi(lvl, 0, 63);
            if (!lvl) continue;

            int limit = lvl >> shift;
            limit = h->sharpness ? clampi(limit, 1, 9 - (int)h->sharpness) : clampi(limit, 1, 63);
            int blimit = 2 * (lvl + 2) + limit;
            int thresh = lvl >> 4;

            /* Process the cell_span (8 luma or 4 chroma) pixels in this eligible cell */
            unsigned end_i = ci + cell_span;
            if (end_i > len) end_i = len;
            for (unsigned i = ci; i < end_i; i++) {
                unsigned x = col * 8U + (pass ? (i << sub) : edge * (4U << sub));
                unsigned y = row * 8U + (pass ? edge * (4U << sub) : (i << sub));
                if (x >= gw8 || y >= gh8) break;
                int sx = (int)(x >> sub), sy = (int)(y >> sub);

                int interior = pass ? (sy >= 8 && sy + 7 < fh) : (sx >= 8 && sx + 7 < fw);
                if (interior) {
                    const uint8_t *at = pl + (size_t)sy * st + sx;
                    /* Ultra-fast constant-edge reject for BOTH 8-tap (size<2) AND 16-tap (size==2)! */
                    uint8_t v0 = at[0];
                    if (at[-step] == v0 && at[step] == v0 && at[-2 * step] == v0 && at[2 * step] == v0 &&
                        at[-3 * step] == v0 && at[3 * step] == v0 && at[-4 * step] == v0) {
                        if (size < 2U) continue;
                        if (at[-5 * step] == v0 && at[4 * step] == v0 && at[-6 * step] == v0 && at[5 * step] == v0 &&
                            at[-7 * step] == v0 && at[6 * step] == v0 && at[-8 * step] == v0 && at[7 * step] == v0) {
                            continue;
                        }
                    }
                    unsigned n = batch.count++;
                    batch.x[n] = sx; batch.y[n] = sy; batch.size[n] = (int)size;
                    batch.limit[n] = limit; batch.blimit[n] = blimit; batch.thresh[n] = thresh;
                    for (int j = 0; j < 4; j++) {
                        batch.values[j][n]     = at[-(j + 1) * step];
                        batch.values[4 + j][n] = at[j * step];
                    }
                    batch.values[8][n] = limit;
                    batch.values[9][n] = blimit;
                    if (batch.count == 16U) flush_batch(&batch, pl, st, dx, dy, fw, fh);
                } else {
                    unsigned n = batch.count++;
                    batch.x[n] = sx; batch.y[n] = sy; batch.size[n] = (int)size;
                    batch.limit[n] = limit; batch.blimit[n] = blimit; batch.thresh[n] = thresh;
                    for (int j = 0; j < 4; j++) {
                        batch.values[j][n]     = readp(pl, st, sx, sy, dx, dy, -1 - j, fw, fh);
                        batch.values[4 + j][n] = readp(pl, st, sx, sy, dx, dy, j, fw, fh);
                    }
                    batch.values[8][n] = limit;
                    batch.values[9][n] = blimit;
                    if (batch.count == 16U) flush_batch(&batch, pl, st, dx, dy, fw, fh);
                }
            }
        }
        flush_batch(&batch, pl, st, dx, dy, fw, fh);
    }
    return 0;
}

int hvr_vp9_loop_filter_superblock(uint8_t *p[3], const size_t stride[3],
                                   const struct hvr_vp9_key_header *h,
                                   const struct hvr_vp9_loop_state *state,
                                   const struct hvr_vp9_motion_grid *g,
                                   unsigned plane, unsigned row, unsigned col) {
    if (!p || !stride || !h || !state || !g || !g->cells ||
        g->width != (h->frame.width + 7) / 8 || g->height != (h->frame.height + 7) / 8) return -1;
    if (plane >= 3 || row >= g->height || col >= g->width || (row & 7) || (col & 7)) return -1;
    if (h->segmentation_enabled) return -2;
    if (!h->loop_filter_level) return 0;
    int rc = filter_sb_pass(p, stride, h, state, g, plane, row, col, 0U);
    if (rc) return rc;
    return filter_sb_pass(p, stride, h, state, g, plane, row, col, 1U);
}

int hvr_vp9_loop_filter_slice(uint8_t *p[3], const size_t stride[3],
                              const struct hvr_vp9_key_header *h,
                              const struct hvr_vp9_loop_state *state,
                              const struct hvr_vp9_motion_grid *g,
                              unsigned pass, unsigned sb_start, unsigned sb_end) {
    if (!h->loop_filter_level) return 0;
    if (h->segmentation_enabled) return -2;
    if (pass == 0U) {
        /* Vertical edges: slice across superblock rows [sb_start, sb_end) */
        for (unsigned sb_r = sb_start; sb_r < sb_end; sb_r++) {
            unsigned row = sb_r * 8U;
            if (row >= g->height) break;
            for (unsigned col = 0; col < g->width; col += 8U) {
                for (unsigned plane = 0; plane < 3; plane++) {
                    int rc = filter_sb_pass(p, stride, h, state, g, plane, row, col, 0U);
                    if (rc) return rc;
                }
            }
        }
    } else {
        /* Horizontal edges: slice across superblock cols [sb_start, sb_end) */
        for (unsigned sb_c = sb_start; sb_c < sb_end; sb_c++) {
            unsigned col = sb_c * 8U;
            if (col >= g->width) break;
            for (unsigned row = 0; row < g->height; row += 8U) {
                for (unsigned plane = 0; plane < 3; plane++) {
                    int rc = filter_sb_pass(p, stride, h, state, g, plane, row, col, 1U);
                    if (rc) return rc;
                }
            }
        }
    }
    return 0;
}

int hvr_vp9_loop_filter_plane(uint8_t *p[3], const size_t stride[3],
                              const struct hvr_vp9_key_header *h,
                              const struct hvr_vp9_loop_state *state,
                              const struct hvr_vp9_motion_grid *g, unsigned plane) {
    if (!p || !stride || !h || !state || !g || !g->cells || !g->width || !g->height || plane >= 3 ||
        g->width != (h->frame.width + 7) / 8 || g->height != (h->frame.height + 7) / 8) return -1;
    if (!h->loop_filter_level) return 0;
    for (unsigned row = 0; row < g->height; row += 8U) {
        for (unsigned col = 0; col < g->width; col += 8U) {
            int rc = filter_sb_pass(p, stride, h, state, g, plane, row, col, 0U);
            if (rc) return rc;
        }
    }
    for (unsigned row = 0; row < g->height; row += 8U) {
        for (unsigned col = 0; col < g->width; col += 8U) {
            int rc = filter_sb_pass(p, stride, h, state, g, plane, row, col, 1U);
            if (rc) return rc;
        }
    }
    return 0;
}

int hvr_vp9_loop_filter(uint8_t *p[3], const size_t stride[3],
                        const struct hvr_vp9_key_header *h,
                        const struct hvr_vp9_loop_state *state,
                        const struct hvr_vp9_motion_grid *g) {
    if (!h->loop_filter_level) return 0;
    for (unsigned plane = 0; plane < 3; plane++) {
        int status = hvr_vp9_loop_filter_plane(p, stride, h, state, g, plane);
        if (status) return status;
    }
    return 0;
}
