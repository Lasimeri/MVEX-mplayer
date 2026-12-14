/*
 * mvex_vp9.S -- Pure 512-bit Knights Corner MVEX-ASM VP9 Subpel Inter-Prediction.
 *
 * Implements all three VP9 8-tap separable interpolation kernels directly in
 * 512-bit ZMM registers for ALL block widths w in {4, 8, 16, 32, 64} and
 * heights h in {4, 8, 16, 32, 64} with ZERO stack tmp[][] spills:
 *
 *   1. mvex_vp9_subpel_h  : 1D horizontal 8-tap (single-load valignd for w<=8,
 *                           sliding dual-load valignd for w>=16).
 *   2. mvex_vp9_subpel_v  : 1D vertical 8-tap (8-register sliding row ring in
 *                           zmm8..zmm15: only 1 row load per output row!).
 *   3. mvex_vp9_subpel_hv : 2D separable 8x8-tap fused in all 32 ZMM registers
 *                           (zmm8..zmm15 = 8-row clamped H-ring, zmm16..zmm23 =
 *                           vertical taps, zmm24..zmm31 = horizontal taps).
 *
 * Strictly KNC-legal MVEX + base x86-64 only. ZERO x87, ZERO SSE/AVX, ZERO CMOV.
 */
.section .note.GNU-stack,"",@progbits

.section .rodata
.balign 64
.Lvp9_c64:  .long 64
.Lvp9_c0:   .long 0
.Lvp9_c255: .long 255

/*
 * Horizontal 8-tap dot product from (zmm0 = src[0..15], zmm1 = src[16..31])
 * using horizontal taps in zmm24..zmm31, rounding +64 >> 7 and clamping [0, 255].
 * Output -> \dst_reg. Clobbers zmm2, zmm3, zmm4, zmm5.
 * Note: For w <= 8, pass zmm0 as both zmm_lo and zmm_hi (all 15 needed bytes live in zmm0!).
 */
.macro H8_COMPUTE z_lo, z_hi, z_out
    vpmulld %zmm24, \z_lo, %zmm3             /* even acc: tap0 * p0 */
    valignd $1, \z_lo, \z_hi, %zmm2
    vpmulld %zmm25, %zmm2, %zmm4             /* odd  acc: tap1 * p1 */

    valignd $2, \z_lo, \z_hi, %zmm2
    vpmulld %zmm26, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3

    valignd $3, \z_lo, \z_hi, %zmm2
    vpmulld %zmm27, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4

    valignd $4, \z_lo, \z_hi, %zmm2
    vpmulld %zmm28, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3

    valignd $5, \z_lo, \z_hi, %zmm2
    vpmulld %zmm29, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4

    valignd $6, \z_lo, \z_hi, %zmm2
    vpmulld %zmm30, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3

    valignd $7, \z_lo, \z_hi, %zmm2
    vpmulld %zmm31, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4

    vpaddd  %zmm4, %zmm3, \z_out
    vpaddd  %zmm6, \z_out, \z_out            /* + 64 */
    vpsrad  $7, \z_out, \z_out               /* >> 7 (exact floor_div) */
    vpmaxsd %zmm7, \z_out, \z_out            /* max(0) */
    vpminsd %zmm2, \z_out, \z_out            /* placeholder replaced below? NO: use explicit const */
.endm

/* Clean H8_COMPUTE using zmm5 as scratch, loading c64/c0/c255 from zmm16..18 (for 1D H)
 * or from %rip broadcast (for 2D HV where zmm16..23 hold vertical taps). */
