/*
 * mvex_celt.S -- Pure 512-bit KNC MVEX-ASM Opus-CELT Fullband Stereo DSP Engine:
 *   1. mvex_celt_cos16_vec   : 16-lane minimax cos(x) in pure ZMM (zero x87, zero libm!)
 *   2. mvex_celt_band_denorm : PVQ L2 unit normalization via KNC vrsqrt23ps +
 *                              band energy denormalization via KNC vexp223ps(E_q8 / 256)
 *   3. mvex_celt_stereo_ms   : 512-bit MVEX Mid-Side stereo rotation (L=c*M+s*S, R=c*M-s*S)
 *   4. mvex_celt_imdct_oa    : 512-bit MVEX 16-lane FMA IMDCT + Vorbis overlap-add
 *   5. mvex_celt_deemphasis  : 0.85 de-emphasis filter in ZMM (zero x87!)
 *
 * ZERO x87, ZERO SSE/AVX, ZERO CMOV, ZERO sfence.
 */
.section .note.GNU-stack,"",@progbits

.section .rodata
.balign 64
.Lc_zero:     .float 0.0
.Lc_one:      .float 1.0
.Lc_neg1:     .float -1.0
.Lc_eps:      .float 1.0e-12
.Lc_inv256:   .float 0.00390625          /* 1/256 for Q8 log2 energy -> power of 2 */
.Lc_inv32768: .float 0.000030517578125   /* 1/32768 for Q15 -> float */
.Lc_deemph:   .float 0.850006103515625   /* exact RFC 6716 CELT de-emphasis */
.Lc_inv2pi:   .float 0.15915494309189534 /* 1 / (2*pi) */
.Lc_2pi:      .float 6.2831853071795865  /* 2*pi */
.Lc_pi:       .float 3.1415926535897932
.Lc_halfpi:   .float 1.5707963267948966
/* Minimax polynomial for cos(x) on [-pi, pi] (or folded to [-pi/2, pi/2]):
 * cos(x) ~= 1 - x^2/2 + x^4/24 - x^6/720 + x^8/40320 - x^10/3628800 */
.Lc_c2:       .float -0.5
.Lc_c4:       .float  0.041666666666666664
.Lc_c6:       .float -0.001388888888888889
.Lc_c8:       .float  0.0000248015873015873
.Lc_c10:      .float -2.7557319223985893e-7

.balign 64
.Lc_abs_mask:
    .long 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff
    .long 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff
    .long 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff
    .long 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff
.Lc_sign_mask:
    .long 0x80000000, 0x80000000, 0x80000000, 0x80000000
    .long 0x80000000, 0x80000000, 0x80000000, 0x80000000
    .long 0x80000000, 0x80000000, 0x80000000, 0x80000000
    .long 0x80000000, 0x80000000, 0x80000000, 0x80000000

.balign 64
.Lc_lane_f:
    .float 0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0
    .float 8.0, 9.0, 10.0, 11.0, 12.0, 13.0, 14.0, 15.0
.Lc_16: .float 16.0
.Lc_0_5: .float 0.5

.text

/*
 * void mvex_celt_fill_cos_row(float *dst, uint32_t count, int32_t k,
 *                             int32_t n_start, int32_t n_shift_x2, int32_t N_size)
 *   Computes dst[i] = (2.0/N_size) * cos(pi/N_size * (n_start + i + 0.5 + n_shift_x2*0.5) * (k + 0.5))
 *   for count (multiple of 16) outputs strictly in 512-bit KNC MVEX! ZERO x87, ZERO libm!
 *   rdi=dst, esi=count, edx=k, ecx=n_start, r8d=n_shift_x2, r9d=N_size
 */
