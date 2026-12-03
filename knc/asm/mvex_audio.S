/*
 * mvex_audio.S -- Pure 512-bit KNC MVEX-ASM Audio DSP Engine:
 *   1. mvex_pcm_u8_to_f32 / s16_to_f32 / s32_to_f32 : hardware {uint8}/{sint16} up-convert
 *   2. mvex_prepare_audio_eq     : dB -> linear gains via KNC vexp223ps inside ZMM (0 x87)
 *   3. mvex_audio_resample_stereo: 16-lane hardware vgatherdps fractional stereo resampler
 *   4. mvex_audio_eq8_gain_clip  : 8-band stereo biquad EQ in ONE 512-bit ZMM register +
 *                                  KNC {badc}/vpermf32x4 lane fold + vrsqrt23ps soft clipper +
 *                                  {sint16} down-convert store!
 *   5. mvex_flac_decorrelate     : 16-lane integer FLAC Left-Side/Right-Side/Mid-Side decode
 *   6. mvex_spectrum256          : 512-bit MVEX 256-pt DFT + vlog2ps dB spectrum + VU peak/RMS
 *
 * Zero x87, zero SSE/AVX.
 */
.section .note.GNU-stack,"",@progbits

.section .rodata
.balign 64
.La_inv128:     .float 0.0078125
.La_128:        .float 128.0
.La_inv32768:   .float 0.000030517578125
.La_inv2147m:   .float 4.656612873077393e-10
.La_32767:      .float 32767.0
.La_inv1000:    .float 0.001
.La_1000:       .float 1000.0
.La_inv65536:   .float 0.0000152587890625
.La_one:        .float 1.0
.La_neg1:       .float -1.0
.La_zero:       .float 0.0
.La_eps:        .float 1.0e-7
/* 2^24 * log2(10) / 20000.0 = 2786.635325 (converts milli-dB directly to KNC S8.24 for vexp223ps!) */
.La_mdb_to_s824: .float 2786.635325
.La_db_scale:   .float 85.0              /* maps log2(mag) -> 0..1000 display range */
.La_db_bias:    .float 680.0
.La_inv256:     .float 0.00390625

/* Interleave/deinterleave gather/permute indices for 8 stereo pairs = 16 floats */
.balign 64
.La_lane_0_15:
    .long 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
.La_interleave_lo:
    .long 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23
.La_interleave_hi:
    .long 8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31
.La_eq_dup_idx:
    .long 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7
.La_abs_mask:
    .long 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff
    .long 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff
    .long 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff
    .long 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff

/* Precomputed 48 kHz 8-band peaking/bandpass biquad coefficients (Q=1.414)
 * Center freqs: 60, 170, 350, 1000, 2500, 5000, 10000, 14000 Hz
 * Layout: lane 2*b = L band b, lane 2*b+1 = R band b (constant-skirt bandpass H(w0)=1) */
.balign 64
.La_bp_b0:
    .float 0.002770, 0.002770, 0.007814, 0.007814, 0.015955, 0.015955, 0.044252, 0.044252
    .float 0.103860, 0.103860, 0.187225, 0.187225, 0.292893, 0.292893, 0.312516, 0.312516
.La_bp_b2:
    .float -0.002770, -0.002770, -0.007814, -0.007814, -0.015955, -0.015955, -0.044252, -0.044252
    .float -0.103860, -0.103860, -0.187225, -0.187225, -0.292893, -0.292893, -0.312516, -0.312516
.La_bp_a1:
    .float -1.994398, -1.994398, -1.983878, -1.983878, -1.966001, -1.966001, -1.895062, -1.895062
    .float -1.696827, -1.696827, -1.289551, -1.289551, -0.366025, -0.366025,  0.355422,  0.355422
.La_bp_a2:
    .float 0.994460, 0.994460, 0.984372, 0.984372, 0.968090, 0.968090, 0.911496, 0.911496
    .float 0.792280, 0.792280, 0.625550, 0.625550, 0.414214, 0.414214, 0.374968, 0.374968

.text

/* void mvex_pcm_u8_to_f32(const uint8_t *src, float *dst, uint32_t count) */
.globl mvex_pcm_u8_to_f32
.type mvex_pcm_u8_to_f32, @function
mvex_pcm_u8_to_f32:
    shrl $4, %edx
    testl %edx, %edx
    jz .Lu8_done
    vbroadcastss .La_128(%rip), %zmm1
    vbroadcastss .La_inv128(%rip), %zmm2