.macro H8_DOT_2ACC z_lo, z_hi, z_out
    vpmulld %zmm24, \z_lo, %zmm3
    valignd $1, \z_lo, \z_hi, %zmm2
    vpmulld %zmm25, %zmm2, %zmm4

    valignd $2, \z_lo, \z_hi, %zmm2
    vpmulld %zmm26, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3

    valignd $3, \z_lo, \z_hi, %zmm2
    vpmulld %zmm27, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4

    valignd $4, \z_lo, \z_hi, %zmm2
    vpmulld %zmm28, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3

    valignd $5, \z_lo, \z_hi, %zmm2
    vpmulld %zmm29, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4

    valignd $6, \z_lo, \z_hi, %zmm2
    vpmulld %zmm30, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3

    valignd $7, \z_lo, \z_hi, %zmm2
    vpmulld %zmm31, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4

    vpaddd  %zmm4, %zmm3, \z_out
    vpaddd  %zmm6, \z_out, \z_out            /* + 64 */
    vpsrad  $7, \z_out, \z_out
    vpmaxsd %zmm7, \z_out, \z_out            /* max(0) */
    vpbroadcastd .Lvp9_c255(%rip), %zmm2
    vpminsd %zmm2, \z_out, \z_out            /* min(255) */
.endm

/*
 * Vertical 8-tap dot product from 8 row registers r0..r7 using vertical taps in zmm16..zmm23.
 * Output -> zmm3. Uses zmm6=64, zmm7=0, clobbers zmm2, zmm4, zmm5.
 */
.macro V8_DOT_2ACC r0, r1, r2, r3, r4, r5, r6, r7
    vpmulld %zmm16, \r0, %zmm3
    vpmulld %zmm17, \r1, %zmm4
    vpmulld %zmm18, \r2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3
    vpmulld %zmm19, \r3, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4
    vpmulld %zmm20, \r4, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3
    vpmulld %zmm21, \r5, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4
    vpmulld %zmm22, \r6, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3
    vpmulld %zmm23, \r7, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4

    vpaddd  %zmm4, %zmm3, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $7, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpbroadcastd .Lvp9_c255(%rip), %zmm2
    vpminsd %zmm2, %zmm3, %zmm3
.endm

/* Load 16 uint8 bytes from (%reg) into zmm_dst (unaligned safe across all 64 CL offsets!) */
.macro LOAD_U8_16 reg, z_dst
    vloadunpackld  0(\reg){uint8}, \z_dst
    vloadunpackhd 64(\reg){uint8}, \z_dst
.endm

/* Store masked uint8 bytes from z_src into (%reg) using %k1 (unaligned safe across all 64 CL offsets!) */
.macro STORE_U8_K1 z_src, reg
    vpackstoreld \z_src{uint8},  0(\reg){%k1}
    vpackstorehd \z_src{uint8}, 64(\reg){%k1}
.endm

/* Compute one new H row from (%r10) into r_new, advance %r10 += %rcx,
 * then compute V8_DOT_2ACC across r0..r_new and store to (%r11), advance %r11 += %rsi. */
.macro HV_STEP_SMALL r0, r1, r2, r3, r4, r5, r6, r_new
    LOAD_U8_16 %r10, %zmm0
    addq %rcx, %r10
    H8_DOT_2ACC %zmm0, %zmm0, \r_new
    V8_DOT_2ACC \r0, \r1, \r2, \r3, \r4, \r5, \r6, \r_new
    STORE_U8_K1 %zmm3, %r11
    addq %rsi, %r11
.endm

.macro HV_STEP_WIDE r0, r1, r2, r3, r4, r5, r6, r_new
    vloadunpackld  0(%r10){uint8}, %zmm0
    vloadunpackhd 64(%r10){uint8}, %zmm0
    vloadunpackld 16(%r10){uint8}, %zmm1
    vloadunpackhd 80(%r10){uint8}, %zmm1
    addq %rcx, %r10
    H8_DOT_2ACC %zmm0, %zmm1, \r_new
    V8_DOT_2ACC \r0, \r1, \r2, \r3, \r4, \r5, \r6, \r_new
    STORE_U8_K1 %zmm3, %r11
    addq %rsi, %r11
.endm

