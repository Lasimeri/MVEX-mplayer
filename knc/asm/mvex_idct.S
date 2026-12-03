/*
 * mvex_idct.S -- 16-Block Simultaneous 8x8 2D Inverse DCT in Pure 512-bit KNC MVEX-ASM.
 *
 * Processes 16 independent 8x8 DCT blocks in parallel across the 16 float32 lanes
 * of zmm0..zmm31. Uses all 32 ZMM registers so the 7 orthonormal cosine constants
 * (c1..c7) remain register-resident throughout both 1D row and 1D column passes.
 *
 * Orthonormal 1D 8-pt IDCT:
 *   x[n] = sum_{u=0..7} alpha(u) * X[u] * cos((2n+1)*u*pi/16)
 *   c_k = 0.5 * cos(k * pi / 16) for k = 1..7; alpha(0) = c_4 = 1/sqrt(8).
 *
 * Signature:
 *   void mvex_idct_16x8x8_soa(const int32_t *coeff_soa_64x16, uint8_t *out_soa_64x16)
 *     rdi = 64 x 16 int32 dequantized coefficients (64-byte aligned, 4096 bytes)
 *     rsi = 64 x 16 uint8 output pixels (16-byte aligned, 1024 bytes)
 *
 * Zero x87, zero SSE/AVX, zero branches inside the math!
 */
.section .note.GNU-stack,"",@progbits

.section .rodata
.balign 64
.Lidct_c1: .float 0.4903926402016152
.Lidct_c2: .float 0.46193976625564337
.Lidct_c3: .float 0.4157348061512726
.Lidct_c4: .float 0.35355339059327373
.Lidct_c5: .float 0.27778511650980114
.Lidct_c6: .float 0.19134171618254492
.Lidct_c7: .float 0.09754516100806417
.Lidct_128_5: .float 128.5
.Lidct_zero:  .float 0.0
.Lidct_255:   .float 255.0

/*
 * Macro: IDCT_1D_8PT
 *   Inputs  : zmm0..zmm7 = X0..X7 (16 blocks simultaneously)
 *   Consts  : zmm25=c1, zmm26=c2, zmm27=c3, zmm28=c4, zmm29=c5, zmm30=c6, zmm31=c7
 *   Scratch : zmm8..zmm23
 *   Outputs : zmm16..zmm23 = x[0]..x[7]
 */
