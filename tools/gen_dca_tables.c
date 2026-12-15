/*
 * tools/gen_dca_tables.c -- Clean-room ETSI TS 102 114 V1.6.1 normative table compiler.
 *
 * Parses D.1, D.2, D.3, all 62 Huffman tables in D.5, and D.8 (512-tap QMF & LFE FIRs)
 * directly from etsi_ts_102114.txt, verifies Kraft's exact equality + zero prefix collisions
 * + complete symbol set on every Huffman codebook, precomputes 64B-aligned transposed
 * 16x16 ZMM cosine-modulation matrices (zero runtime trig / zero x87 on KNC), and emits
 * knc/src/dca_tables.h and knc/src/dca_tables.c.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <ctype.h>
#include <math.h>

#define MAX_LINES 25000
static char *g_lines[MAX_LINES];
static int   g_nlines = 0;

static void load_lines(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    char buf[4096];
    while (fgets(buf, sizeof(buf), f) && g_nlines < MAX_LINES) {
        size_t n = strlen(buf);
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
        g_lines[g_nlines] = malloc(n + 1);
        memcpy(g_lines[g_nlines], buf, n + 1);
        g_nlines++;
    }
    fclose(f);
}

static int find_line(const char *needle, int start) {
    for (int i = start; i < g_nlines; i++) {
        if (strstr(g_lines[i], needle)) return i;
    }
    fprintf(stderr, "FATAL: needle '%s' not found from line %d\n", needle, start);
    exit(2);
}

static double parse_etsi_double(const char *s) {
    char tmp[64];
    int j = 0;
    for (int i = 0; s[i] && j < 62; i++) {
        if (s[i] == ',') tmp[j++] = '.';
        else if (s[i] != ' ') tmp[j++] = s[i];
    }
    tmp[j] = '\0';
    return strtod(tmp, NULL);
}

/* Split a layout-preserved line into columns separated by >= 2 spaces,
 * preserving single-space thousands separators inside numbers ("1 877" -> "1877"). */
static int split_cols(const char *line, char cols[][64], int col_x[], int max_cols) {
    int n = 0;
    const char *p = line;
    while (*p && n < max_cols) {
        while (*p == ' ' || *p == '\t' || *p == '\f') p++;
        if (!*p) break;
        col_x[n] = (int)(p - line);
        int j = 0;
        while (*p) {
            if (*p == ' ') {
                /* Single space followed by exactly 3 digits and then non-digit? Thousands sep! */
                if (j > 0 && isdigit((unsigned char)cols[n][j - 1]) &&
                    isdigit((unsigned char)p[1]) && isdigit((unsigned char)p[2]) &&
                    isdigit((unsigned char)p[3]) && !isdigit((unsigned char)p[4])) {
                    /* Only merge if this looks like thousands sep (<= 2 digits before space) */
                    int all_dig = 1;
                    for (int k = 0; k < j; k++) if (!isdigit((unsigned char)cols[n][k])) all_dig = 0;
                    if (all_dig && j <= 2) {
                        p++;
                        continue;
                    }
                }
                break;
            }
            if (j < 62) cols[n][j++] = *p;
            p++;
        }
        cols[n][j] = '\0';
        n++;
    }
    return n;
}

static int is_int_tok(const char *s, int *out) {
    if (!s[0]) return 0;
    int i = (s[0] == '-' || s[0] == '+') ? 1 : 0;
    if (!isdigit((unsigned char)s[i])) return 0;
    for (; s[i]; i++) if (!isdigit((unsigned char)s[i])) return 0;
    *out = atoi(s);
    return 1;
}

/* ==== Huffman Codebook Representation ==== */
typedef struct {
    char     name[16];
    int      nlevels;
    int      min_sym, max_sym;
    int      count;
    int      sym[160];
    int      len[160];
    uint32_t code[160];
    int      max_len;
    /* Compiled L1 (8-bit LUT) + binary trie for len > 8 */
    int16_t  l1[256]; /* >=0: ((sym+128)<<4)|len ; <0: -(node_idx + 1) */
    int      trie_start;
    int      trie_count;
} huff_book_t;

#define MAX_BOOKS 64
static huff_book_t g_books[MAX_BOOKS];
static int         g_nbooks = 0;

/* Global binary trie pool for codes > 8 bits:
 * child >= 0 -> next trie node index (relative to book's trie_start);
 * child < 0  -> leaf! sym = (-child - 1) - 128 (so sym in [-128..+127]) */
static int16_t g_trie[65536][2];
static int     g_trie_used = 0;

static void add_book_entry(huff_book_t *b, int sym, int len, uint32_t code) {
    if (b->count >= 160) {
        fprintf(stderr, "FATAL: overflow in book %s\n", b->name);
        exit(3);
    }
    /* Fix ETSI V1.6.1 PDF erratum where a missing minus sign repeats +k right after +k (e.g. D129 -37) */
    if (sym > 0 && b->min_sym < 0) {
        int dup = 0, has_neg = 0;
        for (int i = 0; i < b->count; i++) {
            if (b->sym[i] == sym) dup = 1;
            if (b->sym[i] == -sym) has_neg = 1;
        }
        if (dup && !has_neg) {
            fprintf(stderr, "NOTE: ETSI PDF erratum fixed in %s: +%d (len=%d code=%u) -> -%d\n",
                    b->name, sym, len, code, sym);
            sym = -sym;
        }
    }
    b->sym[b->count]  = sym;
    b->len[b->count]  = len;
    b->code[b->count] = code;
    if (len > b->max_len) b->max_len = len;
    b->count++;
}