.macro V_STEP r0, r1, r2, r3, r4, r5, r6, r_new
    LOAD_U8_16 %r10, \r_new
    addq %rcx, %r10
    V8_DOT_2ACC \r0, \r1, \r2, \r3, \r4, \r5, \r6, \r_new
    STORE_U8_K1 %zmm3, %r11
    addq %rsi, %r11
.endm

.text

/* ============================================================================
 * void mvex_vp9_subpel_h(uint8_t *dst, size_t ds, const uint8_t *ref_m3,
 *                        size_t rs, uint32_t w, uint32_t h, const int32_t *taps8)
 *   rdi = dst, rsi = ds, rdx = ref_m3, rcx = rs, r8d = w, r9d = h, 8(%rsp) = taps8
 * ============================================================================ */
.globl mvex_vp9_subpel_h
.type mvex_vp9_subpel_h, @function
mvex_vp9_subpel_h:
    movq 8(%rsp), %rax
    vpbroadcastd  0(%rax), %zmm24
    vpbroadcastd  4(%rax), %zmm25
    vpbroadcastd  8(%rax), %zmm26
    vpbroadcastd 12(%rax), %zmm27
    vpbroadcastd 16(%rax), %zmm28
    vpbroadcastd 20(%rax), %zmm29
    vpbroadcastd 24(%rax), %zmm30
    vpbroadcastd 28(%rax), %zmm31
    vpbroadcastd .Lvp9_c64(%rip),  %zmm6
    vpbroadcastd .Lvp9_c0(%rip),   %zmm7
    vpbroadcastd .Lvp9_c255(%rip), %zmm16

    cmpl $8, %r8d
    ja .Lh_wide

    /* Small width path: w == 4 or w == 8 (single 16B load per row!) */
    movl $0x00FF, %eax
    cmpl $4, %r8d
    jne .Lh_small_mask_ok
    movl $0x000F, %eax
.Lh_small_mask_ok:
    kmovw %eax, %k1
.Lh_small_row:
    LOAD_U8_16 %rdx, %zmm0
    vpmulld %zmm24, %zmm0, %zmm3
    valignd $1, %zmm0, %zmm0, %zmm2
    vpmulld %zmm25, %zmm2, %zmm4
    valignd $2, %zmm0, %zmm0, %zmm2
    vpmulld %zmm26, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3
    valignd $3, %zmm0, %zmm0, %zmm2
    vpmulld %zmm27, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4
    valignd $4, %zmm0, %zmm0, %zmm2
    vpmulld %zmm28, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3
    valignd $5, %zmm0, %zmm0, %zmm2
    vpmulld %zmm29, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4
    valignd $6, %zmm0, %zmm0, %zmm2
    vpmulld %zmm30, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3
    valignd $7, %zmm0, %zmm0, %zmm2
    vpmulld %zmm31, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4
    vpaddd  %zmm4, %zmm3, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $7, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpminsd %zmm16, %zmm3, %zmm3
    STORE_U8_K1 %zmm3, %rdi
    addq %rcx, %rdx
    addq %rsi, %rdi
    decl %r9d
    jnz .Lh_small_row
    ret

.Lh_wide:
    /* w in {16, 32, 64}: slide zmm0 <- zmm1 across 16-pixel chunks! */
    movl $0xFFFF, %eax
    kmovw %eax, %k1
.Lh_wide_row:
    movq %rdx, %r10
    movq %rdi, %r11
    movl %r8d, %eax
    LOAD_U8_16 %r10, %zmm0
