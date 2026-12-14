/*
 * tools/gen_mvex_vp9_lf.c -- Metaprogramming generator for knc/asm/mvex_vp9_lf.S
 *
 * Synthesizes pure 512-bit Knights Corner MVEX-ASM VP9 loop filter kernels:
 *   - mvex_vp9_lf_h16 : 16-column horizontal edge filter (normal4 + flat8 + flat16)
 *   - mvex_vp9_lf_v16 : 16-row vertical edge filter using 112-insn in-register
 *                       16x16 ZMM butterfly transpose ({cdab}/{badc}/valignd)
 *
 * Compile & run: tcc -Wall -Werror -run tools/gen_mvex_vp9_lf.c knc/asm/mvex_vp9_lf.S
 */
#include <stdio.h>
#include <stdlib.h>

static void emit_abs_diff(FILE *f, int za, int zb, int zdst, int ztmp) {
    fprintf(f, "    vpsubd %%zmm%d, %%zmm%d, %%zmm%d\n", za, zb, zdst);
    fprintf(f, "    vpsubd %%zmm%d, %%zmm%d, %%zmm%d\n", zb, za, ztmp);
    fprintf(f, "    vpmaxsd %%zmm%d, %%zmm%d, %%zmm%d\n", ztmp, zdst, zdst);
}

static void emit_transpose16(FILE *f) {
    /* 112-insn in-place 16x16 ZMM transpose across zmm0..zmm15 (scratch: zmm16, zmm17, k2, k3, eax) */
    fprintf(f, "    movl $0xAAAA, %%eax; kmovw %%eax, %%k2\n");
    fprintf(f, "    movl $0x5555, %%eax; kmovw %%eax, %%k3\n");
    for (int i = 0; i < 16; i += 2) {
        fprintf(f, "    vmovdqa32 %%zmm%d, %%zmm16\n", i);
        fprintf(f, "    vmovdqa32 %%zmm%d{cdab}, %%zmm%d{%%k2}\n", i + 1, i);
        fprintf(f, "    vmovdqa32 %%zmm16{cdab}, %%zmm%d{%%k3}\n", i + 1);
    }
    fprintf(f, "    movl $0xCCCC, %%eax; kmovw %%eax, %%k2\n");
    fprintf(f, "    movl $0x3333, %%eax; kmovw %%eax, %%k3\n");
    for (int g = 0; g < 16; g += 4) {
        for (int j = 0; j < 2; j++) {
            int a = g + j, b = g + j + 2;
            fprintf(f, "    vmovdqa32 %%zmm%d, %%zmm16\n", a);
            fprintf(f, "    vmovdqa32 %%zmm%d{badc}, %%zmm%d{%%k2}\n", b, a);
            fprintf(f, "    vmovdqa32 %%zmm16{badc}, %%zmm%d{%%k3}\n", b);
        }
    }
    fprintf(f, "    movl $0xF0F0, %%eax; kmovw %%eax, %%k2\n");
    fprintf(f, "    movl $0x0F0F, %%eax; kmovw %%eax, %%k3\n");
    for (int g = 0; g < 16; g += 8) {
        for (int j = 0; j < 4; j++) {
            int a = g + j, b = g + j + 4;
            fprintf(f, "    valignd $12, %%zmm%d, %%zmm%d, %%zmm16\n", b, b);
            fprintf(f, "    valignd $4,  %%zmm%d, %%zmm%d, %%zmm17\n", a, a);
            fprintf(f, "    vmovdqa32 %%zmm16, %%zmm%d{%%k2}\n", a);
            fprintf(f, "    vmovdqa32 %%zmm17, %%zmm%d{%%k3}\n", b);
        }
    }
    fprintf(f, "    movl $0xFF00, %%eax; kmovw %%eax, %%k2\n");
    fprintf(f, "    movl $0x00FF, %%eax; kmovw %%eax, %%k3\n");
    for (int j = 0; j < 8; j++) {
        int a = j, b = j + 8;
        fprintf(f, "    valignd $8, %%zmm%d, %%zmm%d, %%zmm16\n", b, b);
        fprintf(f, "    valignd $8, %%zmm%d, %%zmm%d, %%zmm17\n", a, a);
        fprintf(f, "    vmovdqa32 %%zmm16, %%zmm%d{%%k2}\n", a);
        fprintf(f, "    vmovdqa32 %%zmm17, %%zmm%d{%%k3}\n", b);
    }
}

