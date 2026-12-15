/*
 * mvex_video.S -- Pure 512-bit KNC MVEX-ASM Video Processing Pipeline:
 *   1. mvex_prepare_video_fx  : integer milli-params -> float FX struct inside ZMM (0 x87)
 *   2. mvex_yuv_row_to_rgba   : {uint8} up-convert -> BT.601/709 FMA -> contrast/sat ->
 *                               hardware MVEX gamma (vlog2ps + vmulps + vexp223ps) -> RGBA8888
 *   3. mvex_bilinear_scale_row: 16-lane hardware vgatherdps bilinear image scaler
 *   4. mvex_conv3x3_fx_row    : 512-bit MVEX 3x3 spatial filter (Sharpen/Edge/Emboss/Night)
 *   5. mvex_render_viz_row    : 512-bit MVEX 60 FPS neon spectrum + oscilloscope renderer
 *
 * Zero x87, zero SSE/AVX.
 */
.section .note.GNU-stack,"",@progbits

.section .rodata
.balign 64
.Lv_inv1000:   .float 0.001
.Lv_255:       .float 255.0
.Lv_inv255:    .float 0.00392156862745098
.Lv_128:       .float 128.0
.Lv_0_5:       .float 0.5
.Lv_0_25:      .float 0.25
.Lv_zero:      .float 0.0
.Lv_eps:       .float 0.0001
.Lv_one:       .float 1.0
.Lv_luma_r:    .float 0.299
.Lv_luma_g:    .float 0.587
.Lv_luma_b:    .float 0.114
.Lv_inv65536:  .float 0.0000152587890625
.Lv_1_0:       .float 1.0
.Lv_5_0:       .float 5.0
.Lv_neg1:      .float -1.0
.Lv_2_0:       .float 2.0
.Lv_2p24:      .float 16777216.0         /* 2^24 scale for KNC vexp223ps S8.24 input */

/* Full-range JPEG BT.601 constants: y_bias, y_scale, cr_r, cb_g, cr_g, cb_b */
.balign 64
.Lv_bt601_full:
    .float 0.0, 1.0, 1.402, -0.344136, -0.714136, 1.772
    .float 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0

/* Limited-range BT.709 constants (mode 1) */
.balign 64
.Lv_bt709_lim:
    .float -16.0, 1.16438356, 1.79274107, -0.21324861, -0.53290933, 2.11240179
    .float 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0

/* Full-range BT.709 constants (mode 2) */
.balign 64
.Lv_bt709_full:
    .float 0.0, 1.0, 1.5748, -0.18732427, -0.46812427, 1.8556
    .float 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0

/* Limited-range BT.601 constants (mode 3) */
.balign 64
.Lv_bt601_lim:
    .float -16.0, 1.16438356, 1.59602679, -0.39176229, -0.81296765, 2.01723214
    .float 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0

.balign 64
.Lv_alpha_mask:
    .long 0xff000000, 0xff000000, 0xff000000, 0xff000000
    .long 0xff000000, 0xff000000, 0xff000000, 0xff000000
    .long 0xff000000, 0xff000000, 0xff000000, 0xff000000
    .long 0xff000000, 0xff000000, 0xff000000, 0xff000000

.balign 64
.Lv_mask_ff:
    .long 0x000000ff, 0x000000ff, 0x000000ff, 0x000000ff
    .long 0x000000ff, 0x000000ff, 0x000000ff, 0x000000ff
    .long 0x000000ff, 0x000000ff, 0x000000ff, 0x000000ff
    .long 0x000000ff, 0x000000ff, 0x000000ff, 0x000000ff

.balign 64
.Lv_lane_0_15:
    .long 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15

.balign 64
.Lv_lane_f_0_15:
    .float 0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0
    .float 8.0, 9.0, 10.0, 11.0, 12.0, 13.0, 14.0, 15.0

.balign 64
.Lv_night_r: .float 0.15
.Lv_night_g: .float 1.35
.Lv_night_b: .float 0.25

.balign 64
.Lv_dup8_lo:
    .long 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7
.balign 64
.Lv_dup8_hi:
    .long 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15
.balign 64
.Lv_all0:
    .long 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
.balign 64
.Lv_all15:
    .long 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15

.text

/*
 * void mvex_prepare_video_fx(const int32_t *milli_params_4, uint32_t limited_range,
 *                            struct mvex_video_fx_vec *out_fx)
 *   milli_params_4 = { brightness_milli, contrast_milli, saturation_milli, gamma_milli }
 *   Pure ZMM conversion -- ZERO x87!
 */
.globl mvex_prepare_video_fx
.type mvex_prepare_video_fx, @function
mvex_prepare_video_fx:
    /* Copy base color matrix (6 floats) in ZMM: 0=BT601_full, 1=BT709_lim, 2=BT709_full, 3=BT601_lim */
    cmpl $1, %esi
    je .Lfx_bt709_lim
    cmpl $2, %esi
    je .Lfx_bt709_full
    cmpl $3, %esi
    je .Lfx_bt601_lim
    vmovaps .Lv_bt601_full(%rip), %zmm0
    jmp .Lfx_store_base
.Lfx_bt709_lim:
    vmovaps .Lv_bt709_lim(%rip), %zmm0
    jmp .Lfx_store_base
.Lfx_bt709_full:
    vmovaps .Lv_bt709_full(%rip), %zmm0
    jmp .Lfx_store_base
.Lfx_bt601_lim:
    vmovaps .Lv_bt601_lim(%rip), %zmm0
.Lfx_store_base:
    vmovaps %zmm0, 0(%rdx)

    /* Convert 4 integer milli-params to floats strictly inside ZMM */
    pushq %rbp
    movq %rsp, %rbp
    subq $128, %rsp
    andq $-64, %rsp
    movl 0(%rdi), %eax
    movl %eax, 0(%rsp)
    movl 4(%rdi), %eax
    movl %eax, 4(%rsp)
    movl 8(%rdi), %eax
    movl %eax, 8(%rsp)
    movl 12(%rdi), %eax
    movl %eax, 12(%rsp)
    vcvtfxpntdq2ps $0, 0(%rsp), %zmm1
    vbroadcastss .Lv_inv1000(%rip), %zmm2
    vmulps %zmm2, %zmm1, %zmm1
    /* Scale brightness (lane 0) by 255.0 */
    vbroadcastss .Lv_255(%rip), %zmm3
    movl $1, %eax
    kmov %eax, %k1
    vmulps %zmm3, %zmm1, %zmm1 {%k1}
    vmovaps %zmm1, 0(%rsp)

    movl 0(%rsp), %eax
    movl %eax, 24(%rdx)        /* brightness */
    movl 4(%rsp), %eax
    movl %eax, 28(%rdx)        /* contrast */
    movl 8(%rsp), %eax
    movl %eax, 32(%rdx)        /* saturation */
    movl 12(%rsp), %eax
    movl %eax, 36(%rdx)        /* gamma */

    /* do_gamma = (gamma_milli != 1000) */
    xorl %eax, %eax
    cmpl $1000, 12(%rdi)
    setne %al
    movl %eax, 40(%rdx)

    movq %rbp, %rsp
    popq %rbp
    ret

/*
 * void mvex_yuv_row_to_rgba(const uint8_t *y, const uint8_t *u, const uint8_t *v,
 *                           uint32_t *dst, uint32_t width, const struct mvex_video_fx_vec *fx)
 *   rdi=y, rsi=u, rdx=v, rcx=dst, r8d=width (multiple of 16), r9=fx
 */
.globl mvex_yuv_row_to_rgba
.type mvex_yuv_row_to_rgba, @function
mvex_yuv_row_to_rgba:
    shrl $4, %r8d
    testl %r8d, %r8d
    jz .Lyuv_done

    /* Broadcast FX constants into ZMM16..ZMM31 */
    vbroadcastss 0(%r9), %zmm16          /* y_bias */
    vbroadcastss 4(%r9), %zmm17          /* y_scale */
    vbroadcastss 8(%r9), %zmm18          /* cr_r */
    vbroadcastss 12(%r9), %zmm19         /* cb_g */
    vbroadcastss 16(%r9), %zmm20         /* cr_g */
    vbroadcastss 20(%r9), %zmm21         /* cb_b */
    vbroadcastss 24(%r9), %zmm22         /* brightness */
    vbroadcastss 28(%r9), %zmm23         /* contrast */
    vbroadcastss 32(%r9), %zmm24         /* saturation */
    vbroadcastss 36(%r9), %zmm25         /* gamma */
    vbroadcastss .Lv_128(%rip), %zmm26
    vbroadcastss .Lv_zero(%rip), %zmm27
    vbroadcastss .Lv_255(%rip), %zmm28
    vmovdqa32    .Lv_alpha_mask(%rip), %zmm29
    movl 40(%r9), %r10d                  /* do_gamma flag */