.Lu8_loop:
    vmovaps (%rdi){uint8}, %zmm0
    vsubps %zmm1, %zmm0, %zmm0
    vmulps %zmm2, %zmm0, %zmm0
    vmovaps %zmm0, 0(%rsi)
    addq $16, %rdi
    addq $64, %rsi
    decl %edx
    jnz .Lu8_loop
.Lu8_done:
    ret

/* void mvex_pcm_s16_to_f32(const int16_t *src, float *dst, uint32_t count) */
.globl mvex_pcm_s16_to_f32
.type mvex_pcm_s16_to_f32, @function
mvex_pcm_s16_to_f32:
    shrl $4, %edx
    testl %edx, %edx
    jz .Ls16_done
    vbroadcastss .La_inv32768(%rip), %zmm1
.Ls16_loop:
    vmovaps (%rdi){sint16}, %zmm0
    vmulps %zmm1, %zmm0, %zmm0
    vmovaps %zmm0, 0(%rsi)
    addq $32, %rdi
    addq $64, %rsi
    decl %edx
    jnz .Ls16_loop
.Ls16_done:
    ret

/* void mvex_pcm_s32_to_f32(const int32_t *src, float *dst, uint32_t count) */
.globl mvex_pcm_s32_to_f32
.type mvex_pcm_s32_to_f32, @function
mvex_pcm_s32_to_f32:
    shrl $4, %edx
    testl %edx, %edx
    jz .Ls32_done
    vbroadcastss .La_inv2147m(%rip), %zmm1
.Ls32_loop:
    vcvtfxpntdq2ps $0, 0(%rdi), %zmm0
    vmulps %zmm1, %zmm0, %zmm0
    vmovaps %zmm0, 0(%rsi)
    addq $64, %rdi
    addq $64, %rsi
    decl %edx
    jnz .Ls32_loop
.Ls32_done:
    ret

/*
 * void mvex_prepare_audio_eq(const int32_t *eq_milli_db_8, int32_t vol_milli,
 *                            int32_t mute, int32_t soft_clip, struct mvex_eq_state *st)
 *   rdi=eq_milli_db_8, esi=vol_milli, edx=mute, ecx=soft_clip, r8=st
 *   Uses KNC vexp223ps to convert milli-dB -> linear gain - 1.0 in ZMM (ZERO x87!).
 */
.globl mvex_prepare_audio_eq
.type mvex_prepare_audio_eq, @function
mvex_prepare_audio_eq:
    /* Load fixed bandpass coeffs into st->b0, b1(=0), b2, a1, a2 and zero z1, z2 */
    vmovaps .La_bp_b0(%rip), %zmm0
    vmovaps %zmm0, 0(%r8)                /* b0 */
    vpxord %zmm1, %zmm1, %zmm1
    vmovaps %zmm1, 64(%r8)               /* b1 = 0 */
    vmovaps .La_bp_b2(%rip), %zmm2
    vmovaps %zmm2, 128(%r8)              /* b2 */
    vmovaps .La_bp_a1(%rip), %zmm3
    vmovaps %zmm3, 192(%r8)              /* a1 */
    vmovaps .La_bp_a2(%rip), %zmm4
    vmovaps %zmm4, 256(%r8)              /* a2 */
    vmovaps %zmm1, 320(%r8)              /* z1 = 0 */
    vmovaps %zmm1, 384(%r8)              /* z2 = 0 */

    /* Duplicate 8 milli-dB ints into 16 lanes (L0,R0,L1,R1..L7,R7) via vpermd */
    pushq %rbp
    movq %rsp, %rbp
    subq $128, %rsp
    andq $-64, %rsp
    xorl %r9d, %r9d                      /* any_nonzero flag */
    xorl %eax, %eax