.Lh_wide_col:
    vloadunpackld 16(%r10){uint8}, %zmm1
    vloadunpackhd 80(%r10){uint8}, %zmm1
    vpmulld %zmm24, %zmm0, %zmm3
    valignd $1, %zmm0, %zmm1, %zmm2
    vpmulld %zmm25, %zmm2, %zmm4
    valignd $2, %zmm0, %zmm1, %zmm2
    vpmulld %zmm26, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3
    valignd $3, %zmm0, %zmm1, %zmm2
    vpmulld %zmm27, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4
    valignd $4, %zmm0, %zmm1, %zmm2
    vpmulld %zmm28, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3
    valignd $5, %zmm0, %zmm1, %zmm2
    vpmulld %zmm29, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4
    valignd $6, %zmm0, %zmm1, %zmm2
    vpmulld %zmm30, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3
    valignd $7, %zmm0, %zmm1, %zmm2
    vpmulld %zmm31, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4
    vpaddd  %zmm4, %zmm3, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $7, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpminsd %zmm16, %zmm3, %zmm3
    STORE_U8_K1 %zmm3, %r11
    vmovdqa32 %zmm1, %zmm0
    addq $16, %r10
    addq $16, %r11
    subl $16, %eax
    jnz .Lh_wide_col

    addq %rcx, %rdx
    addq %rsi, %rdi
    decl %r9d
    jnz .Lh_wide_row
    ret

/* ============================================================================
 * void mvex_vp9_subpel_v(uint8_t *dst, size_t ds, const uint8_t *ref_m3row,
 *                        size_t rs, uint32_t w, uint32_t h, const int32_t *taps8)
 *   rdi = dst, rsi = ds, rdx = ref_m3row, rcx = rs, r8d = w, r9d = h, 8(%rsp) = taps8
 * ============================================================================ */
.globl mvex_vp9_subpel_v
.type mvex_vp9_subpel_v, @function
mvex_vp9_subpel_v:
    movq 8(%rsp), %rax
    vpbroadcastd  0(%rax), %zmm16
    vpbroadcastd  4(%rax), %zmm17
    vpbroadcastd  8(%rax), %zmm18
    vpbroadcastd 12(%rax), %zmm19
    vpbroadcastd 16(%rax), %zmm20
    vpbroadcastd 20(%rax), %zmm21
    vpbroadcastd 24(%rax), %zmm22
    vpbroadcastd 28(%rax), %zmm23
    vpbroadcastd .Lvp9_c64(%rip), %zmm6
    vpbroadcastd .Lvp9_c0(%rip),  %zmm7

    movl $0xFFFF, %eax
    cmpl $8, %r8d
    ja .Lv_mask_ok
    movl $0x00FF, %eax
    cmpl $4, %r8d
    jne .Lv_mask_ok
    movl $0x000F, %eax
.Lv_mask_ok:
    kmovw %eax, %k1

.Lv_strip_loop:
    movq %rdx, %r10
    movq %rdi, %r11
    movl %r9d, %eax

    /* Warm up 7 source rows into zmm8..zmm14 */
    LOAD_U8_16 %r10, %zmm8;  addq %rcx, %r10
    LOAD_U8_16 %r10, %zmm9;  addq %rcx, %r10
    LOAD_U8_16 %r10, %zmm10; addq %rcx, %r10
    LOAD_U8_16 %r10, %zmm11; addq %rcx, %r10
    LOAD_U8_16 %r10, %zmm12; addq %rcx, %r10
    LOAD_U8_16 %r10, %zmm13; addq %rcx, %r10
    LOAD_U8_16 %r10, %zmm14; addq %rcx, %r10

    cmpl $8, %eax
    jb .Lv_tail4

.Lv_row8_loop:
    V_STEP %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15
    V_STEP %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8
    V_STEP %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9
    V_STEP %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10
    V_STEP %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11
    V_STEP %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12
    V_STEP %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13
    V_STEP %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14
    subl $8, %eax
    cmpl $8, %eax
    jae .Lv_row8_loop
    testl %eax, %eax
    jz .Lv_strip_next

.Lv_tail4:
    /* Exactly 4 remaining rows (VP9 block heights are 4, 8, 16, 32, 64) */
    V_STEP %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15
    V_STEP %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8
    V_STEP %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9
    V_STEP %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10

.Lv_strip_next:
    addq $16, %rdx
    addq $16, %rdi
    subl $16, %r8d
    jg .Lv_strip_loop
    ret

