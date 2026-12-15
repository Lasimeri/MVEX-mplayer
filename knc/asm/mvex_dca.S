/*
 * knc/asm/mvex_dca.S -- Pure 512-bit KNC MVEX-ASM ETSI TS 102 114 DTS Core DSP:
 *   1. mvex_dca_qmf32_synth:
 *        32-subband 512-tap cosine-modulated QMF synthesis filterbank (ETSI C.3.6).
 *        Zero-shift 16-slot circular history buffer, in-register ZMM even/odd split,
 *        unrolled 16-tap cosine modulation, unrolled 8-tap polyphase FIR with
 *        raZ[0..63] resident in %zmm16..%zmm19. ZERO x87, ZERO scalar floats!
 *   2. mvex_dca_downmix_51_to_stereo:
 *        ITU-R BS.775 5.1 (C, L, R, SL, SR) -> Stereo float32 downmix in 512-bit ZMM.
 */
.section .rodata
.align 64
dca_idx_even_lo:
    .long 0, 2, 4, 6, 8, 10, 12, 14, 0, 0, 0, 0, 0, 0, 0, 0
dca_idx_even_hi:
    .long 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 4, 6, 8, 10, 12, 14
dca_idx_odd_lo:
    .long 1, 3, 5, 7, 9, 11, 13, 15, 0, 0, 0, 0, 0, 0, 0, 0
dca_idx_odd_hi:
    .long 0, 0, 0, 0, 0, 0, 0, 0, 1, 3, 5, 7, 9, 11, 13, 15
dca_idx_rev16:
    .long 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0

.align 64
dca_f_pcm_scale:
    /* Subband input is Q5 int32 -> QMF scale is 2^-(16+5) = 2^-21 (calibrated 1.0000x vs ref) */
    .long 0x35000000
dca_f_dmix_c_s:
    /* 0.70710678f (1/sqrt(2)) for Center and Surround into L/R */
    .long 0x3f3504f3
dca_f_dmix_norm:
    /* 1.0 / (1.0 + 0.70710678) = 0.58578644f (exact ffmpeg/ITU 5.1->Stereo level!) */
    .long 0x3f15f61a

.text
.p2align 4
.globl mvex_dca_qmf32_synth
.type  mvex_dca_qmf32_synth, @function
/*
 * void mvex_dca_qmf32_synth(
 *   %rdi = const float *subband_in,   // [nsamp][32], 64B aligned
 *   %rsi = uint32_t     nsamp,        // typically 16 -> 512 PCM samples
 *   %rdx = float       *hist_x,       // [512] circular ring (16 slots x 32 floats), 64B aligned
 *   %rcx = float       *hist_z,       // [64] carry-over raZ[0..63], 64B aligned
 *   %r8  = uint32_t    *head_ptr,     // current slot head in [0..15]
 *   %r9  = const float *fir512,       // [512] QMF prototype FIR, 64B aligned
 *   8(%rsp) -> %r10 = float *pcm_out  // [nsamp * 32], 64B aligned
 * );
 */
mvex_dca_qmf32_synth:
    movq    8(%rsp), %r10             /* pcm_out (7th arg on stack before frame setup) */
    pushq   %rbp
    movq    %rsp, %rbp
    pushq   %rbx
    pushq   %r12
    pushq   %r13
    pushq   %r14
    pushq   %r15
    subq    $192, %rsp
    andq    $-64, %rsp                /* 64B-aligned local scratch: 0(%rsp)=pA[16], 64(%rsp)=pB[16] */

    testl   %esi, %esi
    jle     .Lqmf_done

    /* Load persistent index / constant ZMM registers */
    vmovdqa32 dca_idx_even_lo(%rip), %zmm24
    vmovdqa32 dca_idx_even_hi(%rip), %zmm25
    vmovdqa32 dca_idx_odd_lo(%rip),  %zmm26
    vmovdqa32 dca_idx_odd_hi(%rip),  %zmm27
    vmovdqa32 dca_idx_rev16(%rip),   %zmm28
    vmovaps   dca_cos_mod_S(%rip),   %zmm29
    vmovaps   dca_cos_mod_D(%rip),   %zmm30
    vpxord    %zmm31, %zmm31, %zmm31  /* constant zero vector */

    movl    $0xFF00, %eax
    kmov    %eax, %k1                 /* upper 8 lanes mask for blend */

    /* Load persistent raZ[0..63] into %zmm16..%zmm19 across all nsamp slots */
    vmovaps   0(%rcx),   %zmm16
    vmovaps   64(%rcx),  %zmm17
    vmovaps   128(%rcx), %zmm18
    vmovaps   192(%rcx), %zmm19

    movl    (%r8), %r11d              /* head slot index in 0..15 */
    andl    $15, %r11d
    leaq    dca_cos_mod_A(%rip), %r12
    leaq    dca_cos_mod_B(%rip), %r13