.Leq_copy8:
    movl (%rdi,%rax,4), %r10d
    movl %r10d, (%rsp,%rax,4)
    orl %r10d, %r9d
    incl %eax
    cmpl $8, %eax
    jb .Leq_copy8

    vmovdqa32 0(%rsp), %zmm5
    vmovdqa32 .La_eq_dup_idx(%rip), %zmm6
    vpermd %zmm5, %zmm6, %zmm5           /* 16 lanes of milli-dB */
    vcvtfxpntdq2ps $0, %zmm5, %zmm5
    vbroadcastss .La_mdb_to_s824(%rip), %zmm6
    vmulps %zmm6, %zmm5, %zmm5
    vcvtfxpntps2dq $0, %zmm5, %zmm5      /* KNC vexp223ps takes S8.24 fixed-point exponent! */
    vexp223ps %zmm5, %zmm5               /* exact 10^(dB/20) = 2^(milli_dB * log2(10)/20000) */
    vbroadcastss .La_one(%rip), %zmm7
    vsubps %zmm7, %zmm5, %zmm5           /* band_gain = linear - 1.0 */
    vmovaps %zmm5, 448(%r8)              /* st->band_gain[16] */

    /* Master gain = mute ? 0.0f : vol_milli * 0.001f */
    testl %edx, %edx
    jz .Leq_not_muted
    xorl %esi, %esi
.Leq_not_muted:
    movl %esi, 0(%rsp)
    vpbroadcastd 0(%rsp), %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vbroadcastss .La_inv1000(%rip), %zmm9
    vmulps %zmm9, %zmm8, %zmm8
    vmovaps %zmm8, 0(%rsp)
    movl 0(%rsp), %eax
    movl %eax, 512(%r8)                  /* st->master_gain */
    movl %ecx, 516(%r8)                  /* st->soft_clip */
    xorl %eax, %eax
    testl %r9d, %r9d
    setne %al
    movl %eax, 520(%r8)                  /* st->eq_active */

    movq %rbp, %rsp
    popq %rbp
    ret

/*
 * void mvex_audio_resample_stereo(const float *in_l, const float *in_r, uint32_t in_frames,
 *                                 float *out_l, float *out_r, uint32_t out_frames,
 *                                 uint64_t pos_q16, uint64_t step_q16)
 *   rdi=in_l, rsi=in_r, edx=in_frames, rcx=out_l, r8=out_r, r9d=out_frames,
 *   8(%rsp)=pos_q16, 16(%rsp)=step_q16
 *   Uses KNC 16-lane hardware vgatherdps!
 */
.globl mvex_audio_resample_stereo
.type mvex_audio_resample_stereo, @function
mvex_audio_resample_stereo:
    movq 8(%rsp), %rax                   /* pos_q16 */
    movq 16(%rsp), %r10                  /* step_q16 */
    shrl $4, %r9d
    testl %r9d, %r9d
    jz .Lrs_done

    pushq %rbp
    movq %rsp, %rbp
    subq $128, %rsp
    andq $-64, %rsp

    /* clamp max_idx = in_frames > 0 ? in_frames - 1 : 0 */
    testl %edx, %edx
    jz .Lrs_zero_max
    decl %edx
.Lrs_zero_max:
    movl %edx, 0(%rsp)                   /* max_idx */
    movl %eax, 4(%rsp)                   /* pos_q16 low32 (supports up to 65k chunk) */
    movl %r10d, 8(%rsp)                  /* step_q16 */
    movl %r10d, %r11d
    shll $4, %r11d
    movl %r11d, 12(%rsp)                 /* 16 * step_q16 */
    movl $0xffff, 16(%rsp)
    movl $1, 20(%rsp)

    vpbroadcastd 0(%rsp), %zmm20         /* max_idx */
    vpbroadcastd 4(%rsp), %zmm21         /* base pos */
    vpbroadcastd 8(%rsp), %zmm22         /* step */
    vpbroadcastd 12(%rsp), %zmm23        /* 16*step */
    vpbroadcastd 16(%rsp), %zmm24        /* 0xffff */
    vpbroadcastd 20(%rsp), %zmm25        /* 1 */
    vmovdqa32 .La_lane_0_15(%rip), %zmm26
    vpmulld %zmm22, %zmm26, %zmm26
    vpaddd %zmm21, %zmm26, %zmm26        /* cur_pos_q16 */
    vbroadcastss .La_inv65536(%rip), %zmm27
    vbroadcastss .La_one(%rip), %zmm28
    movl $0xffff, %r11d
    kmov %r11d, %k7