/* ============================================================================
 * void mvex_vp9_subpel_hv(uint8_t *dst, size_t ds, const uint8_t *ref_m3m3,
 *                         size_t rs, uint32_t w, uint32_t h,
 *                         const int32_t *taps_h, const int32_t *taps_v)
 *   rdi = dst, rsi = ds, rdx = ref_m3m3, rcx = rs, r8d = w, r9d = h,
 *   8(%rsp) = taps_h, 16(%rsp) = taps_v
 * ============================================================================ */
.globl mvex_vp9_subpel_hv
.type mvex_vp9_subpel_hv, @function
mvex_vp9_subpel_hv:
    movq  8(%rsp), %rax
    vpbroadcastd  0(%rax), %zmm24
    vpbroadcastd  4(%rax), %zmm25
    vpbroadcastd  8(%rax), %zmm26
    vpbroadcastd 12(%rax), %zmm27
    vpbroadcastd 16(%rax), %zmm28
    vpbroadcastd 20(%rax), %zmm29
    vpbroadcastd 24(%rax), %zmm30
    vpbroadcastd 28(%rax), %zmm31

    movq 16(%rsp), %rax
    vpbroadcastd  0(%rax), %zmm16
    vpbroadcastd  4(%rax), %zmm17
    vpbroadcastd  8(%rax), %zmm18
    vpbroadcastd 12(%rax), %zmm19
    vpbroadcastd 16(%rax), %zmm20
    vpbroadcastd 20(%rax), %zmm21
    vpbroadcastd 24(%rax), %zmm22
    vpbroadcastd 28(%rax), %zmm23

    vpbroadcastd .Lvp9_c64(%rip), %zmm6
    vpbroadcastd .Lvp9_c0(%rip),  %zmm7

    cmpl $8, %r8d
    ja .Lhv_wide

    /* ---- Small 2D path: w == 4 or w == 8 (single 16B load/row, ZERO tmp[][] spill!) ---- */
    movl $0x00FF, %eax
    cmpl $4, %r8d
    jne .Lhv_sm_mask_ok
    movl $0x000F, %eax
.Lhv_sm_mask_ok:
    kmovw %eax, %k1

    movq %rdx, %r10
    movq %rdi, %r11
    movl %r9d, %eax

    /* Warm up 7 clamped H-rows into zmm8..zmm14 */
    LOAD_U8_16 %r10, %zmm0; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm0, %zmm8
    LOAD_U8_16 %r10, %zmm0; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm0, %zmm9
    LOAD_U8_16 %r10, %zmm0; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm0, %zmm10
    LOAD_U8_16 %r10, %zmm0; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm0, %zmm11
    LOAD_U8_16 %r10, %zmm0; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm0, %zmm12
    LOAD_U8_16 %r10, %zmm0; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm0, %zmm13
    LOAD_U8_16 %r10, %zmm0; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm0, %zmm14

    cmpl $8, %eax
    jb .Lhv_sm_tail4

.Lhv_sm_row8:
    HV_STEP_SMALL %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15
    HV_STEP_SMALL %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8
    HV_STEP_SMALL %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9
    HV_STEP_SMALL %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10
    HV_STEP_SMALL %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11
    HV_STEP_SMALL %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12
    HV_STEP_SMALL %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13
    HV_STEP_SMALL %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14
    subl $8, %eax
    cmpl $8, %eax
    jae .Lhv_sm_row8
    testl %eax, %eax
    jz .Lhv_done

.Lhv_sm_tail4:
    HV_STEP_SMALL %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15
    HV_STEP_SMALL %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8
    HV_STEP_SMALL %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9
    HV_STEP_SMALL %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10
.Lhv_done:
    ret

    /* ---- Wide 2D path: w in {16, 32, 64}, processed in 16-col zero-spill strips! ---- */
.Lhv_wide:
    movl $0xFFFF, %eax
    kmovw %eax, %k1