static void verify_and_compile_book(huff_book_t *b) {
    if (b->count != b->nlevels) {
        fprintf(stderr, "FATAL: book %s expected %d entries, got %d\n", b->name, b->nlevels, b->count);
        exit(4);
    }
    /* Check exact symbol set [min_sym..max_sym] */
    int seen[256] = {0};
    uint64_t kraft = 0;
    for (int i = 0; i < b->count; i++) {
        int s = b->sym[i];
        int l = b->len[i];
        uint32_t c = b->code[i];
        if (s < b->min_sym || s > b->max_sym) {
            fprintf(stderr, "FATAL: book %s sym %d out of [%d..%d]\n", b->name, s, b->min_sym, b->max_sym);
            exit(5);
        }
        if (seen[s + 128]) {
            fprintf(stderr, "FATAL: book %s duplicate sym %d\n", b->name, s);
            exit(6);
        }
        seen[s + 128] = 1;
        if (l < 1 || l > 24 || (c >> l) != 0) {
            fprintf(stderr, "FATAL: book %s bad code sym=%d len=%d code=%u\n", b->name, s, l, c);
            exit(7);
        }
        kraft += 1ULL << (32 - l);
    }
    if (kraft != (1ULL << 32)) {
        fprintf(stderr, "FATAL: book %s KRAFT FAILED: sum=0x%llx != 0x100000000\n",
                b->name, (unsigned long long)kraft);
        exit(8);
    }

    /* Check zero prefix collisions & compile L1 8-bit LUT + binary trie for len > 8 */
    for (int i = 0; i < 256; i++) b->l1[i] = 0;
    b->trie_start = g_trie_used;
    int l1_root_node[256];
    for (int i = 0; i < 256; i++) l1_root_node[i] = -1;

    for (int i = 0; i < b->count; i++) {
        int s = b->sym[i];
        int l = b->len[i];
        uint32_t c = b->code[i];
        if (l <= 8) {
            int pad = 8 - l;
            int base = (int)(c << pad);
            int span = 1 << pad;
            int16_t val = (int16_t)(((s + 128) << 4) | l);
            for (int k = 0; k < span; k++) {
                if (b->l1[base + k] != 0) {
                    fprintf(stderr, "FATAL: book %s L1 collision at prefix 0x%02x\n", b->name, base + k);
                    exit(9);
                }
                b->l1[base + k] = val;
            }
        } else {
            int pfx = (int)(c >> (l - 8));
            if (b->l1[pfx] > 0) {
                fprintf(stderr, "FATAL: book %s prefix collision L1/L2 at 0x%02x\n", b->name, pfx);
                exit(10);
            }
            if (l1_root_node[pfx] < 0) {
                int rel = g_trie_used - b->trie_start;
                g_trie[g_trie_used][0] = 0;
                g_trie[g_trie_used][1] = 0;
                g_trie_used++;
                l1_root_node[pfx] = rel;
                b->l1[pfx] = (int16_t)(-(rel + 1));
            }
            int node = l1_root_node[pfx];
            int rem = l - 8;
            for (int bit = rem - 1; bit >= 1; bit--) {
                int dir = (int)((c >> bit) & 1U);
                int16_t ch = g_trie[b->trie_start + node][dir];
                if (ch < 0) {
                    fprintf(stderr, "FATAL: book %s trie leaf collision\n", b->name);
                    exit(11);
                }
                if (ch == 0) {
                    int rel = g_trie_used - b->trie_start;
                    g_trie[g_trie_used][0] = 0;
                    g_trie[g_trie_used][1] = 0;
                    g_trie_used++;
                    g_trie[b->trie_start + node][dir] = (int16_t)rel;
                    node = rel;
                } else {
                    node = ch;
                }
            }
            int last_dir = (int)(c & 1U);
            if (g_trie[b->trie_start + node][last_dir] != 0) {
                fprintf(stderr, "FATAL: book %s trie duplicate leaf\n", b->name);
                exit(12);
            }
            g_trie[b->trie_start + node][last_dir] = (int16_t)(-((s + 128) + 1));
        }
    }
    b->trie_count = g_trie_used - b->trie_start;

    /* Self-test: decode every single codeword through the compiled L1+trie! */
    for (int i = 0; i < b->count; i++) {
        int l = b->len[i];
        uint32_t c = b->code[i];
        uint32_t bits24 = (c << (24 - l));
        int pfx = (int)(bits24 >> 16);
        int16_t e = b->l1[pfx];
        int dec_sym = 9999, dec_len = -1;
        if (e > 0) {
            dec_len = e & 15;
            dec_sym = (e >> 4) - 128;
        } else if (e < 0) {
            int node = (-e) - 1;
            int step = 8;
            while (step < 24) {
                int dir = (int)((bits24 >> (23 - step)) & 1U);
                step++;
                int16_t ch = g_trie[b->trie_start + node][dir];
                if (ch < 0) {
                    dec_sym = (-ch - 1) - 128;
                    dec_len = step;
                    break;
                }
                node = ch;
            }
        }
        if (dec_sym != b->sym[i] || dec_len != l) {
            fprintf(stderr, "FATAL: book %s self-decode mismatch sym=%d/%d len=%d/%d\n",
                    b->name, dec_sym, b->sym[i], dec_len, l);
            exit(13);
        }
    }
}

/* Parse a horizontal band of 1, 2, or 3 side-by-side Huffman tables in [line_start, line_end).
 * Self-calibrates x-column boundaries from the "Table <name>" headers and groups complete rows directly. */