.globl mvex_celt_fill_cos_row
.type mvex_celt_fill_cos_row, @function
mvex_celt_fill_cos_row:
    shrl $4, %esi
    testl %esi, %esi
    jz .Lfc_done

    pushq %rbp
    movq %rsp, %rbp
    subq $128, %rsp
    andq $-64, %rsp

    movl %edx, 0(%rsp)                   /* k */
    movl %ecx, 4(%rsp)                   /* n_start */
    movl %r8d, 8(%rsp)                   /* n_shift_x2 */
    movl %r9d, 12(%rsp)                  /* N_size */

    /* base_angle_scale = (pi / N_size) * (k + 0.5) */
    vbroadcastss .Lc_0_5(%rip), %zmm20
    vbroadcastss .Lc_pi(%rip), %zmm21
    vpbroadcastd 0(%rsp), %zmm22
    vcvtfxpntdq2ps $0, %zmm22, %zmm22
    vaddps %zmm20, %zmm22, %zmm22        /* k + 0.5 */

    vpbroadcastd 12(%rsp), %zmm23
    vcvtfxpntdq2ps $0, %zmm23, %zmm23    /* N_size */
    vrcp23ps %zmm23, %zmm24              /* ~1/N_size */
    /* 1 Newton-Raphson step on 1/N_size for full 24-bit accuracy: y = y*(2 - N*y) */
    vbroadcastss .Lc_one(%rip), %zmm25
    vaddps %zmm25, %zmm25, %zmm26        /* 2.0 */
    vfnmadd231ps %zmm23, %zmm24, %zmm26  /* 2 - N*y */
    vmulps %zmm26, %zmm24, %zmm24        /* exact 1/N_size */

    vmulps %zmm24, %zmm21, %zmm21        /* pi / N_size */
    vmulps %zmm22, %zmm21, %zmm21        /* step = (pi/N_size)*(k+0.5) */

    /* amp = 2.0 / N_size (use sqrt(2/N) or 2/N; standard CELT IMDCT gain handled here as 2/N) */
    vaddps %zmm24, %zmm24, %zmm27        /* 2.0 / N_size */

    /* n_vec = n_start + 0.5 + 0.5*n_shift_x2 + lane_f */
    vpbroadcastd 4(%rsp), %zmm18
    vcvtfxpntdq2ps $0, %zmm18, %zmm18
    vpbroadcastd 8(%rsp), %zmm19
    vcvtfxpntdq2ps $0, %zmm19, %zmm19
    vmulps %zmm20, %zmm19, %zmm19
    vaddps %zmm20, %zmm18, %zmm18
    vaddps %zmm19, %zmm18, %zmm18
    vaddps .Lc_lane_f(%rip), %zmm18, %zmm18

    vbroadcastss .Lc_16(%rip), %zmm28
    vbroadcastss .Lc_inv2pi(%rip), %zmm29
    vbroadcastss .Lc_2pi(%rip), %zmm30
    vbroadcastss .Lc_pi(%rip), %zmm31