.macro IDCT_1D_8PT
    /* Even part:
     *   t0 = c4 * (X0 + X4)  -> zmm8
     *   t1 = c4 * (X0 - X4)  -> zmm9
     *   t2 = c2*X2 + c6*X6   -> zmm10
     *   t3 = c6*X2 - c2*X6   -> zmm11
     */
    vaddps %zmm4, %zmm0, %zmm8
    vsubps %zmm4, %zmm0, %zmm9
    vmulps %zmm28, %zmm8, %zmm8          /* t0 */
    vmulps %zmm28, %zmm9, %zmm9          /* t1 */

    vmulps %zmm26, %zmm2, %zmm10         /* c2 * X2 */
    vfmadd231ps %zmm30, %zmm6, %zmm10    /* t2 = c2*X2 + c6*X6 */

    vmulps %zmm30, %zmm2, %zmm11         /* c6 * X2 */
    vfnmadd231ps %zmm26, %zmm6, %zmm11   /* t3 = c6*X2 - c2*X6 */

    /* E0 = t0 + t2 (zmm12), E3 = t0 - t2 (zmm15)
     * E1 = t1 + t3 (zmm13), E2 = t1 - t3 (zmm14) */
    vaddps %zmm10, %zmm8, %zmm12
    vsubps %zmm10, %zmm8, %zmm15
    vaddps %zmm11, %zmm9, %zmm13
    vsubps %zmm11, %zmm9, %zmm14

    /* Odd part:
     *   O0 = c1*X1 + c3*X3 + c5*X5 + c7*X7 -> zmm8
     *   O1 = c3*X1 - c7*X3 - c1*X5 - c5*X7 -> zmm9
     *   O2 = c5*X1 - c1*X3 + c7*X5 + c3*X7 -> zmm10
     *   O3 = c7*X1 - c5*X3 + c3*X5 - c1*X7 -> zmm11
     */
    vmulps %zmm25, %zmm1, %zmm8          /* c1 * X1 */
    vfmadd231ps %zmm27, %zmm3, %zmm8     /* + c3 * X3 */
    vfmadd231ps %zmm29, %zmm5, %zmm8     /* + c5 * X5 */
    vfmadd231ps %zmm31, %zmm7, %zmm8     /* + c7 * X7 */

    vmulps %zmm27, %zmm1, %zmm9          /* c3 * X1 */
    vfnmadd231ps %zmm31, %zmm3, %zmm9    /* - c7 * X3 */
    vfnmadd231ps %zmm25, %zmm5, %zmm9    /* - c1 * X5 */
    vfnmadd231ps %zmm29, %zmm7, %zmm9    /* - c5 * X7 */

    vmulps %zmm29, %zmm1, %zmm10         /* c5 * X1 */
    vfnmadd231ps %zmm25, %zmm3, %zmm10   /* - c1 * X3 */
    vfmadd231ps %zmm31, %zmm5, %zmm10    /* + c7 * X5 */
    vfmadd231ps %zmm27, %zmm7, %zmm10    /* + c3 * X7 */

    vmulps %zmm31, %zmm1, %zmm11         /* c7 * X1 */
    vfnmadd231ps %zmm29, %zmm3, %zmm11   /* - c5 * X3 */
    vfmadd231ps %zmm27, %zmm5, %zmm11    /* + c3 * X5 */
    vfnmadd231ps %zmm25, %zmm7, %zmm11   /* - c1 * X7 */

    /* Final butterfly: x[0..7] -> zmm16..zmm23 */
    vaddps %zmm8,  %zmm12, %zmm16        /* x0 = E0 + O0 */
    vsubps %zmm8,  %zmm12, %zmm23        /* x7 = E0 - O0 */
    vaddps %zmm9,  %zmm13, %zmm17        /* x1 = E1 + O1 */
    vsubps %zmm9,  %zmm13, %zmm22        /* x6 = E1 - O1 */
    vaddps %zmm10, %zmm14, %zmm18        /* x2 = E2 + O2 */
    vsubps %zmm10, %zmm14, %zmm21        /* x5 = E2 - O2 */
    vaddps %zmm11, %zmm15, %zmm19        /* x3 = E3 + O3 */
    vsubps %zmm11, %zmm15, %zmm20        /* x4 = E3 - O3 */
.endm

.text
.globl mvex_idct_16x8x8_soa
.type mvex_idct_16x8x8_soa, @function
mvex_idct_16x8x8_soa:
    pushq %rbp
    movq %rsp, %rbp
    subq $4160, %rsp
    andq $-64, %rsp                      /* rsp = 4096-byte 64B-aligned temp[64][16] */

    /* Load 7 cosine constants once into zmm25..zmm31 */
    vbroadcastss .Lidct_c1(%rip), %zmm25
    vbroadcastss .Lidct_c2(%rip), %zmm26
    vbroadcastss .Lidct_c3(%rip), %zmm27
    vbroadcastss .Lidct_c4(%rip), %zmm28
    vbroadcastss .Lidct_c5(%rip), %zmm29
    vbroadcastss .Lidct_c6(%rip), %zmm30
    vbroadcastss .Lidct_c7(%rip), %zmm31

    /* ==== PASS 1: 8 Rows (each row = 8 x 64B = 512 bytes) ==== */
    movq %rdi, %rax                      /* src row ptr */
    movq %rsp, %rdx                      /* tmp row ptr */
    movl $8, %ecx