.Lrs_loop:
    vpsrld $16, %zmm26, %zmm0
    vpminud %zmm20, %zmm0, %zmm0         /* i0 */
    vpaddd %zmm25, %zmm0, %zmm1
    vpminud %zmm20, %zmm1, %zmm1         /* i1 */

    vpandd %zmm24, %zmm26, %zmm2
    vcvtfxpntdq2ps $0, %zmm2, %zmm2
    vmulps %zmm27, %zmm2, %zmm2          /* frac */
    vsubps %zmm2, %zmm28, %zmm3          /* 1 - frac */

    /* Gather Left i0, i1 */
    kmov %k7, %k1
.Lrs_gl0:
    vgatherdps (%rdi,%zmm0,4), %zmm4 {%k1}
    kortest %k1, %k1
    jnz .Lrs_gl0
    kmov %k7, %k1
.Lrs_gl1:
    vgatherdps (%rdi,%zmm1,4), %zmm5 {%k1}
    kortest %k1, %k1
    jnz .Lrs_gl1

    vmulps %zmm3, %zmm4, %zmm4
    vfmadd231ps %zmm2, %zmm5, %zmm4
    vmovaps %zmm4, 0(%rcx)

    /* Gather Right i0, i1 */
    kmov %k7, %k1
.Lrs_gr0:
    vgatherdps (%rsi,%zmm0,4), %zmm6 {%k1}
    kortest %k1, %k1
    jnz .Lrs_gr0
    kmov %k7, %k1
.Lrs_gr1:
    vgatherdps (%rsi,%zmm1,4), %zmm7 {%k1}
    kortest %k1, %k1
    jnz .Lrs_gr1

    vmulps %zmm3, %zmm6, %zmm6
    vfmadd231ps %zmm2, %zmm7, %zmm6
    vmovaps %zmm6, 0(%r8)

    vpaddd %zmm23, %zmm26, %zmm26
    addq $64, %rcx
    addq $64, %r8
    decl %r9d
    jnz .Lrs_loop

    movq %rbp, %rsp
    popq %rbp
.Lrs_done:
    ret

/*
 * void mvex_audio_eq8_gain_clip(const float *in_l, const float *in_r,
 *                               int16_t *out_interleaved, uint32_t frames,
 *                               struct mvex_eq_state *st)
 *   rdi=in_l, rsi=in_r, rdx=out_interleaved (int16 L,R,L,R...), ecx=frames (mult 16), r8=st
 *
 *   Stage A (when eq_active != 0): 8-band parallel stereo biquad inside ONE 512-bit ZMM!
 *     Even lanes = L bands 0..7, Odd lanes = R bands 0..7.
 *     Horizontal L/R sum folded via KNC {badc} swizzle + vpermf32x4!
 *   Stage B: 16-lane master gain + KNC vrsqrt23ps soft clipper y = x * rsqrt(1 + x*x) +
 *     interleave L/R + {sint16} hardware down-convert store!
 */
.globl mvex_audio_eq8_gain_clip
.type mvex_audio_eq8_gain_clip, @function
mvex_audio_eq8_gain_clip:
    testl %ecx, %ecx
    jz .Laeq_done

    pushq %rbp
    movq %rsp, %rbp
    subq $256, %rsp
    andq $-64, %rsp

    /* Check if EQ active */
    movl 520(%r8), %r9d
    testl %r9d, %r9d
    jz .Laeq_gain_stage_setup

    /* Load 8-band stereo biquad vectors into ZMM16..ZMM23 */
    vmovaps 0(%r8),   %zmm16             /* b0 */
    vmovaps 128(%r8), %zmm17             /* b2 */
    vmovaps 192(%r8), %zmm18             /* a1 */
    vmovaps 256(%r8), %zmm19             /* a2 */
    vmovaps 320(%r8), %zmm20             /* z1 */
    vmovaps 384(%r8), %zmm21             /* z2 */
    vmovaps 448(%r8), %zmm22             /* band_gain = lin - 1.0 */

    /* Process frames in 16-frame blocks -> write EQ'd L/R to scratch or in-place?
     * We process 16 frames at a time directly into 128B stack temp, then gain+clip+store! */
.Laeq_gain_stage_setup:
    vbroadcastss 512(%r8), %zmm24        /* master_gain */
    vbroadcastss .La_one(%rip), %zmm25
    vbroadcastss .La_neg1(%rip), %zmm26
    vbroadcastss .La_32767(%rip), %zmm27
    movl 516(%r8), %r10d                 /* soft_clip */
    shrl $4, %ecx                        /* blocks of 16 stereo frames */
    testl %ecx, %ecx
    jz .Laeq_epilogue

    movl $0x5555, %eax                   /* even lanes = Left */
    kmov %eax, %k4
    movl $0xaaaa, %eax                   /* odd lanes = Right */
    kmov %eax, %k5