.Lhv_wide_strip:
    movq %rdx, %r10
    movq %rdi, %r11
    movl %r9d, %eax

    /* Warm up 7 clamped H-rows into zmm8..zmm14 */
    LOAD_U8_16 %r10, %zmm0; vloadunpackld 16(%r10){uint8}, %zmm1; vloadunpackhd 80(%r10){uint8}, %zmm1; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm1, %zmm8
    LOAD_U8_16 %r10, %zmm0; vloadunpackld 16(%r10){uint8}, %zmm1; vloadunpackhd 80(%r10){uint8}, %zmm1; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm1, %zmm9
    LOAD_U8_16 %r10, %zmm0; vloadunpackld 16(%r10){uint8}, %zmm1; vloadunpackhd 80(%r10){uint8}, %zmm1; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm1, %zmm10
    LOAD_U8_16 %r10, %zmm0; vloadunpackld 16(%r10){uint8}, %zmm1; vloadunpackhd 80(%r10){uint8}, %zmm1; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm1, %zmm11
    LOAD_U8_16 %r10, %zmm0; vloadunpackld 16(%r10){uint8}, %zmm1; vloadunpackhd 80(%r10){uint8}, %zmm1; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm1, %zmm12
    LOAD_U8_16 %r10, %zmm0; vloadunpackld 16(%r10){uint8}, %zmm1; vloadunpackhd 80(%r10){uint8}, %zmm1; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm1, %zmm13
    LOAD_U8_16 %r10, %zmm0; vloadunpackld 16(%r10){uint8}, %zmm1; vloadunpackhd 80(%r10){uint8}, %zmm1; addq %rcx, %r10; H8_DOT_2ACC %zmm0, %zmm1, %zmm14

    cmpl $8, %eax
    jb .Lhv_wide_tail4

.Lhv_wide_row8:
    HV_STEP_WIDE %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15
    HV_STEP_WIDE %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8
    HV_STEP_WIDE %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9
    HV_STEP_WIDE %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10
    HV_STEP_WIDE %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11
    HV_STEP_WIDE %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12
    HV_STEP_WIDE %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13
    HV_STEP_WIDE %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14
    subl $8, %eax
    cmpl $8, %eax
    jae .Lhv_wide_row8
    testl %eax, %eax
    jz .Lhv_wide_next

.Lhv_wide_tail4:
    HV_STEP_WIDE %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15
    HV_STEP_WIDE %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8
    HV_STEP_WIDE %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9
    HV_STEP_WIDE %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10

.Lhv_wide_next:
    addq $16, %rdx
    addq $16, %rdi
    subl $16, %r8d
    jg .Lhv_wide_strip
    ret

/* ============================================================================
 * void mvex_vp9_avg_pred(uint8_t *dst, size_t ds,
 *                        const uint8_t *p0, size_t s0,
 *                        const uint8_t *p1, size_t s1,
 *                        uint32_t w, uint32_t h)
 *   rdi=dst, rsi=ds, rdx=p0, rcx=s0, r8=p1, r9=s1, 8(%rsp)=w, 16(%rsp)=h
 *   Computes dst[r][c] = (p0[r][c] + p1[r][c] + 1) >> 1 in 512-bit KNC MVEX!
 * ============================================================================ */
.globl mvex_vp9_avg_pred
.type mvex_vp9_avg_pred, @function
mvex_vp9_avg_pred:
    movl  8(%rsp), %r10d       /* w */
    movl 16(%rsp), %r11d       /* h */
    movl $1, %eax
    subq $16, %rsp
    movl %eax, 0(%rsp)
    vpbroadcastd 0(%rsp), %zmm4

    cmpl $8, %r10d
    ja .Lavg_wide

    movl $0x00FF, %eax
    cmpl $4, %r10d
    jne .Lavg_sm_m
    movl $0x000F, %eax
.Lavg_sm_m:
    kmovw %eax, %k1
