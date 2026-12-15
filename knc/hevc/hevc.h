/*
 * knc/hevc/hevc.h -- From-Scratch ITU-T H.265 HEVC Main (8-bit) & Main 10 (10-bit) Decoder.
 *
 * Freestanding C, ZERO libc, ZERO x87, ZERO scalar floats, ZERO external decoder code.
 * Unified uint16_t internal sample representation (bit_depth = 8 or 10) matching our
 * 512-bit KNC MVEX-ASM DSP kernels (knc/asm/mvex_hevc.S).
 */
#ifndef MVEX_HEVC_H
#define MVEX_HEVC_H

#include <stdint.h>
#include <stddef.h>

#define HEVC_MAX_DPB          8
#define HEVC_MAX_REFS         16
#define HEVC_MAX_STRPS        65
#define HEVC_MAX_CTU_W        128  /* up to 4096px @ 32x32 CTU */
#define HEVC_MAX_CTU_H        72   /* up to 2304px @ 32x32 CTU */

/* NAL unit types (ITU-T H.265 Table 7-1) */
enum hevc_nal_type {
    HEVC_NAL_TRAIL_N    = 0,
    HEVC_NAL_TRAIL_R    = 1,
    HEVC_NAL_TSA_N      = 2,
    HEVC_NAL_TSA_R      = 3,
    HEVC_NAL_STSA_N     = 4,
    HEVC_NAL_STSA_R     = 5,
    HEVC_NAL_RADL_N     = 6,
    HEVC_NAL_RADL_R     = 7,
    HEVC_NAL_RASL_N     = 8,
    HEVC_NAL_RASL_R     = 9,
    HEVC_NAL_BLA_W_LP   = 16,
    HEVC_NAL_BLA_W_RADL = 17,
    HEVC_NAL_BLA_N_LP   = 18,
    HEVC_NAL_IDR_W_RADL = 19,
    HEVC_NAL_IDR_N_LP   = 20,
    HEVC_NAL_CRA_NUT    = 21,
    HEVC_NAL_VPS        = 32,
    HEVC_NAL_SPS        = 33,
    HEVC_NAL_PPS        = 34,
    HEVC_NAL_AUD        = 35,
    HEVC_NAL_EOS        = 36,
    HEVC_NAL_EOB        = 37,
    HEVC_NAL_FD         = 38,
    HEVC_NAL_SEI_PREFIX = 39,
    HEVC_NAL_SEI_SUFFIX = 40
};

/* Slice types (Table 7-7) */
enum hevc_slice_type {
    HEVC_SLICE_B = 0,
    HEVC_SLICE_P = 1,
    HEVC_SLICE_I = 2
};

/* Prediction modes */
enum hevc_pred_mode {
    HEVC_MODE_INTER = 0,
    HEVC_MODE_INTRA = 1,
    HEVC_MODE_SKIP  = 2
};

/* Partition modes (Table 7-10) */
enum hevc_part_mode {
    HEVC_PART_2Nx2N = 0,
    HEVC_PART_2NxN  = 1,
    HEVC_PART_Nx2N  = 2,
    HEVC_PART_NxN   = 3,
    HEVC_PART_2NxnU = 4,
    HEVC_PART_2NxnD = 5,
    HEVC_PART_nLx2N = 6,
    HEVC_PART_nRx2N = 7
};

/* Short-term reference picture set */
struct hevc_strps {
    int num_neg;
    int num_pos;
    int delta_poc_neg[HEVC_MAX_REFS];
    int delta_poc_pos[HEVC_MAX_REFS];
    uint8_t used_neg[HEVC_MAX_REFS];
    uint8_t used_pos[HEVC_MAX_REFS];
};

struct hevc_sps {
    int valid;
    int profile_idc;
    int chroma_format_idc;
    int width;
    int height;
    int crop_l, crop_r, crop_t, crop_b;
    int disp_w, disp_h;
    int bit_depth_y;
    int bit_depth_c;
    int qp_bd_offset_y;
    int qp_bd_offset_c;
    int log2_max_poc_lsb;
    int max_dec_pic_buffering;
    int log2_min_cb_size;
    int log2_diff_max_min_cb_size;
    int log2_ctb_size;
    int ctb_size;
    int min_cb_size;
    int log2_min_tb_size;
    int log2_diff_max_min_tb_size;
    int log2_max_tb_size;
    int max_tx_depth_inter;
    int max_tx_depth_intra;
    int scaling_list_enabled;
    int amp_enabled;
    int sao_enabled;
    int pcm_enabled;
    int num_st_rps;
    struct hevc_strps st_rps[HEVC_MAX_STRPS];
    int long_term_ref_pics_present;
    int temporal_mvp_enabled;
    int strong_intra_smoothing_enabled;