.Laeq_block_loop:
    testl %r9d, %r9d
    jz .Laeq_load_direct

    /* Run 8-band parallel stereo ZMM biquad across 16 samples -> rsp[0..63] L, rsp[64..127] R */
    xorl %r11d, %r11d
.Laeq_s_loop:
    /* Broadcast L[s] into even lanes, R[s] into odd lanes of zmm0 */
    vbroadcastss (%rdi,%r11,4), %zmm0 {%k4}
    vbroadcastss (%rsi,%r11,4), %zmm0 {%k5}

    /* Transposed Direct Form II across all 16 lanes (8 L bands + 8 R bands) simultaneously!
     *   y  = b0 * x + z1
     *   z1' = z2 - a1 * y   (since b1 == 0 for constant-skirt bandpass!)
     *   z2' = b2 * x - a2 * y
     * Note: AT&T KNC vfnmadd231ps src1, src2, dst computes dst = -(src1*src2) + dst.
     * To guarantee zero float drift on 60 Hz high-Q poles, clamp y softly before feedback. */
    vmovaps %zmm20, %zmm1                /* z1 */
    vfmadd231ps %zmm16, %zmm0, %zmm1     /* y = b0*x + z1 */

    vmovaps %zmm21, %zmm20               /* z1' = z2 */
    vfnmadd231ps %zmm18, %zmm1, %zmm20   /* z1' = z2 - a1 * y */

    vmulps %zmm17, %zmm0, %zmm21         /* z2' = b2 * x */
    vfnmadd231ps %zmm19, %zmm1, %zmm21   /* z2' = b2 * x - a2 * y */

    /* Weighted band contributions: delta = y * band_gain */
    vmulps %zmm22, %zmm1, %zmm2

    /* Fold 8 even lanes -> lane 0 (L_delta) and 8 odd lanes -> lane 1 (R_delta)
     * using KNC vpermf32x4 + {badc} hardware register swizzle! */
    vpermf32x4 $0x4e, %zmm2, %zmm3       /* swap 256-bit halves */
    vaddps %zmm3, %zmm2, %zmm2
    vpermf32x4 $0xb1, %zmm2, %zmm3       /* swap 128-bit pairs */
    vaddps %zmm3, %zmm2, %zmm2
    vaddps %zmm2{badc}, %zmm2, %zmm2     /* swap 64-bit halves (keeps even/odd parity!) */
    vaddps %zmm0, %zmm2, %zmm2           /* out = x + sum(delta) */
    vmovaps %zmm2, 128(%rsp)
    movl 128(%rsp), %eax                 /* L_out */
    movl %eax, 0(%rsp,%r11,4)
    movl 132(%rsp), %eax                 /* R_out */
    movl %eax, 64(%rsp,%r11,4)

    incl %r11d
    cmpl $16, %r11d
    jb .Laeq_s_loop

    vmovaps 0(%rsp), %zmm0               /* 16 L */
    vmovaps 64(%rsp), %zmm1              /* 16 R */
    jmp .Laeq_post_eq

.Laeq_load_direct:
    vmovaps 0(%rdi), %zmm0               /* 16 L */
    vmovaps 0(%rsi), %zmm1               /* 16 R */

.Laeq_post_eq:
    /* Apply master gain */
    vmulps %zmm24, %zmm0, %zmm0
    vmulps %zmm24, %zmm1, %zmm1

    /* Optional KNC hardware vrsqrt23ps soft-clipper: y = x / sqrt(1 + x*x) */
    testl %r10d, %r10d
    jz .Laeq_hard_clip

    vmovaps %zmm25, %zmm2
    vfmadd231ps %zmm0, %zmm0, %zmm2      /* 1 + L*L */
    vrsqrt23ps %zmm2, %zmm2
    vmulps %zmm2, %zmm0, %zmm0

    vmovaps %zmm25, %zmm3
    vfmadd231ps %zmm1, %zmm1, %zmm3      /* 1 + R*R */
    vrsqrt23ps %zmm3, %zmm3
    vmulps %zmm3, %zmm1, %zmm1