.Lavg_sm_row:
    LOAD_U8_16 %rdx, %zmm0
    LOAD_U8_16 %r8,  %zmm1
    vpaddd %zmm1, %zmm0, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrld $1, %zmm0, %zmm0
    STORE_U8_K1 %zmm0, %rdi
    addq %rcx, %rdx
    addq %r9,  %r8
    addq %rsi, %rdi
    decl %r11d
    jnz .Lavg_sm_row
    addq $16, %rsp
    ret

.Lavg_wide:
    movl $0xFFFF, %eax
    kmovw %eax, %k1
.Lavg_w_row:
    xorq %rax, %rax
.Lavg_w_col:
    vloadunpackld  0(%rdx,%rax,1){uint8}, %zmm0
    vloadunpackhd 64(%rdx,%rax,1){uint8}, %zmm0
    vloadunpackld  0(%r8, %rax,1){uint8}, %zmm1
    vloadunpackhd 64(%r8, %rax,1){uint8}, %zmm1
    vpaddd %zmm1, %zmm0, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrld $1, %zmm0, %zmm0
    vpackstoreld %zmm0{uint8},  0(%rdi,%rax,1){%k1}
    vpackstorehd %zmm0{uint8}, 64(%rdi,%rax,1){%k1}
    addq $16, %rax
    cmpq %r10, %rax
    jb .Lavg_w_col
    addq %rcx, %rdx
    addq %r9,  %r8
    addq %rsi, %rdi
    decl %r11d
    jnz .Lavg_w_row
    addq $16, %rsp
    ret

/* ============================================================================
 * void mvex_vp9_add_res(uint8_t *dst, size_t ds, const int32_t *res, uint32_t side)
 *   rdi=dst, rsi=ds, rdx=res (4B-aligned), ecx=side in {4, 8, 16, 32}
 * ============================================================================ */
.globl mvex_vp9_add_res
.type mvex_vp9_add_res, @function
mvex_vp9_add_res:
    vpbroadcastd .Lvp9_c0(%rip),   %zmm6
    vpbroadcastd .Lvp9_c255(%rip), %zmm7
    movl %ecx, %r8d            /* row counter = side */
    cmpl $8, %ecx
    ja .Lres_wide

    movl $0x00FF, %eax
    movl $32, %r9d             /* res row stride = 8*4 = 32B */
    cmpl $4, %ecx
    jne .Lres_sm_m
    movl $0x000F, %eax
    movl $16, %r9d             /* res row stride = 4*4 = 16B */
.Lres_sm_m:
    kmovw %eax, %k1
.Lres_sm_row:
    LOAD_U8_16 %rdi, %zmm0
    vloadunpackld  0(%rdx), %zmm1
    vloadunpackhd 64(%rdx), %zmm1
    vpaddd  %zmm1, %zmm0, %zmm0
    vpmaxsd %zmm6, %zmm0, %zmm0
    vpminsd %zmm7, %zmm0, %zmm0
    STORE_U8_K1 %zmm0, %rdi
    addq %rsi, %rdi
    addq %r9,  %rdx
    decl %r8d
    jnz .Lres_sm_row
    ret

.Lres_wide:
    movl $0xFFFF, %eax
    kmovw %eax, %k1
    cmpl $32, %ecx
    je .Lres_32_row
.Lres_16_row:
    LOAD_U8_16 %rdi, %zmm0
    vloadunpackld  0(%rdx), %zmm1
    vloadunpackhd 64(%rdx), %zmm1
    vpaddd  %zmm1, %zmm0, %zmm0
    vpmaxsd %zmm6, %zmm0, %zmm0
    vpminsd %zmm7, %zmm0, %zmm0
    STORE_U8_K1 %zmm0, %rdi
    addq %rsi, %rdi
    addq $64,  %rdx
    decl %r8d
    jnz .Lres_16_row
    ret