.Lyuv_loop:
    /* Hardware {uint8} up-convert directly into 16 x float32 lanes! */
    vmovaps (%rdi){uint8}, %zmm0         /* Y */
    vmovaps (%rsi){uint8}, %zmm1         /* U */
    vmovaps (%rdx){uint8}, %zmm2         /* V */

    /* Y' = (Y + y_bias) * y_scale; U' = (U - 128) * sat; V' = (V - 128) * sat */
    vaddps %zmm16, %zmm0, %zmm0
    vmulps %zmm17, %zmm0, %zmm0
    vsubps %zmm26, %zmm1, %zmm1
    vsubps %zmm26, %zmm2, %zmm2
    vmulps %zmm24, %zmm1, %zmm1
    vmulps %zmm24, %zmm2, %zmm2

    /* Contrast + brightness on luma: Y'' = (Y' - 128)*contrast + 128 + brightness */
    vsubps %zmm26, %zmm0, %zmm3
    vmovaps %zmm26, %zmm0
    vfmadd231ps %zmm23, %zmm3, %zmm0
    vaddps %zmm22, %zmm0, %zmm0

    /* R = Y + cr_r * V */
    vmovaps %zmm0, %zmm4
    vfmadd231ps %zmm18, %zmm2, %zmm4

    /* G = Y + cb_g * U + cr_g * V */
    vmovaps %zmm0, %zmm5
    vfmadd231ps %zmm19, %zmm1, %zmm5
    vfmadd231ps %zmm20, %zmm2, %zmm5

    /* B = Y + cb_b * U */
    vmovaps %zmm0, %zmm6
    vfmadd231ps %zmm21, %zmm1, %zmm6

    /* Clamp [0, 255] branchlessly */
    vgmaxps %zmm27, %zmm4, %zmm4
    vgminps %zmm28, %zmm4, %zmm4
    vgmaxps %zmm27, %zmm5, %zmm5
    vgminps %zmm28, %zmm5, %zmm5
    vgmaxps %zmm27, %zmm6, %zmm6
    vgminps %zmm28, %zmm6, %zmm6

    /* Optional hardware KNC MVEX Gamma via vlog2ps + vmulps + vexp223ps! */
    testl %r10d, %r10d
    jz .Lyuv_pack

    vbroadcastss .Lv_inv255(%rip), %zmm7
    vbroadcastss .Lv_eps(%rip), %zmm8
    vbroadcastss .Lv_2p24(%rip), %zmm9

    vmulps %zmm7, %zmm4, %zmm4
    vgmaxps %zmm8, %zmm4, %zmm4
    vlog2ps %zmm4, %zmm4
    vmulps %zmm25, %zmm4, %zmm4
    vmulps %zmm9, %zmm4, %zmm4
    vcvtfxpntps2dq $0, %zmm4, %zmm4
    vexp223ps %zmm4, %zmm4
    vmulps %zmm28, %zmm4, %zmm4

    vmulps %zmm7, %zmm5, %zmm5
    vgmaxps %zmm8, %zmm5, %zmm5
    vlog2ps %zmm5, %zmm5
    vmulps %zmm25, %zmm5, %zmm5
    vmulps %zmm9, %zmm5, %zmm5
    vcvtfxpntps2dq $0, %zmm5, %zmm5
    vexp223ps %zmm5, %zmm5
    vmulps %zmm28, %zmm5, %zmm5

    vmulps %zmm7, %zmm6, %zmm6
    vgmaxps %zmm8, %zmm6, %zmm6
    vlog2ps %zmm6, %zmm6
    vmulps %zmm25, %zmm6, %zmm6
    vmulps %zmm9, %zmm6, %zmm6
    vcvtfxpntps2dq $0, %zmm6, %zmm6
    vexp223ps %zmm6, %zmm6
    vmulps %zmm28, %zmm6, %zmm6

    vgmaxps %zmm27, %zmm4, %zmm4
    vgminps %zmm28, %zmm4, %zmm4
    vgmaxps %zmm27, %zmm5, %zmm5
    vgminps %zmm28, %zmm5, %zmm5
    vgmaxps %zmm27, %zmm6, %zmm6
    vgminps %zmm28, %zmm6, %zmm6

.Lyuv_pack:
    vcvtfxpntps2dq $0, %zmm4, %zmm4
    vcvtfxpntps2dq $0, %zmm5, %zmm5
    vcvtfxpntps2dq $0, %zmm6, %zmm6
    vpslld $8, %zmm5, %zmm5
    vpslld $16, %zmm6, %zmm6
    vpord %zmm5, %zmm4, %zmm4
    vpord %zmm6, %zmm4, %zmm4
    vpord %zmm29, %zmm4, %zmm4
    vmovdqa32 %zmm4, 0(%rcx)

    addq $16, %rdi
    addq $16, %rsi
    addq $16, %rdx
    addq $64, %rcx
    decl %r8d
    jnz .Lyuv_loop
.Lyuv_done:
    ret

/*
 * void mvex_yuv420_row_to_rgba(const uint8_t *y, const uint8_t *u, const uint8_t *v,
 *                              uint32_t *dst, uint32_t width, const struct mvex_video_fx_vec *fx)
 *   Direct 32-pixels/iter YUV420 -> RGBA8888: loads 32 Y bytes (2 x 16B aligned) and
 *   16 U + 16 V bytes (strictly 16B aligned for KNC vmovaps {uint8}!), hardware-doubles
 *   low 8 and high 8 chroma bytes via dual KNC vpermd! Zero scalar upsampling!
 */
.globl mvex_yuv420_row_to_rgba
.type mvex_yuv420_row_to_rgba, @function
mvex_yuv420_row_to_rgba:
    shrl $5, %r8d                        /* pairs of 16 pixels (32 px / iter) */
    testl %r8d, %r8d
    jz .Ly420_done

    vbroadcastss 0(%r9), %zmm16          /* y_bias */
    vbroadcastss 4(%r9), %zmm17          /* y_scale */
    vbroadcastss 8(%r9), %zmm18          /* cr_r */
    vbroadcastss 12(%r9), %zmm19         /* cb_g */
    vbroadcastss 16(%r9), %zmm20         /* cr_g */
    vbroadcastss 20(%r9), %zmm21         /* cb_b */
    vbroadcastss 24(%r9), %zmm22         /* brightness */
    vbroadcastss 28(%r9), %zmm23         /* contrast */
    vbroadcastss 32(%r9), %zmm24         /* saturation */
    vbroadcastss 36(%r9), %zmm25         /* gamma */
    vbroadcastss .Lv_128(%rip), %zmm26
    vbroadcastss .Lv_zero(%rip), %zmm27
    vbroadcastss .Lv_255(%rip), %zmm28
    vmovdqa32    .Lv_alpha_mask(%rip), %zmm29
    vmovdqa32    .Lv_dup8_lo(%rip), %zmm30
    vmovdqa32    .Lv_dup8_hi(%rip), %zmm31
    movl 40(%r9), %r10d                  /* do_gamma flag */