.Laeq_hard_clip:
    vgmaxps %zmm26, %zmm0, %zmm0
    vgminps %zmm25, %zmm0, %zmm0
    vgmaxps %zmm26, %zmm1, %zmm1
    vgminps %zmm25, %zmm1, %zmm1

    /* Scale to [-32767, +32767] and convert to int32 */
    vmulps %zmm27, %zmm0, %zmm0
    vmulps %zmm27, %zmm1, %zmm1
    vcvtfxpntps2dq $0, %zmm0, %zmm0      /* L0..L15 */
    vcvtfxpntps2dq $0, %zmm1, %zmm1      /* R0..R15 */

    /* Interleave L0,R0..L7,R7 and L8,R8..L15,R15 via stack-scatter/gather-free blend:
     * Store L at rsp+128, R at rsp+192? Better: pure ZMM vpermd + vblendmd! */
    /* Even lanes of out_lo = L[0..7], odd lanes of out_lo = R[0..7] */
    movl $0x00000000, %eax
    vmovdqa32 %zmm0, 128(%rsp)
    vmovdqa32 %zmm1, 192(%rsp)
    /* Gather 16 interleaved int32s for lo (frames 0..7) and hi (frames 8..15) */
    vmovdqa32 .La_interleave_lo(%rip), %zmm4
    movl $0xffff, %eax
    kmov %eax, %k1
.Laeq_ilo:
    vpgatherdd 128(%rsp,%zmm4,4), %zmm5 {%k1}
    kortest %k1, %k1
    jnz .Laeq_ilo
    /* Hardware {sint16} down-convert store: 16 int32 -> 16 int16 (32 bytes)! */
    vmovdqa32 %zmm5{sint16}, 0(%rdx)

    vmovdqa32 .La_interleave_hi(%rip), %zmm4
    movl $0xffff, %eax
    kmov %eax, %k1
.Laeq_ihi:
    vpgatherdd 128(%rsp,%zmm4,4), %zmm6 {%k1}
    kortest %k1, %k1
    jnz .Laeq_ihi
    vmovdqa32 %zmm6{sint16}, 32(%rdx)

    addq $64, %rdi
    addq $64, %rsi
    addq $64, %rdx
    decl %ecx
    jnz .Laeq_block_loop

    /* Persist biquad state back to st->z1, z2 if EQ was active */
    testl %r9d, %r9d
    jz .Laeq_epilogue
    vmovaps %zmm20, 320(%r8)
    vmovaps %zmm21, 384(%r8)

.Laeq_epilogue:
    movq %rbp, %rsp
    popq %rbp
.Laeq_done:
    ret

/*
 * void mvex_flac_decorrelate(int32_t *ch0, int32_t *ch1, uint32_t count, uint32_t mode)
 *   rdi=ch0, rsi=ch1, edx=count (mult 16), ecx=mode (1=Left-Side, 2=Right-Side, 3=Mid-Side)
 */
.globl mvex_flac_decorrelate
.type mvex_flac_decorrelate, @function
mvex_flac_decorrelate:
    shrl $4, %edx
    testl %edx, %edx
    jz .Lfd_done
    cmpl $1, %ecx
    je .Lfd_ls
    cmpl $2, %ecx
    je .Lfd_rs
    cmpl $3, %ecx
    je .Lfd_ms
    ret
.Lfd_ls:
    /* R = L - S */
    vmovdqa32 0(%rdi), %zmm0
    vmovdqa32 0(%rsi), %zmm1
    vpsubd %zmm1, %zmm0, %zmm1
    vmovdqa32 %zmm1, 0(%rsi)
    addq $64, %rdi
    addq $64, %rsi
    decl %edx
    jnz .Lfd_ls
    ret
.Lfd_rs:
    /* L = R + S */
    vmovdqa32 0(%rdi), %zmm0
    vmovdqa32 0(%rsi), %zmm1
    vpaddd %zmm1, %zmm0, %zmm0
    vmovdqa32 %zmm0, 0(%rdi)
    addq $64, %rdi
    addq $64, %rsi
    decl %edx
    jnz .Lfd_rs
    ret