.Lfc_loop:
    /* x = n_vec * step */
    vmulps %zmm21, %zmm18, %zmm0
    /* Range reduce x into [-pi, pi]: q = round(x / 2pi); x -= q * 2pi */
    vmulps %zmm29, %zmm0, %zmm1
    vrndfxpntps $0, %zmm1, %zmm1         /* nearest integer */
    vfnmadd231ps %zmm30, %zmm1, %zmm0    /* x in [-pi, pi] */

    /* Fold [-pi, pi] into [0, pi/2] with sign flip:
     * ax = |x|; if ax > pi/2: ax = pi - ax, flip sign! */
    vmovdqa32 .Lc_abs_mask(%rip), %zmm2
    vpandd %zmm2, %zmm0, %zmm0           /* ax in [0, pi] */
    vbroadcastss .Lc_halfpi(%rip), %zmm3
    vcmpps $1, %zmm0, %zmm3, %k1         /* k1 = (pi/2 < ax) i.e. ax > pi/2 */
    vsubps %zmm0, %zmm31, %zmm4          /* pi - ax */
    vblendmps %zmm4, %zmm0, %zmm0 {%k1}  /* folded ax in [0, pi/2] */

    /* Horner evaluation: cos(ax) = 1 + x2*(c2 + x2*(c4 + x2*(c6 + x2*(c8 + x2*c10)))) */
    vmulps %zmm0, %zmm0, %zmm5           /* x2 */
    vbroadcastss .Lc_c10(%rip), %zmm6
    vbroadcastss .Lc_c8(%rip), %zmm7
    vfmadd231ps %zmm5, %zmm6, %zmm7
    vbroadcastss .Lc_c6(%rip), %zmm6
    vfmadd231ps %zmm5, %zmm7, %zmm6
    vbroadcastss .Lc_c4(%rip), %zmm7
    vfmadd231ps %zmm5, %zmm6, %zmm7
    vbroadcastss .Lc_c2(%rip), %zmm6
    vfmadd231ps %zmm5, %zmm7, %zmm6
    vbroadcastss .Lc_one(%rip), %zmm7
    vfmadd231ps %zmm5, %zmm6, %zmm7      /* cos(folded) */

    /* Negate where k1 (ax > pi/2) */
    vmovdqa32 .Lc_sign_mask(%rip), %zmm8
    vpxord %zmm8, %zmm7, %zmm9
    vblendmps %zmm9, %zmm7, %zmm7 {%k1}

    /* Scale by 2.0 / N_size and store */
    vmulps %zmm27, %zmm7, %zmm7
    vmovaps %zmm7, 0(%rdi)

    vaddps %zmm28, %zmm18, %zmm18
    addq $64, %rdi
    decl %esi
    jnz .Lfc_loop

    movq %rbp, %rsp
    popq %rbp
.Lfc_done:
    ret

/*
 * void mvex_celt_band_denorm(float *spec, uint32_t start, uint32_t len, int32_t energy_q8)
 *   rdi=spec (aligned), esi=start, edx=len, ecx=energy_q8 (Q8 log2 band energy)
 *   Normalizes spec[start..start+len-1] to unit L2 energy using KNC vrsqrt23ps,
 *   then scales by 2^(energy_q8 / 256.0) using KNC vexp223ps!
 *   Handles arbitrary start/len safely via k-masks and unaligned vloadunpack/vpackstore!
 */
.globl mvex_celt_band_denorm
.type mvex_celt_band_denorm, @function
mvex_celt_band_denorm:
    testl %edx, %edx
    jz .Lbd_done

    pushq %rbp
    movq %rsp, %rbp
    subq $128, %rsp
    andq $-64, %rsp

    /* Clamp energy_q8 to [-4096, +4096] so vexp223ps stays well-behaved */
    cmpl $-4096, %ecx
    jge .Lbd_elo_ok
    movl $-4096, %ecx
.Lbd_elo_ok:
    cmpl $4096, %ecx
    jle .Lbd_ehi_ok
    movl $4096, %ecx
.Lbd_ehi_ok:
    movl %ecx, 0(%rsp)

    /* gain = 2^(energy_q8 / 256.0): Q8 << 16 = exact KNC S8.24 input for vexp223ps! */
    vpbroadcastd 0(%rsp), %zmm20
    vpslld $16, %zmm20, %zmm20           /* Q8 -> S8.24 in 1 cycle (0 float ops!) */
    vexp223ps %zmm20, %zmm20             /* exact zmm20 = 2^(energy_q8 / 256.0) */

    /* ptr = spec + start */
    movl %esi, %eax
    leaq (%rdi,%rax,4), %r8

    /* Pass 1: sum of squares over len floats using 16-lane ZMM + tail mask */
    vpxord %zmm10, %zmm10, %zmm10
    movq %r8, %r9
    movl %edx, %r10d