.Lrow_loop:
    vcvtfxpntdq2ps $0,   0(%rax), %zmm0
    vcvtfxpntdq2ps $0,  64(%rax), %zmm1
    vcvtfxpntdq2ps $0, 128(%rax), %zmm2
    vcvtfxpntdq2ps $0, 192(%rax), %zmm3
    vcvtfxpntdq2ps $0, 256(%rax), %zmm4
    vcvtfxpntdq2ps $0, 320(%rax), %zmm5
    vcvtfxpntdq2ps $0, 384(%rax), %zmm6
    vcvtfxpntdq2ps $0, 448(%rax), %zmm7

    IDCT_1D_8PT

    vmovaps %zmm16,   0(%rdx)
    vmovaps %zmm17,  64(%rdx)
    vmovaps %zmm18, 128(%rdx)
    vmovaps %zmm19, 192(%rdx)
    vmovaps %zmm20, 256(%rdx)
    vmovaps %zmm21, 320(%rdx)
    vmovaps %zmm22, 384(%rdx)
    vmovaps %zmm23, 448(%rdx)

    addq $512, %rax
    addq $512, %rdx
    decl %ecx
    jnz .Lrow_loop

    /* ==== PASS 2: 8 Columns (stride 512B in tmp, 128B in uint8 output) ==== */
    vbroadcastss .Lidct_128_5(%rip), %zmm24
    movq %rsp, %rax                      /* tmp col ptr */
    movq %rsi, %rdx                      /* out col ptr */
    movl $8, %ecx
.Lcol_loop:
    vmovaps    0(%rax), %zmm0
    vmovaps  512(%rax), %zmm1
    vmovaps 1024(%rax), %zmm2
    vmovaps 1536(%rax), %zmm3
    vmovaps 2048(%rax), %zmm4
    vmovaps 2560(%rax), %zmm5
    vmovaps 3072(%rax), %zmm6
    vmovaps 3584(%rax), %zmm7

    IDCT_1D_8PT

    /* Level shift (+128.5), clamp [0, 255] via KNC vgmaxps/vgminps,
     * convert & down-convert store directly to uint8 via {uint8}! */
    vbroadcastss .Lidct_zero(%rip), %zmm12
    vbroadcastss .Lidct_255(%rip), %zmm13

    vaddps %zmm24, %zmm16, %zmm16
    vgmaxps %zmm12, %zmm16, %zmm16
    vgminps %zmm13, %zmm16, %zmm16
    vcvtfxpntps2dq $3, %zmm16, %zmm16
    vmovdqa32 %zmm16{uint8},   0(%rdx)

    vaddps %zmm24, %zmm17, %zmm17
    vgmaxps %zmm12, %zmm17, %zmm17
    vgminps %zmm13, %zmm17, %zmm17
    vcvtfxpntps2dq $3, %zmm17, %zmm17
    vmovdqa32 %zmm17{uint8}, 128(%rdx)

    vaddps %zmm24, %zmm18, %zmm18
    vgmaxps %zmm12, %zmm18, %zmm18
    vgminps %zmm13, %zmm18, %zmm18
    vcvtfxpntps2dq $3, %zmm18, %zmm18
    vmovdqa32 %zmm18{uint8}, 256(%rdx)

    vaddps %zmm24, %zmm19, %zmm19
    vgmaxps %zmm12, %zmm19, %zmm19
    vgminps %zmm13, %zmm19, %zmm19
    vcvtfxpntps2dq $3, %zmm19, %zmm19
    vmovdqa32 %zmm19{uint8}, 384(%rdx)

    vaddps %zmm24, %zmm20, %zmm20
    vgmaxps %zmm12, %zmm20, %zmm20
    vgminps %zmm13, %zmm20, %zmm20
    vcvtfxpntps2dq $3, %zmm20, %zmm20
    vmovdqa32 %zmm20{uint8}, 512(%rdx)

    vaddps %zmm24, %zmm21, %zmm21
    vgmaxps %zmm12, %zmm21, %zmm21
    vgminps %zmm13, %zmm21, %zmm21
    vcvtfxpntps2dq $3, %zmm21, %zmm21
    vmovdqa32 %zmm21{uint8}, 640(%rdx)

    vaddps %zmm24, %zmm22, %zmm22
    vgmaxps %zmm12, %zmm22, %zmm22
    vgminps %zmm13, %zmm22, %zmm22
    vcvtfxpntps2dq $3, %zmm22, %zmm22
    vmovdqa32 %zmm22{uint8}, 768(%rdx)

    vaddps %zmm24, %zmm23, %zmm23
    vgmaxps %zmm12, %zmm23, %zmm23
    vgminps %zmm13, %zmm23, %zmm23
    vcvtfxpntps2dq $3, %zmm23, %zmm23
    vmovdqa32 %zmm23{uint8}, 896(%rdx)

    addq $64, %rax
    addq $16, %rdx
    decl %ecx
    jnz .Lcol_loop

    movq %rbp, %rsp
    popq %rbp
    ret