.Ly420_loop:
    /* Strictly 16-byte aligned {uint8} chroma loads for 32 pixels! */
    vmovaps (%rsi){uint8}, %zmm14        /* 16 U */
    vmovaps (%rdx){uint8}, %zmm15        /* 16 V */

    /* Pre-center and saturate all 16 U & 16 V once before duplicating */
    vsubps %zmm26, %zmm14, %zmm14
    vsubps %zmm26, %zmm15, %zmm15
    vmulps %zmm24, %zmm14, %zmm14
    vmulps %zmm24, %zmm15, %zmm15

    /* ==== FIRST 16 PIXELS (lanes 0..7 of U/V duplicated) ==== */
    vmovaps 0(%rdi){uint8}, %zmm0        /* Y[0..15] */
    vpermd %zmm14, %zmm30, %zmm1         /* U0,U0..U7,U7 */
    vpermd %zmm15, %zmm30, %zmm2         /* V0,V0..V7,V7 */

    vaddps %zmm16, %zmm0, %zmm0
    vmulps %zmm17, %zmm0, %zmm0
    vsubps %zmm26, %zmm0, %zmm3
    vmovaps %zmm26, %zmm0
    vfmadd231ps %zmm23, %zmm3, %zmm0
    vaddps %zmm22, %zmm0, %zmm0

    vmovaps %zmm0, %zmm4
    vfmadd231ps %zmm18, %zmm2, %zmm4
    vmovaps %zmm0, %zmm5
    vfmadd231ps %zmm19, %zmm1, %zmm5
    vfmadd231ps %zmm20, %zmm2, %zmm5
    vmovaps %zmm0, %zmm6
    vfmadd231ps %zmm21, %zmm1, %zmm6

    vgmaxps %zmm27, %zmm4, %zmm4
    vgminps %zmm28, %zmm4, %zmm4
    vgmaxps %zmm27, %zmm5, %zmm5
    vgminps %zmm28, %zmm5, %zmm5
    vgmaxps %zmm27, %zmm6, %zmm6
    vgminps %zmm28, %zmm6, %zmm6

    testl %r10d, %r10d
    jz .Ly420_pack0
    vbroadcastss .Lv_inv255(%rip), %zmm7
    vbroadcastss .Lv_eps(%rip), %zmm8
    vbroadcastss .Lv_2p24(%rip), %zmm9
    vmulps %zmm7, %zmm4, %zmm4
    vgmaxps %zmm8, %zmm4, %zmm4
    vlog2ps %zmm4, %zmm4
    vmulps %zmm25, %zmm4, %zmm4
    vmulps %zmm9, %zmm4, %zmm4
    vcvtfxpntps2dq $0, %zmm4, %zmm4
    vexp223ps %zmm4, %zmm4
    vmulps %zmm28, %zmm4, %zmm4
    vmulps %zmm7, %zmm5, %zmm5
    vgmaxps %zmm8, %zmm5, %zmm5
    vlog2ps %zmm5, %zmm5
    vmulps %zmm25, %zmm5, %zmm5
    vmulps %zmm9, %zmm5, %zmm5
    vcvtfxpntps2dq $0, %zmm5, %zmm5
    vexp223ps %zmm5, %zmm5
    vmulps %zmm28, %zmm5, %zmm5
    vmulps %zmm7, %zmm6, %zmm6
    vgmaxps %zmm8, %zmm6, %zmm6
    vlog2ps %zmm6, %zmm6
    vmulps %zmm25, %zmm6, %zmm6
    vmulps %zmm9, %zmm6, %zmm6
    vcvtfxpntps2dq $0, %zmm6, %zmm6
    vexp223ps %zmm6, %zmm6
    vmulps %zmm28, %zmm6, %zmm6
    vgmaxps %zmm27, %zmm4, %zmm4
    vgminps %zmm28, %zmm4, %zmm4
    vgmaxps %zmm27, %zmm5, %zmm5
    vgminps %zmm28, %zmm5, %zmm5
    vgmaxps %zmm27, %zmm6, %zmm6
    vgminps %zmm28, %zmm6, %zmm6
.Ly420_pack0:
    vcvtfxpntps2dq $0, %zmm4, %zmm4
    vcvtfxpntps2dq $0, %zmm5, %zmm5
    vcvtfxpntps2dq $0, %zmm6, %zmm6
    vpslld $8, %zmm5, %zmm5
    vpslld $16, %zmm6, %zmm6
    vpord %zmm5, %zmm4, %zmm4
    vpord %zmm6, %zmm4, %zmm4
    vpord %zmm29, %zmm4, %zmm4
    vmovdqa32 %zmm4, 0(%rcx)

    /* ==== SECOND 16 PIXELS (lanes 8..15 of U/V duplicated) ==== */
    vmovaps 16(%rdi){uint8}, %zmm0       /* Y[16..31] */
    vpermd %zmm14, %zmm31, %zmm1         /* U8,U8..U15,U15 */
    vpermd %zmm15, %zmm31, %zmm2         /* V8,V8..V15,V15 */

    vaddps %zmm16, %zmm0, %zmm0
    vmulps %zmm17, %zmm0, %zmm0
    vsubps %zmm26, %zmm0, %zmm3
    vmovaps %zmm26, %zmm0
    vfmadd231ps %zmm23, %zmm3, %zmm0
    vaddps %zmm22, %zmm0, %zmm0

    vmovaps %zmm0, %zmm4
    vfmadd231ps %zmm18, %zmm2, %zmm4
    vmovaps %zmm0, %zmm5
    vfmadd231ps %zmm19, %zmm1, %zmm5
    vfmadd231ps %zmm20, %zmm2, %zmm5
    vmovaps %zmm0, %zmm6
    vfmadd231ps %zmm21, %zmm1, %zmm6

    vgmaxps %zmm27, %zmm4, %zmm4
    vgminps %zmm28, %zmm4, %zmm4
    vgmaxps %zmm27, %zmm5, %zmm5
    vgminps %zmm28, %zmm5, %zmm5
    vgmaxps %zmm27, %zmm6, %zmm6
    vgminps %zmm28, %zmm6, %zmm6

    testl %r10d, %r10d
    jz .Ly420_pack1
    vbroadcastss .Lv_inv255(%rip), %zmm7
    vbroadcastss .Lv_eps(%rip), %zmm8
    vbroadcastss .Lv_2p24(%rip), %zmm9
    vmulps %zmm7, %zmm4, %zmm4
    vgmaxps %zmm8, %zmm4, %zmm4
    vlog2ps %zmm4, %zmm4
    vmulps %zmm25, %zmm4, %zmm4
    vmulps %zmm9, %zmm4, %zmm4
    vcvtfxpntps2dq $0, %zmm4, %zmm4
    vexp223ps %zmm4, %zmm4
    vmulps %zmm28, %zmm4, %zmm4
    vmulps %zmm7, %zmm5, %zmm5
    vgmaxps %zmm8, %zmm5, %zmm5
    vlog2ps %zmm5, %zmm5
    vmulps %zmm25, %zmm5, %zmm5
    vmulps %zmm9, %zmm5, %zmm5
    vcvtfxpntps2dq $0, %zmm5, %zmm5
    vexp223ps %zmm5, %zmm5
    vmulps %zmm28, %zmm5, %zmm5
    vmulps %zmm7, %zmm6, %zmm6
    vgmaxps %zmm8, %zmm6, %zmm6
    vlog2ps %zmm6, %zmm6
    vmulps %zmm25, %zmm6, %zmm6
    vmulps %zmm9, %zmm6, %zmm6
    vcvtfxpntps2dq $0, %zmm6, %zmm6
    vexp223ps %zmm6, %zmm6
    vmulps %zmm28, %zmm6, %zmm6
    vgmaxps %zmm27, %zmm4, %zmm4
    vgminps %zmm28, %zmm4, %zmm4
    vgmaxps %zmm27, %zmm5, %zmm5
    vgminps %zmm28, %zmm5, %zmm5
    vgmaxps %zmm27, %zmm6, %zmm6
    vgminps %zmm28, %zmm6, %zmm6
.Ly420_pack1:
    vcvtfxpntps2dq $0, %zmm4, %zmm4
    vcvtfxpntps2dq $0, %zmm5, %zmm5
    vcvtfxpntps2dq $0, %zmm6, %zmm6
    vpslld $8, %zmm5, %zmm5
    vpslld $16, %zmm6, %zmm6
    vpord %zmm5, %zmm4, %zmm4
    vpord %zmm6, %zmm4, %zmm4
    vpord %zmm29, %zmm4, %zmm4
    vmovdqa32 %zmm4, 64(%rcx)

    addq $32, %rdi
    addq $16, %rsi
    addq $16, %rdx
    addq $128, %rcx
    decl %r8d
    jnz .Ly420_loop
.Ly420_done:
    ret

/*
 * Parameterized 512-bit KNC MVEX 2D Centered [3/4, 1/4] x [3/4, 1/4] Bilinear
 * YUV420 (8-bit {uint8} or 10-bit {uint16}) -> RGBA8888 (GDDR5 or direct PCIe vmovnrngoaps).
 *   is_10bit = 0: uint8  (step_y=32, step_uv=16, load {uint8})
 *   is_10bit = 1: uint16 (step_y=64, step_uv=32, load {uint16} + exact *0.25 scale -> 0..255.75!)
 *   is_nt    = 0: vmovdqa32 store to GDDR5
 *   is_nt    = 1: vmovnrngoaps non-temporal streaming store straight to PCIe /dev/phihost + fence
 *
 * ZERO stack spills inside hot loop, ZERO x87, ZERO unaligned loads!
 */