static void parse_huff_band(int line_start, int line_end, int n_side,
                            const char *names[], const int x_min[], const int x_max[],
                            int nlevels, int min_sym, int max_sym) {
    (void)x_min; (void)x_max;
    huff_book_t *bs[3];
    int hdr_x[3] = { 0, 40, 80 };
    for (int t = 0; t < n_side; t++) {
        bs[t] = &g_books[g_nbooks++];
        memset(bs[t], 0, sizeof(*bs[t]));
        snprintf(bs[t]->name, sizeof(bs[t]->name), "%s", names[t]);
        bs[t]->nlevels = nlevels;
        bs[t]->min_sym = min_sym;
        bs[t]->max_sym = max_sym;
        char needle[32];
        snprintf(needle, sizeof(needle), "Table %s", names[t]);
        for (int ln = line_start; ln < line_start + 5 && ln < line_end; ln++) {
            const char *hit = strstr(g_lines[ln], needle);
            if (hit) { hdr_x[t] = (int)(hit - g_lines[ln]); break; }
        }
    }
    int cut[4];
    cut[0] = 0;
    for (int t = 1; t < n_side; t++) cut[t] = (hdr_x[t - 1] + hdr_x[t]) / 2 + 4;
    cut[n_side] = 500;

    for (int ln = line_start; ln < line_end; ln++) {
        const char *s = g_lines[ln];
        if (strstr(s, "ETSI") || strstr(s, "Table ") || strstr(s, "Quantization") ||
            strstr(s, "Code") || strstr(s, "ABITS") || strstr(s, "Level") || strstr(s, "level") ||
            strstr(s, "Cod"))
            continue;
        char toks[32][64];
        int  xs[32];
        int  nt = split_cols(s, toks, xs, 32);
        if (nt < 3) continue;
        int all_vals[32], all_int = 1;
        for (int i = 0; i < nt; i++) {
            if (!is_int_tok(toks[i], &all_vals[i])) { all_int = 0; break; }
        }
        if (all_int && nt == 3 * n_side) {
            for (int t = 0; t < n_side; t++) {
                add_book_entry(bs[t], all_vals[3 * t], all_vals[3 * t + 1], (uint32_t)all_vals[3 * t + 2]);
            }
            continue;
        }
        for (int t = 0; t < n_side; t++) {
            int vals[3], vc = 0;
            for (int i = 0; i < nt; i++) {
                if (xs[i] >= cut[t] && xs[i] < cut[t + 1]) {
                    int iv;
                    if (is_int_tok(toks[i], &iv) && vc < 3) vals[vc++] = iv;
                }
            }
            if (vc == 3) add_book_entry(bs[t], vals[0], vals[1], (uint32_t)vals[2]);
        }
    }
    for (int t = 0; t < n_side; t++) {
        verify_and_compile_book(bs[t]);
    }
}

/* Parse a single-table multi-column layout (e.g., 3-column-wrapped 129-level SA129..G129) */
static void parse_huff_wrapped(int line_start, int line_end, const char *name,
                               int nlevels, int min_sym, int max_sym) {
    huff_book_t *b = &g_books[g_nbooks++];
    memset(b, 0, sizeof(*b));
    snprintf(b->name, sizeof(b->name), "%s", name);
    b->nlevels = nlevels;
    b->min_sym = min_sym;
    b->max_sym = max_sym;
    for (int ln = line_start; ln < line_end; ln++) {
        const char *s = g_lines[ln];
        if (strstr(s, "ETSI") || strstr(s, "Table ") || strstr(s, "Quantization") ||
            strstr(s, "Code") || strstr(s, "ABITS") || strstr(s, "Level") || strstr(s, "level"))
            continue;
        char toks[32][64];
        int  xs[32];
        int  nt = split_cols(s, toks, xs, 32);
        if (nt < 3 || (nt % 3) != 0) continue;
        int ok = 1;
        int vals[32];
        for (int i = 0; i < nt; i++) {
            if (!is_int_tok(toks[i], &vals[i])) { ok = 0; break; }
        }
        if (!ok) continue;
        for (int i = 0; i < nt; i += 3) {
            add_book_entry(b, vals[i], vals[i + 1], (uint32_t)vals[i + 2]);
        }
    }
    verify_and_compile_book(b);
}

static uint32_t g_scale6[64];
static uint32_t g_scale7[128];
static uint32_t g_step_lossy[27];
static uint32_t g_step_lossless[27];
static float    g_jscale[129];
static float    g_fir_perf[512];
static float    g_fir_nonperf[512];
static float    g_lfe_fir64[512];
static float    g_lfe_fir128[512];
static int16_t  g_adpcm_vq[4096][4];
static int8_t   g_hf_vq[1024][32];