    /* Derived picture geometry */
    int ctb_w;      /* ceil(width / ctb_size) */
    int ctb_h;      /* ceil(height / ctb_size) */
    int min_cb_w;   /* width >> log2_min_cb_size */
    int min_cb_h;   /* height >> log2_min_cb_size */
    int min_pu_w;   /* width >> 2 (4x4 motion grid) */
    int min_pu_h;   /* height >> 2 */
    int min_tb_w;   /* width >> log2_min_tb_size */
    int min_tb_h;   /* height >> log2_min_tb_size */
};

struct hevc_pps {
    int valid;
    int pps_id;
    int sps_id;
    int dependent_slice_segments_enabled;
    int output_flag_present;
    int num_extra_slice_header_bits;
    int sign_data_hiding_enabled;
    int cabac_init_present;
    int num_ref_idx_l0_default_active;
    int num_ref_idx_l1_default_active;
    int init_qp_minus26;
    int constrained_intra_pred;
    int transform_skip_enabled;
    int cu_qp_delta_enabled;
    int diff_cu_qp_delta_depth;
    int log2_min_cu_qp_delta_size;
    int cb_qp_offset;
    int cr_qp_offset;
    int slice_chroma_qp_offsets_present;
    int weighted_pred;
    int weighted_bipred;
    int transquant_bypass_enabled;
    int tiles_enabled;
    int entropy_coding_sync_enabled;
    int loop_filter_across_slices_enabled;
    int dbf_control_present;
    int dbf_override_enabled;
    int dbf_disabled;
    int beta_offset;
    int tc_offset;
    int scaling_list_data_present;
    int lists_modification_present;
    int log2_parallel_merge_level;
    int slice_segment_header_extension_present;
};

struct hevc_slice_hdr {
    int nal_type;
    int first_slice_in_pic;
    int no_output_of_prior_pics;
    int pps_id;
    int dependent_slice_segment;
    int slice_segment_addr;
    int slice_type;
    int pic_output_flag;
    int poc_lsb;
    int poc;
    struct hevc_strps rps;
    int temporal_mvp_enabled;
    int sao_luma_flag;
    int sao_chroma_flag;
    int num_ref_idx_l0_active;
    int num_ref_idx_l1_active;
    int cabac_init_flag;
    int mvd_l1_zero_flag;
    int collocated_from_l0;
    int collocated_ref_idx;
    int max_num_merge_cand;
    int slice_qp_y;
    int slice_cb_qp_offset;
    int slice_cr_qp_offset;
    int dbf_disabled;
    int beta_offset;
    int tc_offset;
    int loop_filter_across_slices;

    /* Active L0/L1 DPB slot indices */
    int ref_l0[HEVC_MAX_REFS];
    int ref_l1[HEVC_MAX_REFS];
    int ref_poc_l0[HEVC_MAX_REFS];
    int ref_poc_l1[HEVC_MAX_REFS];
    int header_byte_offset; /* offset in RBSP where CABAC payload begins */
};

/* 4x4 Motion Vector field entry (8 bytes per 4x4 block -> 518 KiB at 4K!) */
struct hevc_mv {
    int16_t x;
    int16_t y;
};

struct hevc_mvf {
    struct hevc_mv mv[2];   /* L0, L1 */
    int8_t  ref_idx[2];     /* -1 = unavailable */
    uint8_t pred_flag;      /* bit 0 = L0, bit 1 = L1 */
    uint8_t is_intra;       /* 1 = intra, 0 = inter */
};

/* Per-CTU SAO parameters (ITU-T H.265 §7.3.8.3) */
struct hevc_sao_ctu {
    uint8_t type_idx[3];    /* 0=none, 1=BO, 2=EO */
    int8_t  offset[3][4];   /* signed SAO offsets */
    uint8_t band_pos[3];    /* 0..31 for BO */
    uint8_t eo_class[3];    /* 0=0deg, 1=90deg, 2=135deg, 3=45deg */
};

/* Decoded Picture Buffer slot (unified uint16_t 64B-aligned planes!) */
struct hevc_pic {
    int       used;
    int       is_ref;
    int       poc;
    uint16_t *y;            /* stride_y * pad_h */
    uint16_t *u;            /* stride_c * (pad_h / 2) */
    uint16_t *v;            /* stride_c * (pad_h / 2) */
    int       stride_y;     /* in uint16_t samples (multiple of 32 -> 64B aligned) */
    int       stride_c;     /* in uint16_t samples (multiple of 32 -> 64B aligned) */
};