.macro MVEX_YUV420_BILINEAR_KERNEL name, is_10bit, is_nt
.globl \name
.type \name, @function
\name:
    movl 8(%rsp), %r11d                  /* width (multiple of 32) */
    movq 16(%rsp), %r10                  /* fx */
    shrl $5, %r11d                       /* iters = width / 32 */
    testl %r11d, %r11d
    jz .Ldone_\name

    /* Persistent constants in ZMM16..ZMM31 */
    vbroadcastss 0(%r10), %zmm16         /* y_bias */
    vbroadcastss 4(%r10), %zmm17         /* y_scale */
    vbroadcastss 8(%r10), %zmm18         /* cr_r */
    vbroadcastss 12(%r10), %zmm19        /* cb_g */
    vbroadcastss 16(%r10), %zmm20        /* cr_g */
    vbroadcastss 20(%r10), %zmm21        /* cb_b */
    vbroadcastss 24(%r10), %zmm22        /* brightness */
    vbroadcastss 28(%r10), %zmm23        /* contrast */
    vbroadcastss 32(%r10), %zmm24        /* saturation */
    vbroadcastss .Lv_0_25(%rip), %zmm25  /* 0.25 exact power-of-two weight (& 10->8 scale!) */
    vbroadcastss .Lv_128(%rip), %zmm26
    vbroadcastss .Lv_zero(%rip), %zmm27
    vbroadcastss .Lv_255(%rip), %zmm28
    vmovdqa32    .Lv_alpha_mask(%rip), %zmm29
    vmovdqa32    .Lv_dup8_lo(%rip), %zmm30
    vmovdqa32    .Lv_dup8_hi(%rip), %zmm31

    movl $0xaaaa, %eax
    kmov %eax, %k3                       /* odd-lane merge mask 0xAAAA */
    movl 40(%r10), %eax                  /* do_gamma flag in %eax */

    /* Prolog: load chunk 0 U_cur (zmm11) & V_cur (zmm14), vertical blend + center + sat */
.if \is_10bit
    vmovaps 0(%rsi){uint16}, %zmm11
    vmovaps 0(%rdx){uint16}, %zmm0
    vmulps %zmm25, %zmm11, %zmm11        /* 10-bit -> exact 0..255.75 */
    vmulps %zmm25, %zmm0, %zmm0
.else
    vmovaps 0(%rsi){uint8}, %zmm11
    vmovaps 0(%rdx){uint8}, %zmm0
.endif
    vsubps %zmm11, %zmm0, %zmm0
    vfmadd231ps %zmm25, %zmm0, %zmm11    /* u_pri + 0.25*(u_sec - u_pri) */
    vsubps %zmm26, %zmm11, %zmm11
    vmulps %zmm24, %zmm11, %zmm11

.if \is_10bit
    vmovaps 0(%rcx){uint16}, %zmm14
    vmovaps 0(%r8){uint16}, %zmm1
    vmulps %zmm25, %zmm14, %zmm14
    vmulps %zmm25, %zmm1, %zmm1
.else
    vmovaps 0(%rcx){uint8}, %zmm14
    vmovaps 0(%r8){uint8}, %zmm1
.endif
    vsubps %zmm14, %zmm1, %zmm1
    vfmadd231ps %zmm25, %zmm1, %zmm14
    vsubps %zmm26, %zmm14, %zmm14
    vmulps %zmm24, %zmm14, %zmm14

.if \is_10bit
    addq $32, %rsi
    addq $32, %rdx
    addq $32, %rcx
    addq $32, %r8
.else
    addq $16, %rsi
    addq $16, %rdx
    addq $16, %rcx
    addq $16, %r8
.endif

    /* Clamp left border: U_prev = broadcast(U_cur[0]), V_prev = broadcast(V_cur[0]) */
    vmovdqa32 .Lv_all0(%rip), %zmm0
    vpermd %zmm11, %zmm0, %zmm10
    vpermd %zmm14, %zmm0, %zmm13

.Lloop_\name:
    cmpl $1, %r11d
    je .Llast_\name

    /* Load & vertically filter next 16 chroma samples into U_next (zmm12), V_next (zmm15) */
.if \is_10bit
    vmovaps 0(%rsi){uint16}, %zmm12
    vmovaps 0(%rdx){uint16}, %zmm0
    vmulps %zmm25, %zmm12, %zmm12
    vmulps %zmm25, %zmm0, %zmm0
.else
    vmovaps 0(%rsi){uint8}, %zmm12
    vmovaps 0(%rdx){uint8}, %zmm0
.endif
    vsubps %zmm12, %zmm0, %zmm0
    vfmadd231ps %zmm25, %zmm0, %zmm12
    vsubps %zmm26, %zmm12, %zmm12
    vmulps %zmm24, %zmm12, %zmm12

.if \is_10bit
    vmovaps 0(%rcx){uint16}, %zmm15
    vmovaps 0(%r8){uint16}, %zmm1
    vmulps %zmm25, %zmm15, %zmm15
    vmulps %zmm25, %zmm1, %zmm1
.else
    vmovaps 0(%rcx){uint8}, %zmm15
    vmovaps 0(%r8){uint8}, %zmm1
.endif
    vsubps %zmm15, %zmm1, %zmm1
    vfmadd231ps %zmm25, %zmm1, %zmm15
    vsubps %zmm26, %zmm15, %zmm15
    vmulps %zmm24, %zmm15, %zmm15

.if \is_10bit
    addq $32, %rsi
    addq $32, %rdx
    addq $32, %rcx
    addq $32, %r8
.else
    addq $16, %rsi
    addq $16, %rdx
    addq $16, %rcx
    addq $16, %r8
.endif
    jmp .Lhfilt_\name

.Llast_\name:
    vmovdqa32 .Lv_all15(%rip), %zmm0
    vpermd %zmm11, %zmm0, %zmm12
    vpermd %zmm14, %zmm0, %zmm15

.Lhfilt_\name:
    valignd $15, %zmm10, %zmm11, %zmm0
    valignd $1,  %zmm11, %zmm12, %zmm1
    vsubps %zmm11, %zmm0, %zmm0
    vmovaps %zmm11, %zmm6
    vfmadd231ps %zmm25, %zmm0, %zmm6     /* U_even */
    vsubps %zmm11, %zmm1, %zmm1
    vmovaps %zmm11, %zmm7
    vfmadd231ps %zmm25, %zmm1, %zmm7     /* U_odd */

    valignd $15, %zmm13, %zmm14, %zmm0
    valignd $1,  %zmm14, %zmm15, %zmm1
    vsubps %zmm14, %zmm0, %zmm0
    vmovaps %zmm14, %zmm8
    vfmadd231ps %zmm25, %zmm0, %zmm8     /* V_even */
    vsubps %zmm14, %zmm1, %zmm1
    vmovaps %zmm14, %zmm9
    vfmadd231ps %zmm25, %zmm1, %zmm9     /* V_odd */

    /* ==== FIRST 16 PIXELS ==== */
.if \is_10bit
    vmovaps 0(%rdi){uint16}, %zmm0
    vmulps %zmm25, %zmm0, %zmm0
.else
    vmovaps 0(%rdi){uint8}, %zmm0
.endif
    vpermd %zmm6, %zmm30, %zmm1
    vpermd %zmm7, %zmm30, %zmm1 {%k3}
    vpermd %zmm8, %zmm30, %zmm2
    vpermd %zmm9, %zmm30, %zmm2 {%k3}

    vaddps %zmm16, %zmm0, %zmm0
    vmulps %zmm17, %zmm0, %zmm0
    vsubps %zmm26, %zmm0, %zmm3
    vmovaps %zmm26, %zmm0
    vfmadd231ps %zmm23, %zmm3, %zmm0
    vaddps %zmm22, %zmm0, %zmm0

    vmovaps %zmm0, %zmm3
    vfmadd231ps %zmm18, %zmm2, %zmm3
    vmovaps %zmm0, %zmm4
    vfmadd231ps %zmm19, %zmm1, %zmm4
    vfmadd231ps %zmm20, %zmm2, %zmm4
    vmovaps %zmm0, %zmm5
    vfmadd231ps %zmm21, %zmm1, %zmm5

    vgmaxps %zmm27, %zmm3, %zmm3
    vgminps %zmm28, %zmm3, %zmm3
    vgmaxps %zmm27, %zmm4, %zmm4
    vgminps %zmm28, %zmm4, %zmm4
    vgmaxps %zmm27, %zmm5, %zmm5
    vgminps %zmm28, %zmm5, %zmm5

    testl %eax, %eax
    jz .Lpack0_\name
    vbroadcastss 36(%r10), %zmm0
    vbroadcastss .Lv_inv255(%rip), %zmm1
    vbroadcastss .Lv_eps(%rip), %zmm2
    vmulps %zmm1, %zmm3, %zmm3
    vgmaxps %zmm2, %zmm3, %zmm3
    vlog2ps %zmm3, %zmm3
    vmulps %zmm0, %zmm3, %zmm3
    vmulps %zmm1, %zmm4, %zmm4
    vgmaxps %zmm2, %zmm4, %zmm4
    vlog2ps %zmm4, %zmm4
    vmulps %zmm0, %zmm4, %zmm4
    vmulps %zmm1, %zmm5, %zmm5
    vgmaxps %zmm2, %zmm5, %zmm5
    vlog2ps %zmm5, %zmm5
    vmulps %zmm0, %zmm5, %zmm5
    vbroadcastss .Lv_2p24(%rip), %zmm1
    vmulps %zmm1, %zmm3, %zmm3
    vcvtfxpntps2dq $0, %zmm3, %zmm3
    vexp223ps %zmm3, %zmm3
    vmulps %zmm28, %zmm3, %zmm3
    vmulps %zmm1, %zmm4, %zmm4
    vcvtfxpntps2dq $0, %zmm4, %zmm4
    vexp223ps %zmm4, %zmm4
    vmulps %zmm28, %zmm4, %zmm4
    vmulps %zmm1, %zmm5, %zmm5
    vcvtfxpntps2dq $0, %zmm5, %zmm5
    vexp223ps %zmm5, %zmm5
    vmulps %zmm28, %zmm5, %zmm5
    vgmaxps %zmm27, %zmm3, %zmm3
    vgminps %zmm28, %zmm3, %zmm3
    vgmaxps %zmm27, %zmm4, %zmm4
    vgminps %zmm28, %zmm4, %zmm4
    vgmaxps %zmm27, %zmm5, %zmm5
    vgminps %zmm28, %zmm5, %zmm5