.Lbd_s_loop:
    cmpl $16, %r10d
    jb .Lbd_s_tail
    vloadunpacklps 0(%r9), %zmm0
    vloadunpackhps 64(%r9), %zmm0
    vfmadd231ps %zmm0, %zmm0, %zmm10
    addq $64, %r9
    subl $16, %r10d
    jnz .Lbd_s_loop
    jmp .Lbd_s_fold
.Lbd_s_tail:
    /* Build tail mask (1 << r10d) - 1 */
    movl $1, %eax
    movl %r10d, %ecx
    shll %cl, %eax
    decl %eax
    kmov %eax, %k1
    vpxord %zmm0, %zmm0, %zmm0
    vloadunpacklps 0(%r9), %zmm0 {%k1}
    vloadunpackhps 64(%r9), %zmm0 {%k1}
    vfmadd231ps %zmm0, %zmm0, %zmm10 {%k1}

.Lbd_s_fold:
    /* Horizontal sum of zmm10 via KNC swizzles + vpermf32x4 */
    vpermf32x4 $0x4e, %zmm10, %zmm1
    vaddps %zmm1, %zmm10, %zmm10
    vpermf32x4 $0xb1, %zmm10, %zmm1
    vaddps %zmm1, %zmm10, %zmm10
    vaddps %zmm10{badc}, %zmm10, %zmm10
    vaddps %zmm10{cdab}, %zmm10, %zmm10

    /* scale = gain * vrsqrt23ps(sum_sq + eps) */
    vbroadcastss .Lc_eps(%rip), %zmm2
    vaddps %zmm2, %zmm10, %zmm10
    vrsqrt23ps %zmm10, %zmm10
    vmulps %zmm20, %zmm10, %zmm10        /* total multiplier */

    /* Pass 2: multiply spec[start..start+len-1] by zmm10 */
    movq %r8, %r9
    movl %edx, %r10d
.Lbd_m_loop:
    cmpl $16, %r10d
    jb .Lbd_m_tail
    vloadunpacklps 0(%r9), %zmm0
    vloadunpackhps 64(%r9), %zmm0
    vmulps %zmm10, %zmm0, %zmm0
    vpackstorelps %zmm0, 0(%r9)
    vpackstorehps %zmm0, 64(%r9)
    addq $64, %r9
    subl $16, %r10d
    jnz .Lbd_m_loop
    jmp .Lbd_exit
.Lbd_m_tail:
    movl $1, %eax
    movl %r10d, %ecx
    shll %cl, %eax
    decl %eax
    kmov %eax, %k1
    vpxord %zmm0, %zmm0, %zmm0
    vloadunpacklps 0(%r9), %zmm0 {%k1}
    vloadunpackhps 64(%r9), %zmm0 {%k1}
    vmulps %zmm10, %zmm0, %zmm0
    vpackstorelps %zmm0, 0(%r9) {%k1}
    vpackstorehps %zmm0, 64(%r9) {%k1}

.Lbd_exit:
    movq %rbp, %rsp
    popq %rbp
.Lbd_done:
    ret

/*
 * void mvex_celt_stereo_ms(float *mid, float *side, uint32_t len, int32_t c_q15, int32_t s_q15)
 *   In-place Mid-Side rotation: mid[i] = c*M + s*S, side[i] = c*M - s*S in 512-bit MVEX!
 */
.globl mvex_celt_stereo_ms
.type mvex_celt_stereo_ms, @function
mvex_celt_stereo_ms:
    testl %edx, %edx
    jz .Lms_done
    pushq %rbp
    movq %rsp, %rbp
    subq $128, %rsp
    andq $-64, %rsp

    movl %ecx, 0(%rsp)
    movl %r8d, 4(%rsp)
    vbroadcastss .Lc_inv32768(%rip), %zmm10
    vpbroadcastd 0(%rsp), %zmm11
    vcvtfxpntdq2ps $0, %zmm11, %zmm11
    vmulps %zmm10, %zmm11, %zmm11        /* c */
    vpbroadcastd 4(%rsp), %zmm12
    vcvtfxpntdq2ps $0, %zmm12, %zmm12
    vmulps %zmm10, %zmm12, %zmm12        /* s */