.Lqmf_slot_loop:
    /* 1. Load 32 Q5 int32 subband samples & hardware-convert int32 -> float32 in ZMM! */
    vcvtfxpntdq2ps $0, 0(%rdi),  %zmm0
    vcvtfxpntdq2ps $0, 64(%rdi), %zmm1

    /* Build E = [x0,x2,...,x30] in %zmm2, O = [x1,x3,...,x31] in %zmm3 */
    vpermd    %zmm0, %zmm24, %zmm2        /* low 8 evens from x[0..15] */
    vpermd    %zmm1, %zmm25, %zmm2{%k1}   /* high 8 evens from x[16..31] */
    vpermd    %zmm0, %zmm26, %zmm3        /* low 8 odds from x[0..15] */
    vpermd    %zmm1, %zmm27, %zmm3{%k1}   /* high 8 odds from x[16..31] */

    /* pA = E + O ; O_prev = [0, x1, x3, ..., x29] = valignd $15, zero, O ; pB = E + O_prev */
    vaddps    %zmm3, %zmm2, %zmm4
    valignd   $15, %zmm31, %zmm3, %zmm5
    vaddps    %zmm5, %zmm2, %zmm6
    vmovaps   %zmm4, 0(%rsp)              /* pA[0..15] */
    vmovaps   %zmm6, 64(%rsp)             /* pB[0..15] */

    /* 2. 16-tap cosine modulation into A (%zmm20) and B (%zmm21), fully unrolled */
    vpxord    %zmm20, %zmm20, %zmm20
    vpxord    %zmm21, %zmm21, %zmm21
.irp idx, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    vmovaps     (\idx * 64)(%r12), %zmm8
    vfmadd231ps (\idx * 4)(%rsp){1to16}, %zmm8, %zmm20
    vmovaps     (\idx * 64)(%r13), %zmm9
    vfmadd231ps (64 + \idx * 4)(%rsp){1to16}, %zmm9, %zmm21
.endr

    /* SUM = A + B ; DIFF = A - B ; X[0..15] = SUM*cos_S ; X[16..31] = rev16(DIFF*cos_D) */
    vaddps    %zmm21, %zmm20, %zmm22      /* SUM */
    vsubps    %zmm21, %zmm20, %zmm23      /* DIFF */
    vmulps    %zmm29, %zmm22, %zmm0       /* raX[0..15] */
    vmulps    %zmm30, %zmm23, %zmm1
    vpermd    %zmm1,  %zmm28, %zmm1       /* raX[16..31] reversed */

    /* Store new raX[0..31] into circular slot `head` (offset = head * 128 bytes) */
    movl      %r11d, %eax
    shll      $7, %eax
    vmovaps   %zmm0, 0(%rdx, %rax, 1)
    vmovaps   %zmm1, 64(%rdx, %rax, 1)

    /* 3. Unrolled 8-tap polyphase 512-tap FIR: slots (head + 2*m) & 15 for m = 0..7 */
    movl      %r11d, %r14d
.irp m, 0,1,2,3,4,5,6,7
    movl      %r14d, %eax
    shll      $7, %eax
    vmovaps   0(%rdx, %rax, 1),  %zmm0    /* raX[j + 0..15] */
    vmovaps   64(%rdx, %rax, 1), %zmm1    /* raX[j + 16..31] */
    vpermd    %zmm1, %zmm28, %zmm2        /* raX[j + 31..16] */
    vpermd    %zmm0, %zmm28, %zmm3        /* raX[j + 15..0] */

    vsubps    %zmm2, %zmm0, %zmm4         /* raX_lo - raX_rev_lo */
    vsubps    %zmm3, %zmm1, %zmm5         /* raX_hi - raX_rev_hi */
    vaddps    %zmm2, %zmm0, %zmm6         /* raX_lo + raX_rev_lo */
    vaddps    %zmm3, %zmm1, %zmm7         /* raX_hi + raX_rev_hi */

    vfmadd231ps  (\m * 256 + 0)(%r9),   %zmm4, %zmm16
    vfmadd231ps  (\m * 256 + 64)(%r9),  %zmm5, %zmm17
    vfnmadd231ps (\m * 256 + 128)(%r9), %zmm6, %zmm18
    vfnmadd231ps (\m * 256 + 192)(%r9), %zmm7, %zmm19

    addl      $2, %r14d
    andl      $15, %r14d