.Lpack0_\name:
    vcvtfxpntps2dq $0, %zmm3, %zmm3
    vcvtfxpntps2dq $0, %zmm4, %zmm4
    vcvtfxpntps2dq $0, %zmm5, %zmm5
    vpslld $8, %zmm4, %zmm4
    vpslld $16, %zmm5, %zmm5
    vpord %zmm4, %zmm3, %zmm3
    vpord %zmm5, %zmm3, %zmm3
    vpord %zmm29, %zmm3, %zmm3
.if \is_nt
    vmovnrngoaps %zmm3, 0(%r9)
.else
    vmovdqa32 %zmm3, 0(%r9)
.endif

    /* ==== SECOND 16 PIXELS ==== */
.if \is_10bit
    vmovaps 32(%rdi){uint16}, %zmm0
    vmulps %zmm25, %zmm0, %zmm0
.else
    vmovaps 16(%rdi){uint8}, %zmm0
.endif
    vpermd %zmm6, %zmm31, %zmm1
    vpermd %zmm7, %zmm31, %zmm1 {%k3}
    vpermd %zmm8, %zmm31, %zmm2
    vpermd %zmm9, %zmm31, %zmm2 {%k3}

    vaddps %zmm16, %zmm0, %zmm0
    vmulps %zmm17, %zmm0, %zmm0
    vsubps %zmm26, %zmm0, %zmm3
    vmovaps %zmm26, %zmm0
    vfmadd231ps %zmm23, %zmm3, %zmm0
    vaddps %zmm22, %zmm0, %zmm0

    vmovaps %zmm0, %zmm3
    vfmadd231ps %zmm18, %zmm2, %zmm3
    vmovaps %zmm0, %zmm4
    vfmadd231ps %zmm19, %zmm1, %zmm4
    vfmadd231ps %zmm20, %zmm2, %zmm4
    vmovaps %zmm0, %zmm5
    vfmadd231ps %zmm21, %zmm1, %zmm5

    vgmaxps %zmm27, %zmm3, %zmm3
    vgminps %zmm28, %zmm3, %zmm3
    vgmaxps %zmm27, %zmm4, %zmm4
    vgminps %zmm28, %zmm4, %zmm4
    vgmaxps %zmm27, %zmm5, %zmm5
    vgminps %zmm28, %zmm5, %zmm5

    testl %eax, %eax
    jz .Lpack1_\name
    vbroadcastss 36(%r10), %zmm0
    vbroadcastss .Lv_inv255(%rip), %zmm1
    vbroadcastss .Lv_eps(%rip), %zmm2
    vmulps %zmm1, %zmm3, %zmm3
    vgmaxps %zmm2, %zmm3, %zmm3
    vlog2ps %zmm3, %zmm3
    vmulps %zmm0, %zmm3, %zmm3
    vmulps %zmm1, %zmm4, %zmm4
    vgmaxps %zmm2, %zmm4, %zmm4
    vlog2ps %zmm4, %zmm4
    vmulps %zmm0, %zmm4, %zmm4
    vmulps %zmm1, %zmm5, %zmm5
    vgmaxps %zmm2, %zmm5, %zmm5
    vlog2ps %zmm5, %zmm5
    vmulps %zmm0, %zmm5, %zmm5
    vbroadcastss .Lv_2p24(%rip), %zmm1
    vmulps %zmm1, %zmm3, %zmm3
    vcvtfxpntps2dq $0, %zmm3, %zmm3
    vexp223ps %zmm3, %zmm3
    vmulps %zmm28, %zmm3, %zmm3
    vmulps %zmm1, %zmm4, %zmm4
    vcvtfxpntps2dq $0, %zmm4, %zmm4
    vexp223ps %zmm4, %zmm4
    vmulps %zmm28, %zmm4, %zmm4
    vmulps %zmm1, %zmm5, %zmm5
    vcvtfxpntps2dq $0, %zmm5, %zmm5
    vexp223ps %zmm5, %zmm5
    vmulps %zmm28, %zmm5, %zmm5
    vgmaxps %zmm27, %zmm3, %zmm3
    vgminps %zmm28, %zmm3, %zmm3
    vgmaxps %zmm27, %zmm4, %zmm4
    vgminps %zmm28, %zmm4, %zmm4
    vgmaxps %zmm27, %zmm5, %zmm5
    vgminps %zmm28, %zmm5, %zmm5
.Lpack1_\name:
    vcvtfxpntps2dq $0, %zmm3, %zmm3
    vcvtfxpntps2dq $0, %zmm4, %zmm4
    vcvtfxpntps2dq $0, %zmm5, %zmm5
    vpslld $8, %zmm4, %zmm4
    vpslld $16, %zmm5, %zmm5
    vpord %zmm4, %zmm3, %zmm3
    vpord %zmm5, %zmm3, %zmm3
    vpord %zmm29, %zmm3, %zmm3
.if \is_nt
    vmovnrngoaps %zmm3, 64(%r9)
.else
    vmovdqa32 %zmm3, 64(%r9)
.endif

    /* Slide ZMM chroma window forward */
    vmovaps %zmm11, %zmm10
    vmovaps %zmm12, %zmm11
    vmovaps %zmm14, %zmm13
    vmovaps %zmm15, %zmm14

.if \is_10bit
    addq $64, %rdi
.else
    addq $32, %rdi
.endif
    addq $128, %r9
    decl %r11d
    jnz .Lloop_\name
.if \is_nt
    lock addl $0, -4(%rsp)
.endif
.Ldone_\name:
    ret
.endm

MVEX_YUV420_BILINEAR_KERNEL mvex_yuv420_row_to_rgba_bilinear,       0, 0
MVEX_YUV420_BILINEAR_KERNEL mvex_yuv420_row_to_rgba_bilinear_nt,    0, 1
MVEX_YUV420_BILINEAR_KERNEL mvex_yuv420p10_row_to_rgba_bilinear,    1, 0
MVEX_YUV420_BILINEAR_KERNEL mvex_yuv420p10_row_to_rgba_bilinear_nt, 1, 1

/*
 * void mvex_bilinear_scale_row(const uint32_t *src, uint32_t src_w, uint32_t src_h,
 *                              uint32_t *dst, uint32_t dst_w, uint32_t y_q16, uint32_t x_step_q16)
 *   rdi=src, esi=src_w, edx=src_h, rcx=dst, r8d=dst_w (mult 16), r9d=y_q16, 8(%rsp)=x_step_q16
 *   Uses KNC 16-lane hardware vgatherdps + kortest gather loops!
 */
.globl mvex_bilinear_scale_row
.type mvex_bilinear_scale_row, @function
mvex_bilinear_scale_row:
    movl 8(%rsp), %r10d                  /* x_step_q16 */
    shrl $4, %r8d
    testl %r8d, %r8d
    jz .Lsc_done

    /* Compute y0, y1 clamped to src_h-1 without CMOV (KNC lacks CMOV!) */
    movl %r9d, %eax
    shrl $16, %eax                       /* y0 */
    leal -1(%rdx), %r11d                 /* max_y = src_h - 1 */
    cmpl %r11d, %eax
    jbe .Lsc_y0_ok
    movl %r11d, %eax
.Lsc_y0_ok:
    leal 1(%rax), %edx                   /* y1 */
    cmpl %r11d, %edx
    jbe .Lsc_y1_ok
    movl %r11d, %edx