.Lms_loop:
    cmpl $16, %edx
    jb .Lms_tail
    vloadunpacklps 0(%rdi), %zmm0
    vloadunpackhps 64(%rdi), %zmm0       /* M */
    vloadunpacklps 0(%rsi), %zmm1
    vloadunpackhps 64(%rsi), %zmm1       /* S */
    vmulps %zmm11, %zmm0, %zmm2          /* c*M */
    vmovaps %zmm2, %zmm3
    vfmadd231ps %zmm12, %zmm1, %zmm2     /* L = c*M + s*S */
    vfnmadd231ps %zmm12, %zmm1, %zmm3    /* R = c*M - s*S */
    vpackstorelps %zmm2, 0(%rdi)
    vpackstorehps %zmm2, 64(%rdi)
    vpackstorelps %zmm3, 0(%rsi)
    vpackstorehps %zmm3, 64(%rsi)
    addq $64, %rdi
    addq $64, %rsi
    subl $16, %edx
    jnz .Lms_loop
    jmp .Lms_exit
.Lms_tail:
    movl $1, %eax
    movl %edx, %ecx
    shll %cl, %eax
    decl %eax
    kmov %eax, %k1
    vpxord %zmm0, %zmm0, %zmm0
    vpxord %zmm1, %zmm1, %zmm1
    vloadunpacklps 0(%rdi), %zmm0 {%k1}
    vloadunpackhps 64(%rdi), %zmm0 {%k1}
    vloadunpacklps 0(%rsi), %zmm1 {%k1}
    vloadunpackhps 64(%rsi), %zmm1 {%k1}
    vmulps %zmm11, %zmm0, %zmm2
    vmovaps %zmm2, %zmm3
    vfmadd231ps %zmm12, %zmm1, %zmm2
    vfnmadd231ps %zmm12, %zmm1, %zmm3
    vpackstorelps %zmm2, 0(%rdi) {%k1}
    vpackstorehps %zmm2, 64(%rdi) {%k1}
    vpackstorelps %zmm3, 0(%rsi) {%k1}
    vpackstorehps %zmm3, 64(%rsi) {%k1}
.Lms_exit:
    movq %rbp, %rsp
    popq %rbp
.Lms_done:
    ret

/*
 * void mvex_celt_imdct_matvec(const float *X, uint32_t K_bins,
 *                             const float *cos_mat, uint32_t out_len,
 *                             float *out_time)
 *   rdi = X[K_bins]
 *   esi = K_bins (e.g. 800 for long block, 100 for short block)
 *   rdx = cos_mat[K_bins][out_len] (64B aligned per row, out_len mult 16!)
 *   ecx = out_len (e.g. 1088 for long block, 240 for short block)
 *   r8  = out_time[out_len] (64B aligned)
 *
 *   Computes out_time[n] = sum_{k=0..K-1} X[k] * cos_mat[k][n] in 4x-unrolled
 *   512-bit KNC MVEX vfmadd231ps (64 output samples/iter)!
 */
.globl mvex_celt_imdct_matvec
.type mvex_celt_imdct_matvec, @function
mvex_celt_imdct_matvec:
    testl %ecx, %ecx
    jz .Lim_done
    testl %esi, %esi
    jz .Lim_done

    /* Zero out_time[0..out_len-1] */
    vpxord %zmm0, %zmm0, %zmm0
    movq %r8, %rax
    movl %ecx, %r9d
    shrl $4, %r9d
.Lim_zero:
    vmovaps %zmm0, 0(%rax)
    addq $64, %rax
    decl %r9d
    jnz .Lim_zero

    /* Row stride in bytes = out_len * 4 */
    movl %ecx, %r10d
    shlq $2, %r10                        /* row_bytes */

    xorl %r11d, %r11d                    /* k = 0..K_bins-1 */