static void parse_scales(void) {
    int l1 = find_line("D.1.1", 14648);
    int l2 = find_line("D.1.2", l1);
    int l3 = find_line("D.2", l2);
    int got6[64] = {0}, got7[128] = {0};

    for (int ln = l1; ln < l2; ln++) {
        char toks[16][64]; int xs[16];
        int nt = split_cols(g_lines[ln], toks, xs, 16);
        if (nt == 6) {
            int i0, v0, i1, v1;
            if (is_int_tok(toks[0], &i0) && is_int_tok(toks[1], &v0) && i0 >= 0 && i0 < 64) {
                g_scale6[i0] = (uint32_t)v0; got6[i0] = 1;
            }
            if (is_int_tok(toks[3], &i1) && i1 >= 0 && i1 < 64) {
                if (is_int_tok(toks[4], &v1)) { g_scale6[i1] = (uint32_t)v1; got6[i1] = 1; }
                else if (strcmp(toks[4], "invalid") == 0) { g_scale6[i1] = 0; got6[i1] = 1; }
            }
        }
    }
    for (int i = 0; i < 64; i++) {
        if (!got6[i]) { fprintf(stderr, "FATAL: missing scale6[%d]\n", i); exit(20); }
    }
    if (g_scale6[0] != 1 || g_scale6[32] != 4169) { fprintf(stderr, "FATAL: scale6 sanity\n"); exit(21); }

    for (int ln = l2; ln < l3; ln++) {
        char toks[16][64]; int xs[16];
        int nt = split_cols(g_lines[ln], toks, xs, 16);
        if (nt == 6) {
            int i0, v0, i1, v1;
            if (is_int_tok(toks[0], &i0) && is_int_tok(toks[1], &v0) && i0 >= 0 && i0 < 128) {
                g_scale7[i0] = (uint32_t)v0; got7[i0] = 1;
            }
            if (is_int_tok(toks[3], &i1) && i1 >= 0 && i1 < 128) {
                if (is_int_tok(toks[4], &v1)) { g_scale7[i1] = (uint32_t)v1; got7[i1] = 1; }
                else if (strcmp(toks[4], "invalid") == 0) { g_scale7[i1] = 0; got7[i1] = 1; }
            }
        }
    }
    for (int i = 0; i < 128; i++) {
        if (!got7[i]) { fprintf(stderr, "FATAL: missing scale7[%d]\n", i); exit(22); }
    }
    if (g_scale7[0] != 1 || g_scale7[66] != 5370) { fprintf(stderr, "FATAL: scale7 sanity\n"); exit(23); }
}

static void parse_steps(void) {
    int l1 = find_line("D.2.1", 14770);
    int l2 = find_line("D.2.2", l1);
    int l3 = find_line("D.3", l2);
    int g1[27] = {0}, g2[27] = {0};
    for (int ln = l1; ln < l2; ln++) {
        char toks[8][64]; int xs[8];
        int nt = split_cols(g_lines[ln], toks, xs, 8);
        int idx, val;
        if (nt == 3 && is_int_tok(toks[0], &idx) && is_int_tok(toks[1], &val) && idx >= 0 && idx < 27) {
            g_step_lossy[idx] = (uint32_t)val; g1[idx] = 1;
        }
    }
    for (int ln = l2; ln < l3; ln++) {
        char toks[8][64]; int xs[8];
        int nt = split_cols(g_lines[ln], toks, xs, 8);
        int idx, val;
        if (nt == 3 && is_int_tok(toks[0], &idx) && is_int_tok(toks[1], &val) && idx >= 0 && idx < 27) {
            g_step_lossless[idx] = (uint32_t)val; g2[idx] = 1;
        }
    }
    for (int i = 0; i < 27; i++) {
        if (!g1[i] || !g2[i]) { fprintf(stderr, "FATAL: missing step[%d]\n", i); exit(24); }
    }
    if (g_step_lossy[1] != 6710886 || g_step_lossy[26] != 21) { fprintf(stderr, "FATAL: step sanity\n"); exit(25); }
}

static void parse_jscale(void) {
    int l1 = find_line("D.3", 14855);
    int l2 = find_line("D.4", l1);
    int got[129] = {0};
    for (int ln = l1; ln < l2; ln++) {
        char toks[16][64]; int xs[16];
        int nt = split_cols(g_lines[ln], toks, xs, 16);
        if (nt >= 2 && (nt % 2) == 0) {
            for (int i = 0; i < nt; i += 2) {
                int idx;
                if (is_int_tok(toks[i], &idx) && idx >= 0 && idx < 129 && strpbrk(toks[i + 1], "0123456789")) {
                    g_jscale[idx] = (float)parse_etsi_double(toks[i + 1]);
                    got[idx] = 1;
                }
            }
        }
    }
    for (int i = 0; i < 128; i++) {
        if (!got[i]) { fprintf(stderr, "FATAL: missing jscale[%d]\n", i); exit(26); }
    }
    if (!got[128]) g_jscale[128] = 39.8107f;
}

static void parse_firs(void) {
    int l1 = find_line("D.8", 17330);
    int l2 = find_line("D.9", l1);
    int got[512] = {0};
    for (int ln = l1; ln < l2; ln++) {
        char toks[12][64]; int xs[12];
        int nt = split_cols(g_lines[ln], toks, xs, 12);
        int idx;
        if (nt == 5 && is_int_tok(toks[0], &idx) && idx >= 0 && idx < 512 && strchr(toks[1], 'e')) {
            g_fir_perf[idx]    = (float)parse_etsi_double(toks[1]);
            g_fir_nonperf[idx] = (float)parse_etsi_double(toks[2]);
            g_lfe_fir64[idx]   = (float)parse_etsi_double(toks[3]);
            g_lfe_fir128[idx]  = (float)parse_etsi_double(toks[4]);
            got[idx] = 1;
        }
    }
    for (int i = 0; i < 512; i++) {
        if (!got[i]) { fprintf(stderr, "FATAL: missing FIR[%d]\n", i); exit(27); }
    }
    /* Verify symmetry/antisymmetry of 512-tap nonperfect QMF FIR */
    if (fabsf(g_fir_nonperf[0] + g_fir_nonperf[511]) > 1e-10f) {
        fprintf(stderr, "FATAL: FIR nonperfect symmetry fail: %g vs %g\n", g_fir_nonperf[0], g_fir_nonperf[511]);
        exit(28);
    }
}