.Lsc_y1_ok:

    /* row0 ptr = src + y0 * src_w * 4; row1 ptr = src + y1 * src_w * 4 */
    imulq %rsi, %rax
    leaq (%rdi,%rax,4), %rax             /* row0 */
    imulq %rsi, %rdx
    leaq (%rdi,%rdx,4), %rdx             /* row1 */

    pushq %rbp
    movq %rsp, %rbp
    subq $128, %rsp
    andq $-64, %rsp
    movl %r9d, %r11d
    andl $0xffff, %r11d
    movl %r11d, 0(%rsp)                  /* fy_int */
    leal -1(%rsi), %r11d                 /* max_x = src_w - 1 */
    movl %r11d, 4(%rsp)
    movl %r10d, 8(%rsp)                  /* x_step_q16 */
    movl %r10d, %r11d
    shll $4, %r11d                       /* 16 * x_step_q16 */
    movl %r11d, 12(%rsp)

    vpbroadcastd 0(%rsp), %zmm20
    vcvtfxpntdq2ps $0, %zmm20, %zmm20
    vbroadcastss .Lv_inv65536(%rip), %zmm21
    vmulps %zmm21, %zmm20, %zmm20        /* fy */
    vbroadcastss .Lv_one(%rip), %zmm22
    vsubps %zmm20, %zmm22, %zmm23        /* 1.0 - fy */

    vpbroadcastd 4(%rsp), %zmm24         /* max_x */
    vpbroadcastd 8(%rsp), %zmm25         /* x_step_q16 */
    vpbroadcastd 12(%rsp), %zmm26        /* 16 * x_step_q16 */
    vmovdqa32 .Lv_lane_0_15(%rip), %zmm27
    vpmulld %zmm25, %zmm27, %zmm27       /* cur_x_q16 = lane * x_step_q16 */
    vmovdqa32 .Lv_mask_ff(%rip), %zmm28
    vmovdqa32 .Lv_alpha_mask(%rip), %zmm29
    movl $0xffff, %r11d
    kmov %r11d, %k7                      /* all-ones mask */

    /* Helper constants for frac_x mask 0xffff */
    movl $0xffff, 16(%rsp)
    vpbroadcastd 16(%rsp), %zmm30
    movl $1, 20(%rsp)
    vpbroadcastd 20(%rsp), %zmm31

.Lsc_loop:
    /* x0 = min(cur_x_q16 >> 16, max_x), x1 = min(x0 + 1, max_x) */
    vpsrld $16, %zmm27, %zmm0
    vpminud %zmm24, %zmm0, %zmm0         /* x0 */
    vpaddd %zmm31, %zmm0, %zmm1
    vpminud %zmm24, %zmm1, %zmm1         /* x1 */

    /* fx = (cur_x_q16 & 0xffff) / 65536.0 */
    vpandd %zmm30, %zmm27, %zmm2
    vcvtfxpntdq2ps $0, %zmm2, %zmm2
    vmulps %zmm21, %zmm2, %zmm2          /* fx */
    vsubps %zmm2, %zmm22, %zmm3          /* 1 - fx */

    /* 4 weights: w00=(1-fx)*(1-fy), w10=fx*(1-fy), w01=(1-fx)*fy, w11=fx*fy */
    vmulps %zmm23, %zmm3, %zmm12         /* w00 */
    vmulps %zmm23, %zmm2, %zmm13         /* w10 */
    vmulps %zmm20, %zmm3, %zmm14         /* w01 */
    vmulps %zmm20, %zmm2, %zmm15         /* w11 */

    /* 4 x KNC hardware vgatherdps loops (p00, p10, p01, p11) */
    kmov %k7, %k1
.Lg00:
    vgatherdps (%rax,%zmm0,4), %zmm4 {%k1}
    kortest %k1, %k1
    jnz .Lg00

    kmov %k7, %k1
.Lg10:
    vgatherdps (%rax,%zmm1,4), %zmm5 {%k1}
    kortest %k1, %k1
    jnz .Lg10

    kmov %k7, %k1
.Lg01:
    vgatherdps (%rdx,%zmm0,4), %zmm6 {%k1}
    kortest %k1, %k1
    jnz .Lg01

    kmov %k7, %k1
.Lg11:
    vgatherdps (%rdx,%zmm1,4), %zmm7 {%k1}
    kortest %k1, %k1
    jnz .Lg11

    /* Channel R (bits 0..7) */
    vpandd %zmm28, %zmm4, %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vmulps %zmm12, %zmm8, %zmm16
    vpandd %zmm28, %zmm5, %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vfmadd231ps %zmm13, %zmm8, %zmm16
    vpandd %zmm28, %zmm6, %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vfmadd231ps %zmm14, %zmm8, %zmm16
    vpandd %zmm28, %zmm7, %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vfmadd231ps %zmm15, %zmm8, %zmm16
    vcvtfxpntps2dq $0, %zmm16, %zmm16

    /* Channel G (bits 8..15) */
    vpsrld $8, %zmm4, %zmm8
    vpandd %zmm28, %zmm8, %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vmulps %zmm12, %zmm8, %zmm17
    vpsrld $8, %zmm5, %zmm8
    vpandd %zmm28, %zmm8, %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vfmadd231ps %zmm13, %zmm8, %zmm17
    vpsrld $8, %zmm6, %zmm8
    vpandd %zmm28, %zmm8, %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vfmadd231ps %zmm14, %zmm8, %zmm17
    vpsrld $8, %zmm7, %zmm8
    vpandd %zmm28, %zmm8, %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vfmadd231ps %zmm15, %zmm8, %zmm17
    vcvtfxpntps2dq $0, %zmm17, %zmm17

    /* Channel B (bits 16..23) */
    vpsrld $16, %zmm4, %zmm8
    vpandd %zmm28, %zmm8, %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vmulps %zmm12, %zmm8, %zmm18
    vpsrld $16, %zmm5, %zmm8
    vpandd %zmm28, %zmm8, %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vfmadd231ps %zmm13, %zmm8, %zmm18
    vpsrld $16, %zmm6, %zmm8
    vpandd %zmm28, %zmm8, %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vfmadd231ps %zmm14, %zmm8, %zmm18
    vpsrld $16, %zmm7, %zmm8
    vpandd %zmm28, %zmm8, %zmm8
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vfmadd231ps %zmm15, %zmm8, %zmm18
    vcvtfxpntps2dq $0, %zmm18, %zmm18

    /* Pack RGBA8888 */
    vpslld $8, %zmm17, %zmm17
    vpslld $16, %zmm18, %zmm18
    vpord %zmm17, %zmm16, %zmm16
    vpord %zmm18, %zmm16, %zmm16
    vpord %zmm29, %zmm16, %zmm16
    vmovdqa32 %zmm16, 0(%rcx)

    vpaddd %zmm26, %zmm27, %zmm27        /* cur_x_q16 += 16 * x_step_q16 */
    addq $64, %rcx
    decl %r8d
    jnz .Lsc_loop

    movq %rbp, %rsp
    popq %rbp
.Lsc_done:
    ret

/*
 * void mvex_conv3x3_fx_row(const uint32_t *prev, const uint32_t *cur, const uint32_t *next,
 *                          uint32_t *dst, uint32_t width, uint32_t fx_mode)
 *   rdi=prev, rsi=cur, rdx=next, rcx=dst, r8d=width (mult 16), r9d=fx_mode (1..4)
 *   Pure 512-bit MVEX spatial convolution using unaligned vloadunpackld/hd!
 */
.globl mvex_conv3x3_fx_row
.type mvex_conv3x3_fx_row, @function
mvex_conv3x3_fx_row:
    shrl $4, %r8d
    testl %r8d, %r8d
    jz .Lfx3_done

    vmovdqa32 .Lv_mask_ff(%rip), %zmm28
    vmovdqa32 .Lv_alpha_mask(%rip), %zmm29
    vbroadcastss .Lv_zero(%rip), %zmm26
    vbroadcastss .Lv_255(%rip), %zmm27

    /* Night-vision mode (4): fast ZMM luma -> phosphor green tint */
    cmpl $4, %r9d
    je .Lfx3_night_prep

    /* Modes 1=Sharpen (c=5, n=-1), 2=Edge (c=4, n=-1), 3=Emboss (c=1, up/left=-1, down/right=+1 +128) */
    cmpl $1, %r9d
    jne .Lfx3_chk2
    vbroadcastss .Lv_5_0(%rip), %zmm20   /* center */
    vbroadcastss .Lv_neg1(%rip), %zmm21  /* N,S,W,E */
    vbroadcastss .Lv_zero(%rip), %zmm22  /* bias */
    jmp .Lfx3_5tap
.Lfx3_chk2:
    cmpl $2, %r9d
    jne .Lfx3_emboss
    vbroadcastss .Lv_2_0(%rip), %zmm20
    vaddps %zmm20, %zmm20, %zmm20        /* center = 4.0 */
    vbroadcastss .Lv_neg1(%rip), %zmm21  /* N,S,W,E = -1.0 */
    vbroadcastss .Lv_zero(%rip), %zmm22
    jmp .Lfx3_5tap