/*
 * Emit unified 16-lane VP9 loop filter core on zmm0..zmm15:
 *   zmm0..3   = a7, a6, a5, a4 (for H: loaded lazily only if size==2 && k_flat!=0)
 *   zmm4..7   = a3, a2, a1, a0
 *   zmm8..11  = b0, b1, b2, b3
 *   zmm12..15 = b4, b5, b6, b7 (for H: loaded lazily only if size==2 && k_flat!=0)
 * Stack layout at entry:
 *   0(%rsp) = limit, 4(%rsp) = blimit, 8(%rsp) = thresh, 12(%rsp) = size, 16(%rsp) = active_mask
 * On exit to .L<pfx>_writeback:
 *   k3 = k_norm, k7 = k_outer (norm & ~hev), k4 = k_flat8, k5 = k_flat16
 *   zmm1..zmm14 updated IN PLACE under disjoint masks k3/k7/k4/k5!
 * If no lane is filtered, jumps directly to .L<pfx>_exit!
 */
static void emit_lf_core(FILE *f, const char *pfx, int lazy_outer_h) {
    /* Load active mask into k1 */
    fprintf(f, "    movl 16(%%rsp), %%eax\n");
    fprintf(f, "    kmovw %%eax, %%k1\n");

    /* 1. Compute delta = max(|a3-a2|, |a2-a1|, |a1-a0|, |b1-b0|, |b2-b1|, |b3-b2|)
     *    Keep zmm24 = |a1-a0|, zmm25 = |b1-b0| for hev + flat checks! */
    emit_abs_diff(f, 6, 7, 24, 17); /* zmm24 = |a1 - a0| */
    emit_abs_diff(f, 8, 9, 25, 17); /* zmm25 = |b1 - b0| */
    fprintf(f, "    vpmaxsd %%zmm25, %%zmm24, %%zmm16\n"); /* delta = max(|a1-a0|, |b1-b0|) */
    emit_abs_diff(f, 4, 5, 18, 17); fprintf(f, "    vpmaxsd %%zmm18, %%zmm16, %%zmm16\n"); /* |a3-a2| */
    emit_abs_diff(f, 5, 6, 18, 17); fprintf(f, "    vpmaxsd %%zmm18, %%zmm16, %%zmm16\n"); /* |a2-a1| */
    emit_abs_diff(f, 9, 10, 18, 17); fprintf(f, "    vpmaxsd %%zmm18, %%zmm16, %%zmm16\n"); /* |b2-b1| */
    emit_abs_diff(f, 10, 11, 18, 17); fprintf(f, "    vpmaxsd %%zmm18, %%zmm16, %%zmm16\n"); /* |b3-b2| */

    /* k1 &= (delta <= limit) */
    fprintf(f, "    vpbroadcastd 0(%%rsp), %%zmm20\n");
    fprintf(f, "    vpcmpgtd %%zmm20, %%zmm16, %%k2\n");
    fprintf(f, "    knot %%k2, %%k2\n");
    fprintf(f, "    kand %%k2, %%k1\n");

    /* 2. Compute cross = 2*|a0-b0| + (|a1-b1| >> 1), k1 &= (cross <= blimit) */
    emit_abs_diff(f, 7, 8, 19, 17); /* |a0-b0| */
    fprintf(f, "    vpslld $1, %%zmm19, %%zmm19\n");
    emit_abs_diff(f, 6, 9, 18, 17); /* |a1-b1| */
    fprintf(f, "    vpsrld $1, %%zmm18, %%zmm18\n");
    fprintf(f, "    vpaddd %%zmm18, %%zmm19, %%zmm19\n");
    fprintf(f, "    vpbroadcastd 4(%%rsp), %%zmm20\n");
    fprintf(f, "    vpcmpgtd %%zmm20, %%zmm19, %%k2\n");
    fprintf(f, "    knot %%k2, %%k2\n");
    fprintf(f, "    kand %%k2, %%k1\n");

    /* 3. Fast bitwise OR-XOR constant-8 check into zmm21 */
    fprintf(f, "    vpxord %%zmm7, %%zmm4, %%zmm21\n");
    fprintf(f, "    vpxord %%zmm7, %%zmm5, %%zmm17; vpord %%zmm17, %%zmm21, %%zmm21\n");
    fprintf(f, "    vpxord %%zmm7, %%zmm6, %%zmm17; vpord %%zmm17, %%zmm21, %%zmm21\n");
    fprintf(f, "    vpxord %%zmm7, %%zmm8, %%zmm17; vpord %%zmm17, %%zmm21, %%zmm21\n");
    fprintf(f, "    vpxord %%zmm7, %%zmm9, %%zmm17; vpord %%zmm17, %%zmm21, %%zmm21\n");
    fprintf(f, "    vpxord %%zmm7, %%zmm10, %%zmm17; vpord %%zmm17, %%zmm21, %%zmm21\n");
    fprintf(f, "    vpxord %%zmm7, %%zmm11, %%zmm17; vpord %%zmm17, %%zmm21, %%zmm21\n");

    fprintf(f, "    cmpl $2, 12(%%rsp)\n");
    fprintf(f, "    je .L%s_skip_diff8\n", pfx);
    fprintf(f, "    vpxord %%zmm22, %%zmm22, %%zmm22\n");
    fprintf(f, "    vpcmpgtd %%zmm22, %%zmm21, %%k2\n");
    fprintf(f, "    kand %%k2, %%k1\n");
    fprintf(f, ".L%s_skip_diff8:\n", pfx);

    /* Fast exit if zero eligible lanes! */
    fprintf(f, "    kmovw %%k1, %%eax\n");
    fprintf(f, "    testl %%eax, %%eax\n");
    fprintf(f, "    jz .L%s_exit\n", pfx);

    /* 4. Split k1 into disjoint masks: k3=norm, k4=flat8, k5=flat16 */
    fprintf(f, "    xorl %%eax, %%eax\n");
    fprintf(f, "    kmovw %%eax, %%k4\n");
    fprintf(f, "    kmovw %%eax, %%k5\n");
    fprintf(f, "    cmpl $0, 12(%%rsp)\n");
    fprintf(f, "    jne .L%s_check_flat\n", pfx);
    fprintf(f, "    kmov %%k1, %%k3\n");
    fprintf(f, "    jmp .L%s_run_filters\n", pfx);

    fprintf(f, ".L%s_check_flat:\n", pfx);
    /* flatdiff = max(|a1-a0|, |a2-a0|, |a3-a0|, |b1-b0|, |b2-b0|, |b3-b0|) */
    fprintf(f, "    vpmaxsd %%zmm25, %%zmm24, %%zmm20\n");
    emit_abs_diff(f, 5, 7, 18, 17); fprintf(f, "    vpmaxsd %%zmm18, %%zmm20, %%zmm20\n");
    emit_abs_diff(f, 4, 7, 18, 17); fprintf(f, "    vpmaxsd %%zmm18, %%zmm20, %%zmm20\n");
    emit_abs_diff(f, 8, 10, 18, 17); fprintf(f, "    vpmaxsd %%zmm18, %%zmm20, %%zmm20\n");
    emit_abs_diff(f, 8, 11, 18, 17); fprintf(f, "    vpmaxsd %%zmm18, %%zmm20, %%zmm20\n");
    fprintf(f, "    vpbroadcastd .Llf_c1(%%rip), %%zmm22\n");
    fprintf(f, "    vpcmpgtd %%zmm22, %%zmm20, %%k2\n"); /* k2 = (flatdiff > 1) = NOT flat */
    fprintf(f, "    kmov %%k1, %%k3; kand %%k2, %%k3\n");  /* k3 = k_norm = k1 & k2 */
    fprintf(f, "    knot %%k2, %%k2\n");
    fprintf(f, "    kmov %%k1, %%k4; kand %%k2, %%k4\n");  /* k4 = k_flat_cand = k1 & ~k2 */

    fprintf(f, "    cmpl $2, 12(%%rsp)\n");
    fprintf(f, "    jne .L%s_run_filters\n", pfx);
    /* size == 2: mask k3 by diff8 (constant inner-8 has flat=1 anyway, so k3 never contains constant-8,
     * and if k4 != 0 load outer 8 rows if lazy_outer_h, then split k4 into k4=flat8, k5=flat16) */
    fprintf(f, "    kmovw %%k4, %%eax\n");
    fprintf(f, "    testl %%eax, %%eax\n");
    fprintf(f, "    jz .L%s_run_filters\n", pfx);

    if (lazy_outer_h) {
        /* Load outer 8 rows: -8..-5 -> zmm0..3, +4..+7 -> zmm12..15.
         * rdi = at (row 0), rsi = stride. */
        fprintf(f, "    movq %%rsi, %%rax\n");
        fprintf(f, "    shlq $3, %%rax\n");
        fprintf(f, "    movq %%rdi, %%r11\n");
        fprintf(f, "    subq %%rax, %%r11\n"); /* r11 = at - 8*stride */
        for (int r = 0; r < 4; r++) {
            fprintf(f, "    vloadunpackld  0(%%r11){uint8}, %%zmm%d\n", r);
            fprintf(f, "    vloadunpackhd 64(%%r11){uint8}, %%zmm%d\n", r);
            fprintf(f, "    addq %%rsi, %%r11\n");
        }
        fprintf(f, "    leaq (%%rdi,%%rsi,4), %%r11\n"); /* r11 = at + 4*stride */
        for (int r = 12; r < 16; r++) {
            fprintf(f, "    vloadunpackld  0(%%r11){uint8}, %%zmm%d\n", r);
            fprintf(f, "    vloadunpackhd 64(%%r11){uint8}, %%zmm%d\n", r);
            if (r < 15) fprintf(f, "    addq %%rsi, %%r11\n");
        }
    }

    /* Check diff16 (OR-XOR outer 8 against a0, combined with zmm21) so constant-16 lanes skip! */
    for (int r = 0; r < 4; r++)
        fprintf(f, "    vpxord %%zmm7, %%zmm%d, %%zmm17; vpord %%zmm17, %%zmm21, %%zmm21\n", r);
    for (int r = 12; r < 16; r++)
        fprintf(f, "    vpxord %%zmm7, %%zmm%d, %%zmm17; vpord %%zmm17, %%zmm21, %%zmm21\n", r);
    fprintf(f, "    vpxord %%zmm18, %%zmm18, %%zmm18\n");
    fprintf(f, "    vpcmpgtd %%zmm18, %%zmm21, %%k2\n");
    fprintf(f, "    kand %%k2, %%k4\n");

    /* Compute flat2: max(|a4..a7 - a0|, |b4..b7 - b0|) <= 1 (exact VP9 spec & vp9_loopfilter.c:64) */
    emit_abs_diff(f, 0, 7, 20, 17);
    for (int r = 1; r < 4; r++) {
        emit_abs_diff(f, r, 7, 18, 17);
        fprintf(f, "    vpmaxsd %%zmm18, %%zmm20, %%zmm20\n");
    }
    for (int r = 12; r < 16; r++) {
        emit_abs_diff(f, r, 8, 18, 17);
        fprintf(f, "    vpmaxsd %%zmm18, %%zmm20, %%zmm20\n");
    }
    fprintf(f, "    vpbroadcastd .Llf_c1(%%rip), %%zmm22\n");
    fprintf(f, "    vpcmpgtd %%zmm22, %%zmm20, %%k2\n"); /* k2 = NOT flat2 */
    fprintf(f, "    kmov %%k4, %%k6; kand %%k2, %%k6\n");  /* k6 = flat8 */
    fprintf(f, "    knot %%k2, %%k2\n");
    fprintf(f, "    kmov %%k4, %%k5; kand %%k2, %%k5\n");  /* k5 = flat16 */
    fprintf(f, "    kmov %%k6, %%k4\n");                   /* k4 = flat8 */

    /* ---- 5. Execute active filter branches in-place on disjoint masks k3, k4, k5 ---- */
    fprintf(f, ".L%s_run_filters:\n", pfx);
    fprintf(f, "    xorl %%eax, %%eax; kmovw %%eax, %%k7\n"); /* k7 = k_outer = 0 by default */

    /* Check if any of k3|k4|k5 is non-zero (in case size==2 rejected all constant-16 lanes) */
    fprintf(f, "    kmov %%k3, %%k2; kor %%k4, %%k2; kor %%k5, %%k2\n");
    fprintf(f, "    kmovw %%k2, %%eax\n");
    fprintf(f, "    testl %%eax, %%eax\n");
    fprintf(f, "    jz .L%s_exit\n", pfx);

    /* Branch A: Normal 4-tap filter (k3) */
    fprintf(f, "    kmovw %%k3, %%eax\n");
    fprintf(f, "    testl %%eax, %%eax\n");
    fprintf(f, "    jz .L%s_do_flat8\n", pfx);

    /* hev: max(|a1-a0|, |b1-b0|) > thresh */
    fprintf(f, "    vpmaxsd %%zmm25, %%zmm24, %%zmm16\n");
    fprintf(f, "    vpbroadcastd 8(%%rsp), %%zmm17\n");
    fprintf(f, "    vpcmpgtd %%zmm17, %%zmm16, %%k6\n");
    fprintf(f, "    kand %%k3, %%k6\n");          /* k6 = hev & k3 */
    fprintf(f, "    knot %%k6, %%k7\n");
    fprintf(f, "    kand %%k3, %%k7\n");          /* k7 = k_outer = k3 & ~hev */

    fprintf(f, "    vpbroadcastd .Llf_cm128(%%rip), %%zmm26\n");
    fprintf(f, "    vpbroadcastd .Llf_c127(%%rip),  %%zmm27\n");
    fprintf(f, "    vpbroadcastd .Llf_c0(%%rip),    %%zmm28\n");
    fprintf(f, "    vpbroadcastd .Llf_c255(%%rip),  %%zmm29\n");

    /* f = hev ? clamp(a1 - b1, -128, 127) : 0 */
    fprintf(f, "    vpxord %%zmm16, %%zmm16, %%zmm16\n");
    fprintf(f, "    vpsubd %%zmm9, %%zmm6, %%zmm16{%%k6}\n"); /* a1 - b1 where hev */
    fprintf(f, "    vpmaxsd %%zmm26, %%zmm16, %%zmm16\n");
    fprintf(f, "    vpminsd %%zmm27, %%zmm16, %%zmm16\n");

    /* f = clamp(f + 3*(b0 - a0), -128, 127) */
    fprintf(f, "    vpsubd %%zmm7, %%zmm8, %%zmm17\n");       /* d = b0 - a0 */
    fprintf(f, "    vpslld $1, %%zmm17, %%zmm18\n");          /* 2*d */
    fprintf(f, "    vpaddd %%zmm18, %%zmm17, %%zmm17\n");     /* 3*d */
    fprintf(f, "    vpaddd %%zmm17, %%zmm16, %%zmm16\n");
    fprintf(f, "    vpmaxsd %%zmm26, %%zmm16, %%zmm16\n");
    fprintf(f, "    vpminsd %%zmm27, %%zmm16, %%zmm16\n");

    /* f1 = clamp(f + 4, -128, 127) >> 3; f2 = clamp(f + 3, -128, 127) >> 3 */
    fprintf(f, "    vpbroadcastd .Llf_c4(%%rip), %%zmm19\n");
    fprintf(f, "    vpaddd %%zmm19, %%zmm16, %%zmm17\n");
    fprintf(f, "    vpmaxsd %%zmm26, %%zmm17, %%zmm17\n");
    fprintf(f, "    vpminsd %%zmm27, %%zmm17, %%zmm17\n");
    fprintf(f, "    vpsrad $3, %%zmm17, %%zmm17\n");          /* zmm17 = f1 */

    fprintf(f, "    vpbroadcastd .Llf_c3(%%rip), %%zmm19\n");
    fprintf(f, "    vpaddd %%zmm19, %%zmm16, %%zmm18\n");
    fprintf(f, "    vpmaxsd %%zmm26, %%zmm18, %%zmm18\n");
    fprintf(f, "    vpminsd %%zmm27, %%zmm18, %%zmm18\n");
    fprintf(f, "    vpsrad $3, %%zmm18, %%zmm18\n");          /* zmm18 = f2 */

    /* Update a0 (zmm7) += f2, b0 (zmm8) -= f1 under mask k3 */
    fprintf(f, "    vpaddd %%zmm18, %%zmm7, %%zmm19\n");
    fprintf(f, "    vpmaxsd %%zmm28, %%zmm19, %%zmm19\n");
    fprintf(f, "    vpminsd %%zmm29, %%zmm19, %%zmm19\n");
    fprintf(f, "    vmovdqa32 %%zmm19, %%zmm7{%%k3}\n");

    fprintf(f, "    vpsubd %%zmm17, %%zmm8, %%zmm19\n");
    fprintf(f, "    vpmaxsd %%zmm28, %%zmm19, %%zmm19\n");
    fprintf(f, "    vpminsd %%zmm29, %%zmm19, %%zmm19\n");
    fprintf(f, "    vmovdqa32 %%zmm19, %%zmm8{%%k3}\n");

    /* Update a1 (zmm6) += edge, b1 (zmm9) -= edge under mask k7 (k_outer) */
    fprintf(f, "    kmovw %%k7, %%eax\n");
    fprintf(f, "    testl %%eax, %%eax\n");
    fprintf(f, "    jz .L%s_do_flat8\n", pfx);
    fprintf(f, "    vpbroadcastd .Llf_c1(%%rip), %%zmm19\n");
    fprintf(f, "    vpaddd %%zmm19, %%zmm17, %%zmm17\n");
    fprintf(f, "    vpsrad $1, %%zmm17, %%zmm17\n");          /* edge = (f1 + 1) >> 1 */

    fprintf(f, "    vpaddd %%zmm17, %%zmm6, %%zmm19\n");
    fprintf(f, "    vpmaxsd %%zmm28, %%zmm19, %%zmm19\n");
    fprintf(f, "    vpminsd %%zmm29, %%zmm19, %%zmm19\n");
    fprintf(f, "    vmovdqa32 %%zmm19, %%zmm6{%%k7}\n");

    fprintf(f, "    vpsubd %%zmm17, %%zmm9, %%zmm19\n");
    fprintf(f, "    vpmaxsd %%zmm28, %%zmm19, %%zmm19\n");
    fprintf(f, "    vpminsd %%zmm29, %%zmm19, %%zmm19\n");
    fprintf(f, "    vmovdqa32 %%zmm19, %%zmm9{%%k7}\n");

    /* Branch B: Flat 8-tap filter (k4) -- writes a2..b2 (zmm5..zmm10) */
    fprintf(f, ".L%s_do_flat8:\n", pfx);
    fprintf(f, "    kmovw %%k4, %%eax\n");
    fprintf(f, "    testl %%eax, %%eax\n");
    fprintf(f, "    jz .L%s_do_flat16\n", pfx);

    /* sum = 3*a3(z4) + a2(z5) + a1(z6) + a0(z7) + b0(z8) */
    fprintf(f, "    vpslld $1, %%zmm4, %%zmm16\n");
    fprintf(f, "    vpaddd %%zmm4, %%zmm16, %%zmm16\n");
    fprintf(f, "    vpaddd %%zmm5, %%zmm16, %%zmm16\n");
    fprintf(f, "    vpaddd %%zmm6, %%zmm16, %%zmm16\n");
    fprintf(f, "    vpaddd %%zmm7, %%zmm16, %%zmm16\n");
    fprintf(f, "    vpaddd %%zmm8, %%zmm16, %%zmm16\n");
    fprintf(f, "    vpbroadcastd .Llf_c4(%%rip), %%zmm17\n");

    const int f8_cur[6] = { 5, 6, 7, 8, 9, 10 };
    const int f8_sub[6] = { 4, 4, 4, 5, 6, 7 };
    const int f8_add[6] = { 9, 10, 11, 11, 11, 11 };
    for (int i = 0; i < 6; i++) {
        fprintf(f, "    vpaddd %%zmm%d, %%zmm16, %%zmm%d\n", f8_cur[i], 18 + i);
        fprintf(f, "    vpaddd %%zmm17, %%zmm%d, %%zmm%d\n", 18 + i, 18 + i);
        fprintf(f, "    vpsrld $3, %%zmm%d, %%zmm%d\n", 18 + i, 18 + i);
        if (i < 5) {
            fprintf(f, "    vpsubd %%zmm%d, %%zmm16, %%zmm16\n", f8_sub[i]);
            fprintf(f, "    vpaddd %%zmm%d, %%zmm16, %%zmm16\n", f8_add[i]);
        }
    }
    for (int i = 0; i < 6; i++) {
        fprintf(f, "    vmovdqa32 %%zmm%d, %%zmm%d{%%k4}\n", 18 + i, 5 + i);
    }

    /* Branch C: Wide flat 16-tap filter (k5) -- writes a6..b6 (zmm1..zmm14) */
    fprintf(f, ".L%s_do_flat16:\n", pfx);
    fprintf(f, "    kmovw %%k5, %%eax\n");
    fprintf(f, "    testl %%eax, %%eax\n");
    fprintf(f, "    jz .L%s_writeback\n", pfx);

    /* sum = 7*a7(z0) + z1 + z2 + z3 + z4 + z5 + z6 + z7 + z8 */
    fprintf(f, "    vpslld $3, %%zmm0, %%zmm16\n");
    fprintf(f, "    vpsubd %%zmm0, %%zmm16, %%zmm16\n"); /* 7 * a7 */
    for (int r = 1; r <= 8; r++) {
        fprintf(f, "    vpaddd %%zmm%d, %%zmm16, %%zmm16\n", r);
    }
    fprintf(f, "    vpbroadcastd .Llf_c8(%%rip), %%zmm17\n");

    for (int i = 0; i < 14; i++) {
        int cur_z = 1 + i;              /* zmm1..zmm14 */
        int sub_z = (i < 7) ? 0 : (i - 6);   /* z0 x7, then z1..z7 */
        int add_z = (i < 7) ? (9 + i) : 15;  /* z9..z15, then z15 x7 */
        fprintf(f, "    vpaddd %%zmm%d, %%zmm16, %%zmm%d\n", cur_z, 18 + i);
        fprintf(f, "    vpaddd %%zmm17, %%zmm%d, %%zmm%d\n", 18 + i, 18 + i);
        fprintf(f, "    vpsrld $4, %%zmm%d, %%zmm%d\n", 18 + i, 18 + i);
        if (i < 13) {
            fprintf(f, "    vpsubd %%zmm%d, %%zmm16, %%zmm16\n", sub_z);
            fprintf(f, "    vpaddd %%zmm%d, %%zmm16, %%zmm16\n", add_z);
        }
    }
    for (int i = 0; i < 14; i++) {
        fprintf(f, "    vmovdqa32 %%zmm%d, %%zmm%d{%%k5}\n", 18 + i, 1 + i);
    }

    fprintf(f, ".L%s_writeback:\n", pfx);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "Usage: %s <out.S>\n", argv[0]); return 1; }
    FILE *f = fopen(argv[1], "wb");
    if (!f) { perror(argv[1]); return 1; }

    fprintf(f, "/* AUTO-GENERATED by tools/gen_mvex_vp9_lf.c -- Pure 512-bit KNC MVEX VP9 Loop Filter */\n");
    fprintf(f, ".section .note.GNU-stack,\"\",@progbits\n\n");
    fprintf(f, ".section .rodata\n.balign 64\n");
    fprintf(f, ".Llf_c0:    .long 0\n");
    fprintf(f, ".Llf_c1:    .long 1\n");
    fprintf(f, ".Llf_c3:    .long 3\n");
    fprintf(f, ".Llf_c4:    .long 4\n");
    fprintf(f, ".Llf_c8:    .long 8\n");
    fprintf(f, ".Llf_c127:  .long 127\n");
    fprintf(f, ".Llf_cm128: .long -128\n");
    fprintf(f, ".Llf_c255:  .long 255\n\n");
    fprintf(f, ".text\n\n");

    /* ========================================================================
     * 1. mvex_vp9_lf_h16(at, stride, size, limit, blimit, thresh, active_mask)
     * ======================================================================== */
    fprintf(f, ".globl mvex_vp9_lf_h16\n.type mvex_vp9_lf_h16, @function\n");
    fprintf(f, "mvex_vp9_lf_h16:\n");
    fprintf(f, "    movl 8(%%rsp), %%r10d\n");
    fprintf(f, "    subq $32, %%rsp\n");
    fprintf(f, "    movl %%ecx, 0(%%rsp)\n");
    fprintf(f, "    movl %%r8d, 4(%%rsp)\n");
    fprintf(f, "    movl %%r9d, 8(%%rsp)\n");
    fprintf(f, "    movl %%edx, 12(%%rsp)\n");
    fprintf(f, "    movl %%r10d, 16(%%rsp)\n");

    /* Load inner 8 rows (-4..+3) into zmm4..zmm11 */
    fprintf(f, "    movq %%rsi, %%rax\n");
    fprintf(f, "    shlq $2, %%rax\n");
    fprintf(f, "    movq %%rdi, %%r11\n");
    fprintf(f, "    subq %%rax, %%r11\n"); /* r11 = at - 4*stride */
    for (int r = 4; r < 12; r++) {
        fprintf(f, "    vloadunpackld  0(%%r11){uint8}, %%zmm%d\n", r);
        fprintf(f, "    vloadunpackhd 64(%%r11){uint8}, %%zmm%d\n", r);
        if (r < 11) fprintf(f, "    addq %%rsi, %%r11\n");
    }

    emit_lf_core(f, "h16", 1);

    /* Horizontal writeback: zmm1..zmm14 preserve exact original bytes in all unmodified lanes,
     * so we MUST store with contiguous prefix mask active_mask (16(%rsp)) because KNC
     * vpackstoreld/hd packs active bits contiguously at 0(%ptr)! */
    fprintf(f, "    movl 16(%%rsp), %%eax; kmovw %%eax, %%k1\n");
    fprintf(f, "    movq %%rdi, %%r11; subq %%rsi, %%r11\n"); /* row -1 */
    fprintf(f, "    vpackstoreld %%zmm7{uint8},  0(%%r11){%%k1}\n");
    fprintf(f, "    vpackstorehd %%zmm7{uint8}, 64(%%r11){%%k1}\n");
    fprintf(f, "    vpackstoreld %%zmm8{uint8},  0(%%rdi){%%k1}\n"); /* row 0 */
    fprintf(f, "    vpackstorehd %%zmm8{uint8}, 64(%%rdi){%%k1}\n");

    fprintf(f, "    kmov %%k7, %%k2; kor %%k4, %%k2; kor %%k5, %%k2\n");
    fprintf(f, "    kmovw %%k2, %%eax; testl %%eax, %%eax; jz .Lh16_exit\n");
    fprintf(f, "    subq %%rsi, %%r11\n"); /* row -2 */
    fprintf(f, "    vpackstoreld %%zmm6{uint8},  0(%%r11){%%k1}\n");
    fprintf(f, "    vpackstorehd %%zmm6{uint8}, 64(%%r11){%%k1}\n");
    fprintf(f, "    leaq (%%rdi,%%rsi,1), %%rax\n"); /* row +1 */
    fprintf(f, "    vpackstoreld %%zmm9{uint8},  0(%%rax){%%k1}\n");
    fprintf(f, "    vpackstorehd %%zmm9{uint8}, 64(%%rax){%%k1}\n");

    fprintf(f, "    kmov %%k4, %%k6; kor %%k5, %%k6\n");
    fprintf(f, "    kmovw %%k6, %%eax; testl %%eax, %%eax; jz .Lh16_exit\n");
    fprintf(f, "    subq %%rsi, %%r11\n"); /* row -3 */
    fprintf(f, "    vpackstoreld %%zmm5{uint8},  0(%%r11){%%k1}\n");
    fprintf(f, "    vpackstorehd %%zmm5{uint8}, 64(%%r11){%%k1}\n");
    fprintf(f, "    leaq (%%rdi,%%rsi,2), %%rax\n"); /* row +2 */
    fprintf(f, "    vpackstoreld %%zmm10{uint8},  0(%%rax){%%k1}\n");
    fprintf(f, "    vpackstorehd %%zmm10{uint8}, 64(%%rax){%%k1}\n");

    fprintf(f, "    kmovw %%k5, %%eax; testl %%eax, %%eax; jz .Lh16_exit\n");
    /* rows -4, -5, -6, -7 (z4, z3, z2, z1) */
    for (int z = 4; z >= 1; z--) {
        fprintf(f, "    subq %%rsi, %%r11\n");
        fprintf(f, "    vpackstoreld %%zmm%d{uint8},  0(%%r11){%%k1}\n", z);
        fprintf(f, "    vpackstorehd %%zmm%d{uint8}, 64(%%r11){%%k1}\n", z);
    }
    /* rows +3, +4, +5, +6 (z11, z12, z13, z14) */
    fprintf(f, "    leaq (%%rdi,%%rsi,2), %%r11\n");
    for (int z = 11; z <= 14; z++) {
        fprintf(f, "    addq %%rsi, %%r11\n");
        fprintf(f, "    vpackstoreld %%zmm%d{uint8},  0(%%r11){%%k1}\n", z);
        fprintf(f, "    vpackstorehd %%zmm%d{uint8}, 64(%%r11){%%k1}\n", z);
    }

    fprintf(f, ".Lh16_exit:\n");
    fprintf(f, "    addq $32, %%rsp\n");
    fprintf(f, "    ret\n\n");

    /* ========================================================================
     * 2. mvex_vp9_lf_v16(at, stride, size, limit, blimit, thresh, active_mask)
     * ======================================================================== */
    fprintf(f, ".globl mvex_vp9_lf_v16\n.type mvex_vp9_lf_v16, @function\n");
    fprintf(f, "mvex_vp9_lf_v16:\n");
    fprintf(f, "    movl 8(%%rsp), %%r10d\n");
    fprintf(f, "    subq $32, %%rsp\n");
    fprintf(f, "    movl %%ecx, 0(%%rsp)\n");
    fprintf(f, "    movl %%r8d, 4(%%rsp)\n");
    fprintf(f, "    movl %%r9d, 8(%%rsp)\n");
    fprintf(f, "    movl %%edx, 12(%%rsp)\n");
    fprintf(f, "    movl %%r10d, 16(%%rsp)\n");

    /* Load active rows (4, 8, or 16 rows) of 16 bytes [at + r*stride - 8 .. +7] into zmm0..zmm15.
     * Note: active_mask is 0x000F (4 rows), 0x00FF (8 rows), or 0xFFFF (16 rows). */
    fprintf(f, "    leaq -8(%%rdi), %%r11\n");
    for (int r = 0; r < 4; r++) {
        fprintf(f, "    vloadunpackld  0(%%r11){uint8}, %%zmm%d\n", r);
        fprintf(f, "    vloadunpackhd 64(%%r11){uint8}, %%zmm%d\n", r);
        fprintf(f, "    addq %%rsi, %%r11\n");
    }
    fprintf(f, "    testl $0x00F0, %%r10d\n");
    fprintf(f, "    jz .Lv16_zero_4_15\n");
    for (int r = 4; r < 8; r++) {
        fprintf(f, "    vloadunpackld  0(%%r11){uint8}, %%zmm%d\n", r);
        fprintf(f, "    vloadunpackhd 64(%%r11){uint8}, %%zmm%d\n", r);
        fprintf(f, "    addq %%rsi, %%r11\n");
    }
    fprintf(f, "    testl $0xFF00, %%r10d\n");
    fprintf(f, "    jz .Lv16_zero_8_15\n");
    for (int r = 8; r < 16; r++) {
        fprintf(f, "    vloadunpackld  0(%%r11){uint8}, %%zmm%d\n", r);
        fprintf(f, "    vloadunpackhd 64(%%r11){uint8}, %%zmm%d\n", r);
        if (r < 15) fprintf(f, "    addq %%rsi, %%r11\n");
    }
    fprintf(f, "    jmp .Lv16_loaded\n");
    fprintf(f, ".Lv16_zero_4_15:\n");
    for (int r = 4; r < 8; r++) fprintf(f, "    vpxord %%zmm%d, %%zmm%d, %%zmm%d\n", r, r, r);
    fprintf(f, ".Lv16_zero_8_15:\n");
    for (int r = 8; r < 16; r++) fprintf(f, "    vpxord %%zmm%d, %%zmm%d, %%zmm%d\n", r, r, r);

    fprintf(f, ".Lv16_loaded:\n");
    emit_transpose16(f);

    emit_lf_core(f, "v16", 0);

    /* Save modified-row bitmask (k3|k4|k5) in r10d BEFORE transpose clobbers k2/k3! */
    fprintf(f, "    kmov %%k3, %%k1; kor %%k4, %%k1; kor %%k5, %%k1\n");
    fprintf(f, "    kmovw %%k1, %%r10d\n");       /* r10d = modified row bitmask */

    emit_transpose16(f);

    /* Write ONLY modified rows (r10d bits 0..15) with contiguous 16B mask 0xFFFF! */
    fprintf(f, "    movl $0xFFFF, %%eax; kmovw %%eax, %%k1\n");
    fprintf(f, "    leaq -8(%%rdi), %%r11\n");
    for (int r = 0; r < 16; r++) {
        fprintf(f, "    testl $%d, %%r10d\n", 1 << r);
        fprintf(f, "    jz .Lv16_skip_r%d\n", r);
        fprintf(f, "    vpackstoreld %%zmm%d{uint8},  0(%%r11){%%k1}\n", r);
        fprintf(f, "    vpackstorehd %%zmm%d{uint8}, 64(%%r11){%%k1}\n", r);
        fprintf(f, ".Lv16_skip_r%d:\n", r);
        if (r < 15) fprintf(f, "    addq %%rsi, %%r11\n");
    }

    fprintf(f, ".Lv16_exit:\n");
    fprintf(f, "    addq $32, %%rsp\n");
    fprintf(f, "    ret\n");

    fclose(f);
    return 0;
}