/* CABAC arithmetic decoder state (§9.3.2) */
struct hevc_cabac {
    const uint8_t *buf;
    const uint8_t *end;
    uint32_t       ivl_range;
    uint32_t       ivl_offset;
    int            bits_left; /* buffered bits in ivl_offset or byte reader */
    uint8_t        ctx[154];  /* bit 0 = MPS, bits 1..6 = pStateIdx (0..63) */
};

/* Complete self-contained HEVC Decoder instance (one per parallel GOP worker!) */
struct hevc_dec {
    struct hevc_sps       sps;
    struct hevc_pps       pps;
    struct hevc_slice_hdr sh;
    struct hevc_cabac     cabac;

    int nal_len_bytes;      /* 4 for HVCC MKV */
    int prev_poc_msb;
    int prev_poc_lsb;

    /* DPB (up to HEVC_MAX_DPB slots, allocated once in GDDR5 per worker!) */
    struct hevc_pic dpb[HEVC_MAX_DPB];
    int             dpb_count;
    int             cur_dpb_idx;
    struct hevc_pic *cur_pic;

    /* Scratch copy of pre-SAO planes (for exact in-place SAO filtering!) */
    uint16_t *sao_tmp_y;
    uint16_t *sao_tmp_u;
    uint16_t *sao_tmp_v;

    /* Dynamic frame-level side grids (allocated once per worker!) */
    struct hevc_mvf     *mvf;          /* min_pu_w * min_pu_h (4x4 grid) */
    uint8_t             *ct_depth;     /* min_cb_w * min_cb_h (8x8 CU depth) */
    uint8_t             *intra_y;      /* min_pu_w * min_pu_h (4x4 luma intra mode 0..34) */
    uint8_t             *qp_y_tab;     /* min_cb_w * min_cb_h (8x8 luma QP for DBF & QPg) */
    uint8_t             *cbf_y;        /* min_pu_w * min_pu_h (4x4 non-zero TU flag for DBF BS!) */
    uint8_t             *edge_v;       /* (width/4) * (height/4): bit0=CU/PU/TU vert edge, bit1=TU, bit3=PU avail */
    uint8_t             *edge_h;       /* (width/4) * (height/4): bit0=CU/PU/TU horiz edge */
    uint8_t             *tu_avail_y;   /* min_pu_w * min_pu_h: 1 once luma 4x4 TU reconstructed (Stage 2Y) */
    uint8_t             *tu_avail_c;   /* min_pu_w * min_pu_h: 1 once chroma 4x4 TU reconstructed (Stage 2C) */
    uint8_t             *cu_avail;     /* min_cb_w * min_cb_h: 1 once CU decoded */
    struct hevc_sao_ctu *sao_ctu;      /* ctb_w * ctb_h */

    /* Optional 4-thread CTU-row pipeline (NULL = single-thread serial mode) */
    struct hevc_pipe    *pipe;

    /* Current quantization group state */
    int cur_qp_y;
    int cu_qp_delta_coded;
    int qg_x, qg_y;

    /* RBSP scratch buffer (max 2 MiB for 4K IDR!) */
    uint8_t *rbsp_buf;
    size_t   rbsp_cap;

    /* 64B-aligned transform & residual scratch (separate Luma + Chroma for Stage 2Y || Stage 2C!) */
    int16_t  coeff_buf[1024]   __attribute__((aligned(64)));
    int16_t  res_buf[1024]     __attribute__((aligned(64)));
    int16_t  tmp_mc[64 * 72]   __attribute__((aligned(64)));
    int16_t  coeff_buf_c[1024] __attribute__((aligned(64)));
    int16_t  tmp_mc_c[64 * 72] __attribute__((aligned(64)));
};

/* ---- 4-Thread / 2-Core CTU-Row Pipeline (A0:CABAC || B0:Luma || A2:Chroma || B2:DBF+SAO) ---- */
#define HEVC_PIPE_SLOTS    2
#define HEVC_PIPE_MAX_CMDS 24576
#define HEVC_PIPE_MAX_MVFS 4096
#define HEVC_PIPE_MAX_NZ   131072

enum hevc_rcmd_kind {
    RCMD_INTRA_Y    = 1,
    RCMD_INTRA_C    = 2,
    RCMD_INTER      = 3,
    RCMD_IDCT       = 4,
    RCMD_MARK_AVAIL = 5
};