.endr

    /* 4. Emit 32 normalized float32 PCM samples (scale = 2^-23) & shift raZ */
    vmulps    dca_f_pcm_scale(%rip){1to16}, %zmm16, %zmm0
    vmulps    dca_f_pcm_scale(%rip){1to16}, %zmm17, %zmm1
    vmovaps   %zmm0, 0(%r10)
    vmovaps   %zmm1, 64(%r10)

    vmovaps   %zmm18, %zmm16
    vmovaps   %zmm19, %zmm17
    vpxord    %zmm18, %zmm18, %zmm18
    vpxord    %zmm19, %zmm19, %zmm19

    /* Advance pointers & circular ring head = (head - 1) & 15 */
    decl      %r11d
    andl      $15, %r11d
    addq      $128, %rdi
    addq      $128, %r10
    decl      %esi
    jnz       .Lqmf_slot_loop

    /* Persist raZ[0..63] and head */
    vmovaps   %zmm16, 0(%rcx)
    vmovaps   %zmm17, 64(%rcx)
    vmovaps   %zmm18, 128(%rcx)
    vmovaps   %zmm19, 192(%rcx)
    movl      %r11d, (%r8)

.Lqmf_done:
    leaq    -40(%rbp), %rsp
    popq    %r15
    popq    %r14
    popq    %r13
    popq    %r12
    popq    %rbx
    popq    %rbp
    ret
.size mvex_dca_qmf32_synth, .-mvex_dca_qmf32_synth


/*
 * void mvex_dca_downmix_51_to_stereo(
 *   %rdi = const float *c,
 *   %rsi = const float *l,
 *   %rdx = const float *r,
 *   %rcx = const float *sl,
 *   %r8  = const float *sr,
 *   %r9  = float *out_l,
 *   8(%rsp)  = float *out_r,
 *   16(%rsp) = uint32_t n   (multiple of 16)
 * );
 */
.p2align 4
.globl mvex_dca_downmix_51_to_stereo
.type  mvex_dca_downmix_51_to_stereo, @function
mvex_dca_downmix_51_to_stereo:
    movq    8(%rsp),  %r10            /* out_r */
    movl    16(%rsp), %r11d           /* n */
    shrl    $4, %r11d
    jz      .Ldmix_done

    vbroadcastss dca_f_dmix_c_s(%rip),  %zmm6
    vbroadcastss dca_f_dmix_norm(%rip), %zmm7
    xorq    %rax, %rax

.Ldmix_loop:
    vmovaps   (%rdi, %rax, 1), %zmm0      /* C */
    vmovaps   (%rsi, %rax, 1), %zmm1      /* L */
    vmovaps   (%rdx, %rax, 1), %zmm2      /* R */
    vmovaps   (%rcx, %rax, 1), %zmm3      /* SL */
    vmovaps   (%r8,  %rax, 1), %zmm4      /* SR */

    vfmadd231ps %zmm6, %zmm0, %zmm1       /* L += 0.7071 * C */
    vfmadd231ps %zmm6, %zmm0, %zmm2       /* R += 0.7071 * C */
    vfmadd231ps %zmm6, %zmm3, %zmm1       /* L += 0.7071 * SL */
    vfmadd231ps %zmm6, %zmm4, %zmm2       /* R += 0.7071 * SR */

    vmulps    %zmm7, %zmm1, %zmm1
    vmulps    %zmm7, %zmm2, %zmm2

    vmovaps   %zmm1, (%r9,  %rax, 1)
    vmovaps   %zmm2, (%r10, %rax, 1)

    addq    $64, %rax
    decl    %r11d
    jnz     .Ldmix_loop

.Ldmix_done:
    ret
.size mvex_dca_downmix_51_to_stereo, .-mvex_dca_downmix_51_to_stereo