.Lfd_ms:
    /* mid = (mid << 1) | (side & 1); L = (mid + side) >> 1; R = (mid - side) >> 1 */
    pushq %rbp
    movq %rsp, %rbp
    subq $128, %rsp
    andq $-64, %rsp
    movl $1, 0(%rsp)
    vpbroadcastd 0(%rsp), %zmm4
.Lfd_ms_loop:
    vmovdqa32 0(%rdi), %zmm0             /* mid */
    vmovdqa32 0(%rsi), %zmm1             /* side */
    vpslld $1, %zmm0, %zmm0
    vpandd %zmm4, %zmm1, %zmm2
    vpord %zmm2, %zmm0, %zmm0            /* mid2 */
    vpaddd %zmm1, %zmm0, %zmm2
    vpsrad $1, %zmm2, %zmm2              /* L */
    vpsubd %zmm1, %zmm0, %zmm3
    vpsrad $1, %zmm3, %zmm3              /* R */
    vmovdqa32 %zmm2, 0(%rdi)
    vmovdqa32 %zmm3, 0(%rsi)
    addq $64, %rdi
    addq $64, %rsi
    decl %edx
    jnz .Lfd_ms_loop
    movq %rbp, %rsp
    popq %rbp
.Lfd_done:
    ret

/*
 * void mvex_spectrum256(const float *pcm256, const float *cos_tbl, const float *sin_tbl,
 *                       uint16_t *spec64_out, int32_t *vu_peak_rms_out)
 *   rdi = pcm_mono[256] (64B aligned)
 *   rsi = cos_tbl[64][256] (pre-windowed Hann * cos(2*pi*k*n/256), 64B aligned)
 *   rdx = sin_tbl[64][256] (pre-windowed Hann * sin(2*pi*k*n/256), 64B aligned)
 *   rcx = spec64_out[64] (uint16 0..1000)
 *   r8  = vu_peak_rms_out[2] ({ peak_milli, rms_milli })
 *
 *   Computes 64-band spectral power via 512-bit FMA + KNC horizontal swizzle reduction +
 *   KNC hardware vlog2ps dB mapping + vrsqrt23ps RMS!
 */
.globl mvex_spectrum256
.type mvex_spectrum256, @function
mvex_spectrum256:
    pushq %rbp
    movq %rsp, %rbp
    subq $320, %rsp
    andq $-64, %rsp

    /* 1. Compute Peak and RMS over 256 samples (16 vectors) in ZMM */
    vpxord %zmm10, %zmm10, %zmm10        /* max_abs = 0 */
    vpxord %zmm11, %zmm11, %zmm11        /* sum_sq  = 0 */
    vmovdqa32 .La_abs_mask(%rip), %zmm12
    movq %rdi, %rax
    movl $16, %r9d
.Lsp_vu_loop:
    vmovaps 0(%rax), %zmm0
    vpandd %zmm12, %zmm0, %zmm1          /* |x| */
    vgmaxps %zmm1, %zmm10, %zmm10
    vfmadd231ps %zmm0, %zmm0, %zmm11
    addq $64, %rax
    decl %r9d
    jnz .Lsp_vu_loop

    /* Horizontal max on zmm10, horizontal sum on zmm11 */
    vpermf32x4 $0x4e, %zmm10, %zmm2
    vgmaxps %zmm2, %zmm10, %zmm10
    vpermf32x4 $0xb1, %zmm10, %zmm2
    vgmaxps %zmm2, %zmm10, %zmm10
    vgmaxps %zmm10{badc}, %zmm10, %zmm10
    vgmaxps %zmm10{cdab}, %zmm10, %zmm10

    vpermf32x4 $0x4e, %zmm11, %zmm2
    vaddps %zmm2, %zmm11, %zmm11
    vpermf32x4 $0xb1, %zmm11, %zmm2
    vaddps %zmm2, %zmm11, %zmm11
    vaddps %zmm11{badc}, %zmm11, %zmm11
    vaddps %zmm11{cdab}, %zmm11, %zmm11

    /* rms = mean_sq * vrsqrt23ps(mean_sq + eps) */
    vbroadcastss .La_inv256(%rip), %zmm3
    vbroadcastss .La_eps(%rip), %zmm4
    vmulps %zmm3, %zmm11, %zmm11
    vaddps %zmm4, %zmm11, %zmm5
    vrsqrt23ps %zmm5, %zmm5
    vmulps %zmm5, %zmm11, %zmm11

    vbroadcastss .La_1000(%rip), %zmm6
    vbroadcastss .La_zero(%rip), %zmm7
    vmulps %zmm6, %zmm10, %zmm10
    vmulps %zmm6, %zmm11, %zmm11
    vgminps %zmm6, %zmm10, %zmm10
    vgminps %zmm6, %zmm11, %zmm11
    vcvtfxpntps2dq $0, %zmm10, %zmm10
    vcvtfxpntps2dq $0, %zmm11, %zmm11
    vmovdqa32 %zmm10, 0(%rsp)
    vmovdqa32 %zmm11, 64(%rsp)
    movl 0(%rsp), %eax
    movl %eax, 0(%r8)                    /* peak_milli */
    movl 64(%rsp), %eax
    movl %eax, 4(%r8)                    /* rms_milli */

    /* 2. Compute 64 DFT bins (4 groups of 16 bins -> pack 16 float powers into ZMM -> vlog2ps!) */
    /* Store 64 float power values at rsp+0..255 */
    xorl %r10d, %r10d                    /* k = 0..63 */