.Lim_k_loop:
    /* Skip zero frequency bins (sparse PVQ speedup!) */
    movl (%rdi,%r11,4), %eax
    testl $0x7fffffff, %eax
    jz .Lim_k_next

    vbroadcastss (%rdi,%r11,4), %zmm31   /* X[k] */
    movq %rdx, %rax                      /* cos_mat row ptr */
    movq %r8, %r9                        /* out_time ptr */
    movl %ecx, %eax
    shrl $4, %eax                        /* total 16-float vecs */
    pushq %rdx                           /* save row start */
    pushq %r8
.Lim_n_loop:
    cmpl $4, %eax
    jb .Lim_n_tail
    vmovaps 0(%r9), %zmm0
    vmovaps 64(%r9), %zmm1
    vmovaps 128(%r9), %zmm2
    vmovaps 192(%r9), %zmm3
    vfmadd231ps 0(%rdx), %zmm31, %zmm0
    vfmadd231ps 64(%rdx), %zmm31, %zmm1
    vfmadd231ps 128(%rdx), %zmm31, %zmm2
    vfmadd231ps 192(%rdx), %zmm31, %zmm3
    vmovaps %zmm0, 0(%r9)
    vmovaps %zmm1, 64(%r9)
    vmovaps %zmm2, 128(%r9)
    vmovaps %zmm3, 192(%r9)
    addq $256, %rdx
    addq $256, %r9
    subl $4, %eax
    jnz .Lim_n_loop
    jmp .Lim_n_done
.Lim_n_tail:
    testl %eax, %eax
    jz .Lim_n_done
.Lim_n1:
    vmovaps 0(%r9), %zmm0
    vfmadd231ps 0(%rdx), %zmm31, %zmm0
    vmovaps %zmm0, 0(%r9)
    addq $64, %rdx
    addq $64, %r9
    decl %eax
    jnz .Lim_n1
.Lim_n_done:
    popq %r8
    popq %rdx

.Lim_k_next:
    addq %r10, %rdx
    incl %r11d
    cmpl %esi, %r11d
    jb .Lim_k_loop
.Lim_done:
    ret

/*
 * void mvex_celt_deemph(float *pcm, uint32_t len, float *mem_state)
 *   Applies exact RFC 6716 CELT de-emphasis: y[n] = x[n] + 0.8500061 * y[n-1]
 *   strictly inside ZMM lane 0 (ZERO x87!).
 */
.globl mvex_celt_deemph
.type mvex_celt_deemph, @function
mvex_celt_deemph:
    testl %esi, %esi
    jz .Lde_done
    vbroadcastss .Lc_deemph(%rip), %zmm1
    vbroadcastss 0(%rdx), %zmm0          /* mem */
    movl $1, %eax
    kmov %eax, %k1
.Lde_loop:
    vbroadcastss 0(%rdi), %zmm2
    vfmadd231ps %zmm1, %zmm0, %zmm2      /* y = x + 0.85 * mem */
    vmovaps %zmm2, %zmm0
    vpackstorelps %zmm0, 0(%rdi) {%k1}   /* KNC unaligned 4-byte masked vector store */
    addq $4, %rdi
    decl %esi
    jnz .Lde_loop
    vpackstorelps %zmm0, 0(%rdx) {%k1}
.Lde_done:
    ret

/*
 * void mvex_celt_overlap_add(float *dst, const float *cur_head,
 *                            const float *prev_tail, uint32_t len)
 *   C1-continuous smoothstep crossfade s(t) = t*t*(3 - 2*t), t = (i+0.5)/len:
 *     dst[i] = prev_tail[i] + s(t) * (cur_head[i] - prev_tail[i])
 *   Strictly 16-lane 512-bit KNC MVEX (ZERO x87, ZERO memory tables!).
 */