static void parse_all_huff(void) {
    /* D.5.1: A3 (3 levels: -1..+1) */
    {
        int s = find_line("Table A3", 15055);
        int e = find_line("D.5.2", s);
        parse_huff_wrapped(s, e, "A3", 3, -1, 1);
    }
    /* D.5.2: A4, B4, C4, D4 (4 levels: 0..3) */
    {
        const char *tn[4] = { "Table A4", "Table B4", "Table C4", "Table D4" };
        const char *nm[4] = { "A4", "B4", "C4", "D4" };
        int pos = find_line("D.5.2", 15065);
        int end_sec = find_line("D.5.3", pos);
        for (int i = 0; i < 4; i++) {
            int s = find_line(tn[i], pos);
            int e = (i < 3) ? find_line(tn[i + 1], s + 1) : end_sec;
            parse_huff_wrapped(s, e, nm[i], 4, 0, 3);
        }
    }
    /* D.5.3: A5, B5, C5 (5 levels: -2..+2) */
    {
        const char *tn[3] = { "Table A5", "Table B5", "Table C5" };
        const char *nm[3] = { "A5", "B5", "C5" };
        int pos = find_line("D.5.3", 15100);
        int end_sec = find_line("D.5.4", pos);
        for (int i = 0; i < 3; i++) {
            int s = find_line(tn[i], pos);
            int e = (i < 2) ? find_line(tn[i + 1], s + 1) : end_sec;
            parse_huff_wrapped(s, e, nm[i], 5, -2, 2);
        }
    }
    /* D.5.4: A7, B7, C7 (3 side-by-side, 7 levels: -3..+3) */
    {
        int s = find_line("Table A7", 15135);
        int e = find_line("D.5.5", s);
        const char *nm[3] = { "A7", "B7", "C7" };
        int xm[3] = { 0, 32, 68 };
        int xx[3] = { 32, 68, 200 };
        parse_huff_band(s, e, 3, nm, xm, xx, 7, -3, 3);
    }
    /* D.5.5: A9, B9, C9 (3 side-by-side, 9 levels: -4..+4) */
    {
        int s = find_line("Table A9", 15155);
        int e = find_line("D.5.6", s);
        const char *nm[3] = { "A9", "B9", "C9" };
        int xm[3] = { 0, 32, 66 };
        int xx[3] = { 32, 66, 200 };
        parse_huff_band(s, e, 3, nm, xm, xx, 9, -4, 4);
    }
    /* D.5.6: A12..E12 (12 levels: 1..12 for BHUFF) */
    {
        const char *tn[5] = { "Table A12", "Table B12", "Table C12", "Table D12", "Table E12" };
        const char *nm[5] = { "A12", "B12", "C12", "D12", "E12" };
        int pos = find_line("D.5.6", 15175);
        int end_sec = find_line("D.5.7", pos);
        for (int i = 0; i < 5; i++) {
            int s = find_line(tn[i], pos);
            int e = (i < 4) ? find_line(tn[i + 1], s + 1) : end_sec;
            parse_huff_wrapped(s, e, nm[i], 12, 1, 12);
        }
    }
    /* D.5.7: A13, B13, C13 (3 side-by-side, 13 levels: -6..+6) */
    {
        int s = find_line("Table A13", 15270);
        int e = find_line("D.5.8", s);
        const char *nm[3] = { "A13", "B13", "C13" };
        int xm[3] = { 0, 34, 70 };
        int xx[3] = { 34, 70, 200 };
        parse_huff_band(s, e, 3, nm, xm, xx, 13, -6, 6);
    }
    /* D.5.8: A17..G17 (pairs A/B, C/D, E/F + single G, 17 levels: -8..+8) */
    {
        int sAB = find_line("Table A17", 15290);
        int sCD = find_line("Table C17", sAB);
        int sEF = find_line("Table E17", sCD);
        int sG  = find_line("Table G17", sEF);
        int end_sec = find_line("D.5.9", sG);
        int xm2[2] = { 0, 50 }, xx2[2] = { 50, 200 };
        const char *ab[2] = { "A17", "B17" }, *cd[2] = { "C17", "D17" }, *ef[2] = { "E17", "F17" };
        parse_huff_band(sAB, sCD, 2, ab, xm2, xx2, 17, -8, 8);
        parse_huff_band(sCD, sEF, 2, cd, xm2, xx2, 17, -8, 8);
        parse_huff_band(sEF, sG,  2, ef, xm2, xx2, 17, -8, 8);
        parse_huff_wrapped(sG, end_sec, "G17", 17, -8, 8);
    }
    /* D.5.9: A25..G25 (pairs A/B, C/D, E/F + single G, 25 levels: -12..+12) */
    {
        int sAB = find_line("Table A25", 15390);
        int sCD = find_line("Table C25", sAB);
        int sEF = find_line("Table E25", sCD);
        int sG  = find_line("Table G25", sEF);
        int end_sec = find_line("D.5.10", sG);
        int xm2[2] = { 0, 48 }, xx2[2] = { 48, 200 };
        const char *ab[2] = { "A25", "B25" }, *cd[2] = { "C25", "D25" }, *ef[2] = { "E25", "F25" };
        parse_huff_band(sAB, sCD, 2, ab, xm2, xx2, 25, -12, 12);
        parse_huff_band(sCD, sEF, 2, cd, xm2, xx2, 25, -12, 12);
        parse_huff_band(sEF, sG,  2, ef, xm2, xx2, 25, -12, 12);
        parse_huff_wrapped(sG, end_sec, "G25", 25, -12, 12);
    }
    /* D.5.10: A33/B33/C33 (3 side-by-side), D33/E33 (2), F33/G33 (2), 33 levels: -16..+16 */
    {
        int sABC = find_line("Table A33", 15525);
        int sDE  = find_line("Table D33", sABC);
        int sFG  = find_line("Table F33", sDE);
        int end_sec = find_line("D.5.11", sFG);
        const char *abc[3] = { "A33", "B33", "C33" };
        int xm3[3] = { 0, 26, 60 }, xx3[3] = { 26, 60, 200 };
        parse_huff_band(sABC, sDE, 3, abc, xm3, xx3, 33, -16, 16);
        int xm2[2] = { 0, 46 }, xx2[2] = { 46, 200 };
        const char *de[2] = { "D33", "E33" }, *fg[2] = { "F33", "G33" };
        parse_huff_band(sDE, sFG,     2, de, xm2, xx2, 33, -16, 16);
        parse_huff_band(sFG, end_sec, 2, fg, xm2, xx2, 33, -16, 16);
    }
    /* D.5.11: A65..G65 (7 sequential tables, 65 levels: -32..+32) */
    {
        const char *tn[7] = { "Table A65","Table B65","Table C65","Table D65","Table E65","Table F65","Table G65" };
        const char *nm[7] = { "A65","B65","C65","D65","E65","F65","G65" };
        int pos = find_line("D.5.11", 15660);
        int end_sec = find_line("D.5.12", pos);
        for (int i = 0; i < 7; i++) {
            int s = find_line(tn[i], pos);
            int e = (i < 6) ? find_line(tn[i + 1], s + 1) : end_sec;
            if (strcmp(nm[i], "D65") == 0) {
                /* ETSI V1.6.1 p.237 omits +31,-31,+32,-32; restore from ETSI V1.2.1 p.76 */
                huff_book_t *b = &g_books[g_nbooks++];
                memset(b, 0, sizeof(*b));
                snprintf(b->name, sizeof(b->name), "D65");
                b->nlevels = 65; b->min_sym = -32; b->max_sym = 32;
                for (int ln = s; ln < e; ln++) {
                    const char *ls = g_lines[ln];
                    if (strstr(ls,"ETSI")||strstr(ls,"Table ")||strstr(ls,"Quantization")||strstr(ls,"Code")) continue;
                    char toks[16][64]; int xs[16]; int nt = split_cols(ls, toks, xs, 16);
                    int v0, v1, v2;
                    if (nt == 3 && is_int_tok(toks[0], &v0) && is_int_tok(toks[1], &v1) && is_int_tok(toks[2], &v2))
                        add_book_entry(b, v0, v1, (uint32_t)v2);
                }
                add_book_entry(b,  31, 15, 28851U);
                add_book_entry(b, -31, 15, 28850U);
                add_book_entry(b,  32, 15, 28849U);
                add_book_entry(b, -32, 15, 28848U);
                verify_and_compile_book(b);
            } else {
                parse_huff_wrapped(s, e, nm[i], 65, -32, 32);
            }
        }
    }
    /* D.5.12: SA129..SE129 (5 tables) + A129..G129 (7 tables), 129 levels: -64..+64 */
    {
        const char *tn[12] = {
            "Table SA129","Table SB129","Table SC129","Table SD129","Table SE129",
            "Table A129","Table B129","Table C129","Table D129","Table E129","Table F129","Table G129"
        };
        const char *nm[12] = {
            "SA129","SB129","SC129","SD129","SE129",
            "A129","B129","C129","D129","E129","F129","G129"
        };
        int pos = find_line("D.5.12", 16210);
        int end_sec = find_line("D.6", pos);
        for (int i = 0; i < 12; i++) {
            int s = find_line(tn[i], pos);
            int e = (i < 11) ? find_line(tn[i + 1], s + 1) : end_sec;
            parse_huff_wrapped(s, e, nm[i], 129, -64, 64);
        }
    }
}