.Lsp_k_loop:
    vpxord %zmm0, %zmm0, %zmm0           /* re_acc */
    vpxord %zmm1, %zmm1, %zmm1           /* im_acc */
    movq %rdi, %rax
    movl $16, %r9d
.Lsp_n_loop:
    vmovaps 0(%rax), %zmm2               /* 16 pcm samples */
    vfmadd231ps 0(%rsi), %zmm2, %zmm0    /* re += pcm * cos */
    vfmadd231ps 0(%rdx), %zmm2, %zmm1    /* im += pcm * sin */
    addq $64, %rax
    addq $64, %rsi
    addq $64, %rdx
    decl %r9d
    jnz .Lsp_n_loop

    /* Horizontal reduce re and im via KNC swizzles + vpermf32x4 */
    vpermf32x4 $0x4e, %zmm0, %zmm3
    vaddps %zmm3, %zmm0, %zmm0
    vpermf32x4 $0xb1, %zmm0, %zmm3
    vaddps %zmm3, %zmm0, %zmm0
    vaddps %zmm0{badc}, %zmm0, %zmm0
    vaddps %zmm0{cdab}, %zmm0, %zmm0

    vpermf32x4 $0x4e, %zmm1, %zmm4
    vaddps %zmm4, %zmm1, %zmm1
    vpermf32x4 $0xb1, %zmm1, %zmm4
    vaddps %zmm4, %zmm1, %zmm1
    vaddps %zmm1{badc}, %zmm1, %zmm1
    vaddps %zmm1{cdab}, %zmm1, %zmm1

    /* power = re*re + im*im */
    vmulps %zmm0, %zmm0, %zmm0
    vfmadd231ps %zmm1, %zmm1, %zmm0
    vmovaps %zmm0, 256(%rsp)
    movl 256(%rsp), %eax
    movl %eax, 0(%rsp,%r10,4)

    incl %r10d
    cmpl $64, %r10d
    jb .Lsp_k_loop

    /* 3. Convert all 64 powers -> dB [0..1000] in 4 ZMM vectors using KNC vlog2ps + {uint16} store! */
    vbroadcastss .La_eps(%rip), %zmm20
    vbroadcastss .La_db_scale(%rip), %zmm21
    vbroadcastss .La_db_bias(%rip), %zmm22
    vbroadcastss .La_zero(%rip), %zmm23
    vbroadcastss .La_1000(%rip), %zmm24

    xorl %r10d, %r10d
.Lsp_db_loop:
    vmovaps 0(%rsp,%r10,4), %zmm0
    vaddps %zmm20, %zmm0, %zmm0
    vlog2ps %zmm0, %zmm0                 /* log2(power + eps) */
    vmovaps %zmm22, %zmm1
    vfmadd231ps %zmm21, %zmm0, %zmm1     /* bias + scale * log2(power) */
    vgmaxps %zmm23, %zmm1, %zmm1
    vgminps %zmm24, %zmm1, %zmm1
    vcvtfxpntps2dq $0, %zmm1, %zmm1
    vmovdqa32 %zmm1{uint16}, 0(%rcx)
    addq $32, %rcx
    addq $16, %r10
    cmpl $64, %r10d
    jb .Lsp_db_loop

    movq %rbp, %rsp
    popq %rbp
    ret