.Lfx3_emboss:
    vbroadcastss .Lv_1_0(%rip), %zmm20   /* center = 1.0 */
    vbroadcastss .Lv_neg1(%rip), %zmm21  /* W/N = -1.0 */
    vbroadcastss .Lv_128(%rip), %zmm22   /* bias = 128.0 */

.Lfx3_5tap:
    /* Preserve first and last vector edges safely by clamping x-1/x+1 on endpoints */
    movl %r8d, %r10d                     /* save total vecs */
    xorl %eax, %eax                      /* vec idx */
.Lfx3_loop:
    /* Load C, N, S aligned */
    vmovdqa32 0(%rsi), %zmm0             /* C */
    vmovdqa32 0(%rdi), %zmm1             /* N */
    vmovdqa32 0(%rdx), %zmm2             /* S */

    /* Load W (cur - 4B) and E (cur + 4B) via KNC vloadunpackld/hd */
    testl %eax, %eax
    jz .Lfx3_w_edge
    vloadunpackld -4(%rsi), %zmm3
    vloadunpackhd 60(%rsi), %zmm3
    jmp .Lfx3_load_e
.Lfx3_w_edge:
    vmovdqa32 %zmm0, %zmm3
.Lfx3_load_e:
    leal 1(%rax), %r11d
    cmpl %r10d, %r11d
    jae .Lfx3_e_edge
    vloadunpackld 4(%rsi), %zmm4
    vloadunpackhd 68(%rsi), %zmm4
    jmp .Lfx3_compute
.Lfx3_e_edge:
    vmovdqa32 %zmm0, %zmm4

.Lfx3_compute:
    /* Apply 5-tap filter across R, G, B channels in ZMM */
    /* ---- R ---- */
    vpandd %zmm28, %zmm0, %zmm5
    vcvtfxpntdq2ps $0, %zmm5, %zmm5
    vmulps %zmm20, %zmm5, %zmm10
    vaddps %zmm22, %zmm10, %zmm10

    vpandd %zmm28, %zmm1, %zmm5
    vpandd %zmm28, %zmm2, %zmm6
    vpaddd %zmm6, %zmm5, %zmm5
    vpandd %zmm28, %zmm3, %zmm6
    vpaddd %zmm6, %zmm5, %zmm5
    vpandd %zmm28, %zmm4, %zmm6
    vpaddd %zmm6, %zmm5, %zmm5
    vcvtfxpntdq2ps $0, %zmm5, %zmm5
    vfmadd231ps %zmm21, %zmm5, %zmm10
    vgmaxps %zmm26, %zmm10, %zmm10
    vgminps %zmm27, %zmm10, %zmm10
    vcvtfxpntps2dq $0, %zmm10, %zmm10

    /* ---- G ---- */
    vpsrld $8, %zmm0, %zmm5
    vpandd %zmm28, %zmm5, %zmm5
    vcvtfxpntdq2ps $0, %zmm5, %zmm5
    vmulps %zmm20, %zmm5, %zmm11
    vaddps %zmm22, %zmm11, %zmm11

    vpsrld $8, %zmm1, %zmm5
    vpandd %zmm28, %zmm5, %zmm5
    vpsrld $8, %zmm2, %zmm6
    vpandd %zmm28, %zmm6, %zmm6
    vpaddd %zmm6, %zmm5, %zmm5
    vpsrld $8, %zmm3, %zmm6
    vpandd %zmm28, %zmm6, %zmm6
    vpaddd %zmm6, %zmm5, %zmm5
    vpsrld $8, %zmm4, %zmm6
    vpandd %zmm28, %zmm6, %zmm6
    vpaddd %zmm6, %zmm5, %zmm5
    vcvtfxpntdq2ps $0, %zmm5, %zmm5
    vfmadd231ps %zmm21, %zmm5, %zmm11
    vgmaxps %zmm26, %zmm11, %zmm11
    vgminps %zmm27, %zmm11, %zmm11
    vcvtfxpntps2dq $0, %zmm11, %zmm11

    /* ---- B ---- */
    vpsrld $16, %zmm0, %zmm5
    vpandd %zmm28, %zmm5, %zmm5
    vcvtfxpntdq2ps $0, %zmm5, %zmm5
    vmulps %zmm20, %zmm5, %zmm12
    vaddps %zmm22, %zmm12, %zmm12

    vpsrld $16, %zmm1, %zmm5
    vpandd %zmm28, %zmm5, %zmm5
    vpsrld $16, %zmm2, %zmm6
    vpandd %zmm28, %zmm6, %zmm6
    vpaddd %zmm6, %zmm5, %zmm5
    vpsrld $16, %zmm3, %zmm6
    vpandd %zmm28, %zmm6, %zmm6
    vpaddd %zmm6, %zmm5, %zmm5
    vpsrld $16, %zmm4, %zmm6
    vpandd %zmm28, %zmm6, %zmm6
    vpaddd %zmm6, %zmm5, %zmm5
    vcvtfxpntdq2ps $0, %zmm5, %zmm5
    vfmadd231ps %zmm21, %zmm5, %zmm12
    vgmaxps %zmm26, %zmm12, %zmm12
    vgminps %zmm27, %zmm12, %zmm12
    vcvtfxpntps2dq $0, %zmm12, %zmm12

    vpslld $8, %zmm11, %zmm11
    vpslld $16, %zmm12, %zmm12
    vpord %zmm11, %zmm10, %zmm10
    vpord %zmm12, %zmm10, %zmm10
    vpord %zmm29, %zmm10, %zmm10
    vmovdqa32 %zmm10, 0(%rcx)

    addq $64, %rdi
    addq $64, %rsi
    addq $64, %rdx
    addq $64, %rcx
    incl %eax
    cmpl %r10d, %eax
    jb .Lfx3_loop
    ret

.Lfx3_night_prep:
    vbroadcastss .Lv_luma_r(%rip), %zmm20
    vbroadcastss .Lv_luma_g(%rip), %zmm21
    vbroadcastss .Lv_luma_b(%rip), %zmm22
    vbroadcastss .Lv_night_r(%rip), %zmm23
    vbroadcastss .Lv_night_g(%rip), %zmm24
    vbroadcastss .Lv_night_b(%rip), %zmm25
.Lfx3_night_loop:
    vmovdqa32 0(%rsi), %zmm0
    vpandd %zmm28, %zmm0, %zmm1
    vpsrld $8, %zmm0, %zmm2
    vpandd %zmm28, %zmm2, %zmm2
    vpsrld $16, %zmm0, %zmm3
    vpandd %zmm28, %zmm3, %zmm3
    vcvtfxpntdq2ps $0, %zmm1, %zmm1
    vcvtfxpntdq2ps $0, %zmm2, %zmm2
    vcvtfxpntdq2ps $0, %zmm3, %zmm3

    vmulps %zmm20, %zmm1, %zmm4
    vfmadd231ps %zmm21, %zmm2, %zmm4
    vfmadd231ps %zmm22, %zmm3, %zmm4    /* luma */

    vmulps %zmm23, %zmm4, %zmm5
    vmulps %zmm24, %zmm4, %zmm6
    vmulps %zmm25, %zmm4, %zmm7
    vgminps %zmm27, %zmm5, %zmm5
    vgminps %zmm27, %zmm6, %zmm6
    vgminps %zmm27, %zmm7, %zmm7
    vcvtfxpntps2dq $0, %zmm5, %zmm5
    vcvtfxpntps2dq $0, %zmm6, %zmm6
    vcvtfxpntps2dq $0, %zmm7, %zmm7
    vpslld $8, %zmm6, %zmm6
    vpslld $16, %zmm7, %zmm7
    vpord %zmm6, %zmm5, %zmm5
    vpord %zmm7, %zmm5, %zmm5
    vpord %zmm29, %zmm5, %zmm5
    vmovdqa32 %zmm5, 0(%rcx)

    addq $64, %rsi
    addq $64, %rcx
    decl %r8d
    jnz .Lfx3_night_loop
.Lfx3_done:
    ret

/*
 * void mvex_render_viz_row(uint32_t *dst, uint32_t width, uint32_t row, uint32_t height,
 *                          const uint16_t *spec64, const int16_t *wave128, uint32_t tick)
 *   rdi=dst, esi=width (mult 16), edx=row, ecx=height, r8=spec64, r9=wave128, 8(%rsp)=tick
 *   Pure 512-bit MVEX neon spectrum analyzer + oscilloscope row renderer!
 */