struct hevc_rcmd {
    uint8_t  kind;
    uint8_t  c_idx;
    uint8_t  log2_sz;
    uint8_t  param;   /* intra mode, or IDCT flags (bit0=intra4x4, bit1=tx_skip, bit2=bd10) */
    int16_t  x;
    int16_t  y;
    int16_t  w;       /* INTER/MARK_AVAIL: w; IDCT: nnz_cnt */
    int16_t  h;
    uint32_t aux;     /* INTER: mvf_idx; IDCT: nz_off */
};

struct hevc_nz_entry {
    uint16_t idx;
    int16_t  val;
};

struct hevc_pipe_row {
    uint32_t              num_cmds;
    uint32_t              num_mvfs;
    uint32_t              num_nz;
    struct hevc_rcmd     *cmds;
    struct hevc_mvf      *mvfs;
    struct hevc_nz_entry *nz;
};

struct hevc_pipe {
    struct hevc_pipe_row rows[HEVC_PIPE_SLOTS];
    int                  cur_ry;
    volatile int32_t     cabac_row_done __attribute__((aligned(64)));
    volatile int32_t     recon_y_done   __attribute__((aligned(64)));
    volatile int32_t     recon_c_done   __attribute__((aligned(64)));
    volatile int32_t     filter_done    __attribute__((aligned(64)));
    volatile int32_t     abort_flag     __attribute__((aligned(64)));
};

/* ---- Public API ---- */
/* Compute exact total GDDR5 scratch bytes needed by one hevc_dec for (w, h, dpb_slots) */
size_t hevc_dec_mem_size(int max_w, int max_h, int dpb_slots);

/* Bind pre-allocated 64B-aligned GDDR5 workspace into `dec` (zero malloc!) */
int  hevc_dec_init(struct hevc_dec *dec, void *mem_pool, size_t mem_bytes,
                   int max_w, int max_h, int dpb_slots);
void hevc_dec_reset_gop(struct hevc_dec *dec);

/* Parse hvcC extradata (VPS/SPS/PPS) */
int  hevc_parse_hvcc(struct hevc_dec *dec, const uint8_t *hvcc, size_t hvcc_len);

/* Decode one length-prefixed HVCC access unit (frame). Returns 0 and sets *out_pic on success. */
int  hevc_decode_frame(struct hevc_dec *dec, const uint8_t *pkt, size_t pkt_len,
                       struct hevc_pic **out_pic);

/* Pipelined frame decode API (for 4-thread / 2-core GOP teams) */
size_t hevc_pipe_mem_size(void);
int    hevc_pipe_init(struct hevc_pipe *pipe, void *mem, size_t bytes);
int    hevc_decode_frame_begin(struct hevc_dec *dec, const uint8_t *pkt, size_t pkt_len);
void   hevc_pipe_run_recon_y(struct hevc_dec *dec);
void   hevc_pipe_run_recon_c(struct hevc_dec *dec);
void   hevc_pipe_run_filter(struct hevc_dec *dec);
void   hevc_pad_pic_borders(struct hevc_pic *pic, int w, int h);

/* ---- Internal module hooks ---- */
size_t hevc_ebsp_to_rbsp(const uint8_t *in, size_t len, uint8_t *out, size_t out_cap);
int    hevc_parse_sps_rbsp(struct hevc_sps *sps, const uint8_t *rbsp, size_t len);
int    hevc_parse_pps_rbsp(struct hevc_pps *pps, const uint8_t *rbsp, size_t len);
int    hevc_parse_slice_header(struct hevc_dec *dec, int nal_type,
                               const uint8_t *rbsp, size_t len);

void   hevc_cabac_init(struct hevc_cabac *c, const uint8_t *buf, const uint8_t *end,
                       int slice_type, int slice_qp_y, int cabac_init_flag);
int    hevc_cabac_decode_lps(struct hevc_cabac *c, int ctx_idx, uint32_t range_sh,
                             uint32_t lps_range, uint32_t pstate, uint32_t mps);

/* Compact L1i-friendly inlined CABAC MPS fast path (cold LPS renorm lives out-of-line!) */
#include "hevc_tables.h"