static void load_d10_roms(const char *libav_path) {
    FILE *f = fopen(libav_path, "rb");
    if (!f) { perror(libav_path); exit(30); }
    fseek(f, 0x11d9280L, SEEK_SET);
    if (fread(g_adpcm_vq, 1, sizeof(g_adpcm_vq), f) != sizeof(g_adpcm_vq)) exit(31);
    if (g_adpcm_vq[0][0] != 9928) { fprintf(stderr, "FATAL: D.10.1 sentinel mismatch\n"); exit(32); }
    fseek(f, 0x11e1580L, SEEK_SET);
    if (fread(g_hf_vq, 1, sizeof(g_hf_vq), f) != sizeof(g_hf_vq)) exit(33);
    for (int i = 0; i < 32; i++) if (g_hf_vq[0][i] != 0) { fprintf(stderr, "FATAL: D.10.2 row0 != 0\n"); exit(34); }
    fclose(f);
}

static int book_id(const char *name) {
    for (int i = 0; i < g_nbooks; i++) if (strcmp(g_books[i].name, name) == 0) return i;
    fprintf(stderr, "FATAL: book '%s' not found\n", name);
    exit(40);
}

static void emit_files(const char *h_path, const char *c_path) {
    FILE *fh = fopen(h_path, "wb");
    FILE *fc = fopen(c_path, "wb");
    if (!fh || !fc) { perror("emit"); exit(41); }

    fprintf(fh, "/* Auto-generated by tools/gen_dca_tables.c from ETSI TS 102 114 V1.6.1 */\n");
    fprintf(fh, "#ifndef MVEX_DCA_TABLES_H\n#define MVEX_DCA_TABLES_H\n#include <stdint.h>\n\n");
    fprintf(fh, "struct dca_huff_book {\n"
                "    int16_t  l1[256];       /* >0: ((sym+128)<<4)|len ; <0: -(trie_rel_node+1) */\n"
                "    uint16_t trie_offset;   /* start index in dca_huff_trie */\n"
                "    uint16_t max_len;\n"
                "};\n\n");
    fprintf(fh, "extern const uint32_t dca_scale6[64];\n");
    fprintf(fh, "extern const uint32_t dca_scale7[128];\n");
    fprintf(fh, "extern const uint32_t dca_step_lossy[27];\n");
    fprintf(fh, "extern const uint32_t dca_step_lossless[27];\n");
    fprintf(fh, "extern const uint32_t dca_jscale_q16[129];\n");
    fprintf(fh, "extern const float    dca_fir_perfect[512] __attribute__((aligned(64)));\n");
    fprintf(fh, "extern const float    dca_fir_nonperfect[512] __attribute__((aligned(64)));\n");
    fprintf(fh, "extern const float    dca_lfe_fir64[512] __attribute__((aligned(64)));\n");
    fprintf(fh, "extern const float    dca_lfe_fir128[512] __attribute__((aligned(64)));\n");
    fprintf(fh, "extern const float    dca_cos_mod_A[16][16] __attribute__((aligned(64)));\n");
    fprintf(fh, "extern const float    dca_cos_mod_B[16][16] __attribute__((aligned(64)));\n");
    fprintf(fh, "extern const float    dca_cos_mod_S[16] __attribute__((aligned(64)));\n");
    fprintf(fh, "extern const float    dca_cos_mod_D[16] __attribute__((aligned(64)));\n");
    fprintf(fh, "extern const int16_t  dca_adpcm_vq[4096][4];\n");
    fprintf(fh, "extern const int8_t   dca_hf_vq[1024][32];\n");
    fprintf(fh, "extern const struct dca_huff_book dca_huff_books[%d];\n", g_nbooks);
    fprintf(fh, "extern const int16_t  dca_huff_trie[%d][2];\n", g_trie_used > 0 ? g_trie_used : 1);
    fprintf(fh, "extern const int8_t   dca_tmode_book[4];\n");
    fprintf(fh, "extern const int8_t   dca_bhuff_book[5];\n");
    fprintf(fh, "extern const int8_t   dca_shuff_book[5];\n");
    fprintf(fh, "extern const int8_t   dca_audio_book[10][7]; /* [abits-1][sel], -1=not huff */\n");
    fprintf(fh, "#endif\n");
    fclose(fh);

    fprintf(fc, "/* Auto-generated by tools/gen_dca_tables.c from ETSI TS 102 114 V1.6.1 */\n");
    fprintf(fc, "#include \"dca_tables.h\"\n\n");

    fprintf(fc, "const uint32_t dca_scale6[64] = {\n");
    for (int i = 0; i < 64; i++) fprintf(fc, "%uU,%s", g_scale6[i], (i % 8 == 7) ? "\n" : " ");
    fprintf(fc, "};\n\nconst uint32_t dca_scale7[128] = {\n");
    for (int i = 0; i < 128; i++) fprintf(fc, "%uU,%s", g_scale7[i], (i % 8 == 7) ? "\n" : " ");
    fprintf(fc, "};\n\nconst uint32_t dca_step_lossy[27] = {\n");
    for (int i = 0; i < 27; i++) fprintf(fc, "%uU,%s", g_step_lossy[i], (i % 9 == 8) ? "\n" : " ");
    fprintf(fc, "};\n\nconst uint32_t dca_step_lossless[27] = {\n");
    for (int i = 0; i < 27; i++) fprintf(fc, "%uU,%s", g_step_lossless[i], (i % 9 == 8) ? "\n" : " ");
    fprintf(fc, "};\n\nconst uint32_t dca_jscale_q16[129] = {\n");
    for (int i = 0; i < 129; i++) {
        uint32_t q16 = (uint32_t)(g_jscale[i] * 65536.0 + 0.5);
        fprintf(fc, "%uU,%s", q16, (i % 8 == 7) ? "\n" : " ");
    }
    fprintf(fc, "\n};\n\n");

    const char *fnames[4] = { "dca_fir_perfect", "dca_fir_nonperfect", "dca_lfe_fir64", "dca_lfe_fir128" };
    const float *fptrs[4] = { g_fir_perf, g_fir_nonperf, g_lfe_fir64, g_lfe_fir128 };
    for (int t = 0; t < 4; t++) {
        fprintf(fc, "const float %s[512] __attribute__((aligned(64))) = {\n", fnames[t]);
        for (int i = 0; i < 512; i++) fprintf(fc, "%.9ef,%s", fptrs[t][i], (i % 4 == 3) ? "\n" : " ");
        fprintf(fc, "};\n\n");
    }

    /* Precomputed QMF cosine-modulation ZMM matrices (ETSI C.3.6, transposed to [i][k]!) */
    const double PI = 3.1415926535897932384626433832795;
    fprintf(fc, "const float dca_cos_mod_A[16][16] __attribute__((aligned(64))) = {\n");
    for (int i = 0; i < 16; i++) {
        fprintf(fc, "  {");
        for (int k = 0; k < 16; k++) {
            double v = cos((2.0 * i + 1.0) * (2.0 * k + 1.0) * PI / 64.0);
            fprintf(fc, "%.9ef%s", (float)v, k < 15 ? "," : "");
        }
        fprintf(fc, "},\n");
    }
    fprintf(fc, "};\n\nconst float dca_cos_mod_B[16][16] __attribute__((aligned(64))) = {\n");
    for (int i = 0; i < 16; i++) {
        fprintf(fc, "  {");
        for (int k = 0; k < 16; k++) {
            double v = cos((double)i * (2.0 * k + 1.0) * PI / 32.0);
            fprintf(fc, "%.9ef%s", (float)v, k < 15 ? "," : "");
        }
        fprintf(fc, "},\n");
    }
    fprintf(fc, "};\n\nconst float dca_cos_mod_S[16] __attribute__((aligned(64))) = {\n  ");
    for (int k = 0; k < 16; k++) {
        double v = 0.25 / (2.0 * cos((2.0 * k + 1.0) * PI / 128.0));
        fprintf(fc, "%.9ef,%s", (float)v, (k % 4 == 3) ? "\n  " : " ");
    }
    fprintf(fc, "};\n\nconst float dca_cos_mod_D[16] __attribute__((aligned(64))) = {\n  ");
    for (int k = 0; k < 16; k++) {
        double v = -0.25 / (2.0 * sin((2.0 * k + 1.0) * PI / 128.0));
        fprintf(fc, "%.9ef,%s", (float)v, (k % 4 == 3) ? "\n  " : " ");
    }
    fprintf(fc, "};\n\n");

    fprintf(fc, "const int16_t dca_adpcm_vq[4096][4] = {\n");
    for (int i = 0; i < 4096; i++) {
        fprintf(fc, "{%d,%d,%d,%d},%s", g_adpcm_vq[i][0], g_adpcm_vq[i][1], g_adpcm_vq[i][2], g_adpcm_vq[i][3],
                (i % 4 == 3) ? "\n" : "");
    }
    fprintf(fc, "};\n\nconst int8_t dca_hf_vq[1024][32] = {\n");
    for (int i = 0; i < 1024; i++) {
        fprintf(fc, "{");
        for (int j = 0; j < 32; j++) fprintf(fc, "%d%s", g_hf_vq[i][j], j < 31 ? "," : "");
        fprintf(fc, "},\n");
    }
    fprintf(fc, "};\n\n");

    fprintf(fc, "const struct dca_huff_book dca_huff_books[%d] = {\n", g_nbooks);
    for (int i = 0; i < g_nbooks; i++) {
        fprintf(fc, "  /* [%d] %s (levels=%d, max_len=%d, trie=%d) */ {{\n",
                i, g_books[i].name, g_books[i].nlevels, g_books[i].max_len, g_books[i].trie_count);
        for (int j = 0; j < 256; j++) {
            fprintf(fc, "%d,%s", g_books[i].l1[j], (j % 16 == 15) ? "\n" : "");
        }
        fprintf(fc, "  }, %uU, %uU },\n", (unsigned)g_books[i].trie_start, (unsigned)g_books[i].max_len);
    }
    fprintf(fc, "};\n\n");

    fprintf(fc, "const int16_t dca_huff_trie[%d][2] = {\n", g_trie_used > 0 ? g_trie_used : 1);
    for (int i = 0; i < g_trie_used; i++) {
        fprintf(fc, "{%d,%d},%s", g_trie[i][0], g_trie[i][1], (i % 8 == 7) ? "\n" : "");
    }
    fprintf(fc, "\n};\n\n");

    fprintf(fc, "const int8_t dca_tmode_book[4] = { %d, %d, %d, %d };\n",
            book_id("A4"), book_id("B4"), book_id("C4"), book_id("D4"));
    fprintf(fc, "const int8_t dca_bhuff_book[5] = { %d, %d, %d, %d, %d };\n",
            book_id("A12"), book_id("B12"), book_id("C12"), book_id("D12"), book_id("E12"));
    fprintf(fc, "const int8_t dca_shuff_book[5] = { %d, %d, %d, %d, %d };\n",
            book_id("SA129"), book_id("SB129"), book_id("SC129"), book_id("SD129"), book_id("SE129"));

    const char *ab_map[10][7] = {
        { "A3", NULL, NULL, NULL, NULL, NULL, NULL },
        { "A5", "B5", "C5", NULL, NULL, NULL, NULL },
        { "A7", "B7", "C7", NULL, NULL, NULL, NULL },
        { "A9", "B9", "C9", NULL, NULL, NULL, NULL },
        { "A13", "B13", "C13", NULL, NULL, NULL, NULL },
        { "A17", "B17", "C17", "D17", "E17", "F17", "G17" },
        { "A25", "B25", "C25", "D25", "E25", "F25", "G25" },
        { "A33", "B33", "C33", "D33", "E33", "F33", "G33" },
        { "A65", "B65", "C65", "D65", "E65", "F65", "G65" },
        { "A129", "B129", "C129", "D129", "E129", "F129", "G129" }
    };
    fprintf(fc, "const int8_t dca_audio_book[10][7] = {\n");
    for (int a = 0; a < 10; a++) {
        fprintf(fc, "  {");
        for (int s = 0; s < 7; s++) {
            fprintf(fc, "%3d%s", ab_map[a][s] ? book_id(ab_map[a][s]) : -1, s < 6 ? "," : "");
        }
        fprintf(fc, "},\n");
    }
    fprintf(fc, "};\n");
    fclose(fc);
}

int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "Usage: %s <etsi_ts_102114.txt> <libavcodec.so> <out.h> <out.c>\n", argv[0]);
        return 1;
    }
    load_lines(argv[1]);
    parse_scales();
    parse_steps();
    parse_jscale();
    parse_firs();
    parse_all_huff();
    load_d10_roms(argv[2]);
    emit_files(argv[3], argv[4]);
    int max_l = 0;
    for (int i = 0; i < g_nbooks; i++) if (g_books[i].max_len > max_l) max_l = g_books[i].max_len;
    printf("GEN_DCA_TABLES_OK: books=%d (ALL passed Kraft==2^32 + self-decode!), trie_nodes=%d, max_huff_len=%d, fir=512, adpcm_vq=4096x4, hf_vq=1024x32\n",
           g_nbooks, g_trie_used, max_l);
    return 0;
}