.globl mvex_render_viz_row
.type mvex_render_viz_row, @function
mvex_render_viz_row:
    movl 8(%rsp), %r10d                  /* tick */
    shrl $4, %esi
    testl %esi, %esi
    jz .Lviz_done

    pushq %rbp
    movq %rsp, %rbp
    subq $128, %rsp
    andq $-64, %rsp

    /* Store scalar ints for ZMM broadcast */
    movl %edx, 0(%rsp)                   /* row */
    movl %ecx, 4(%rsp)                   /* height */
    movl %esi, %eax
    shll $4, %eax
    movl %eax, 8(%rsp)                   /* width */
    movl %r10d, 12(%rsp)                 /* tick */
    movl $64, 16(%rsp)
    movl $128, 20(%rsp)
    movl $1000, 24(%rsp)
    movl $16, 28(%rsp)

    /* Compute row_norm = 1.0 - row/height (0 at bottom, 1 at top) inside ZMM */
    vpbroadcastd 0(%rsp), %zmm20
    vcvtfxpntdq2ps $0, %zmm20, %zmm20    /* row_f */
    vpbroadcastd 4(%rsp), %zmm21
    vcvtfxpntdq2ps $0, %zmm21, %zmm21    /* h_f */
    vrcp23ps %zmm21, %zmm22              /* 1/h */
    vmulps %zmm22, %zmm20, %zmm20        /* y_top = row / h */
    vbroadcastss .Lv_one(%rip), %zmm23
    vsubps %zmm20, %zmm23, %zmm24        /* y_bot = 1.0 - row/h */

    /* inv_w = vrcp23ps(width) */
    vpbroadcastd 8(%rsp), %zmm25
    vcvtfxpntdq2ps $0, %zmm25, %zmm25
    vrcp23ps %zmm25, %zmm25              /* 1/w */

    vpbroadcastd 16(%rsp), %zmm26
    vcvtfxpntdq2ps $0, %zmm26, %zmm26    /* 64.0 */
    vpbroadcastd 20(%rsp), %zmm27
    vcvtfxpntdq2ps $0, %zmm27, %zmm27    /* 128.0 */

    vmovaps .Lv_lane_f_0_15(%rip), %zmm19 /* cur_x = 0..15 */
    vpbroadcastd 28(%rsp), %zmm18
    vcvtfxpntdq2ps $0, %zmm18, %zmm18    /* 16.0 */
    vmovdqa32 .Lv_alpha_mask(%rip), %zmm29
    vbroadcastss .Lv_inv1000(%rip), %zmm30
    vbroadcastss .Lv_255(%rip), %zmm31

    /* Base dark background color: R=12, G=16+18*y_top, B=28+28*y_top */
    movl $12, 32(%rsp)
    movl $16, 36(%rsp)
    movl $28, 40(%rsp)
    movl $63, 44(%rsp)
    movl $127, 48(%rsp)
    movl $18, 52(%rsp)

.Lviz_loop:
    /* x_norm = cur_x * inv_w */
    vmulps %zmm25, %zmm19, %zmm0

    /* Background R/G/B */
    vpbroadcastd 32(%rsp), %zmm1
    vcvtfxpntdq2ps $0, %zmm1, %zmm1      /* bg R = 12 */
    vpbroadcastd 36(%rsp), %zmm2
    vcvtfxpntdq2ps $0, %zmm2, %zmm2      /* bg G */
    vpbroadcastd 52(%rsp), %zmm4
    vcvtfxpntdq2ps $0, %zmm4, %zmm4
    vfmadd231ps %zmm4, %zmm20, %zmm2
    vpbroadcastd 40(%rsp), %zmm3
    vcvtfxpntdq2ps $0, %zmm3, %zmm3      /* bg B */
    vfmadd231ps %zmm4, %zmm20, %zmm3

    /* Spectrum bin index: bin = min(floor(x_norm * 64), 63) */
    vmulps %zmm26, %zmm0, %zmm5
    vcvtfxpntps2dq $3, %zmm5, %zmm6
    vpbroadcastd 44(%rsp), %zmm7
    vpminsd %zmm7, %zmm6, %zmm6          /* bin 0..63 */

    /* Gather 32-bit aligned spec64_u32[bin] with scale 4 (KNC requires 4B alignment for vpgatherdd!) */
    movl $0xffff, %eax
    kmov %eax, %k1
.Lviz_gspec:
    vpgatherdd (%r8,%zmm6,4), %zmm8 {%k1}
    kortest %k1, %k1
    jnz .Lviz_gspec
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    vmulps %zmm30, %zmm8, %zmm8          /* bar_h = spec / 1000.0 (0..1) */

    /* Inside bar mask: y_bot < bar_h * 0.85 */
    vbroadcastss .Lv_0_5(%rip), %zmm9
    vaddps %zmm9, %zmm23, %zmm9          /* 1.5? no, use bar_h * 0.85 directly */
    /* Compare y_bot < bar_h */
    vcmpps $1, %zmm8, %zmm24, %k2        /* k2 = (y_bot < bar_h) */

    /* Bar neon gradient: R = 40 + 215*y_bot, G = 240 - 140*y_bot, B = 255 - 200*x_norm */
    vmulps %zmm31, %zmm24, %zmm10        /* R ~ 255*y_bot */
    vsubps %zmm24, %zmm23, %zmm11
    vmulps %zmm31, %zmm11, %zmm11        /* G ~ 255*(1-y_bot) */
    vsubps %zmm0, %zmm23, %zmm12
    vmulps %zmm31, %zmm12, %zmm12        /* B ~ 255*(1-x_norm) */

    vblendmps %zmm10, %zmm1, %zmm1 {%k2}
    vblendmps %zmm11, %zmm2, %zmm2 {%k2}
    vblendmps %zmm12, %zmm3, %zmm3 {%k2}

    /* Oscilloscope trace centered at y_top = 0.28 */
    vmulps %zmm27, %zmm0, %zmm5
    vcvtfxpntps2dq $3, %zmm5, %zmm6
    vpbroadcastd 48(%rsp), %zmm7
    vpminsd %zmm7, %zmm6, %zmm6          /* widx 0..127 */
    movl $0xffff, %eax
    kmov %eax, %k1
.Lviz_gwave:
    vpgatherdd (%r9,%zmm6,4), %zmm8 {%k1}
    kortest %k1, %k1
    jnz .Lviz_gwave
    vcvtfxpntdq2ps $0, %zmm8, %zmm8
    /* wave_y = 0.25 + sample * (0.20 / 32768.0) -> ~6.1e-6 */
    vbroadcastss .Lv_inv65536(%rip), %zmm9
    vmulps %zmm9, %zmm8, %zmm8           /* -0.5 .. +0.5 */
    vbroadcastss .Lv_0_5(%rip), %zmm9
    vmulps %zmm9, %zmm8, %zmm8           /* -0.25 .. +0.25 */
    vaddps %zmm9, %zmm8, %zmm8           /* 0.25 .. 0.75 */
    vsubps %zmm20, %zmm8, %zmm8          /* dist = wave_y - y_top */
    vmulps %zmm8, %zmm8, %zmm8           /* dist^2 */
    /* Highlight if dist^2 < 0.0001 (within 1% of height) */
    vbroadcastss .Lv_eps(%rip), %zmm9
    vcmpps $1, %zmm9, %zmm8, %k3
    vblendmps %zmm31, %zmm1, %zmm1 {%k3} /* bright white/cyan trace */
    vblendmps %zmm31, %zmm2, %zmm2 {%k3}
    vblendmps %zmm31, %zmm3, %zmm3 {%k3}

    /* Clamp & pack RGBA8888 */
    vbroadcastss .Lv_zero(%rip), %zmm14
    vgmaxps %zmm14, %zmm1, %zmm1
    vgminps %zmm31, %zmm1, %zmm1
    vgmaxps %zmm14, %zmm2, %zmm2
    vgminps %zmm31, %zmm2, %zmm2
    vgmaxps %zmm14, %zmm3, %zmm3
    vgminps %zmm31, %zmm3, %zmm3

    vcvtfxpntps2dq $0, %zmm1, %zmm1
    vcvtfxpntps2dq $0, %zmm2, %zmm2
    vcvtfxpntps2dq $0, %zmm3, %zmm3
    vpslld $8, %zmm2, %zmm2
    vpslld $16, %zmm3, %zmm3
    vpord %zmm2, %zmm1, %zmm1
    vpord %zmm3, %zmm1, %zmm1
    vpord %zmm29, %zmm1, %zmm1
    vmovdqa32 %zmm1, 0(%rdi)

    vaddps %zmm18, %zmm19, %zmm19        /* cur_x += 16 */
    addq $64, %rdi
    decl %esi
    jnz .Lviz_loop

    movq %rbp, %rsp
    popq %rbp
.Lviz_done:
    ret