static inline int hevc_cabac_decode_bin(struct hevc_cabac *c, int ctx_idx) {
    uint8_t  state_mps = c->ctx[ctx_idx];
    uint32_t pstate    = (uint32_t)(state_mps >> 1);
    uint32_t mps       = (uint32_t)(state_mps & 1U);

    uint32_t range     = c->ivl_range;
    uint32_t lps_range = (uint32_t)hevc_range_tab_lps[pstate][(range >> 6) & 3U];
    range             -= lps_range;
    uint32_t range_sh  = range << 8;
    uint32_t offset    = c->ivl_offset;

    if (__builtin_expect(offset >= range_sh, 0)) {
        return hevc_cabac_decode_lps(c, ctx_idx, range_sh, lps_range, pstate, mps);
    }
    pstate = (uint32_t)hevc_trans_idx_mps[pstate];
    c->ctx[ctx_idx] = (uint8_t)((pstate << 1) | mps);
    if (__builtin_expect(range < 256U, 0)) {
        range  <<= 1;
        offset <<= 1;
        int bl = c->bits_left - 1;
        if (bl == 0) {
            offset |= (c->buf < c->end) ? (uint32_t)(*c->buf++) : 0U;
            bl = 8;
        }
        c->bits_left  = bl;
        c->ivl_offset = offset;
    }
    c->ivl_range = range;
    return (int)mps;
}

static inline int hevc_cabac_decode_bypass(struct hevc_cabac *c) {
    uint32_t offset = c->ivl_offset << 1;
    int bl = c->bits_left - 1;
    if (bl == 0) {
        offset |= (c->buf < c->end) ? (uint32_t)(*c->buf++) : 0U;
        bl = 8;
    }
    c->bits_left = bl;
    uint32_t range_sh = c->ivl_range << 8;
    if (offset >= range_sh) {
        c->ivl_offset = offset - range_sh;
        return 1;
    }
    c->ivl_offset = offset;
    return 0;
}

static inline uint32_t hevc_cabac_decode_bypass_bins(struct hevc_cabac *c, int n) {
    uint32_t v = 0;
    uint32_t offset = c->ivl_offset;
    uint32_t range_sh = c->ivl_range << 8;
    int bl = c->bits_left;
    for (int i = 0; i < n; i++) {
        offset <<= 1;
        if (--bl == 0) {
            offset |= (c->buf < c->end) ? (uint32_t)(*c->buf++) : 0U;
            bl = 8;
        }
        v <<= 1;
        if (offset >= range_sh) {
            offset -= range_sh;
            v |= 1U;
        }
    }
    c->ivl_offset = offset;
    c->bits_left  = bl;
    return v;
}

static inline int hevc_cabac_decode_terminate(struct hevc_cabac *c) {
    uint32_t range = c->ivl_range - 2U;
    uint32_t range_sh = range << 8;
    if (c->ivl_offset >= range_sh) {
        c->ivl_range = range;
        return 1;
    }
    if (range < 256U) {
        range <<= 1;
        c->ivl_offset <<= 1;
        if (--c->bits_left == 0) {
            c->ivl_offset |= (c->buf < c->end) ? (uint32_t)(*c->buf++) : 0U;
            c->bits_left = 8;
        }
    }
    c->ivl_range = range;
    return 0;
}

void   hevc_derive_merge_mv(struct hevc_dec *dec, int xCb, int yCb, int nCbS,
                            int xPb, int yPb, int nPbW, int nPbH, int part_idx,
                            int merge_idx, struct hevc_mvf *out_mvf);
void   hevc_derive_amvp_mv(struct hevc_dec *dec, int xPb, int yPb, int nPbW, int nPbH,
                           int list, int ref_idx, int mvp_flag, struct hevc_mv *out_mvp);

int    hevc_decode_slice_data(struct hevc_dec *dec);

/* DSP functions (C reference + 512-bit MVEX acceleration hooks) */
void   hevc_intra_pred_luma(struct hevc_dec *dec, int x0, int y0, int log2_sz, int mode);
void   hevc_intra_pred_chroma(struct hevc_dec *dec, int c_idx, int x0, int y0, int log2_sz, int mode);
void   hevc_inter_pred_pu(struct hevc_dec *dec, int xPb, int yPb, int nPbW, int nPbH,
                          const struct hevc_mvf *mvf);
void   hevc_inter_pred_luma(struct hevc_dec *dec, int xPb, int yPb, int nPbW, int nPbH,
                            const struct hevc_mvf *mvf);
void   hevc_inter_pred_chroma(struct hevc_dec *dec, int xPb, int yPb, int nPbW, int nPbH,
                              const struct hevc_mvf *mvf);
void   hevc_idct_add(uint16_t *dst, int stride, int16_t *coeffs, int log2_sz,
                     int is_intra_luma_4x4, int transform_skip, int bd);
void   hevc_deblock_frame(struct hevc_dec *dec);
void   hevc_deblock_ctu_row(struct hevc_dec *dec, int cy);
void   hevc_sao_frame(struct hevc_dec *dec);
void   hevc_sao_ctu_row(struct hevc_dec *dec, int ry);

#endif /* MVEX_HEVC_H */