.Lres_32_row:
    LOAD_U8_16 %rdi, %zmm0
    vloadunpackld   0(%rdx), %zmm1
    vloadunpackhd  64(%rdx), %zmm1
    vpaddd  %zmm1, %zmm0, %zmm0
    vpmaxsd %zmm6, %zmm0, %zmm0
    vpminsd %zmm7, %zmm0, %zmm0
    STORE_U8_K1 %zmm0, %rdi

    vloadunpackld 16(%rdi){uint8}, %zmm2
    vloadunpackhd 80(%rdi){uint8}, %zmm2
    vloadunpackld  64(%rdx), %zmm3
    vloadunpackhd 128(%rdx), %zmm3
    vpaddd  %zmm3, %zmm2, %zmm2
    vpmaxsd %zmm6, %zmm2, %zmm2
    vpminsd %zmm7, %zmm2, %zmm2
    vpackstoreld %zmm2{uint8}, 16(%rdi){%k1}
    vpackstorehd %zmm2{uint8}, 80(%rdi){%k1}

    addq %rsi, %rdi
    addq $128, %rdx
    decl %r8d
    jnz .Lres_32_row
    ret

/* ============================================================================
 * void mvex_vp9_add_dc(uint8_t *dst, size_t ds, int32_t dc_val, uint32_t side)
 *   rdi=dst, rsi=ds, edx=dc_val, ecx=side in {4, 8, 16, 32}
 * ============================================================================ */
.globl mvex_vp9_add_dc
.type mvex_vp9_add_dc, @function
mvex_vp9_add_dc:
    subq $16, %rsp
    movl %edx, 0(%rsp)
    vpbroadcastd 0(%rsp), %zmm4
    vpbroadcastd .Lvp9_c0(%rip),   %zmm6
    vpbroadcastd .Lvp9_c255(%rip), %zmm7
    movl %ecx, %r8d
    cmpl $8, %ecx
    ja .Ldc_wide

    movl $0x00FF, %eax
    cmpl $4, %ecx
    jne .Ldc_sm_m
    movl $0x000F, %eax
.Ldc_sm_m:
    kmovw %eax, %k1
.Ldc_sm_row:
    LOAD_U8_16 %rdi, %zmm0
    vpaddd  %zmm4, %zmm0, %zmm0
    vpmaxsd %zmm6, %zmm0, %zmm0
    vpminsd %zmm7, %zmm0, %zmm0
    STORE_U8_K1 %zmm0, %rdi
    addq %rsi, %rdi
    decl %r8d
    jnz .Ldc_sm_row
    addq $16, %rsp
    ret

.Ldc_wide:
    movl $0xFFFF, %eax
    kmovw %eax, %k1
    cmpl $32, %ecx
    je .Ldc_32_row
.Ldc_16_row:
    LOAD_U8_16 %rdi, %zmm0
    vpaddd  %zmm4, %zmm0, %zmm0
    vpmaxsd %zmm6, %zmm0, %zmm0
    vpminsd %zmm7, %zmm0, %zmm0
    STORE_U8_K1 %zmm0, %rdi
    addq %rsi, %rdi
    decl %r8d
    jnz .Ldc_16_row
    addq $16, %rsp
    ret

.Ldc_32_row:
    LOAD_U8_16 %rdi, %zmm0
    vpaddd  %zmm4, %zmm0, %zmm0
    vpmaxsd %zmm6, %zmm0, %zmm0
    vpminsd %zmm7, %zmm0, %zmm0
    STORE_U8_K1 %zmm0, %rdi

    vloadunpackld 16(%rdi){uint8}, %zmm2
    vloadunpackhd 80(%rdi){uint8}, %zmm2
    vpaddd  %zmm4, %zmm2, %zmm2
    vpmaxsd %zmm6, %zmm2, %zmm2
    vpminsd %zmm7, %zmm2, %zmm2
    vpackstoreld %zmm2{uint8}, 16(%rdi){%k1}
    vpackstorehd %zmm2{uint8}, 80(%rdi){%k1}

    addq %rsi, %rdi
    decl %r8d
    jnz .Ldc_32_row
    addq $16, %rsp
    ret