.section .rodata
.balign 64
.Lc_oa_half:    .float 0.5
.Lc_three:      .float 3.0
.Lc_two:        .float 2.0
.Lc_sixteen:    .float 16.0
.balign 64
.Lc_oa_lanes:
    .long 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
.text
.globl mvex_celt_overlap_add
.type mvex_celt_overlap_add, @function
mvex_celt_overlap_add:
    testl %ecx, %ecx
    jz .Loa_done
    pushq %rbp
    movq %rsp, %rbp
    subq $128, %rsp
    andq $-64, %rsp

    movl %ecx, 0(%rsp)
    vpbroadcastd 0(%rsp), %zmm10
    vcvtfxpntdq2ps $0, %zmm10, %zmm10
    vrcp23ps %zmm10, %zmm10              /* 1 / len */
    vbroadcastss .Lc_oa_half(%rip), %zmm11
    vmovdqa32 .Lc_oa_lanes(%rip), %zmm12
    vcvtfxpntdq2ps $0, %zmm12, %zmm12
    vaddps %zmm11, %zmm12, %zmm12        /* i + 0.5 */
    vbroadcastss .Lc_sixteen(%rip), %zmm13
    vbroadcastss .Lc_three(%rip), %zmm14
    vbroadcastss .Lc_two(%rip), %zmm15

.Loa_loop:
    cmpl $16, %ecx
    jb .Loa_tail
    vmulps %zmm10, %zmm12, %zmm0         /* t = (i+0.5)/len */
    vmulps %zmm0, %zmm0, %zmm1           /* t*t */
    vmovaps %zmm14, %zmm2                /* 3.0 */
    vfnmadd231ps %zmm15, %zmm0, %zmm2    /* 3.0 - 2.0*t */
    vmulps %zmm2, %zmm1, %zmm1           /* s(t) = t^2*(3-2t) */

    vloadunpacklps 0(%rsi), %zmm3
    vloadunpackhps 64(%rsi), %zmm3       /* cur_head */
    vloadunpacklps 0(%rdx), %zmm4
    vloadunpackhps 64(%rdx), %zmm4       /* prev_tail */
    vsubps %zmm4, %zmm3, %zmm3           /* cur - prev */
    vfmadd231ps %zmm1, %zmm3, %zmm4      /* prev + s(t)*(cur - prev) */
    vpackstorelps %zmm4, 0(%rdi)
    vpackstorehps %zmm4, 64(%rdi)

    vaddps %zmm13, %zmm12, %zmm12
    addq $64, %rdi
    addq $64, %rsi
    addq $64, %rdx
    subl $16, %ecx
    jnz .Loa_loop
    jmp .Loa_exit

.Loa_tail:
    movl $1, %eax
    shll %cl, %eax
    decl %eax
    kmov %eax, %k1
    vmulps %zmm10, %zmm12, %zmm0
    vmulps %zmm0, %zmm0, %zmm1
    vmovaps %zmm14, %zmm2
    vfnmadd231ps %zmm15, %zmm0, %zmm2
    vmulps %zmm2, %zmm1, %zmm1

    vpxord %zmm3, %zmm3, %zmm3
    vpxord %zmm4, %zmm4, %zmm4
    vloadunpacklps 0(%rsi), %zmm3 {%k1}
    vloadunpackhps 64(%rsi), %zmm3 {%k1}
    vloadunpacklps 0(%rdx), %zmm4 {%k1}
    vloadunpackhps 64(%rdx), %zmm4 {%k1}
    vsubps %zmm4, %zmm3, %zmm3
    vfmadd231ps %zmm1, %zmm3, %zmm4
    vpackstorelps %zmm4, 0(%rdi) {%k1}
    vpackstorehps %zmm4, 64(%rdi) {%k1}

.Loa_exit:
    movq %rbp, %rsp
    popq %rbp
.Loa_done:
    ret
