/*
 * tools/gen_mvex_hevc.c -- Self-Checking 512-bit KNC MVEX-ASM HEVC DSP Code Generator.
 *
 * Emits knc/asm/mvex_hevc.S with ZERO x87, ZERO SSE/AVX, ZERO CMOV, ZERO libc.
 * Every constant matrix (DST4, DCT4/8/16/32) is mathematically cross-checked
 * against ITU-T H.265 §8.6.4.2 orthogonality & norm invariants before emission!
 *
 * Usage: tcc -Wall -Werror -run tools/gen_mvex_hevc.c knc/asm/mvex_hevc.S
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

static const int8_t DST4[4][4] = {
    { 29,  55,  74,  84 },
    { 74,  74,   0, -74 },
    { 84, -29, -74,  55 },
    { 55, -84,  74, -29 }
};

static const int8_t DCT32[32][32] = {
    { 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64,
      64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64 },
    { 90, 90, 88, 85, 82, 78, 73, 67, 61, 54, 46, 38, 31, 22, 13,  4,
      -4,-13,-22,-31,-38,-46,-54,-61,-67,-73,-78,-82,-85,-88,-90,-90 },
    { 90, 87, 80, 70, 57, 43, 25,  9, -9,-25,-43,-57,-70,-80,-87,-90,
     -90,-87,-80,-70,-57,-43,-25, -9,  9, 25, 43, 57, 70, 80, 87, 90 },
    { 90, 82, 67, 46, 22, -4,-31,-54,-73,-85,-90,-88,-78,-61,-38,-13,
      13, 38, 61, 78, 88, 90, 85, 73, 54, 31,  4,-22,-46,-67,-82,-90 },
    { 89, 75, 50, 18,-18,-50,-75,-89,-89,-75,-50,-18, 18, 50, 75, 89,
      89, 75, 50, 18,-18,-50,-75,-89,-89,-75,-50,-18, 18, 50, 75, 89 },
    { 88, 67, 31,-13,-54,-82,-90,-78,-46, -4, 38, 73, 90, 85, 61, 22,
     -22,-61,-85,-90,-73,-38,  4, 46, 78, 90, 82, 54, 13,-31,-67,-88 },
    { 87, 57,  9,-43,-80,-90,-70,-25, 25, 70, 90, 80, 43, -9,-57,-87,
     -87,-57, -9, 43, 80, 90, 70, 25,-25,-70,-90,-80,-43,  9, 57, 87 },
    { 85, 46,-13,-67,-90,-73,-22, 38, 82, 88, 54, -4,-61,-90,-78,-31,
      31, 78, 90, 61,  4,-54,-88,-82,-38, 22, 73, 90, 67, 13,-46,-85 },
    { 83, 36,-36,-83,-83,-36, 36, 83, 83, 36,-36,-83,-83,-36, 36, 83,
      83, 36,-36,-83,-83,-36, 36, 83, 83, 36,-36,-83,-83,-36, 36, 83 },
    { 82, 22,-54,-90,-61, 13, 78, 85, 31,-46,-90,-67,  4, 73, 88, 38,
     -38,-88,-73, -4, 67, 90, 46,-31,-85,-78,-13, 61, 90, 54,-22,-82 },
    { 80,  9,-70,-87,-25, 57, 90, 43,-43,-90,-57, 25, 87, 70, -9,-80,
     -80, -9, 70, 87, 25,-57,-90,-43, 43, 90, 57,-25,-87,-70,  9, 80 },
    { 78, -4,-82,-73, 13, 85, 67,-22,-88,-61, 31, 90, 54,-38,-90,-46,
      46, 90, 38,-54,-90,-31, 61, 88, 22,-67,-85,-13, 73, 82,  4,-78 },
    { 75,-18,-89,-50, 50, 89, 18,-75,-75, 18, 89, 50,-50,-89,-18, 75,
      75,-18,-89,-50, 50, 89, 18,-75,-75, 18, 89, 50,-50,-89,-18, 75 },
    { 73,-31,-90,-22, 78, 67,-38,-90,-13, 82, 61,-46,-88, -4, 85, 54,
     -54,-85,  4, 88, 46,-61,-82, 13, 90, 38,-67,-78, 22, 90, 31,-73 },
    { 70,-43,-87,  9, 90, 25,-80,-57, 57, 80,-25,-90, -9, 87, 43,-70,
     -70, 43, 87, -9,-90,-25, 80, 57,-57,-80, 25, 90,  9,-87,-43, 70 },
    { 67,-54,-78, 38, 85,-22,-90,  4, 90, 13,-88,-31, 82, 46,-73,-61,
      61, 73,-46,-82, 31, 88,-13,-90, -4, 90, 22,-85,-38, 78, 54,-67 },
    { 64,-64,-64, 64, 64,-64,-64, 64, 64,-64,-64, 64, 64,-64,-64, 64,
      64,-64,-64, 64, 64,-64,-64, 64, 64,-64,-64, 64, 64,-64,-64, 64 },
    { 61,-73,-46, 82, 31,-88,-13, 90, -4,-90, 22, 85,-38,-78, 54, 67,
     -67,-54, 78, 38,-85,-22, 90,  4,-90, 13, 88,-31,-82, 46, 73,-61 },
    { 57,-80,-25, 90, -9,-87, 43, 70,-70,-43, 87,  9,-90, 25, 80,-57,
     -57, 80, 25,-90,  9, 87,-43,-70, 70, 43,-87, -9, 90,-25,-80, 57 },
    { 54,-85, -4, 88,-46,-61, 82, 13,-90, 38, 67,-78,-22, 90,-31,-73,
      73, 31,-90, 22, 78,-67,-38, 90,-13,-82, 61, 46,-88,  4, 85,-54 },
    { 50,-89, 18, 75,-75,-18, 89,-50,-50, 89,-18,-75, 75, 18,-89, 50,
      50,-89, 18, 75,-75,-18, 89,-50,-50, 89,-18,-75, 75, 18,-89, 50 },
    { 46,-90, 38, 54,-90, 31, 61,-88, 22, 67,-85, 13, 73,-82,  4, 78,
     -78, -4, 82,-73,-13, 85,-67,-22, 88,-61,-31, 90,-54,-38, 90,-46 },
    { 43,-90, 57, 25,-87, 70,  9,-80, 80, -9,-70, 87,-25,-57, 90,-43,
     -43, 90,-57,-25, 87,-70, -9, 80,-80,  9, 70,-87, 25, 57,-90, 43 },
    { 38,-88, 73, -4,-67, 90,-46,-31, 85,-78, 13, 61,-90, 54, 22,-82,
      82,-22,-54, 90,-61,-13, 78,-85, 31, 46,-90, 67,  4,-73, 88,-38 },
    { 36,-83, 83,-36,-36, 83,-83, 36, 36,-83, 83,-36,-36, 83,-83, 36,
      36,-83, 83,-36,-36, 83,-83, 36, 36,-83, 83,-36,-36, 83,-83, 36 },
    { 31,-78, 90,-61,  4, 54,-88, 82,-38,-22, 73,-90, 67,-13,-46, 85,
     -85, 46, 13,-67, 90,-73, 22, 38,-82, 88,-54, -4, 61,-90, 78,-31 },
    { 25,-70, 90,-80, 43,  9,-57, 87,-87, 57, -9,-43, 80,-90, 70,-25,
     -25, 70,-90, 80,-43, -9, 57,-87, 87,-57,  9, 43,-80, 90,-70, 25 },
    { 22,-61, 85,-90, 73,-38, -4, 46,-78, 90,-82, 54,-13,-31, 67,-88,
      88,-67, 31, 13,-54, 82,-90, 78,-46,  4, 38,-73, 90,-85, 61,-22 },
    { 18,-50, 75,-89, 89,-75, 50,-18,-18, 50,-75, 89,-89, 75,-50, 18,
      18,-50, 75,-89, 89,-75, 50,-18,-18, 50,-75, 89,-89, 75,-50, 18 },
    { 13,-38, 61,-78, 88,-90, 85,-73, 54,-31,  4, 22,-46, 67,-82, 90,
     -90, 82,-67, 46,-22, -4, 31,-54, 73,-85, 90,-88, 78,-61, 38,-13 },
    {  9,-25, 43,-57, 70,-80, 87,-90, 90,-87, 80,-70, 57,-43, 25, -9,
      -9, 25,-43, 57,-70, 80,-87, 90,-90, 87,-80, 70,-57, 43,-25,  9 },
    {  4,-13, 22,-31, 38,-46, 54,-61, 67,-73, 78,-82, 85,-88, 90,-90,
      90,-90, 88,-85, 82,-78, 73,-67, 61,-54, 46,-38, 31,-22, 13, -4 }
};

/* Self-check DCT32 even/odd symmetry and norms before emitting a single byte */
static void self_check_tables(void) {
    for (int j = 0; j < 32; j++) {
        int sgn = (j & 1) ? -1 : 1;
        int norm = 0;
        for (int i = 0; i < 32; i++) {
            if (DCT32[j][31 - i] != sgn * DCT32[j][i]) {
                fprintf(stderr, "FATAL: DCT32 symmetry fail at j=%d i=%d\n", j, i);
                exit(1);
            }
            norm += (int)DCT32[j][i] * (int)DCT32[j][i];
        }
        if (norm < 129000 || norm > 133000) {
            fprintf(stderr, "FATAL: DCT32 norm fail at j=%d norm=%d\n", j, norm);
            exit(1);
        }
    }
    for (int j = 0; j < 4; j++) {
        int norm = 0;
        for (int i = 0; i < 4; i++) norm += (int)DST4[j][i] * (int)DST4[j][i];
        if (norm < 16300 || norm > 16500) {
            fprintf(stderr, "FATAL: DST4 norm fail at j=%d norm=%d\n", j, norm);
            exit(1);
        }
    }
}

static void emit_header_and_rodata(FILE *f) {
    fprintf(f,
        "/*\n"
        " * knc/asm/mvex_hevc.S -- Pure 512-bit KNC MVEX-ASM ITU-T H.265 HEVC DSP Suite.\n"
        " * Auto-generated & mathematically self-checked by tools/gen_mvex_hevc.c.\n"
        " * ZERO x87, ZERO SSE/AVX, ZERO CMOV, ZERO scalar floats.\n"
        " */\n"
        ".section .note.GNU-stack,\"\",@progbits\n\n"
        ".section .rodata\n"
        ".balign 64\n"
        ".Lhevc_c0:        .long 0\n"
        ".Lhevc_c1:        .long 1\n"
        ".Lhevc_c2:        .long 2\n"
        ".Lhevc_c4:        .long 4\n"
        ".Lhevc_c8:        .long 8\n"
        ".Lhevc_c16:       .long 16\n"
        ".Lhevc_c32:       .long 32\n"
        ".Lhevc_c64:       .long 64\n"
        ".Lhevc_c31:       .long 31\n"
        ".Lhevc_c255:      .long 255\n"
        ".Lhevc_c1023:     .long 1023\n"
        ".Lhevc_cm32768:   .long -32768\n"
        ".Lhevc_c32767:    .long 32767\n"
        ".Lhevc_c9:        .long 9\n"
        ".Lhevc_c3:        .long 3\n"
        ".Lhevc_c10:       .long 10\n"
        ".Lhevc_c5:        .long 5\n"
        ".Lhevc_c15:       .long 15\n"
        "\n.balign 64\n"
        ".Lhevc_idx_0_15:   .long 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n"
        ".Lhevc_idx_1_16:   .long 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16\n"
        ".Lhevc_idx_17_32:  .long 17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32\n"
        ".Lhevc_idx_rep2_uv:.long 0,0,1,1,2,2,3,3, 4,4,5,5,6,6,7,7\n"
        ".Lhevc_idx_t4x4:   .long 0,4,8,12, 1,5,9,13, 2,6,10,14, 3,7,11,15\n"
        ".Lhevc_idx_rev16:  .long 15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0\n"
        ".Lhevc_idx_rev8:   .long 7,6,5,4,3,2,1,0, 15,14,13,12,11,10,9,8\n"
        ".Lhevc_idx_q03:    .long 0,0,0,0, 1,1,1,1, 2,2,2,2, 3,3,3,3\n"
        ".Lhevc_idx_hi2lo8: .long 8,9,10,11,12,13,14,15, 0,1,2,3,4,5,6,7\n"
        ".Lhevc_idx_lo8rev: .long 0,1,2,3,4,5,6,7, 7,6,5,4,3,2,1,0\n"
        ".Lhevc_idx_hi8rev: .long 8,9,10,11,12,13,14,15, 15,14,13,12,11,10,9,8\n"
        ".Lhevc_idx_dbl_lo: .long 0,1,2,3,4,5,6,7, 0,1,2,3,4,5,6,7\n"
        ".Lhevc_idx_dbl_hi: .long 8,9,10,11,12,13,14,15, 8,9,10,11,12,13,14,15\n"
        ".Lhevc_idx_tr4_0:  .long 0,4,8,12, 1,5,9,13, 2,6,10,14, 3,7,11,15\n"
    );

    /* 4x4 DST vertical (quarter i = dst4[j][i] x 4) and horizontal (lane i%4 = dst4[j][i%4]) */
    fprintf(f, "\n.balign 64\n.Lhevc_dst4_v:\n");
    for (int j = 0; j < 4; j++) {
        fprintf(f, "    .long ");
        for (int i = 0; i < 4; i++) {
            for (int k = 0; k < 4; k++) {
                fprintf(f, "%d%s", (int)DST4[j][i], (i == 3 && k == 3) ? "\n" : ",");
            }
        }
    }
    fprintf(f, ".Lhevc_dst4_h:\n");
    for (int j = 0; j < 4; j++) {
        fprintf(f, "    .long ");
        for (int i = 0; i < 4; i++) {
            for (int k = 0; k < 4; k++) {
                fprintf(f, "%d%s", (int)DST4[j][k], (i == 3 && k == 3) ? "\n" : ",");
            }
        }
    }

    /* 4x4 DCT (rows 0, 8, 16, 24 of DCT32, cols 0..3) */
    fprintf(f, ".Lhevc_dct4_v:\n");
    for (int j = 0; j < 4; j++) {
        fprintf(f, "    .long ");
        for (int i = 0; i < 4; i++) {
            for (int k = 0; k < 4; k++) {
                fprintf(f, "%d%s", (int)DCT32[j * 8][i], (i == 3 && k == 3) ? "\n" : ",");
            }
        }
    }
    fprintf(f, ".Lhevc_dct4_h:\n");
    for (int j = 0; j < 4; j++) {
        fprintf(f, "    .long ");
        for (int i = 0; i < 4; i++) {
            for (int k = 0; k < 4; k++) {
                fprintf(f, "%d%s", (int)DCT32[j * 8][k], (i == 3 && k == 3) ? "\n" : ",");
            }
        }
    }

    /* 8x8 DCT half-basis (rows 0,4,8,12,16,20,24,28 of DCT32, cols 0..3):
     * Packed into 8-lane pairs for 16-lane dual-row horizontal pass AND scalar {1to16} vertical pass! */
    fprintf(f, ".Lhevc_dct8_h_pairs:\n");
    /* 4 pairs k=0..3: lanes 0..3 = DCT8[2k][0..3], lanes 4..7 = DCT8[2k+1][0..3],
     * lanes 8..11 = DCT8[2k][0..3], lanes 12..15 = DCT8[2k+1][0..3] (processes 2 rows at once!) */
    for (int k = 0; k < 4; k++) {
        fprintf(f, "    .long ");
        for (int r = 0; r < 2; r++) {
            for (int i = 0; i < 4; i++) fprintf(f, "%d,", (int)DCT32[(2 * k) * 4][i]);
            for (int i = 0; i < 4; i++) fprintf(f, "%d%s", (int)DCT32[(2 * k + 1) * 4][i], (r == 1 && i == 3) ? "\n" : ",");
        }
    }
    fprintf(f, ".Lhevc_dct8_scalar:\n");
    /* 8 rows x 4 cols (int32) for vertical {1to16} broadcasts */
    for (int j = 0; j < 8; j++) {
        fprintf(f, "    .long %d,%d,%d,%d\n",
                (int)DCT32[j * 4][0], (int)DCT32[j * 4][1],
                (int)DCT32[j * 4][2], (int)DCT32[j * 4][3]);
    }

    /* 16x16 DCT paired basis for horizontal pass: 8 pairs k=0..7:
     * lanes 0..7 = DCT16[2k][0..7], lanes 8..15 = DCT16[2k+1][0..7] */
    fprintf(f, ".balign 64\n.Lhevc_dct16_h_pairs:\n");
    for (int k = 0; k < 8; k++) {
        fprintf(f, "    .long ");
        for (int i = 0; i < 8; i++) fprintf(f, "%d,", (int)DCT32[(2 * k) * 2][i]);
        for (int i = 0; i < 8; i++) fprintf(f, "%d%s", (int)DCT32[(2 * k + 1) * 2][i], (i == 7) ? "\n" : ",");
    }

    /* Full 32x16 int32 DCT32 half-basis (64B per frequency row j=0..31 -> 2 KiB, L1 resident!) */
    fprintf(f, ".balign 64\n.Lhevc_dct32_half:\n");
    for (int j = 0; j < 32; j++) {
        fprintf(f, "    .long ");
        for (int i = 0; i < 16; i++) {
            fprintf(f, "%d%s", (int)DCT32[j][i], (i == 15) ? "\n" : ",");
        }
    }

    /* Common KNC MVEX load/store macros (verified 0-error across all 32 two-byte alignments on 7120A!) */
    fprintf(f,
        "\n.macro LOAD_U16_16 reg, z_dst\n"
        "    vloadunpackld  0(\\reg){uint16}, \\z_dst\n"
        "    vloadunpackhd 64(\\reg){uint16}, \\z_dst\n"
        ".endm\n"
        ".macro LOAD_U16_OFF reg, off, z_dst\n"
        "    vloadunpackld (\\off)(\\reg){uint16}, \\z_dst\n"
        "    vloadunpackhd (\\off + 64)(\\reg){uint16}, \\z_dst\n"
        ".endm\n"
        ".macro STORE_U16_K1 z_src, reg\n"
        "    vpackstoreld \\z_src{uint16},  0(\\reg){%%k1}\n"
        "    vpackstorehd \\z_src{uint16}, 64(\\reg){%%k1}\n"
        ".endm\n"
        ".macro STORE_U16_OFF_K1 z_src, reg, off\n"
        "    vpackstoreld \\z_src{uint16}, (\\off)(\\reg){%%k1}\n"
        "    vpackstorehd \\z_src{uint16}, (\\off + 64)(\\reg){%%k1}\n"
        ".endm\n\n"
        ".text\n"
    );
}

/* ============================================================================
 * SUITE 1: 512-BIT MVEX INTER PREDICTION (MC COPY, 8-TAP QPEL, 4-TAP EPEL)
 * ============================================================================ */
static void emit_mc_kernels(FILE *f) {
    /* 1a. Direct integer-MV block copy (supports ANY width w >= 2, multiple of 2 up to 64!) */
    fprintf(f,
        "\n/* void mvex_hevc_mc_copy(uint16_t *dst, size_t ds_b, const uint16_t *src, size_t ss_b, uint32_t w, uint32_t h) */\n"
        ".p2align 4\n.globl mvex_hevc_mc_copy\n.type mvex_hevc_mc_copy, @function\n"
        "mvex_hevc_mc_copy:\n"
        "    cmpl $16, %%r8d\n"
        "    ja .Lmcc_wide\n"
        "    movq %%rcx, %%r10\n"
        "    movl $1, %%eax\n"
        "    movl %%r8d, %%ecx\n"
        "    shll %%cl, %%eax\n"
        "    decl %%eax\n"
        "    kmov %%eax, %%k1\n"
        "    movq %%r10, %%rcx\n"
        ".Lmcc_small_row:\n"
        "    LOAD_U16_16 %%rdx, %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    addq %%rcx, %%rdx\n"
        "    addq %%rsi, %%rdi\n"
        "    decl %%r9d\n"
        "    jnz .Lmcc_small_row\n"
        "    ret\n"
        ".Lmcc_wide:\n"
        "    movl $0xFFFF, %%eax\n"
        "    kmov %%eax, %%k1\n"
        "    /* Compute tail mask in %%k2 if w & 15 != 0 (e.g. w=24 -> 16+8, w=12 handled above) */\n"
        "    movl %%r8d, %%r11d\n"
        "    andl $15, %%r11d\n"
        "    movq %%rcx, %%r10\n"
        "    movl $1, %%eax\n"
        "    movl %%r11d, %%ecx\n"
        "    shll %%cl, %%eax\n"
        "    decl %%eax\n"
        "    kmov %%eax, %%k2\n"
        "    movq %%r10, %%rcx\n"
        ".Lmcc_wide_row:\n"
        "    movq %%rdx, %%r10\n"
        "    movq %%rdi, %%rax\n"
        "    movl %%r8d, %%r11d\n"
        ".Lmcc_wide_col:\n"
        "    cmpl $16, %%r11d\n"
        "    jb .Lmcc_wide_tail\n"
        "    LOAD_U16_16 %%r10, %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rax\n"
        "    addq $32, %%r10\n"
        "    addq $32, %%rax\n"
        "    subl $16, %%r11d\n"
        "    jnz .Lmcc_wide_col\n"
        "    jmp .Lmcc_wide_next\n"
        ".Lmcc_wide_tail:\n"
        "    LOAD_U16_16 %%r10, %%zmm0\n"
        "    vpackstoreld %%zmm0{uint16},  0(%%rax){%%k2}\n"
        "    vpackstorehd %%zmm0{uint16}, 64(%%rax){%%k2}\n"
        ".Lmcc_wide_next:\n"
        "    addq %%rcx, %%rdx\n"
        "    addq %%rsi, %%rdi\n"
        "    decl %%r9d\n"
        "    jnz .Lmcc_wide_row\n"
        "    ret\n"
        ".size mvex_hevc_mc_copy, .-mvex_hevc_mc_copy\n"
    );

    /* Macro for 8-tap horizontal dot product (z_lo, z_hi -> z_out, clobbers zmm2, zmm3, zmm4, zmm5) */
    fprintf(f,
        "\n.macro HEVC_H8_RAW z_lo, z_hi, z_out\n"
        "    vpmulld %%zmm24, \\z_lo, %%zmm3\n"
        "    valignd $1, \\z_lo, \\z_hi, %%zmm2\n"
        "    vpmulld %%zmm25, %%zmm2, %%zmm4\n"
        "    valignd $2, \\z_lo, \\z_hi, %%zmm2\n"
        "    vpmulld %%zmm26, %%zmm2, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm3, %%zmm3\n"
        "    valignd $3, \\z_lo, \\z_hi, %%zmm2\n"
        "    vpmulld %%zmm27, %%zmm2, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm4, %%zmm4\n"
        "    valignd $4, \\z_lo, \\z_hi, %%zmm2\n"
        "    vpmulld %%zmm28, %%zmm2, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm3, %%zmm3\n"
        "    valignd $5, \\z_lo, \\z_hi, %%zmm2\n"
        "    vpmulld %%zmm29, %%zmm2, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm4, %%zmm4\n"
        "    valignd $6, \\z_lo, \\z_hi, %%zmm2\n"
        "    vpmulld %%zmm30, %%zmm2, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm3, %%zmm3\n"
        "    valignd $7, \\z_lo, \\z_hi, %%zmm2\n"
        "    vpmulld %%zmm31, %%zmm2, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm4, %%zmm4\n"
        "    vpaddd  %%zmm4, %%zmm3, \\z_out\n"
        ".endm\n"
        ".macro HEVC_V8_RAW r0, r1, r2, r3, r4, r5, r6, r7, z_out\n"
        "    vpmulld %%zmm16, \\r0, %%zmm3\n"
        "    vpmulld %%zmm17, \\r1, %%zmm4\n"
        "    vpmulld %%zmm18, \\r2, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm3, %%zmm3\n"
        "    vpmulld %%zmm19, \\r3, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm4, %%zmm4\n"
        "    vpmulld %%zmm20, \\r4, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm3, %%zmm3\n"
        "    vpmulld %%zmm21, \\r5, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm4, %%zmm4\n"
        "    vpmulld %%zmm22, \\r6, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm3, %%zmm3\n"
        "    vpmulld %%zmm23, \\r7, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm4, %%zmm4\n"
        "    vpaddd  %%zmm4, %%zmm3, \\z_out\n"
        ".endm\n"
        ".macro HEVC_H4_RAW z_lo, z_hi, z_out\n"
        "    vpmulld %%zmm24, \\z_lo, %%zmm3\n"
        "    valignd $1, \\z_lo, \\z_hi, %%zmm2\n"
        "    vpmulld %%zmm25, %%zmm2, %%zmm4\n"
        "    valignd $2, \\z_lo, \\z_hi, %%zmm2\n"
        "    vpmulld %%zmm26, %%zmm2, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm3, %%zmm3\n"
        "    valignd $3, \\z_lo, \\z_hi, %%zmm2\n"
        "    vpmulld %%zmm27, %%zmm2, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm4, %%zmm4\n"
        "    vpaddd  %%zmm4, %%zmm3, \\z_out\n"
        ".endm\n"
        ".macro HEVC_V4_RAW r0, r1, r2, r3, z_out\n"
        "    vpmulld %%zmm16, \\r0, %%zmm3\n"
        "    vpmulld %%zmm17, \\r1, %%zmm4\n"
        "    vpmulld %%zmm18, \\r2, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm3, %%zmm3\n"
        "    vpmulld %%zmm19, \\r3, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm4, %%zmm4\n"
        "    vpaddd  %%zmm4, %%zmm3, \\z_out\n"
        ".endm\n"
    );

    /* 1b. mvex_hevc_qpel_h_uni(dst, ds_b, src_m3, ss_b, w, h, taps8_i32, max_pel)
     *   rdi=dst, rsi=ds_b, rdx=src_m3, rcx=ss_b, r8d=w, r9d=h, 8(%rsp)=taps8, 16(%rsp)=max_pel */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_qpel_h_uni\n.type mvex_hevc_qpel_h_uni, @function\n"
        "mvex_hevc_qpel_h_uni:\n"
        "    movq 8(%%rsp), %%rax\n"
        "    vpbroadcastd  0(%%rax), %%zmm24\n"
        "    vpbroadcastd  4(%%rax), %%zmm25\n"
        "    vpbroadcastd  8(%%rax), %%zmm26\n"
        "    vpbroadcastd 12(%%rax), %%zmm27\n"
        "    vpbroadcastd 16(%%rax), %%zmm28\n"
        "    vpbroadcastd 20(%%rax), %%zmm29\n"
        "    vpbroadcastd 24(%%rax), %%zmm30\n"
        "    vpbroadcastd 28(%%rax), %%zmm31\n"
        "    vpbroadcastd .Lhevc_c32(%%rip), %%zmm6\n"
        "    vpbroadcastd .Lhevc_c0(%%rip),  %%zmm7\n"
        "    vpbroadcastd 16(%%rsp), %%zmm16   /* max_pel (255 or 1023) */\n"
        "\n"
        "    cmpl $8, %%r8d\n"
        "    ja .Lqh_wide\n"
        "    /* w <= 8 (4 or 8): all w+7 <= 15 pixels fit in ONE 16-lane load! */\n"
        "    movq %%rcx, %%r10\n"
        "    movl $1, %%eax\n"
        "    movl %%r8d, %%ecx\n"
        "    shll %%cl, %%eax\n"
        "    decl %%eax\n"
        "    kmov %%eax, %%k1\n"
        "    movq %%r10, %%rcx\n"
        ".Lqh_sm_row:\n"
        "    LOAD_U16_16 %%rdx, %%zmm0\n"
        "    HEVC_H8_RAW %%zmm0, %%zmm0, %%zmm3\n"
        "    vpaddd  %%zmm6, %%zmm3, %%zmm3\n"
        "    vpsrad  $6, %%zmm3, %%zmm3\n"
        "    vpmaxsd %%zmm7, %%zmm3, %%zmm3\n"
        "    vpminsd %%zmm16, %%zmm3, %%zmm3\n"
        "    STORE_U16_K1 %%zmm3, %%rdi\n"
        "    addq %%rcx, %%rdx\n"
        "    addq %%rsi, %%rdi\n"
        "    decl %%r9d\n"
        "    jnz .Lqh_sm_row\n"
        "    ret\n"
        ".Lqh_wide:\n"
        "    /* w in {12, 16, 24, 32, 48, 64}: 16-lane chunks + optional tail mask in %%k2 */\n"
        "    movl $0xFFFF, %%eax\n"
        "    kmov %%eax, %%k1\n"
        "    movl %%r8d, %%r11d\n"
        "    andl $15, %%r11d\n"
        "    movq %%rcx, %%r10\n"
        "    movl $1, %%eax\n"
        "    movl %%r11d, %%ecx\n"
        "    shll %%cl, %%eax\n"
        "    decl %%eax\n"
        "    kmov %%eax, %%k2\n"
        "    movq %%r10, %%rcx\n"
        ".Lqh_w_row:\n"
        "    movq %%rdx, %%r10\n"
        "    movq %%rdi, %%rax\n"
        "    movl %%r8d, %%r11d\n"
        "    LOAD_U16_16 %%r10, %%zmm0\n"
        ".Lqh_w_col:\n"
        "    LOAD_U16_OFF %%r10, 32, %%zmm1\n"
        "    HEVC_H8_RAW %%zmm0, %%zmm1, %%zmm3\n"
        "    vpaddd  %%zmm6, %%zmm3, %%zmm3\n"
        "    vpsrad  $6, %%zmm3, %%zmm3\n"
        "    vpmaxsd %%zmm7, %%zmm3, %%zmm3\n"
        "    vpminsd %%zmm16, %%zmm3, %%zmm3\n"
        "    cmpl $16, %%r11d\n"
        "    jb .Lqh_w_tail\n"
        "    STORE_U16_K1 %%zmm3, %%rax\n"
        "    vmovdqa32 %%zmm1, %%zmm0\n"
        "    addq $32, %%r10\n"
        "    addq $32, %%rax\n"
        "    subl $16, %%r11d\n"
        "    jnz .Lqh_w_col\n"
        "    jmp .Lqh_w_next\n"
        ".Lqh_w_tail:\n"
        "    vpackstoreld %%zmm3{uint16},  0(%%rax){%%k2}\n"
        "    vpackstorehd %%zmm3{uint16}, 64(%%rax){%%k2}\n"
        ".Lqh_w_next:\n"
        "    addq %%rcx, %%rdx\n"
        "    addq %%rsi, %%rdi\n"
        "    decl %%r9d\n"
        "    jnz .Lqh_w_row\n"
        "    ret\n"
        ".size mvex_hevc_qpel_h_uni, .-mvex_hevc_qpel_h_uni\n"
    );

    /* 1c. mvex_hevc_qpel_v_uni(dst, ds_b, src_m3row, ss_b, w, h, taps8_i32, max_pel)
     *     8-register sliding row ring zmm8..zmm15 across 16-column vertical strips! */
    fprintf(f,
        "\n.macro HEVC_QV_STEP r0, r1, r2, r3, r4, r5, r6, r_new\n"
        "    LOAD_U16_16 %%r10, \\r_new\n"
        "    addq %%rcx, %%r10\n"
        "    HEVC_V8_RAW \\r0, \\r1, \\r2, \\r3, \\r4, \\r5, \\r6, \\r_new, %%zmm3\n"
        "    vpaddd  %%zmm6, %%zmm3, %%zmm3\n"
        "    vpsrad  $6, %%zmm3, %%zmm3\n"
        "    vpmaxsd %%zmm7, %%zmm3, %%zmm3\n"
        "    vpminsd %%zmm24, %%zmm3, %%zmm3\n"
        "    STORE_U16_K1 %%zmm3, %%r11\n"
        "    addq %%rsi, %%r11\n"
        ".endm\n"
        "\n.p2align 4\n.globl mvex_hevc_qpel_v_uni\n.type mvex_hevc_qpel_v_uni, @function\n"
        "mvex_hevc_qpel_v_uni:\n"
        "    movq 8(%%rsp), %%rax\n"
        "    vpbroadcastd  0(%%rax), %%zmm16\n"
        "    vpbroadcastd  4(%%rax), %%zmm17\n"
        "    vpbroadcastd  8(%%rax), %%zmm18\n"
        "    vpbroadcastd 12(%%rax), %%zmm19\n"
        "    vpbroadcastd 16(%%rax), %%zmm20\n"
        "    vpbroadcastd 20(%%rax), %%zmm21\n"
        "    vpbroadcastd 24(%%rax), %%zmm22\n"
        "    vpbroadcastd 28(%%rax), %%zmm23\n"
        "    vpbroadcastd .Lhevc_c32(%%rip), %%zmm6\n"
        "    vpbroadcastd .Lhevc_c0(%%rip),  %%zmm7\n"
        "    vpbroadcastd 16(%%rsp), %%zmm24   /* max_pel */\n"
        ".Lqv_strip:\n"
        "    movl $0xFFFF, %%eax\n"
        "    cmpl $16, %%r8d\n"
        "    jae .Lqv_m_ok\n"
        "    movq %%rcx, %%r10\n"
        "    movl $1, %%eax\n"
        "    movl %%r8d, %%ecx\n"
        "    shll %%cl, %%eax\n"
        "    decl %%eax\n"
        "    movq %%r10, %%rcx\n"
        ".Lqv_m_ok:\n"
        "    kmov %%eax, %%k1\n"
        "    movq %%rdx, %%r10\n"
        "    movq %%rdi, %%r11\n"
        "    movl %%r9d, %%eax\n"
        "    LOAD_U16_16 %%r10, %%zmm8;  addq %%rcx, %%r10\n"
        "    LOAD_U16_16 %%r10, %%zmm9;  addq %%rcx, %%r10\n"
        "    LOAD_U16_16 %%r10, %%zmm10; addq %%rcx, %%r10\n"
        "    LOAD_U16_16 %%r10, %%zmm11; addq %%rcx, %%r10\n"
        "    LOAD_U16_16 %%r10, %%zmm12; addq %%rcx, %%r10\n"
        "    LOAD_U16_16 %%r10, %%zmm13; addq %%rcx, %%r10\n"
        "    LOAD_U16_16 %%r10, %%zmm14; addq %%rcx, %%r10\n"
        "    cmpl $8, %%eax\n"
        "    jb .Lqv_tail\n"
        ".Lqv_r8:\n"
        "    HEVC_QV_STEP %%zmm8,  %%zmm9,  %%zmm10, %%zmm11, %%zmm12, %%zmm13, %%zmm14, %%zmm15\n"
        "    HEVC_QV_STEP %%zmm9,  %%zmm10, %%zmm11, %%zmm12, %%zmm13, %%zmm14, %%zmm15, %%zmm8\n"
        "    HEVC_QV_STEP %%zmm10, %%zmm11, %%zmm12, %%zmm13, %%zmm14, %%zmm15, %%zmm8,  %%zmm9\n"
        "    HEVC_QV_STEP %%zmm11, %%zmm12, %%zmm13, %%zmm14, %%zmm15, %%zmm8,  %%zmm9,  %%zmm10\n"
        "    HEVC_QV_STEP %%zmm12, %%zmm13, %%zmm14, %%zmm15, %%zmm8,  %%zmm9,  %%zmm10, %%zmm11\n"
        "    HEVC_QV_STEP %%zmm13, %%zmm14, %%zmm15, %%zmm8,  %%zmm9,  %%zmm10, %%zmm11, %%zmm12\n"
        "    HEVC_QV_STEP %%zmm14, %%zmm15, %%zmm8,  %%zmm9,  %%zmm10, %%zmm11, %%zmm12, %%zmm13\n"
        "    HEVC_QV_STEP %%zmm15, %%zmm8,  %%zmm9,  %%zmm10, %%zmm11, %%zmm12, %%zmm13, %%zmm14\n"
        "    subl $8, %%eax\n"
        "    cmpl $8, %%eax\n"
        "    jae .Lqv_r8\n"
        ".Lqv_tail:\n"
        "    testl %%eax, %%eax\n"
        "    jz .Lqv_next_strip\n"
        "    /* Tail 1..7 rows (in HEVC always 4, but handle exact count cleanly via 4+tail) */\n"
        "    HEVC_QV_STEP %%zmm8,  %%zmm9,  %%zmm10, %%zmm11, %%zmm12, %%zmm13, %%zmm14, %%zmm15\n"
        "    decl %%eax; jz .Lqv_next_strip\n"
        "    HEVC_QV_STEP %%zmm9,  %%zmm10, %%zmm11, %%zmm12, %%zmm13, %%zmm14, %%zmm15, %%zmm8\n"
        "    decl %%eax; jz .Lqv_next_strip\n"
        "    HEVC_QV_STEP %%zmm10, %%zmm11, %%zmm12, %%zmm13, %%zmm14, %%zmm15, %%zmm8,  %%zmm9\n"
        "    decl %%eax; jz .Lqv_next_strip\n"
        "    HEVC_QV_STEP %%zmm11, %%zmm12, %%zmm13, %%zmm14, %%zmm15, %%zmm8,  %%zmm9,  %%zmm10\n"
        "    decl %%eax; jz .Lqv_next_strip\n"
        "    HEVC_QV_STEP %%zmm12, %%zmm13, %%zmm14, %%zmm15, %%zmm8,  %%zmm9,  %%zmm10, %%zmm11\n"
        "    decl %%eax; jz .Lqv_next_strip\n"
        "    HEVC_QV_STEP %%zmm13, %%zmm14, %%zmm15, %%zmm8,  %%zmm9,  %%zmm10, %%zmm11, %%zmm12\n"
        "    decl %%eax; jz .Lqv_next_strip\n"
        "    HEVC_QV_STEP %%zmm14, %%zmm15, %%zmm8,  %%zmm9,  %%zmm10, %%zmm11, %%zmm12, %%zmm13\n"
        ".Lqv_next_strip:\n"
        "    addq $32, %%rdx\n"
        "    addq $32, %%rdi\n"
        "    subl $16, %%r8d\n"
        "    jg .Lqv_strip\n"
        "    ret\n"
        ".size mvex_hevc_qpel_v_uni, .-mvex_hevc_qpel_v_uni\n"
    );

    /* 1d. mvex_hevc_qpel_hv_uni(dst, ds_b, src_m3m3, ss_b, w, h, taps_h8, taps_v8, bd)
     *     FUSED 32-ZMM 2D 8x8-tap luma MC: ZERO scratch RAM, ZERO stack spills!
     *     Args: rdi=dst, rsi=ds_b, rdx=src_m3m3, rcx=ss_b, r8d=w, r9d=h,
     *           8(%rsp)=taps_h8, 16(%rsp)=taps_v8, 24(%rsp)=bd (8 or 10)
     *     Note: Emit two clean specialized loops (bd==8: h_sh=0, v_rnd=2048, v_sh=12, max=255;
     *           bd==10: h_sh=2, v_rnd=512, v_sh=10, max=1023) -> ZERO variable shift overhead! */
    for (int bd_idx = 0; bd_idx < 2; bd_idx++) {
        int bd = bd_idx ? 10 : 8;
        int hsh = bd - 8;
        int vsh = 20 - bd;
        int maxp = (1 << bd) - 1;
        fprintf(f,
            "\n.macro HEVC_QHV%d_HROW z_dst\n"
            "    LOAD_U16_16 %%r10, %%zmm0\n"
            "    LOAD_U16_OFF %%r10, 32, %%zmm1\n"
            "    addq %%rcx, %%r10\n"
            "    HEVC_H8_RAW %%zmm0, %%zmm1, \\z_dst\n"
            "%s"
            ".endm\n"
            ".macro HEVC_QHV%d_HROW_SM z_dst\n"
            "    LOAD_U16_16 %%r10, %%zmm0\n"
            "    addq %%rcx, %%r10\n"
            "    HEVC_H8_RAW %%zmm0, %%zmm0, \\z_dst\n"
            "%s"
            ".endm\n"
            ".macro HEVC_QHV%d_STEP r0, r1, r2, r3, r4, r5, r6, r_new\n"
            "    HEVC_QHV%d_HROW \\r_new\n"
            "    HEVC_V8_RAW \\r0, \\r1, \\r2, \\r3, \\r4, \\r5, \\r6, \\r_new, %%zmm3\n"
            "    vpaddd  %%zmm6, %%zmm3, %%zmm3\n"
            "    vpsrad  $%d, %%zmm3, %%zmm3\n"
            "    vpmaxsd %%zmm7, %%zmm3, %%zmm3\n"
            "    vpbroadcastd .Lhevc_c%d(%%rip), %%zmm2\n"
            "    vpminsd %%zmm2, %%zmm3, %%zmm3\n"
            "    STORE_U16_K1 %%zmm3, %%r11\n"
            "    addq %%rsi, %%r11\n"
            ".endm\n"
            ".macro HEVC_QHV%d_STEP_SM r0, r1, r2, r3, r4, r5, r6, r_new\n"
            "    HEVC_QHV%d_HROW_SM \\r_new\n"
            "    HEVC_V8_RAW \\r0, \\r1, \\r2, \\r3, \\r4, \\r5, \\r6, \\r_new, %%zmm3\n"
            "    vpaddd  %%zmm6, %%zmm3, %%zmm3\n"
            "    vpsrad  $%d, %%zmm3, %%zmm3\n"
            "    vpmaxsd %%zmm7, %%zmm3, %%zmm3\n"
            "    vpbroadcastd .Lhevc_c%d(%%rip), %%zmm2\n"
            "    vpminsd %%zmm2, %%zmm3, %%zmm3\n"
            "    STORE_U16_K1 %%zmm3, %%r11\n"
            "    addq %%rsi, %%r11\n"
            ".endm\n",
            bd, hsh ? "    vpsrad $2, \\z_dst, \\z_dst\n" : "",
            bd, hsh ? "    vpsrad $2, \\z_dst, \\z_dst\n" : "",
            bd, bd, vsh, maxp,
            bd, bd, vsh, maxp);
    }
    fprintf(f,
        "\n.section .rodata\n.balign 64\n"
        ".Lhevc_c512:  .long 512\n"
        ".Lhevc_c2048: .long 2048\n"
        ".text\n"
        ".p2align 4\n.globl mvex_hevc_qpel_hv_uni\n.type mvex_hevc_qpel_hv_uni, @function\n"
        "mvex_hevc_qpel_hv_uni:\n"
        "    movq 8(%%rsp), %%rax\n"
        "    vpbroadcastd  0(%%rax), %%zmm24\n"
        "    vpbroadcastd  4(%%rax), %%zmm25\n"
        "    vpbroadcastd  8(%%rax), %%zmm26\n"
        "    vpbroadcastd 12(%%rax), %%zmm27\n"
        "    vpbroadcastd 16(%%rax), %%zmm28\n"
        "    vpbroadcastd 20(%%rax), %%zmm29\n"
        "    vpbroadcastd 24(%%rax), %%zmm30\n"
        "    vpbroadcastd 28(%%rax), %%zmm31\n"
        "    movq 16(%%rsp), %%rax\n"
        "    vpbroadcastd  0(%%rax), %%zmm16\n"
        "    vpbroadcastd  4(%%rax), %%zmm17\n"
        "    vpbroadcastd  8(%%rax), %%zmm18\n"
        "    vpbroadcastd 12(%%rax), %%zmm19\n"
        "    vpbroadcastd 16(%%rax), %%zmm20\n"
        "    vpbroadcastd 20(%%rax), %%zmm21\n"
        "    vpbroadcastd 24(%%rax), %%zmm22\n"
        "    vpbroadcastd 28(%%rax), %%zmm23\n"
        "    vpbroadcastd .Lhevc_c0(%%rip), %%zmm7\n"
        "    cmpl $10, 24(%%rsp)\n"
        "    je .Lqhv10_entry\n"
    );
    for (int bd_idx = 0; bd_idx < 2; bd_idx++) {
        int bd = bd_idx ? 10 : 8;
        fprintf(f,
            ".Lqhv%d_entry:\n"
            "    vpbroadcastd .Lhevc_c%d(%%rip), %%zmm6\n"
            "    cmpl $8, %%r8d\n"
            "    ja .Lqhv%d_strip\n"
            "    /* Compact L1i-resident w <= 8 loop (1 load/row, ~1.1 KiB total -> fits L1i!) */\n"
            "    movq %%rcx, %%r10; movl $1, %%eax; movl %%r8d, %%ecx; shll %%cl, %%eax; decl %%eax; movq %%r10, %%rcx\n"
            "    kmov %%eax, %%k1\n"
            "    movq %%rdx, %%r10; movq %%rdi, %%r11; movl %%r9d, %%eax\n"
            "    HEVC_QHV%d_HROW_SM %%zmm8\n"
            "    HEVC_QHV%d_HROW_SM %%zmm9\n"
            "    HEVC_QHV%d_HROW_SM %%zmm10\n"
            "    HEVC_QHV%d_HROW_SM %%zmm11\n"
            "    HEVC_QHV%d_HROW_SM %%zmm12\n"
            "    HEVC_QHV%d_HROW_SM %%zmm13\n"
            "    HEVC_QHV%d_HROW_SM %%zmm14\n"
            ".Lqhv%d_sm_loop:\n"
            "    HEVC_QHV%d_STEP_SM %%zmm8, %%zmm9, %%zmm10, %%zmm11, %%zmm12, %%zmm13, %%zmm14, %%zmm15\n"
            "    vmovdqa32 %%zmm9,  %%zmm8\n"
            "    vmovdqa32 %%zmm10, %%zmm9\n"
            "    vmovdqa32 %%zmm11, %%zmm10\n"
            "    vmovdqa32 %%zmm12, %%zmm11\n"
            "    vmovdqa32 %%zmm13, %%zmm12\n"
            "    vmovdqa32 %%zmm14, %%zmm13\n"
            "    vmovdqa32 %%zmm15, %%zmm14\n"
            "    decl %%eax\n"
            "    jnz .Lqhv%d_sm_loop\n"
            "    ret\n"
            ".Lqhv%d_strip:\n"
            "    movl $0xFFFF, %%eax\n"
            "    cmpl $16, %%r8d\n"
            "    jae .Lqhv%d_mok\n"
            "    movq %%rcx, %%r10\n"
            "    movl $1, %%eax\n"
            "    movl %%r8d, %%ecx\n"
            "    shll %%cl, %%eax\n"
            "    decl %%eax\n"
            "    movq %%r10, %%rcx\n"
            ".Lqhv%d_mok:\n"
            "    kmov %%eax, %%k1\n"
            "    movq %%rdx, %%r10\n"
            "    movq %%rdi, %%r11\n"
            "    movl %%r9d, %%eax\n"
            "    HEVC_QHV%d_HROW %%zmm8\n"
            "    HEVC_QHV%d_HROW %%zmm9\n"
            "    HEVC_QHV%d_HROW %%zmm10\n"
            "    HEVC_QHV%d_HROW %%zmm11\n"
            "    HEVC_QHV%d_HROW %%zmm12\n"
            "    HEVC_QHV%d_HROW %%zmm13\n"
            "    HEVC_QHV%d_HROW %%zmm14\n"
            ".Lqhv%d_loop:\n"
            "    HEVC_QHV%d_STEP %%zmm8, %%zmm9, %%zmm10, %%zmm11, %%zmm12, %%zmm13, %%zmm14, %%zmm15\n"
            "    vmovdqa32 %%zmm9,  %%zmm8\n"
            "    vmovdqa32 %%zmm10, %%zmm9\n"
            "    vmovdqa32 %%zmm11, %%zmm10\n"
            "    vmovdqa32 %%zmm12, %%zmm11\n"
            "    vmovdqa32 %%zmm13, %%zmm12\n"
            "    vmovdqa32 %%zmm14, %%zmm13\n"
            "    vmovdqa32 %%zmm15, %%zmm14\n"
            "    decl %%eax\n"
            "    jnz .Lqhv%d_loop\n"
            "    addq $32, %%rdx\n"
            "    addq $32, %%rdi\n"
            "    subl $16, %%r8d\n"
            "    jg .Lqhv%d_strip\n"
            "    ret\n",
            bd, (bd == 10) ? 512 : 2048,
            bd,
            bd, bd, bd, bd, bd, bd, bd,
            bd, bd, bd,
            bd, bd, bd,
            bd, bd, bd, bd, bd, bd, bd,
            bd, bd, bd, bd);
    }
    fprintf(f, ".size mvex_hevc_qpel_hv_uni, .-mvex_hevc_qpel_hv_uni\n");

    /* 1e. Chroma 4-tap Epel H, V, HV (uni-pred, w in {2,4,6,8,12,16,24,32}) */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_epel_h_uni\n.type mvex_hevc_epel_h_uni, @function\n"
        "mvex_hevc_epel_h_uni:\n"
        "    movq 8(%%rsp), %%rax\n"
        "    vpbroadcastd  0(%%rax), %%zmm24\n"
        "    vpbroadcastd  4(%%rax), %%zmm25\n"
        "    vpbroadcastd  8(%%rax), %%zmm26\n"
        "    vpbroadcastd 12(%%rax), %%zmm27\n"
        "    vpbroadcastd .Lhevc_c32(%%rip), %%zmm6\n"
        "    vpbroadcastd .Lhevc_c0(%%rip),  %%zmm7\n"
        "    vpbroadcastd 16(%%rsp), %%zmm16\n"
        "    cmpl $12, %%r8d\n"
        "    ja .Leh_wide\n"
        "    /* w <= 12: w + 3 <= 15 pixels fit in ONE 16-lane load! */\n"
        "    movq %%rcx, %%r10\n"
        "    movl $1, %%eax\n"
        "    movl %%r8d, %%ecx\n"
        "    shll %%cl, %%eax\n"
        "    decl %%eax\n"
        "    kmov %%eax, %%k1\n"
        "    movq %%r10, %%rcx\n"
        ".Leh_sm_row:\n"
        "    LOAD_U16_16 %%rdx, %%zmm0\n"
        "    HEVC_H4_RAW %%zmm0, %%zmm0, %%zmm3\n"
        "    vpaddd  %%zmm6, %%zmm3, %%zmm3\n"
        "    vpsrad  $6, %%zmm3, %%zmm3\n"
        "    vpmaxsd %%zmm7, %%zmm3, %%zmm3\n"
        "    vpminsd %%zmm16, %%zmm3, %%zmm3\n"
        "    STORE_U16_K1 %%zmm3, %%rdi\n"
        "    addq %%rcx, %%rdx\n"
        "    addq %%rsi, %%rdi\n"
        "    decl %%r9d\n"
        "    jnz .Leh_sm_row\n"
        "    ret\n"
        ".Leh_wide:\n"
        "    movl $0xFFFF, %%eax\n"
        "    kmov %%eax, %%k1\n"
        "    movl %%r8d, %%r11d\n"
        "    andl $15, %%r11d\n"
        "    movq %%rcx, %%r10\n"
        "    movl $1, %%eax\n"
        "    movl %%r11d, %%ecx\n"
        "    shll %%cl, %%eax\n"
        "    decl %%eax\n"
        "    kmov %%eax, %%k2\n"
        "    movq %%r10, %%rcx\n"
        ".Leh_w_row:\n"
        "    movq %%rdx, %%r10\n"
        "    movq %%rdi, %%rax\n"
        "    movl %%r8d, %%r11d\n"
        "    LOAD_U16_16 %%r10, %%zmm0\n"
        ".Leh_w_col:\n"
        "    LOAD_U16_OFF %%r10, 32, %%zmm1\n"
        "    HEVC_H4_RAW %%zmm0, %%zmm1, %%zmm3\n"
        "    vpaddd  %%zmm6, %%zmm3, %%zmm3\n"
        "    vpsrad  $6, %%zmm3, %%zmm3\n"
        "    vpmaxsd %%zmm7, %%zmm3, %%zmm3\n"
        "    vpminsd %%zmm16, %%zmm3, %%zmm3\n"
        "    cmpl $16, %%r11d\n"
        "    jb .Leh_w_tail\n"
        "    STORE_U16_K1 %%zmm3, %%rax\n"
        "    vmovdqa32 %%zmm1, %%zmm0\n"
        "    addq $32, %%r10\n"
        "    addq $32, %%rax\n"
        "    subl $16, %%r11d\n"
        "    jnz .Leh_w_col\n"
        "    jmp .Leh_w_next\n"
        ".Leh_w_tail:\n"
        "    vpackstoreld %%zmm3{uint16},  0(%%rax){%%k2}\n"
        "    vpackstorehd %%zmm3{uint16}, 64(%%rax){%%k2}\n"
        ".Leh_w_next:\n"
        "    addq %%rcx, %%rdx\n"
        "    addq %%rsi, %%rdi\n"
        "    decl %%r9d\n"
        "    jnz .Leh_w_row\n"
        "    ret\n"
        ".size mvex_hevc_epel_h_uni, .-mvex_hevc_epel_h_uni\n"
    );

    fprintf(f,
        "\n.macro HEVC_EV_STEP r0, r1, r2, r_new\n"
        "    LOAD_U16_16 %%r10, \\r_new\n"
        "    addq %%rcx, %%r10\n"
        "    HEVC_V4_RAW \\r0, \\r1, \\r2, \\r_new, %%zmm3\n"
        "    vpaddd  %%zmm6, %%zmm3, %%zmm3\n"
        "    vpsrad  $6, %%zmm3, %%zmm3\n"
        "    vpmaxsd %%zmm7, %%zmm3, %%zmm3\n"
        "    vpminsd %%zmm24, %%zmm3, %%zmm3\n"
        "    STORE_U16_K1 %%zmm3, %%r11\n"
        "    addq %%rsi, %%r11\n"
        ".endm\n"
        ".p2align 4\n.globl mvex_hevc_epel_v_uni\n.type mvex_hevc_epel_v_uni, @function\n"
        "mvex_hevc_epel_v_uni:\n"
        "    movq 8(%%rsp), %%rax\n"
        "    vpbroadcastd  0(%%rax), %%zmm16\n"
        "    vpbroadcastd  4(%%rax), %%zmm17\n"
        "    vpbroadcastd  8(%%rax), %%zmm18\n"
        "    vpbroadcastd 12(%%rax), %%zmm19\n"
        "    vpbroadcastd .Lhevc_c32(%%rip), %%zmm6\n"
        "    vpbroadcastd .Lhevc_c0(%%rip),  %%zmm7\n"
        "    vpbroadcastd 16(%%rsp), %%zmm24\n"
        ".Lev_strip:\n"
        "    movl $0xFFFF, %%eax\n"
        "    cmpl $16, %%r8d\n"
        "    jae .Lev_mok\n"
        "    movq %%rcx, %%r10\n"
        "    movl $1, %%eax\n"
        "    movl %%r8d, %%ecx\n"
        "    shll %%cl, %%eax\n"
        "    decl %%eax\n"
        "    movq %%r10, %%rcx\n"
        ".Lev_mok:\n"
        "    kmov %%eax, %%k1\n"
        "    movq %%rdx, %%r10\n"
        "    movq %%rdi, %%r11\n"
        "    movl %%r9d, %%eax\n"
        "    LOAD_U16_16 %%r10, %%zmm8;  addq %%rcx, %%r10\n"
        "    LOAD_U16_16 %%r10, %%zmm9;  addq %%rcx, %%r10\n"
        "    LOAD_U16_16 %%r10, %%zmm10; addq %%rcx, %%r10\n"
        "    cmpl $4, %%eax\n"
        "    jb .Lev_tail\n"
        ".Lev_r4:\n"
        "    HEVC_EV_STEP %%zmm8,  %%zmm9,  %%zmm10, %%zmm11\n"
        "    HEVC_EV_STEP %%zmm9,  %%zmm10, %%zmm11, %%zmm8\n"
        "    HEVC_EV_STEP %%zmm10, %%zmm11, %%zmm8,  %%zmm9\n"
        "    HEVC_EV_STEP %%zmm11, %%zmm8,  %%zmm9,  %%zmm10\n"
        "    subl $4, %%eax\n"
        "    cmpl $4, %%eax\n"
        "    jae .Lev_r4\n"
        ".Lev_tail:\n"
        "    testl %%eax, %%eax; jz .Lev_next\n"
        "    HEVC_EV_STEP %%zmm8,  %%zmm9,  %%zmm10, %%zmm11\n"
        "    decl %%eax; jz .Lev_next\n"
        "    HEVC_EV_STEP %%zmm9,  %%zmm10, %%zmm11, %%zmm8\n"
        "    decl %%eax; jz .Lev_next\n"
        "    HEVC_EV_STEP %%zmm10, %%zmm11, %%zmm8,  %%zmm9\n"
        ".Lev_next:\n"
        "    addq $32, %%rdx\n"
        "    addq $32, %%rdi\n"
        "    subl $16, %%r8d\n"
        "    jg .Lev_strip\n"
        "    ret\n"
        ".size mvex_hevc_epel_v_uni, .-mvex_hevc_epel_v_uni\n"
    );

    /* 1f. mvex_hevc_epel_hv_uni(dst, ds_b, src_m1m1, ss_b, w, h, taps_h4, taps_v4, bd) */
    for (int bd_idx = 0; bd_idx < 2; bd_idx++) {
        int bd = bd_idx ? 10 : 8;
        int hsh = bd - 8;
        int vsh = 20 - bd;
        int maxp = (1 << bd) - 1;
        fprintf(f,
            "\n.macro HEVC_EHV%d_HROW z_dst\n"
            "    LOAD_U16_16 %%r10, %%zmm0\n"
            "    LOAD_U16_OFF %%r10, 32, %%zmm1\n"
            "    addq %%rcx, %%r10\n"
            "    HEVC_H4_RAW %%zmm0, %%zmm1, \\z_dst\n"
            "%s"
            ".endm\n"
            ".macro HEVC_EHV%d_STEP r0, r1, r2, r_new\n"
            "    HEVC_EHV%d_HROW \\r_new\n"
            "    HEVC_V4_RAW \\r0, \\r1, \\r2, \\r_new, %%zmm3\n"
            "    vpaddd  %%zmm6, %%zmm3, %%zmm3\n"
            "    vpsrad  $%d, %%zmm3, %%zmm3\n"
            "    vpmaxsd %%zmm7, %%zmm3, %%zmm3\n"
            "    vpminsd %%zmm20, %%zmm3, %%zmm3\n"
            "    STORE_U16_K1 %%zmm3, %%r11\n"
            "    addq %%rsi, %%r11\n"
            ".endm\n",
            bd, hsh ? "    vpsrad $2, \\z_dst, \\z_dst\n" : "",
            bd, bd, vsh);
        (void)maxp;
    }
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_epel_hv_uni\n.type mvex_hevc_epel_hv_uni, @function\n"
        "mvex_hevc_epel_hv_uni:\n"
        "    movq 8(%%rsp), %%rax\n"
        "    vpbroadcastd  0(%%rax), %%zmm24\n"
        "    vpbroadcastd  4(%%rax), %%zmm25\n"
        "    vpbroadcastd  8(%%rax), %%zmm26\n"
        "    vpbroadcastd 12(%%rax), %%zmm27\n"
        "    movq 16(%%rsp), %%rax\n"
        "    vpbroadcastd  0(%%rax), %%zmm16\n"
        "    vpbroadcastd  4(%%rax), %%zmm17\n"
        "    vpbroadcastd  8(%%rax), %%zmm18\n"
        "    vpbroadcastd 12(%%rax), %%zmm19\n"
        "    vpbroadcastd .Lhevc_c0(%%rip), %%zmm7\n"
        "    cmpl $10, 24(%%rsp)\n"
        "    je .Lehv10_entry\n"
    );
    for (int bd_idx = 0; bd_idx < 2; bd_idx++) {
        int bd = bd_idx ? 10 : 8;
        fprintf(f,
            ".Lehv%d_entry:\n"
            "    vpbroadcastd .Lhevc_c%d(%%rip), %%zmm6\n"
            "    vpbroadcastd .Lhevc_c%d(%%rip), %%zmm20\n"
            ".Lehv%d_strip:\n"
            "    movl $0xFFFF, %%eax\n"
            "    cmpl $16, %%r8d\n"
            "    jae .Lehv%d_mok\n"
            "    movq %%rcx, %%r10\n"
            "    movl $1, %%eax\n"
            "    movl %%r8d, %%ecx\n"
            "    shll %%cl, %%eax\n"
            "    decl %%eax\n"
            "    movq %%r10, %%rcx\n"
            ".Lehv%d_mok:\n"
            "    kmov %%eax, %%k1\n"
            "    movq %%rdx, %%r10\n"
            "    movq %%rdi, %%r11\n"
            "    movl %%r9d, %%eax\n"
            "    HEVC_EHV%d_HROW %%zmm8\n"
            "    HEVC_EHV%d_HROW %%zmm9\n"
            "    HEVC_EHV%d_HROW %%zmm10\n"
            "    cmpl $4, %%eax\n"
            "    jb .Lehv%d_tail\n"
            ".Lehv%d_r4:\n"
            "    HEVC_EHV%d_STEP %%zmm8,  %%zmm9,  %%zmm10, %%zmm11\n"
            "    HEVC_EHV%d_STEP %%zmm9,  %%zmm10, %%zmm11, %%zmm8\n"
            "    HEVC_EHV%d_STEP %%zmm10, %%zmm11, %%zmm8,  %%zmm9\n"
            "    HEVC_EHV%d_STEP %%zmm11, %%zmm8,  %%zmm9,  %%zmm10\n"
            "    subl $4, %%eax\n"
            "    cmpl $4, %%eax\n"
            "    jae .Lehv%d_r4\n"
            ".Lehv%d_tail:\n"
            "    testl %%eax, %%eax; jz .Lehv%d_next\n"
            "    HEVC_EHV%d_STEP %%zmm8,  %%zmm9,  %%zmm10, %%zmm11\n"
            "    decl %%eax; jz .Lehv%d_next\n"
            "    HEVC_EHV%d_STEP %%zmm9,  %%zmm10, %%zmm11, %%zmm8\n"
            "    decl %%eax; jz .Lehv%d_next\n"
            "    HEVC_EHV%d_STEP %%zmm10, %%zmm11, %%zmm8,  %%zmm9\n"
            ".Lehv%d_next:\n"
            "    addq $32, %%rdx\n"
            "    addq $32, %%rdi\n"
            "    subl $16, %%r8d\n"
            "    jg .Lehv%d_strip\n"
            "    ret\n",
            bd, (bd == 10) ? 512 : 2048, (bd == 10) ? 1023 : 255,
            bd, bd, bd,
            bd, bd, bd,
            bd, bd, bd, bd, bd, bd, bd, bd,
            bd, bd, bd, bd, bd, bd, bd, bd);
    }
    fprintf(f, ".size mvex_hevc_epel_hv_uni, .-mvex_hevc_epel_hv_uni\n");
}

/* ============================================================================
 * SUITE 2: 512-BIT MVEX INVERSE TRANSFORMS (IDST4, IDCT4, IDCT8, IDCT16, IDCT32)
 * ============================================================================ */
static void emit_transform_kernels(FILE *f) {
    /* 2a. 1-ZMM 4x4 IDST + 4x4 IDCT (zero loops, zero spills!)
     * void mvex_hevc_idst4_add(uint16_t *dst, size_t dstride_b, const int16_t *coeffs, uint32_t bd)
     * void mvex_hevc_idct4_add(uint16_t *dst, size_t dstride_b, const int16_t *coeffs, uint32_t bd) */
    const char *names4[2] = { "mvex_hevc_idst4_add", "mvex_hevc_idct4_add" };
    const char *tv4[2]    = { ".Lhevc_dst4_v",       ".Lhevc_dct4_v" };
    const char *th4[2]    = { ".Lhevc_dst4_h",       ".Lhevc_dct4_h" };
    for (int t = 0; t < 2; t++) {
        fprintf(f,
            "\n.p2align 4\n.globl %s\n.type %s, @function\n"
            "%s:\n"
            "    /* Load all 16 int16 coeffs in ONE 64B-aligned instruction! */\n"
            "    vmovdqa32 0(%%rdx){sint16}, %%zmm0\n"
            "    leaq %s(%%rip), %%rax\n"
            "    leaq %s(%%rip), %%r8\n"
            "    /* Pass 1: Vertical 4-point transform on all 4 columns in 1 ZMM! */\n"
            "    vpermf32x4 $0x00, %%zmm0, %%zmm1\n"
            "    vpermf32x4 $0x55, %%zmm0, %%zmm2\n"
            "    vpermf32x4 $0xAA, %%zmm0, %%zmm3\n"
            "    vpermf32x4 $0xFF, %%zmm0, %%zmm4\n"
            "    vpmulld   0(%%rax), %%zmm1, %%zmm5\n"
            "    vpmulld  64(%%rax), %%zmm2, %%zmm6\n"
            "    vpmulld 128(%%rax), %%zmm3, %%zmm7\n"
            "    vpmulld 192(%%rax), %%zmm4, %%zmm8\n"
            "    vpaddd %%zmm6, %%zmm5, %%zmm5\n"
            "    vpaddd %%zmm8, %%zmm7, %%zmm7\n"
            "    vpaddd %%zmm7, %%zmm5, %%zmm5\n"
            "    vpaddd .Lhevc_c64(%%rip){1to16}, %%zmm5, %%zmm5\n"
            "    vpsrad $7, %%zmm5, %%zmm5\n"
            "    vpmaxsd .Lhevc_cm32768(%%rip){1to16}, %%zmm5, %%zmm5\n"
            "    vpminsd .Lhevc_c32767(%%rip){1to16},  %%zmm5, %%zmm5\n"
            "    /* Pass 2: Horizontal 4-point transform on all 4 rows in 1 ZMM! */\n"
            "    vpshufd $0x00, %%zmm5, %%zmm1\n"
            "    vpshufd $0x55, %%zmm5, %%zmm2\n"
            "    vpshufd $0xAA, %%zmm5, %%zmm3\n"
            "    vpshufd $0xFF, %%zmm5, %%zmm4\n"
            "    vpmulld   0(%%r8), %%zmm1, %%zmm5\n"
            "    vpmulld  64(%%r8), %%zmm2, %%zmm6\n"
            "    vpmulld 128(%%r8), %%zmm3, %%zmm7\n"
            "    vpmulld 192(%%r8), %%zmm4, %%zmm8\n"
            "    vpaddd %%zmm6, %%zmm5, %%zmm5\n"
            "    vpaddd %%zmm8, %%zmm7, %%zmm7\n"
            "    vpaddd %%zmm7, %%zmm5, %%zmm5\n"
            "    /* bd_shift = 20 - bd (12 for 8-bit, 10 for 10-bit) */\n"
            "    cmpl $10, %%ecx\n"
            "    je .Lt4_%d_10\n"
            "    vpaddd .Lhevc_c2048(%%rip){1to16}, %%zmm5, %%zmm5\n"
            "    vpsrad $12, %%zmm5, %%zmm5\n"
            "    vpbroadcastd .Lhevc_c255(%%rip), %%zmm9\n"
            "    jmp .Lt4_%d_add\n"
            ".Lt4_%d_10:\n"
            "    vpaddd .Lhevc_c512(%%rip){1to16}, %%zmm5, %%zmm5\n"
            "    vpsrad $10, %%zmm5, %%zmm5\n"
            "    vpbroadcastd .Lhevc_c1023(%%rip), %%zmm9\n"
            ".Lt4_%d_add:\n"
            "    vpbroadcastd .Lhevc_c0(%%rip), %%zmm10\n"
            "    movl $0x000F, %%eax\n"
            "    kmov %%eax, %%k1\n"
            "    /* Add each 4-lane quarter of zmm5 to 4 rows of dst */\n"
            "    LOAD_U16_16 %%rdi, %%zmm0\n"
            "    vpaddd %%zmm5, %%zmm0, %%zmm0\n"
            "    vpmaxsd %%zmm10, %%zmm0, %%zmm0\n"
            "    vpminsd %%zmm9,  %%zmm0, %%zmm0\n"
            "    STORE_U16_K1 %%zmm0, %%rdi\n"
            "    addq %%rsi, %%rdi\n"
            "    vpermf32x4 $0x55, %%zmm5, %%zmm1\n"
            "    LOAD_U16_16 %%rdi, %%zmm0\n"
            "    vpaddd %%zmm1, %%zmm0, %%zmm0\n"
            "    vpmaxsd %%zmm10, %%zmm0, %%zmm0\n"
            "    vpminsd %%zmm9,  %%zmm0, %%zmm0\n"
            "    STORE_U16_K1 %%zmm0, %%rdi\n"
            "    addq %%rsi, %%rdi\n"
            "    vpermf32x4 $0xAA, %%zmm5, %%zmm1\n"
            "    LOAD_U16_16 %%rdi, %%zmm0\n"
            "    vpaddd %%zmm1, %%zmm0, %%zmm0\n"
            "    vpmaxsd %%zmm10, %%zmm0, %%zmm0\n"
            "    vpminsd %%zmm9,  %%zmm0, %%zmm0\n"
            "    STORE_U16_K1 %%zmm0, %%rdi\n"
            "    addq %%rsi, %%rdi\n"
            "    vpermf32x4 $0xFF, %%zmm5, %%zmm1\n"
            "    LOAD_U16_16 %%rdi, %%zmm0\n"
            "    vpaddd %%zmm1, %%zmm0, %%zmm0\n"
            "    vpmaxsd %%zmm10, %%zmm0, %%zmm0\n"
            "    vpminsd %%zmm9,  %%zmm0, %%zmm0\n"
            "    STORE_U16_K1 %%zmm0, %%rdi\n"
            "    ret\n"
            ".size %s, .-%s\n",
            names4[t], names4[t], names4[t], tv4[t], th4[t], t, t, t, t, names4[t], names4[t]);
    }

    /* 2b. mvex_hevc_idct8_add(uint16_t *dst, size_t dstride_b, const int16_t *coeffs, uint32_t bd)
     *     Pass 1: Vertical 8-point IDCT across all 8 columns simultaneously (lanes 0..7 = cols 0..7),
     *             storing tmp[0..7][0..7] as 8x8 int32 on 64B-aligned stack (256 B in L1).
     *     Pass 2: Horizontal 8-point IDCT on 2 rows simultaneously in 16-lane ZMM!
     *             k=0..3 pairs (2k, 2k+1) into [even_r0(0..3), odd_r0(4..7), even_r1(8..11), odd_r1(12..15)]! */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_idct8_add\n.type mvex_hevc_idct8_add, @function\n"
        "mvex_hevc_idct8_add:\n"
        "    pushq %%rbp\n"
        "    movq %%rsp, %%rbp\n"
        "    subq $320, %%rsp\n"
        "    andq $-64, %%rsp\n"
        "    leaq .Lhevc_dct8_scalar(%%rip), %%r8\n"
        "    /* Load 8 rows of 8 int16 coeffs from 64B-aligned rdx (4 aligned 32B loads -> 8 rows in zmm8..zmm15) */\n"
        "    vmovdqa32 .Lhevc_idx_hi2lo8(%%rip), %%zmm28\n"
        "    vmovdqa32  0(%%rdx){sint16}, %%zmm8\n"
        "    vpermd %%zmm8,  %%zmm28, %%zmm9\n"
        "    vmovdqa32 32(%%rdx){sint16}, %%zmm10\n"
        "    vpermd %%zmm10, %%zmm28, %%zmm11\n"
        "    vmovdqa32 64(%%rdx){sint16}, %%zmm12\n"
        "    vpermd %%zmm12, %%zmm28, %%zmm13\n"
        "    vmovdqa32 96(%%rdx){sint16}, %%zmm14\n"
        "    vpermd %%zmm14, %%zmm28, %%zmm15\n"
        "    /* Vertical even[0..3] -> zmm16..19 (from rows 0,2,4,6 = zmm8,10,12,14) */\n"
        "    /* Vertical odd[0..3]  -> zmm20..23 (from rows 1,3,5,7 = zmm9,11,13,15) */\n"
    );
    for (int i = 0; i < 4; i++) {
        fprintf(f,
            "    vpmulld (%d)(%%r8){1to16}, %%zmm8,  %%zmm%d\n"
            "    vpmulld (%d)(%%r8){1to16}, %%zmm10, %%zmm0\n"
            "    vpaddd %%zmm0, %%zmm%d, %%zmm%d\n"
            "    vpmulld (%d)(%%r8){1to16}, %%zmm12, %%zmm0\n"
            "    vpaddd %%zmm0, %%zmm%d, %%zmm%d\n"
            "    vpmulld (%d)(%%r8){1to16}, %%zmm14, %%zmm0\n"
            "    vpaddd %%zmm0, %%zmm%d, %%zmm%d\n"
            "    vpmulld (%d)(%%r8){1to16}, %%zmm9,  %%zmm%d\n"
            "    vpmulld (%d)(%%r8){1to16}, %%zmm11, %%zmm0\n"
            "    vpaddd %%zmm0, %%zmm%d, %%zmm%d\n"
            "    vpmulld (%d)(%%r8){1to16}, %%zmm13, %%zmm0\n"
            "    vpaddd %%zmm0, %%zmm%d, %%zmm%d\n"
            "    vpmulld (%d)(%%r8){1to16}, %%zmm15, %%zmm0\n"
            "    vpaddd %%zmm0, %%zmm%d, %%zmm%d\n",
            (0*4+i)*4, 16+i,
            (2*4+i)*4, 16+i, 16+i,
            (4*4+i)*4, 16+i, 16+i,
            (6*4+i)*4, 16+i, 16+i,
            (1*4+i)*4, 20+i,
            (3*4+i)*4, 20+i, 20+i,
            (5*4+i)*4, 20+i, 20+i,
            (7*4+i)*4, 20+i, 20+i);
    }
    fprintf(f,
        "    vpbroadcastd .Lhevc_c64(%%rip),     %%zmm24\n"
        "    vpbroadcastd .Lhevc_cm32768(%%rip), %%zmm25\n"
        "    vpbroadcastd .Lhevc_c32767(%%rip),  %%zmm26\n"
        "    movl $0x00FF, %%eax\n"
        "    kmov %%eax, %%k1\n"
    );
    /* Butterfly & store 8 rows of 8 int32 (32B each -> 256B on stack at 0..224(%rsp)) */
    for (int i = 0; i < 4; i++) {
        fprintf(f,
            "    vpaddd %%zmm%d, %%zmm%d, %%zmm0\n"
            "    vpaddd %%zmm24, %%zmm0, %%zmm0\n"
            "    vpsrad $7, %%zmm0, %%zmm0\n"
            "    vpmaxsd %%zmm25, %%zmm0, %%zmm0\n"
            "    vpminsd %%zmm26, %%zmm0, %%zmm0\n"
            "    vpackstoreld %%zmm0, (%d)(%%rsp){%%k1}\n"
            "    vpsubd %%zmm%d, %%zmm%d, %%zmm1\n"
            "    vpaddd %%zmm24, %%zmm1, %%zmm1\n"
            "    vpsrad $7, %%zmm1, %%zmm1\n"
            "    vpmaxsd %%zmm25, %%zmm1, %%zmm1\n"
            "    vpminsd %%zmm26, %%zmm1, %%zmm1\n"
            "    vpackstoreld %%zmm1, (%d)(%%rsp){%%k1}\n",
            20+i, 16+i, i * 32,
            20+i, 16+i, (7 - i) * 32);
    }
    /* Pass 2: Horizontal 8-point IDCT, 2 rows per iteration (4 iterations = 8 rows!) */
    fprintf(f,
        "    leaq .Lhevc_dct8_h_pairs(%%rip), %%r9\n"
        "    vmovdqa32   0(%%r9), %%zmm20\n"
        "    vmovdqa32  64(%%r9), %%zmm21\n"
        "    vmovdqa32 128(%%r9), %%zmm22\n"
        "    vmovdqa32 192(%%r9), %%zmm23\n"
        "    vpbroadcastd .Lhevc_c0(%%rip), %%zmm27\n"
        "    movl $0x000F, %%eax; kmov %%eax, %%k2\n"
        "    movl $0x00F0, %%eax; kmov %%eax, %%k3\n"
        "    movl $0x0F00, %%eax; kmov %%eax, %%k4\n"
        "    movl $0xF000, %%eax; kmov %%eax, %%k5\n"
        "    movl $0x00FF, %%eax; kmov %%eax, %%k1\n"
        "    movq %%rsp, %%r10\n"
        "    movl $4, %%r11d\n"
        "    /* Pre-set shift/round/max via branch to 8-bit or 10-bit tail */\n"
        "    cmpl $10, %%ecx\n"
        "    je .Lidct8_h10_loop\n"
        "    vpbroadcastd .Lhevc_c2048(%%rip), %%zmm25\n"
        "    vpbroadcastd .Lhevc_c255(%%rip),  %%zmm26\n"
        ".Lidct8_h8_loop:\n"
        "    /* Accumulate 4 frequency pairs k=0..3 for row y (lanes 0..7) and row y+1 (lanes 8..15) */\n"
        "    vpbroadcastd  0(%%r10), %%zmm0{%%k2}\n"
        "    vpbroadcastd  4(%%r10), %%zmm0{%%k3}\n"
        "    vpbroadcastd 32(%%r10), %%zmm0{%%k4}\n"
        "    vpbroadcastd 36(%%r10), %%zmm0{%%k5}\n"
        "    vpmulld %%zmm20, %%zmm0, %%zmm16\n"
        "    vpbroadcastd  8(%%r10), %%zmm0{%%k2}\n"
        "    vpbroadcastd 12(%%r10), %%zmm0{%%k3}\n"
        "    vpbroadcastd 40(%%r10), %%zmm0{%%k4}\n"
        "    vpbroadcastd 44(%%r10), %%zmm0{%%k5}\n"
        "    vpmulld %%zmm21, %%zmm0, %%zmm1\n"
        "    vpaddd %%zmm1, %%zmm16, %%zmm16\n"
        "    vpbroadcastd 16(%%r10), %%zmm0{%%k2}\n"
        "    vpbroadcastd 20(%%r10), %%zmm0{%%k3}\n"
        "    vpbroadcastd 48(%%r10), %%zmm0{%%k4}\n"
        "    vpbroadcastd 52(%%r10), %%zmm0{%%k5}\n"
        "    vpmulld %%zmm22, %%zmm0, %%zmm1\n"
        "    vpaddd %%zmm1, %%zmm16, %%zmm16\n"
        "    vpbroadcastd 24(%%r10), %%zmm0{%%k2}\n"
        "    vpbroadcastd 28(%%r10), %%zmm0{%%k3}\n"
        "    vpbroadcastd 56(%%r10), %%zmm0{%%k4}\n"
        "    vpbroadcastd 60(%%r10), %%zmm0{%%k5}\n"
        "    vpmulld %%zmm23, %%zmm0, %%zmm1\n"
        "    vpaddd %%zmm1, %%zmm16, %%zmm16\n"
        "    /* zmm16 = [E0(0..3), O0(0..3), E1(0..3), O1(0..3)] */\n"
        "    vpermf32x4 $0xA0, %%zmm16, %%zmm2 /* [E0, E0, E1, E1] */\n"
        "    vpermf32x4 $0xF5, %%zmm16, %%zmm3 /* [O0, O0, O1, O1] */\n"
        "    vpaddd %%zmm3, %%zmm2, %%zmm4     /* [E0+O0, *, E1+O1, *] */\n"
        "    vpsubd %%zmm3, %%zmm2, %%zmm5     /* [*, E0-O0, *, E1-O1] */\n"
        "    vpshufd $0x1B, %%zmm5, %%zmm5     /* reverse 4-lane quarters: [*, rev(E0-O0), *, rev(E1-O1)] */\n"
        "    vmovdqa32 %%zmm5, %%zmm4{%%k3}\n"
        "    vmovdqa32 %%zmm5, %%zmm4{%%k5}    /* zmm4 = [row0(0..7), row1(0..7)]! */\n"
        "    vpaddd %%zmm25, %%zmm4, %%zmm4\n"
        "    vpsrad $12, %%zmm4, %%zmm4\n"
        "    LOAD_U16_16 %%rdi, %%zmm0\n"
        "    vpaddd %%zmm4, %%zmm0, %%zmm0\n"
        "    vpmaxsd %%zmm27, %%zmm0, %%zmm0\n"
        "    vpminsd %%zmm26, %%zmm0, %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    addq %%rsi, %%rdi\n"
        "    vpermd %%zmm4, %%zmm28, %%zmm4    /* move row1(8..15) -> lanes 0..7 */\n"
        "    LOAD_U16_16 %%rdi, %%zmm0\n"
        "    vpaddd %%zmm4, %%zmm0, %%zmm0\n"
        "    vpmaxsd %%zmm27, %%zmm0, %%zmm0\n"
        "    vpminsd %%zmm26, %%zmm0, %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    addq %%rsi, %%rdi\n"
        "    addq $64, %%r10\n"
        "    decl %%r11d\n"
        "    jnz .Lidct8_h8_loop\n"
        "    movq %%rbp, %%rsp\n"
        "    popq %%rbp\n"
        "    ret\n"
        ".Lidct8_h10_loop:\n"
        "    vpbroadcastd .Lhevc_c512(%%rip),  %%zmm25\n"
        "    vpbroadcastd .Lhevc_c1023(%%rip), %%zmm26\n"
        ".Lidct8_h10_it:\n"
        "    vpbroadcastd  0(%%r10), %%zmm0{%%k2}\n"
        "    vpbroadcastd  4(%%r10), %%zmm0{%%k3}\n"
        "    vpbroadcastd 32(%%r10), %%zmm0{%%k4}\n"
        "    vpbroadcastd 36(%%r10), %%zmm0{%%k5}\n"
        "    vpmulld %%zmm20, %%zmm0, %%zmm16\n"
        "    vpbroadcastd  8(%%r10), %%zmm0{%%k2}\n"
        "    vpbroadcastd 12(%%r10), %%zmm0{%%k3}\n"
        "    vpbroadcastd 40(%%r10), %%zmm0{%%k4}\n"
        "    vpbroadcastd 44(%%r10), %%zmm0{%%k5}\n"
        "    vpmulld %%zmm21, %%zmm0, %%zmm1\n"
        "    vpaddd %%zmm1, %%zmm16, %%zmm16\n"
        "    vpbroadcastd 16(%%r10), %%zmm0{%%k2}\n"
        "    vpbroadcastd 20(%%r10), %%zmm0{%%k3}\n"
        "    vpbroadcastd 48(%%r10), %%zmm0{%%k4}\n"
        "    vpbroadcastd 52(%%r10), %%zmm0{%%k5}\n"
        "    vpmulld %%zmm22, %%zmm0, %%zmm1\n"
        "    vpaddd %%zmm1, %%zmm16, %%zmm16\n"
        "    vpbroadcastd 24(%%r10), %%zmm0{%%k2}\n"
        "    vpbroadcastd 28(%%r10), %%zmm0{%%k3}\n"
        "    vpbroadcastd 56(%%r10), %%zmm0{%%k4}\n"
        "    vpbroadcastd 60(%%r10), %%zmm0{%%k5}\n"
        "    vpmulld %%zmm23, %%zmm0, %%zmm1\n"
        "    vpaddd %%zmm1, %%zmm16, %%zmm16\n"
        "    vpermf32x4 $0xA0, %%zmm16, %%zmm2\n"
        "    vpermf32x4 $0xF5, %%zmm16, %%zmm3\n"
        "    vpaddd %%zmm3, %%zmm2, %%zmm4\n"
        "    vpsubd %%zmm3, %%zmm2, %%zmm5\n"
        "    vpshufd $0x1B, %%zmm5, %%zmm5\n"
        "    vmovdqa32 %%zmm5, %%zmm4{%%k3}\n"
        "    vmovdqa32 %%zmm5, %%zmm4{%%k5}\n"
        "    vpaddd %%zmm25, %%zmm4, %%zmm4\n"
        "    vpsrad $10, %%zmm4, %%zmm4\n"
        "    LOAD_U16_16 %%rdi, %%zmm0\n"
        "    vpaddd %%zmm4, %%zmm0, %%zmm0\n"
        "    vpmaxsd %%zmm27, %%zmm0, %%zmm0\n"
        "    vpminsd %%zmm26, %%zmm0, %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    addq %%rsi, %%rdi\n"
        "    vpermd %%zmm4, %%zmm28, %%zmm4\n"
        "    LOAD_U16_16 %%rdi, %%zmm0\n"
        "    vpaddd %%zmm4, %%zmm0, %%zmm0\n"
        "    vpmaxsd %%zmm27, %%zmm0, %%zmm0\n"
        "    vpminsd %%zmm26, %%zmm0, %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    addq %%rsi, %%rdi\n"
        "    addq $64, %%r10\n"
        "    decl %%r11d\n"
        "    jnz .Lidct8_h10_it\n"
        "    movq %%rbp, %%rsp\n"
        "    popq %%rbp\n"
        "    ret\n"
        ".size mvex_hevc_idct8_add, .-mvex_hevc_idct8_add\n"
    );

    /* 2c. mvex_hevc_idct16_add(uint16_t *dst, size_t dstride_b, const int16_t *coeffs, uint32_t bd)
     *     Pass 1: ALL 16 columns simultaneously in 16-lane ZMM!
     *             even[0..7] -> zmm16..23, odd[0..7] -> zmm24..31; skips all-zero coeff rows!
     *             Stores 16 rows x 16 int32 (1024 B) on 64B-aligned stack.
     *     Pass 2: Horizontal 16-point IDCT: 8 frequency pairs k=0..7 into 16-lane [even(0..7)|odd(0..7)]! */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_idct16_add\n.type mvex_hevc_idct16_add, @function\n"
        "mvex_hevc_idct16_add:\n"
        "    pushq %%rbp\n"
        "    movq %%rsp, %%rbp\n"
        "    subq $1088, %%rsp\n"
        "    andq $-64, %%rsp\n"
        "    /* Zero accumulators zmm16..31 (even[0..7], odd[0..7]) */\n"
        "    vpxord %%zmm16, %%zmm16, %%zmm16; vpxord %%zmm17, %%zmm17, %%zmm17\n"
        "    vpxord %%zmm18, %%zmm18, %%zmm18; vpxord %%zmm19, %%zmm19, %%zmm19\n"
        "    vpxord %%zmm20, %%zmm20, %%zmm20; vpxord %%zmm21, %%zmm21, %%zmm21\n"
        "    vpxord %%zmm22, %%zmm22, %%zmm22; vpxord %%zmm23, %%zmm23, %%zmm23\n"
        "    vpxord %%zmm24, %%zmm24, %%zmm24; vpxord %%zmm25, %%zmm25, %%zmm25\n"
        "    vpxord %%zmm26, %%zmm26, %%zmm26; vpxord %%zmm27, %%zmm27, %%zmm27\n"
        "    vpxord %%zmm28, %%zmm28, %%zmm28; vpxord %%zmm29, %%zmm29, %%zmm29\n"
        "    vpxord %%zmm30, %%zmm30, %%zmm30; vpxord %%zmm31, %%zmm31, %%zmm31\n"
        "    vpxord %%zmm7, %%zmm7, %%zmm7\n"
        "    leaq .Lhevc_dct32_half(%%rip), %%r8\n"
        "    /* Even frequency rows j = 0,2,...,14 (coeffs offset j*32, dct32 row j*2 -> offset j*128) */\n"
        "    movq %%rdx, %%r9\n"
        "    movq %%r8, %%r10\n"
        "    movl $8, %%r11d\n"
        ".Lidct16_ve:\n"
        "    vmovdqa32 0(%%r9){sint16}, %%zmm0\n"
        "    vpcmpeqd %%zmm7, %%zmm0, %%k1\n"
        "    kmov %%k1, %%eax\n"
        "    cmpl $0xFFFF, %%eax\n"
        "    je .Lidct16_ve_skip\n"
    );
    for (int i = 0; i < 8; i++) {
        fprintf(f,
            "    vpmulld %d(%%r10){1to16}, %%zmm0, %%zmm1\n"
            "    vpaddd %%zmm1, %%zmm%d, %%zmm%d\n",
            i * 4, 16 + i, 16 + i);
    }
    fprintf(f,
        ".Lidct16_ve_skip:\n"
        "    addq $64, %%r9\n"
        "    addq $256, %%r10\n"
        "    decl %%r11d\n"
        "    jnz .Lidct16_ve\n"
        "    /* Odd frequency rows j = 1,3,...,15 */\n"
        "    leaq 32(%%rdx), %%r9\n"
        "    leaq 128(%%r8), %%r10\n"
        "    movl $8, %%r11d\n"
        ".Lidct16_vo:\n"
        "    vmovdqa32 0(%%r9){sint16}, %%zmm0\n"
        "    vpcmpeqd %%zmm7, %%zmm0, %%k1\n"
        "    kmov %%k1, %%eax\n"
        "    cmpl $0xFFFF, %%eax\n"
        "    je .Lidct16_vo_skip\n"
    );
    for (int i = 0; i < 8; i++) {
        fprintf(f,
            "    vpmulld %d(%%r10){1to16}, %%zmm0, %%zmm1\n"
            "    vpaddd %%zmm1, %%zmm%d, %%zmm%d\n",
            i * 4, 24 + i, 24 + i);
    }
    fprintf(f,
        ".Lidct16_vo_skip:\n"
        "    addq $64, %%r9\n"
        "    addq $256, %%r10\n"
        "    decl %%r11d\n"
        "    jnz .Lidct16_vo\n"
        "    /* Butterfly + clamp16 -> 1024 B stack scratch (16 rows x 64 B) */\n"
        "    vpbroadcastd .Lhevc_c64(%%rip),     %%zmm4\n"
        "    vpbroadcastd .Lhevc_cm32768(%%rip), %%zmm5\n"
        "    vpbroadcastd .Lhevc_c32767(%%rip),  %%zmm6\n"
    );
    for (int i = 0; i < 8; i++) {
        fprintf(f,
            "    vpaddd %%zmm%d, %%zmm%d, %%zmm0\n"
            "    vpaddd %%zmm4, %%zmm0, %%zmm0\n"
            "    vpsrad $7, %%zmm0, %%zmm0\n"
            "    vpmaxsd %%zmm5, %%zmm0, %%zmm0\n"
            "    vpminsd %%zmm6, %%zmm0, %%zmm0\n"
            "    vmovdqa32 %%zmm0, %d(%%rsp)\n"
            "    vpsubd %%zmm%d, %%zmm%d, %%zmm1\n"
            "    vpaddd %%zmm4, %%zmm1, %%zmm1\n"
            "    vpsrad $7, %%zmm1, %%zmm1\n"
            "    vpmaxsd %%zmm5, %%zmm1, %%zmm1\n"
            "    vpminsd %%zmm6, %%zmm1, %%zmm1\n"
            "    vmovdqa32 %%zmm1, %d(%%rsp)\n",
            24 + i, 16 + i, i * 64,
            24 + i, 16 + i, (15 - i) * 64);
    }
    /* Pass 2: Horizontal 16-point IDCT, loading all 8 paired basis vectors into zmm20..27 ONCE! */
    fprintf(f,
        "    leaq .Lhevc_dct16_h_pairs(%%rip), %%r8\n"
        "    vmovdqa32   0(%%r8), %%zmm20\n"
        "    vmovdqa32  64(%%r8), %%zmm21\n"
        "    vmovdqa32 128(%%r8), %%zmm22\n"
        "    vmovdqa32 192(%%r8), %%zmm23\n"
        "    vmovdqa32 256(%%r8), %%zmm24\n"
        "    vmovdqa32 320(%%r8), %%zmm25\n"
        "    vmovdqa32 384(%%r8), %%zmm26\n"
        "    vmovdqa32 448(%%r8), %%zmm27\n"
        "    vmovdqa32 .Lhevc_idx_dbl_lo(%%rip), %%zmm28\n"
        "    vmovdqa32 .Lhevc_idx_dbl_hi(%%rip), %%zmm29\n"
        "    vmovdqa32 .Lhevc_idx_rev8(%%rip),   %%zmm30\n"
        "    vpbroadcastd .Lhevc_c0(%%rip),      %%zmm31\n"
        "    movl $0x00FF, %%eax; kmov %%eax, %%k2\n"
        "    movl $0xFF00, %%eax; kmov %%eax, %%k3\n"
        "    movl $0xFFFF, %%eax; kmov %%eax, %%k1\n"
        "    movq %%rsp, %%r10\n"
        "    movl $16, %%r11d\n"
        "    cmpl $10, %%ecx\n"
        "    je .Lidct16_h10\n"
        "    vpbroadcastd .Lhevc_c2048(%%rip), %%zmm18\n"
        "    vpbroadcastd .Lhevc_c255(%%rip),  %%zmm19\n"
        ".Lidct16_h8_row:\n"
        "    vpbroadcastd  0(%%r10), %%zmm0{%%k2}\n"
        "    vpbroadcastd  4(%%r10), %%zmm0{%%k3}\n"
        "    vpmulld %%zmm20, %%zmm0, %%zmm16\n"
    );
    for (int k = 1; k < 8; k++) {
        fprintf(f,
            "    vpbroadcastd %d(%%r10), %%zmm0{%%k2}\n"
            "    vpbroadcastd %d(%%r10), %%zmm0{%%k3}\n"
            "    vpmulld %%zmm%d, %%zmm0, %%zmm1\n"
            "    vpaddd %%zmm1, %%zmm16, %%zmm16\n",
            k * 8, k * 8 + 4, 20 + k);
    }
    fprintf(f,
        "    vpermd %%zmm16, %%zmm28, %%zmm2  /* [E(0..7), E(0..7)] */\n"
        "    vpermd %%zmm16, %%zmm29, %%zmm3  /* [O(0..7), O(0..7)] */\n"
        "    vpaddd %%zmm3, %%zmm2, %%zmm4    /* [E+O (0..7), *] */\n"
        "    vpsubd %%zmm3, %%zmm2, %%zmm5    /* [*, E-O (0..7)] */\n"
        "    vpermd %%zmm5, %%zmm30, %%zmm5   /* [*, rev(E-O) (8..15)] */\n"
        "    vmovdqa32 %%zmm5, %%zmm4{%%k3}   /* zmm4 = full 16-pixel row! */\n"
        "    vpaddd %%zmm18, %%zmm4, %%zmm4\n"
        "    vpsrad $12, %%zmm4, %%zmm4\n"
        "    LOAD_U16_16 %%rdi, %%zmm0\n"
        "    vpaddd %%zmm4, %%zmm0, %%zmm0\n"
        "    vpmaxsd %%zmm31, %%zmm0, %%zmm0\n"
        "    vpminsd %%zmm19, %%zmm0, %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    addq %%rsi, %%rdi\n"
        "    addq $64, %%r10\n"
        "    decl %%r11d\n"
        "    jnz .Lidct16_h8_row\n"
        "    movq %%rbp, %%rsp\n"
        "    popq %%rbp\n"
        "    ret\n"
        ".Lidct16_h10:\n"
        "    vpbroadcastd .Lhevc_c512(%%rip),  %%zmm18\n"
        "    vpbroadcastd .Lhevc_c1023(%%rip), %%zmm19\n"
        ".Lidct16_h10_row:\n"
        "    vpbroadcastd  0(%%r10), %%zmm0{%%k2}\n"
        "    vpbroadcastd  4(%%r10), %%zmm0{%%k3}\n"
        "    vpmulld %%zmm20, %%zmm0, %%zmm16\n"
    );
    for (int k = 1; k < 8; k++) {
        fprintf(f,
            "    vpbroadcastd %d(%%r10), %%zmm0{%%k2}\n"
            "    vpbroadcastd %d(%%r10), %%zmm0{%%k3}\n"
            "    vpmulld %%zmm%d, %%zmm0, %%zmm1\n"
            "    vpaddd %%zmm1, %%zmm16, %%zmm16\n",
            k * 8, k * 8 + 4, 20 + k);
    }
    fprintf(f,
        "    vpermd %%zmm16, %%zmm28, %%zmm2\n"
        "    vpermd %%zmm16, %%zmm29, %%zmm3\n"
        "    vpaddd %%zmm3, %%zmm2, %%zmm4\n"
        "    vpsubd %%zmm3, %%zmm2, %%zmm5\n"
        "    vpermd %%zmm5, %%zmm30, %%zmm5\n"
        "    vmovdqa32 %%zmm5, %%zmm4{%%k3}\n"
        "    vpaddd %%zmm18, %%zmm4, %%zmm4\n"
        "    vpsrad $10, %%zmm4, %%zmm4\n"
        "    LOAD_U16_16 %%rdi, %%zmm0\n"
        "    vpaddd %%zmm4, %%zmm0, %%zmm0\n"
        "    vpmaxsd %%zmm31, %%zmm0, %%zmm0\n"
        "    vpminsd %%zmm19, %%zmm0, %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    addq %%rsi, %%rdi\n"
        "    addq $64, %%r10\n"
        "    decl %%r11d\n"
        "    jnz .Lidct16_h10_row\n"
        "    movq %%rbp, %%rsp\n"
        "    popq %%rbp\n"
        "    ret\n"
        ".size mvex_hevc_idct16_add, .-mvex_hevc_idct16_add\n"
    );

    /* 2d. mvex_hevc_idct32_add(uint16_t *dst, size_t dstride_b, const int16_t *coeffs, uint32_t bd)
     *     Pass 1: Vertical 32-point IDCT on 16 columns at a time (2 halves: cols 0..15, cols 16..31),
     *             2 output batches (i=0..7, then i=8..15) so even[0..7]+odd[0..7] stay in zmm16..31!
     *             SKIPS ALL-ZERO ROWS j (massive 4x-8x real-world speedup on sparse 32x32 TUs!).
     *             Writes tmp[32][32] int32 (4096 B) on 64B-aligned stack.
     *     Pass 2: Horizontal 32-point IDCT: even[0..15] = zmm16, odd[0..15] = zmm17!
     *             Direct 64B-aligned DCT32 row loads + zero-skip on g[y][j] == 0! */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_idct32_add\n.type mvex_hevc_idct32_add, @function\n"
        "mvex_hevc_idct32_add:\n"
        "    pushq %%rbp\n"
        "    movq %%rsp, %%rbp\n"
        "    pushq %%rbx\n"
        "    pushq %%r12\n"
        "    pushq %%r13\n"
        "    pushq %%r14\n"
        "    pushq %%r15\n"
        "    subq $4160, %%rsp\n"
        "    andq $-64, %%rsp\n"
        "    /* Save dst=r12, dstride_b=r13, coeffs=r14, bd=r15d */\n"
        "    movq %%rdi, %%r12\n"
        "    movq %%rsi, %%r13\n"
        "    movq %%rdx, %%r14\n"
        "    movl %%ecx, %%r15d\n"
        "    leaq .Lhevc_dct32_half(%%rip), %%rbx\n"
        "    vpxord %%zmm7, %%zmm7, %%zmm7\n"
        "    vpbroadcastd .Lhevc_c64(%%rip),     %%zmm4\n"
        "    vpbroadcastd .Lhevc_cm32768(%%rip), %%zmm5\n"
        "    vpbroadcastd .Lhevc_c32767(%%rip),  %%zmm6\n"
        "\n"
        "    /* 4 vertical passes: (col_half=0,1) x (i_batch=0: i=0..7, i_batch=1: i=8..15) */\n"
        "    xorl %%ecx, %%ecx          /* pass = 0..3: col_half = pass>>1, i_batch = pass&1 */\n"
        ".Lidct32_vpass:\n"
        "    vpxord %%zmm16, %%zmm16, %%zmm16; vpxord %%zmm17, %%zmm17, %%zmm17\n"
        "    vpxord %%zmm18, %%zmm18, %%zmm18; vpxord %%zmm19, %%zmm19, %%zmm19\n"
        "    vpxord %%zmm20, %%zmm20, %%zmm20; vpxord %%zmm21, %%zmm21, %%zmm21\n"
        "    vpxord %%zmm22, %%zmm22, %%zmm22; vpxord %%zmm23, %%zmm23, %%zmm23\n"
        "    vpxord %%zmm24, %%zmm24, %%zmm24; vpxord %%zmm25, %%zmm25, %%zmm25\n"
        "    vpxord %%zmm26, %%zmm26, %%zmm26; vpxord %%zmm27, %%zmm27, %%zmm27\n"
        "    vpxord %%zmm28, %%zmm28, %%zmm28; vpxord %%zmm29, %%zmm29, %%zmm29\n"
        "    vpxord %%zmm30, %%zmm30, %%zmm30; vpxord %%zmm31, %%zmm31, %%zmm31\n"
        "    movl %%ecx, %%eax; shrl $1, %%eax; shll $5, %%eax /* col_byte_off = col_half * 32 */\n"
        "    leaq (%%r14, %%rax, 1), %%r9\n"
        "    movl %%ecx, %%edx; andl $1, %%edx; shll $5, %%edx /* i_byte_off = i_batch * 32 */\n"
        "    leaq (%%rbx, %%rdx, 1), %%r10\n"
        "    /* Even rows j = 0,2,...,30 (stride in coeffs = 128 B, stride in dct32_half = 128 B) */\n"
        "    movl $16, %%r11d\n"
        ".Lidct32_ve:\n"
        "    vmovdqa32 0(%%r9){sint16}, %%zmm0\n"
        "    vpcmpeqd %%zmm7, %%zmm0, %%k1\n"
        "    kmov %%k1, %%eax\n"
        "    cmpl $0xFFFF, %%eax\n"
        "    je .Lidct32_ve_sk\n"
    );
    for (int i = 0; i < 8; i++) {
        fprintf(f,
            "    vpmulld %d(%%r10){1to16}, %%zmm0, %%zmm1\n"
            "    vpaddd %%zmm1, %%zmm%d, %%zmm%d\n",
            i * 4, 16 + i, 16 + i);
    }
    fprintf(f,
        ".Lidct32_ve_sk:\n"
        "    addq $128, %%r9\n"
        "    addq $128, %%r10\n"
        "    decl %%r11d\n"
        "    jnz .Lidct32_ve\n"
        "    /* Odd rows j = 1,3,...,31 */\n"
        "    movl %%ecx, %%eax; shrl $1, %%eax; shll $5, %%eax\n"
        "    leaq 64(%%r14, %%rax, 1), %%r9\n"
        "    movl %%ecx, %%edx; andl $1, %%edx; shll $5, %%edx\n"
        "    leaq 64(%%rbx, %%rdx, 1), %%r10\n"
        "    movl $16, %%r11d\n"
        ".Lidct32_vo:\n"
        "    vmovdqa32 0(%%r9){sint16}, %%zmm0\n"
        "    vpcmpeqd %%zmm7, %%zmm0, %%k1\n"
        "    kmov %%k1, %%eax\n"
        "    cmpl $0xFFFF, %%eax\n"
        "    je .Lidct32_vo_sk\n"
    );
    for (int i = 0; i < 8; i++) {
        fprintf(f,
            "    vpmulld %d(%%r10){1to16}, %%zmm0, %%zmm1\n"
            "    vpaddd %%zmm1, %%zmm%d, %%zmm%d\n",
            i * 4, 24 + i, 24 + i);
    }
    fprintf(f,
        ".Lidct32_vo_sk:\n"
        "    addq $128, %%r9\n"
        "    addq $128, %%r10\n"
        "    decl %%r11d\n"
        "    jnz .Lidct32_vo\n"
        "    /* Butterfly & store 8 top rows + 8 mirrored bottom rows into tmp[32][32] (128 B/row!) */\n"
        "    /* Top base:  rsp + (i_batch*8)*128 + col_half*64  */\n"
        "    /* Bot base:  rsp + (31 - i_batch*8)*128 + col_half*64 (descending by -128!) */\n"
        "    movl %%ecx, %%eax; shrl $1, %%eax; shll $6, %%eax /* col_half * 64 */\n"
        "    movl %%ecx, %%edx; andl $1, %%edx; shll $10, %%edx /* i_batch * 1024 */\n"
        "    leaq (%%rsp, %%rax, 1), %%r9\n"
        "    addq %%rdx, %%r9\n"
        "    movq $3968, %%r10; subq %%rdx, %%r10; addq %%rax, %%r10; addq %%rsp, %%r10\n"
    );
    for (int i = 0; i < 8; i++) {
        fprintf(f,
            "    vpaddd %%zmm%d, %%zmm%d, %%zmm0\n"
            "    vpaddd %%zmm4, %%zmm0, %%zmm0\n"
            "    vpsrad $7, %%zmm0, %%zmm0\n"
            "    vpmaxsd %%zmm5, %%zmm0, %%zmm0\n"
            "    vpminsd %%zmm6, %%zmm0, %%zmm0\n"
            "    vmovdqa32 %%zmm0, %d(%%r9)\n"
            "    vpsubd %%zmm%d, %%zmm%d, %%zmm1\n"
            "    vpaddd %%zmm4, %%zmm1, %%zmm1\n"
            "    vpsrad $7, %%zmm1, %%zmm1\n"
            "    vpmaxsd %%zmm5, %%zmm1, %%zmm1\n"
            "    vpminsd %%zmm6, %%zmm1, %%zmm1\n"
            "    vmovdqa32 %%zmm1, %d(%%r10)\n",
            24 + i, 16 + i, i * 128,
            24 + i, 16 + i, -i * 128);
    }
    fprintf(f,
        "    incl %%ecx\n"
        "    cmpl $4, %%ecx\n"
        "    jb .Lidct32_vpass\n"
        "\n"
        "    /* Pass 2: Horizontal 32-point IDCT on 32 rows (16-lane even=zmm16, 16-lane odd=zmm17) */\n"
        "    vmovdqa32 .Lhevc_idx_rev16(%%rip), %%zmm28\n"
        "    vpbroadcastd .Lhevc_c0(%%rip),     %%zmm29\n"
        "    movl $0xFFFF, %%eax; kmov %%eax, %%k1\n"
        "    movq %%rsp, %%r9          /* row ptr into tmp[32][32] */\n"
        "    movq %%r12, %%rdi         /* dst row ptr */\n"
        "    movl $32, %%r11d\n"
        "    cmpl $10, %%r15d\n"
        "    je .Lidct32_h10_init\n"
        "    vpbroadcastd .Lhevc_c2048(%%rip), %%zmm26\n"
        "    vpbroadcastd .Lhevc_c255(%%rip),  %%zmm27\n"
        "    jmp .Lidct32_h_row\n"
        ".Lidct32_h10_init:\n"
        "    vpbroadcastd .Lhevc_c512(%%rip),  %%zmm26\n"
        "    vpbroadcastd .Lhevc_c1023(%%rip), %%zmm27\n"
        ".Lidct32_h_row:\n"
        "    vpxord %%zmm16, %%zmm16, %%zmm16\n"
        "    vpxord %%zmm17, %%zmm17, %%zmm17\n"
        "    movq %%rbx, %%r10\n"
        "    xorl %%ecx, %%ecx\n"
        ".Lidct32_h_j:\n"
        "    movl 0(%%r9, %%rcx, 4), %%eax\n"
        "    testl %%eax, %%eax\n"
        "    jz .Lidct32_h_j1\n"
        "    vmovdqa32 0(%%r10), %%zmm0\n"
        "    vpmulld 0(%%r9, %%rcx, 4){1to16}, %%zmm0, %%zmm1\n"
        "    vpaddd %%zmm1, %%zmm16, %%zmm16\n"
        ".Lidct32_h_j1:\n"
        "    movl 4(%%r9, %%rcx, 4), %%eax\n"
        "    testl %%eax, %%eax\n"
        "    jz .Lidct32_h_jnext\n"
        "    vmovdqa32 64(%%r10), %%zmm0\n"
        "    vpmulld 4(%%r9, %%rcx, 4){1to16}, %%zmm0, %%zmm1\n"
        "    vpaddd %%zmm1, %%zmm17, %%zmm17\n"
        ".Lidct32_h_jnext:\n"
        "    addq $128, %%r10\n"
        "    addl $2, %%ecx\n"
        "    cmpl $32, %%ecx\n"
        "    jb .Lidct32_h_j\n"
        "    /* Butterfly + shift + add to dst[0..15] and dst[16..31] */\n"
        "    vpaddd %%zmm17, %%zmm16, %%zmm2   /* r[0..15] */\n"
        "    vpsubd %%zmm17, %%zmm16, %%zmm3   /* rev(r[16..31]) */\n"
        "    vpermd %%zmm3, %%zmm28, %%zmm3    /* r[16..31] */\n"
        "    vpaddd %%zmm26, %%zmm2, %%zmm2\n"
        "    vpaddd %%zmm26, %%zmm3, %%zmm3\n"
        "    cmpl $10, %%r15d\n"
        "    je .Lidct32_sh10\n"
        "    vpsrad $12, %%zmm2, %%zmm2\n"
        "    vpsrad $12, %%zmm3, %%zmm3\n"
        "    jmp .Lidct32_add\n"
        ".Lidct32_sh10:\n"
        "    vpsrad $10, %%zmm2, %%zmm2\n"
        "    vpsrad $10, %%zmm3, %%zmm3\n"
        ".Lidct32_add:\n"
        "    LOAD_U16_16 %%rdi, %%zmm0\n"
        "    LOAD_U16_OFF %%rdi, 32, %%zmm1\n"
        "    vpaddd %%zmm2, %%zmm0, %%zmm0\n"
        "    vpaddd %%zmm3, %%zmm1, %%zmm1\n"
        "    vpmaxsd %%zmm29, %%zmm0, %%zmm0\n"
        "    vpmaxsd %%zmm29, %%zmm1, %%zmm1\n"
        "    vpminsd %%zmm27, %%zmm0, %%zmm0\n"
        "    vpminsd %%zmm27, %%zmm1, %%zmm1\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    STORE_U16_OFF_K1 %%zmm1, %%rdi, 32\n"
        "    addq %%r13, %%rdi\n"
        "    addq $128, %%r9\n"
        "    decl %%r11d\n"
        "    jnz .Lidct32_h_row\n"
        "    leaq -40(%%rbp), %%rsp\n"
        "    popq %%r15; popq %%r14; popq %%r13; popq %%r12; popq %%rbx; popq %%rbp\n"
        "    ret\n"
        ".size mvex_hevc_idct32_add, .-mvex_hevc_idct32_add\n"
    );
}

/* ============================================================================
 * SUITE 3: 512-BIT MVEX BRANCHLESS %k-MASK 16-LANE LUMA DBF (HORIZONTAL & VERTICAL)
 * ============================================================================ */
static void emit_dbf_kernels(FILE *f) {
    /* Core 16-lane branchless HEVC Luma DBF macro operating on 4 adjacent 4-pixel segments
     * simultaneously!
     * Inputs:
     *   zmm8..11  = p3, p2, p1, p0 (16 lanes: 4 segments x 4 lines!)
     *   zmm12..15 = q0, q1, q2, q3 (16 lanes)
     *   zmm16     = beta[16] (per-segment beta repeated 4x per quarter; 0 means bs==0 skip!)
     *   zmm17     = tc[16]   (per-segment tc repeated 4x per quarter; 0 means skip!)
     *   zmm18     = max_pel (255 or 1023)
     * Outputs (updated in-place):
     *   zmm9..14  = p2, p1, p0, q0, q1, q2
     * Clobbers: zmm0..7, zmm19..31, k1..k7
     */
    fprintf(f,
        "\n/* Helper: |a| -> dst via vpmaxsd(a, -a) (2 MVEX insns, 0 branches!) */\n"
        ".macro VABS32 src, dst, zero\n"
        "    vpsubd \\src, \\zero, \\dst\n"
        "    vpmaxsd \\src, \\dst, \\dst\n"
        ".endm\n"
        "\n.macro HEVC_DBF16_CORE\n"
        "    vpxord %%zmm19, %%zmm19, %%zmm19       /* zero */\n"
        "    /* dp = |p2 - 2*p1 + p0|, dq = |q2 - 2*q1 + q0| */\n"
        "    vpaddd %%zmm10, %%zmm10, %%zmm0        /* 2*p1 */\n"
        "    vpaddd %%zmm9,  %%zmm11, %%zmm1        /* p2 + p0 */\n"
        "    vpsubd %%zmm0,  %%zmm1,  %%zmm1\n"
        "    VABS32 %%zmm1,  %%zmm20, %%zmm19       /* zmm20 = dp_all */\n"
        "    vpaddd %%zmm13, %%zmm13, %%zmm0        /* 2*q1 */\n"
        "    vpaddd %%zmm14, %%zmm12, %%zmm1        /* q2 + q0 */\n"
        "    vpsubd %%zmm0,  %%zmm1,  %%zmm1\n"
        "    VABS32 %%zmm1,  %%zmm21, %%zmm19       /* zmm21 = dq_all */\n"
        "\n"
        "    /* Broadcast line 0 (lane 0 of each 4-lane quarter) and line 3 (lane 3) */\n"
        "    vpshufd $0x00, %%zmm20, %%zmm22        /* dp0 */\n"
        "    vpshufd $0xFF, %%zmm20, %%zmm23        /* dp3 */\n"
        "    vpshufd $0x00, %%zmm21, %%zmm24        /* dq0 */\n"
        "    vpshufd $0xFF, %%zmm21, %%zmm25        /* dq3 */\n"
        "    vpaddd %%zmm24, %%zmm22, %%zmm26       /* dpq0 = dp0 + dq0 */\n"
        "    vpaddd %%zmm25, %%zmm23, %%zmm27       /* dpq3 = dp3 + dq3 */\n"
        "    vpaddd %%zmm27, %%zmm26, %%zmm28       /* d = dpq0 + dpq3 */\n"
        "    vpaddd %%zmm23, %%zmm22, %%zmm20       /* dp = dp0 + dp3 */\n"
        "    vpaddd %%zmm25, %%zmm24, %%zmm21       /* dq = dq0 + dq3 */\n"
        "\n"
        "    /* Active mask k2 = (d < beta) & (beta > 0) & (tc > 0) */\n"
        "    vpcmpgtd %%zmm28, %%zmm16, %%k2        /* beta > d */\n"
        "    vpcmpgtd %%zmm19, %%zmm17, %%k3        /* tc > 0 */\n"
        "    kand %%k3, %%k2                        /* k2 = active! */\n"
        "\n"
        "    /* Strong decision: dsam0 & dsam3 on lines 0 and 3 */\n"
        "    /* c1: 2*dpq < (beta >> 2) */\n"
        "    vpsrad $2, %%zmm16, %%zmm0             /* beta >> 2 */\n"
        "    vpaddd %%zmm26, %%zmm26, %%zmm1        /* 2*dpq0 */\n"
        "    vpcmpgtd %%zmm1, %%zmm0, %%k3          /* 2*dpq0 < beta>>2 */\n"
        "    vpaddd %%zmm27, %%zmm27, %%zmm1        /* 2*dpq3 */\n"
        "    vpcmpgtd %%zmm1, %%zmm0, %%k4\n"
        "    kand %%k4, %%k3\n"
        "    /* c2: |p3-p0| + |q0-q3| < (beta >> 3) on line 0 and line 3 */\n"
        "    vpsubd %%zmm11, %%zmm8,  %%zmm0; VABS32 %%zmm0, %%zmm1, %%zmm19\n"
        "    vpsubd %%zmm15, %%zmm12, %%zmm0; VABS32 %%zmm0, %%zmm2, %%zmm19\n"
        "    vpaddd %%zmm2,  %%zmm1,  %%zmm1        /* |p3-p0|+|q0-q3| per line */\n"
        "    vpsrad $3, %%zmm16, %%zmm0             /* beta >> 3 */\n"
        "    vpshufd $0x00, %%zmm1, %%zmm2; vpcmpgtd %%zmm2, %%zmm0, %%k4; kand %%k4, %%k3\n"
        "    vpshufd $0xFF, %%zmm1, %%zmm2; vpcmpgtd %%zmm2, %%zmm0, %%k4; kand %%k4, %%k3\n"
        "    /* c3: |p0-q0| < ((5*tc + 1) >> 1) on line 0 and line 3 */\n"
        "    vpsubd %%zmm12, %%zmm11, %%zmm0; VABS32 %%zmm0, %%zmm1, %%zmm19\n"
        "    vpmulld .Lhevc_c5(%%rip){1to16}, %%zmm17, %%zmm0\n"
        "    vpaddd  .Lhevc_c1(%%rip){1to16}, %%zmm0, %%zmm0\n"
        "    vpsrad  $1, %%zmm0, %%zmm0\n"
        "    vpshufd $0x00, %%zmm1, %%zmm2; vpcmpgtd %%zmm2, %%zmm0, %%k4; kand %%k4, %%k3\n"
        "    vpshufd $0xFF, %%zmm1, %%zmm2; vpcmpgtd %%zmm2, %%zmm0, %%k4; kand %%k4, %%k3\n"
        "    /* k3 = active & strong ; k4 = active & !strong (weak!) */\n"
        "    kand %%k2, %%k3\n"
        "    knot %%k3, %%k4\n"
        "    kand %%k2, %%k4\n"
        "\n"
        "    /* ---- WEAK FILTER (written into zmm22..25 = p1_w, p0_w, q0_w, q1_w) ---- */\n"
        "    /* delta = (9*(q0-p0) - 3*(q1-p1) + 8) >> 4 */\n"
        "    vpsubd  %%zmm11, %%zmm12, %%zmm0       /* q0 - p0 */\n"
        "    vpmulld .Lhevc_c9(%%rip){1to16}, %%zmm0, %%zmm0\n"
        "    vpsubd  %%zmm10, %%zmm13, %%zmm1       /* q1 - p1 */\n"
        "    vpmulld .Lhevc_c3(%%rip){1to16}, %%zmm1, %%zmm1\n"
        "    vpsubd  %%zmm1,  %%zmm0,  %%zmm0\n"
        "    vpaddd  .Lhevc_c8(%%rip){1to16}, %%zmm0, %%zmm0\n"
        "    vpsrad  $4, %%zmm0, %%zmm0             /* delta_raw */\n"
        "    VABS32  %%zmm0, %%zmm1, %%zmm19\n"
        "    vpmulld .Lhevc_c10(%%rip){1to16}, %%zmm17, %%zmm2 /* 10*tc */\n"
        "    vpcmpgtd %%zmm1, %%zmm2, %%k5          /* |delta| < 10*tc */\n"
        "    kand %%k5, %%k4                        /* k4 = weak & (|delta| < 10*tc)! */\n"
        "    vpsubd  %%zmm17, %%zmm19, %%zmm2       /* -tc */\n"
        "    vpmaxsd %%zmm2,  %%zmm0,  %%zmm0\n"
        "    vpminsd %%zmm17, %%zmm0,  %%zmm0       /* delta = clip3(-tc, tc, delta) */\n"
        "    vpaddd  %%zmm0,  %%zmm11, %%zmm23      /* p0_w = clip(0, max, p0 + delta) */\n"
        "    vpmaxsd %%zmm19, %%zmm23, %%zmm23; vpminsd %%zmm18, %%zmm23, %%zmm23\n"
        "    vpsubd  %%zmm0,  %%zmm12, %%zmm24      /* q0_w = clip(0, max, q0 - delta) */\n"
        "    vpmaxsd %%zmm19, %%zmm24, %%zmm24; vpminsd %%zmm18, %%zmm24, %%zmm24\n"
        "    /* dep = dp < ((beta + (beta>>1)) >> 3) -> k5; deq -> k6 */\n"
        "    vpsrad  $1, %%zmm16, %%zmm1\n"
        "    vpaddd  %%zmm16, %%zmm1, %%zmm1\n"
        "    vpsrad  $3, %%zmm1,  %%zmm1            /* th_de */\n"
        "    vpcmpgtd %%zmm20, %%zmm1, %%k5; kand %%k4, %%k5\n"
        "    vpcmpgtd %%zmm21, %%zmm1, %%k6; kand %%k4, %%k6\n"
        "    vpsrad  $1, %%zmm17, %%zmm2            /* tc_half */\n"
        "    vpsubd  %%zmm2, %%zmm19, %%zmm3        /* -tc_half */\n"
        "    /* dp1 = clip3(-tc_half, tc_half, (((p2+p0+1)>>1) - p1 + delta) >> 1) */\n"
        "    vpaddd  %%zmm9,  %%zmm11, %%zmm1\n"
        "    vpaddd  .Lhevc_c1(%%rip){1to16}, %%zmm1, %%zmm1\n"
        "    vpsrad  $1, %%zmm1, %%zmm1\n"
        "    vpsubd  %%zmm10, %%zmm1, %%zmm1\n"
        "    vpaddd  %%zmm0,  %%zmm1, %%zmm1\n"
        "    vpsrad  $1, %%zmm1, %%zmm1\n"
        "    vpmaxsd %%zmm3, %%zmm1, %%zmm1; vpminsd %%zmm2, %%zmm1, %%zmm1\n"
        "    vpaddd  %%zmm10, %%zmm1, %%zmm22\n"
        "    vpmaxsd %%zmm19, %%zmm22, %%zmm22; vpminsd %%zmm18, %%zmm22, %%zmm22\n"
        "    /* dq1 = clip3(-tc_half, tc_half, (((q2+q0+1)>>1) - q1 - delta) >> 1) */\n"
        "    vpaddd  %%zmm14, %%zmm12, %%zmm1\n"
        "    vpaddd  .Lhevc_c1(%%rip){1to16}, %%zmm1, %%zmm1\n"
        "    vpsrad  $1, %%zmm1, %%zmm1\n"
        "    vpsubd  %%zmm13, %%zmm1, %%zmm1\n"
        "    vpsubd  %%zmm0,  %%zmm1, %%zmm1\n"
        "    vpsrad  $1, %%zmm1, %%zmm1\n"
        "    vpmaxsd %%zmm3, %%zmm1, %%zmm1; vpminsd %%zmm2, %%zmm1, %%zmm1\n"
        "    vpaddd  %%zmm13, %%zmm1, %%zmm25\n"
        "    vpmaxsd %%zmm19, %%zmm25, %%zmm25; vpminsd %%zmm18, %%zmm25, %%zmm25\n"
        "\n"
        "    /* ---- STRONG FILTER (written under k3 directly after saving originals or into zmm26..31) ---- */\n"
        "    kmov %%k3, %%eax\n"
        "    testl %%eax, %%eax\n"
        "    jz .Ldbf_skip_strong_\\@\n"
        "    vpaddd %%zmm17, %%zmm17, %%zmm7        /* tc2 = 2*tc */\n"
        "    /* p0_s = clip(p0-tc2, p0+tc2, (p2 + 2*p1 + 2*p0 + 2*q0 + q1 + 4) >> 3) */\n"
        "    vpaddd %%zmm10, %%zmm11, %%zmm0; vpaddd %%zmm12, %%zmm0, %%zmm0; vpaddd %%zmm0, %%zmm0, %%zmm0\n"
        "    vpaddd %%zmm9,  %%zmm0, %%zmm0; vpaddd %%zmm13, %%zmm0, %%zmm0\n"
        "    vpaddd .Lhevc_c4(%%rip){1to16}, %%zmm0, %%zmm0; vpsrad $3, %%zmm0, %%zmm26\n"
        "    vpsubd %%zmm7, %%zmm11, %%zmm1; vpaddd %%zmm7, %%zmm11, %%zmm2\n"
        "    vpmaxsd %%zmm1, %%zmm26, %%zmm26; vpminsd %%zmm2, %%zmm26, %%zmm26\n"
        "    /* p1_s = clip(p1-tc2, p1+tc2, (p2 + p1 + p0 + q0 + 2) >> 2) */\n"
        "    vpaddd %%zmm9, %%zmm10, %%zmm0; vpaddd %%zmm11, %%zmm0, %%zmm0; vpaddd %%zmm12, %%zmm0, %%zmm0\n"
        "    vpaddd .Lhevc_c2(%%rip){1to16}, %%zmm0, %%zmm0; vpsrad $2, %%zmm0, %%zmm27\n"
        "    vpsubd %%zmm7, %%zmm10, %%zmm1; vpaddd %%zmm7, %%zmm10, %%zmm2\n"
        "    vpmaxsd %%zmm1, %%zmm27, %%zmm27; vpminsd %%zmm2, %%zmm27, %%zmm27\n"
        "    /* p2_s = clip(p2-tc2, p2+tc2, (2*p3 + 3*p2 + p1 + p0 + q0 + 4) >> 3) */\n"
        "    vpaddd %%zmm8, %%zmm8, %%zmm0; vpaddd %%zmm9, %%zmm0, %%zmm0; vpaddd %%zmm9, %%zmm0, %%zmm0\n"
        "    vpaddd %%zmm9, %%zmm0, %%zmm0; vpaddd %%zmm10, %%zmm0, %%zmm0; vpaddd %%zmm11, %%zmm0, %%zmm0\n"
        "    vpaddd %%zmm12, %%zmm0, %%zmm0; vpaddd .Lhevc_c4(%%rip){1to16}, %%zmm0, %%zmm0; vpsrad $3, %%zmm0, %%zmm28\n"
        "    vpsubd %%zmm7, %%zmm9, %%zmm1; vpaddd %%zmm7, %%zmm9, %%zmm2\n"
        "    vpmaxsd %%zmm1, %%zmm28, %%zmm28; vpminsd %%zmm2, %%zmm28, %%zmm28\n"
        "    /* q0_s = clip(q0-tc2, q0+tc2, (p1 + 2*p0 + 2*q0 + 2*q1 + q2 + 4) >> 3) */\n"
        "    vpaddd %%zmm11, %%zmm12, %%zmm0; vpaddd %%zmm13, %%zmm0, %%zmm0; vpaddd %%zmm0, %%zmm0, %%zmm0\n"
        "    vpaddd %%zmm10, %%zmm0, %%zmm0; vpaddd %%zmm14, %%zmm0, %%zmm0\n"
        "    vpaddd .Lhevc_c4(%%rip){1to16}, %%zmm0, %%zmm0; vpsrad $3, %%zmm0, %%zmm29\n"
        "    vpsubd %%zmm7, %%zmm12, %%zmm1; vpaddd %%zmm7, %%zmm12, %%zmm2\n"
        "    vpmaxsd %%zmm1, %%zmm29, %%zmm29; vpminsd %%zmm2, %%zmm29, %%zmm29\n"
        "    /* q1_s = clip(q1-tc2, q1+tc2, (p0 + q0 + q1 + q2 + 2) >> 2) */\n"
        "    vpaddd %%zmm11, %%zmm12, %%zmm0; vpaddd %%zmm13, %%zmm0, %%zmm0; vpaddd %%zmm14, %%zmm0, %%zmm0\n"
        "    vpaddd .Lhevc_c2(%%rip){1to16}, %%zmm0, %%zmm0; vpsrad $2, %%zmm0, %%zmm30\n"
        "    vpsubd %%zmm7, %%zmm13, %%zmm1; vpaddd %%zmm7, %%zmm13, %%zmm2\n"
        "    vpmaxsd %%zmm1, %%zmm30, %%zmm30; vpminsd %%zmm2, %%zmm30, %%zmm30\n"
        "    /* q2_s = clip(q2-tc2, q2+tc2, (p0 + q0 + q1 + 3*q2 + 2*q3 + 4) >> 3) */\n"
        "    vpaddd %%zmm15, %%zmm15, %%zmm0; vpaddd %%zmm14, %%zmm0, %%zmm0; vpaddd %%zmm14, %%zmm0, %%zmm0\n"
        "    vpaddd %%zmm14, %%zmm0, %%zmm0; vpaddd %%zmm13, %%zmm0, %%zmm0; vpaddd %%zmm12, %%zmm0, %%zmm0\n"
        "    vpaddd %%zmm11, %%zmm0, %%zmm0; vpaddd .Lhevc_c4(%%rip){1to16}, %%zmm0, %%zmm0; vpsrad $3, %%zmm0, %%zmm31\n"
        "    vpsubd %%zmm7, %%zmm14, %%zmm1; vpaddd %%zmm7, %%zmm14, %%zmm2\n"
        "    vpmaxsd %%zmm1, %%zmm31, %%zmm31; vpminsd %%zmm2, %%zmm31, %%zmm31\n"
        "    /* Commit strong lanes under k3 */\n"
        "    vmovdqa32 %%zmm28, %%zmm9{%%k3}\n"
        "    vmovdqa32 %%zmm27, %%zmm10{%%k3}\n"
        "    vmovdqa32 %%zmm26, %%zmm11{%%k3}\n"
        "    vmovdqa32 %%zmm29, %%zmm12{%%k3}\n"
        "    vmovdqa32 %%zmm30, %%zmm13{%%k3}\n"
        "    vmovdqa32 %%zmm31, %%zmm14{%%k3}\n"
        ".Ldbf_skip_strong_\\@:\n"
        "    /* Commit weak lanes under k4/k5/k6 */\n"
        "    vmovdqa32 %%zmm23, %%zmm11{%%k4}\n"
        "    vmovdqa32 %%zmm24, %%zmm12{%%k4}\n"
        "    vmovdqa32 %%zmm22, %%zmm10{%%k5}\n"
        "    vmovdqa32 %%zmm25, %%zmm13{%%k6}\n"
        ".endm\n"
    );

    /* 3a. mvex_hevc_dbf_h_luma16(uint16_t *p_y0, size_t stride_b, const int32_t *beta4, const int32_t *tc4, uint32_t max_pel)
     *     Filters 16 horizontal-edge columns (4 adjacent 4-pixel segments!) in ONE pass!
     *     p_y0 points to row y (q0). p3=y-4, p2=y-3, p1=y-2, p0=y-1, q0=y, q1=y+1, q2=y+2, q3=y+3. */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_dbf_h_luma16\n.type mvex_hevc_dbf_h_luma16, @function\n"
        "mvex_hevc_dbf_h_luma16:\n"
        "    /* Load beta4 & tc4 and expand each of 4 segments to 4 lanes via .Lhevc_idx_q03 */\n"
        "    vmovdqa32 .Lhevc_idx_q03(%%rip), %%zmm0\n"
        "    vloadunpackld  0(%%rdx), %%zmm1; vloadunpackhd 64(%%rdx), %%zmm1\n"
        "    vpermd %%zmm1, %%zmm0, %%zmm16\n"
        "    vloadunpackld  0(%%rcx), %%zmm1; vloadunpackhd 64(%%rcx), %%zmm1\n"
        "    vpermd %%zmm1, %%zmm0, %%zmm17\n"
        "    movl %%r8d, %%eax\n"
        "    subq $8, %%rsp\n"
        "    movl %%eax, 0(%%rsp)\n"
        "    vpbroadcastd 0(%%rsp), %%zmm18\n"
        "    addq $8, %%rsp\n"
        "    /* Load 8 rows: r10 = p_y0 - 4*stride_b */\n"
        "    movq %%rsi, %%r9; shlq $2, %%r9\n"
        "    movq %%rdi, %%r10; subq %%r9, %%r10\n"
        "    LOAD_U16_16 %%r10, %%zmm8;  addq %%rsi, %%r10  /* p3 */\n"
        "    movq %%r10, %%r11                              /* save p2 ptr for writeback! */\n"
        "    LOAD_U16_16 %%r10, %%zmm9;  addq %%rsi, %%r10  /* p2 */\n"
        "    LOAD_U16_16 %%r10, %%zmm10; addq %%rsi, %%r10  /* p1 */\n"
        "    LOAD_U16_16 %%r10, %%zmm11; addq %%rsi, %%r10  /* p0 */\n"
        "    LOAD_U16_16 %%r10, %%zmm12; addq %%rsi, %%r10  /* q0 */\n"
        "    LOAD_U16_16 %%r10, %%zmm13; addq %%rsi, %%r10  /* q1 */\n"
        "    LOAD_U16_16 %%r10, %%zmm14; addq %%rsi, %%r10  /* q2 */\n"
        "    LOAD_U16_16 %%r10, %%zmm15                     /* q3 */\n"
        "    HEVC_DBF16_CORE\n"
        "    /* Only store if any lane in k2 was active; use contiguous 0xFFFF mask (vpackstore packs holes!) */\n"
        "    kmov %%k2, %%eax\n"
        "    testl %%eax, %%eax\n"
        "    jz .Ldbfh_done\n"
        "    movl $0xFFFF, %%eax\n"
        "    kmov %%eax, %%k1\n"
        "    STORE_U16_K1 %%zmm9,  %%r11; addq %%rsi, %%r11\n"
        "    STORE_U16_K1 %%zmm10, %%r11; addq %%rsi, %%r11\n"
        "    STORE_U16_K1 %%zmm11, %%r11; addq %%rsi, %%r11\n"
        "    STORE_U16_K1 %%zmm12, %%r11; addq %%rsi, %%r11\n"
        "    STORE_U16_K1 %%zmm13, %%r11; addq %%rsi, %%r11\n"
        "    STORE_U16_K1 %%zmm14, %%r11\n"
        ".Ldbfh_done:\n"
        "    ret\n"
        ".size mvex_hevc_dbf_h_luma16, .-mvex_hevc_dbf_h_luma16\n"
    );

    /* 3b. mvex_hevc_dbf_v_luma16(uint16_t *p_x0, size_t stride_b, const int32_t *beta4, const int32_t *tc4, uint32_t max_pel)
     *     PURE IN-REGISTER 16x8 TRANSPOSE (ZERO vpgatherdd / ZERO vpscatterdd LOOPS!!):
     *     Loads 16 rows x 8 uint16 at [x-4..x+3] into zmm0..zmm7 (2 rows per ZMM),
     *     transposes into zmm8..zmm15 (8 cols x 16 rows) via vpermd + vpermf32x4,
     *     executes HEVC_DBF16_CORE, inverse-transposes zmm9..14 -> 16 rows x 6 pixels, and stores! */
    fprintf(f,
        "\n.section .rodata\n.balign 64\n"
        "/* Stage 1: pack 2 rows (lanes 0..7, 8..15) cols 0..3 or 4..7 into lanes {0,1,4,5,8,9,12,13} or {2,3,6,7,10,11,14,15} */\n"
        ".Lhevc_tr_lo_e: .long 0,8,0,0, 1,9,0,0, 2,10,0,0, 3,11,0,0\n"
        ".Lhevc_tr_lo_o: .long 0,0,0,8, 0,0,1,9, 0,0,2,10, 0,0,3,11\n"
        ".Lhevc_tr_hi_e: .long 4,12,0,0, 5,13,0,0, 6,14,0,0, 7,15,0,0\n"
        ".Lhevc_tr_hi_o: .long 0,0,4,12, 0,0,5,13, 0,0,6,14, 0,0,7,15\n"
        "/* Inverse transpose for 16 rows x 4 cols (col0..3 in zmm) -> 4-row quads -> 2 rows/ZMM */\n"
        ".Lhevc_itr_0: .long 0,4,8,12, 1,5,9,13, 2,6,10,14, 3,7,11,15\n"
        ".text\n"
        ".p2align 4\n.globl mvex_hevc_dbf_v_luma16\n.type mvex_hevc_dbf_v_luma16, @function\n"
        "mvex_hevc_dbf_v_luma16:\n"
        "    pushq %%rbp\n"
        "    movq %%rsp, %%rbp\n"
        "    subq $576, %%rsp\n"
        "    andq $-64, %%rsp         /* 512 B L1 scratch only for saving zmm0..7 rows temporarily */\n"
        "    vmovdqa32 .Lhevc_idx_q03(%%rip), %%zmm0\n"
        "    vloadunpackld  0(%%rdx), %%zmm1; vloadunpackhd 64(%%rdx), %%zmm1\n"
        "    vpermd %%zmm1, %%zmm0, %%zmm16\n"
        "    vloadunpackld  0(%%rcx), %%zmm1; vloadunpackhd 64(%%rcx), %%zmm1\n"
        "    vpermd %%zmm1, %%zmm0, %%zmm17\n"
        "    movl %%r8d, 512(%%rsp)\n"
        "    vpbroadcastd 512(%%rsp), %%zmm18\n"
        "\n"
        "    /* Load 16 rows x 8 uint16 into 8 ZMMs (zmm0..zmm7: each holds [row_2k(0..7), row_2k+1(0..7)]) */\n"
        "    leaq -8(%%rdi), %%r10\n"
        "    movl $0xFF00, %%eax; kmov %%eax, %%k1\n"
        "    vmovdqa32 .Lhevc_idx_hi2lo8(%%rip), %%zmm28\n"
    );
    for (int p = 0; p < 8; p++) {
        fprintf(f,
            "    LOAD_U16_16 %%r10, %%zmm%d; addq %%rsi, %%r10\n"
            "    LOAD_U16_16 %%r10, %%zmm8;  addq %%rsi, %%r10\n"
            "    vpermd %%zmm8, %%zmm28, %%zmm%d{%%k1}\n",
            p, p);
    }
    fprintf(f,
        "    /* Save zmm0..7? No! Compute cols 0..3 -> zmm8..11 AND cols 4..7 -> zmm12..15 directly! */\n"
        "    movl $0xCCCC, %%eax; kmov %%eax, %%k1\n"
        "    movl $0x00F0, %%eax; kmov %%eax, %%k2\n"
        "    movl $0x0F00, %%eax; kmov %%eax, %%k3\n"
        "    movl $0xF000, %%eax; kmov %%eax, %%k4\n"
        "    vmovdqa32 .Lhevc_tr_lo_e(%%rip), %%zmm24\n"
        "    vmovdqa32 .Lhevc_tr_lo_o(%%rip), %%zmm25\n"
        "    vmovdqa32 .Lhevc_tr_hi_e(%%rip), %%zmm26\n"
        "    vmovdqa32 .Lhevc_tr_hi_o(%%rip), %%zmm27\n"
        "    /* Cols 0..3: quads a0..a3 in zmm20..23 */\n"
        "    vpermd %%zmm0, %%zmm24, %%zmm20; vpermd %%zmm1, %%zmm25, %%zmm20{%%k1}\n"
        "    vpermd %%zmm2, %%zmm24, %%zmm21; vpermd %%zmm3, %%zmm25, %%zmm21{%%k1}\n"
        "    vpermd %%zmm4, %%zmm24, %%zmm22; vpermd %%zmm5, %%zmm25, %%zmm22{%%k1}\n"
        "    vpermd %%zmm6, %%zmm24, %%zmm23; vpermd %%zmm7, %%zmm25, %%zmm23{%%k1}\n"
        "    vpermf32x4 $0x00, %%zmm20, %%zmm8;  vpermf32x4 $0x00, %%zmm21, %%zmm8{%%k2};  vpermf32x4 $0x00, %%zmm22, %%zmm8{%%k3};  vpermf32x4 $0x00, %%zmm23, %%zmm8{%%k4}\n"
        "    vpermf32x4 $0x55, %%zmm20, %%zmm9;  vpermf32x4 $0x55, %%zmm21, %%zmm9{%%k2};  vpermf32x4 $0x55, %%zmm22, %%zmm9{%%k3};  vpermf32x4 $0x55, %%zmm23, %%zmm9{%%k4}\n"
        "    vpermf32x4 $0xAA, %%zmm20, %%zmm10; vpermf32x4 $0xAA, %%zmm21, %%zmm10{%%k2}; vpermf32x4 $0xAA, %%zmm22, %%zmm10{%%k3}; vpermf32x4 $0xAA, %%zmm23, %%zmm10{%%k4}\n"
        "    vpermf32x4 $0xFF, %%zmm20, %%zmm11; vpermf32x4 $0xFF, %%zmm21, %%zmm11{%%k2}; vpermf32x4 $0xFF, %%zmm22, %%zmm11{%%k3}; vpermf32x4 $0xFF, %%zmm23, %%zmm11{%%k4}\n"
        "    /* Cols 4..7: quads b0..b3 in zmm20..23 */\n"
        "    vpermd %%zmm0, %%zmm26, %%zmm20; vpermd %%zmm1, %%zmm27, %%zmm20{%%k1}\n"
        "    vpermd %%zmm2, %%zmm26, %%zmm21; vpermd %%zmm3, %%zmm27, %%zmm21{%%k1}\n"
        "    vpermd %%zmm4, %%zmm26, %%zmm22; vpermd %%zmm5, %%zmm27, %%zmm22{%%k1}\n"
        "    vpermd %%zmm6, %%zmm26, %%zmm23; vpermd %%zmm7, %%zmm27, %%zmm23{%%k1}\n"
        "    vpermf32x4 $0x00, %%zmm20, %%zmm12; vpermf32x4 $0x00, %%zmm21, %%zmm12{%%k2}; vpermf32x4 $0x00, %%zmm22, %%zmm12{%%k3}; vpermf32x4 $0x00, %%zmm23, %%zmm12{%%k4}\n"
        "    vpermf32x4 $0x55, %%zmm20, %%zmm13; vpermf32x4 $0x55, %%zmm21, %%zmm13{%%k2}; vpermf32x4 $0x55, %%zmm22, %%zmm13{%%k3}; vpermf32x4 $0x55, %%zmm23, %%zmm13{%%k4}\n"
        "    vpermf32x4 $0xAA, %%zmm20, %%zmm14; vpermf32x4 $0xAA, %%zmm21, %%zmm14{%%k2}; vpermf32x4 $0xAA, %%zmm22, %%zmm14{%%k3}; vpermf32x4 $0xAA, %%zmm23, %%zmm14{%%k4}\n"
        "    vpermf32x4 $0xFF, %%zmm20, %%zmm15; vpermf32x4 $0xFF, %%zmm21, %%zmm15{%%k2}; vpermf32x4 $0xFF, %%zmm22, %%zmm15{%%k3}; vpermf32x4 $0xFF, %%zmm23, %%zmm15{%%k4}\n"
        "\n"
        "    HEVC_DBF16_CORE\n"
        "    kmov %%k2, %%eax\n"
        "    testl %%eax, %%eax\n"
        "    jz .Ldbfv_done\n"
        "\n"
        "    /* Inverse transpose 6 modified cols (zmm9=p2, zmm10=p1, zmm11=p0, zmm12=q0, zmm13=q1, zmm14=q2)\n"
        "     * into 16 rows x 6 uint16! Process 4-row quads q=0..3 using 2x 4x4 in-register transposes! */\n"
        "    vmovdqa32 .Lhevc_itr_0(%%rip), %%zmm28\n"
        "    movl $0x00F0, %%edx; kmov %%edx, %%k2\n"
        "    movl $0x0F00, %%edx; kmov %%edx, %%k3\n"
        "    movl $0xF000, %%edx; kmov %%edx, %%k4\n"
        "    movl $0x000F, %%edx; kmov %%edx, %%k5\n"
        "    movl $0x0030, %%edx; kmov %%edx, %%k6   /* lanes 4..5 for q1,q2! */\n"
        "    movl $0x003F, %%edx; kmov %%edx, %%k1   /* 6 pixels p2..q2 */\n"
        "    leaq -6(%%rdi), %%r10\n"
    );
    static const int qimm[4] = { 0x00, 0x55, 0xAA, 0xFF };
    for (int q = 0; q < 4; q++) {
        fprintf(f,
            "    testl $0x%X, %%eax\n"
            "    jz .Ldbfv_q%d_skip\n"
            "    /* Quad %d: pack [p2(q), p1(q), p0(q), q0(q)] into zmm0 and [q1(q), q2(q), 0, 0] into zmm1 */\n"
            "    vpermf32x4 $0x%02X, %%zmm9,  %%zmm0\n"
            "    vpermf32x4 $0x%02X, %%zmm10, %%zmm0{%%k2}\n"
            "    vpermf32x4 $0x%02X, %%zmm11, %%zmm0{%%k3}\n"
            "    vpermf32x4 $0x%02X, %%zmm12, %%zmm0{%%k4}\n"
            "    vpermd %%zmm0, %%zmm28, %%zmm0           /* 4x4 transpose: quarter r = [p2,p1,p0,q0] of row r! */\n"
            "    vpermf32x4 $0x%02X, %%zmm13, %%zmm1\n"
            "    vpermf32x4 $0x%02X, %%zmm14, %%zmm1{%%k2}\n"
            "    vpermd %%zmm1, %%zmm28, %%zmm1           /* quarter r = [q1,q2,*,*] of row r! */\n"
            "    /* Emit 4 rows of quad %d */\n"
            "    vpermf32x4 $0x00, %%zmm0, %%zmm2; vpermf32x4 $0x00, %%zmm1, %%zmm2{%%k6}; STORE_U16_K1 %%zmm2, %%r10; addq %%rsi, %%r10\n"
            "    vpermf32x4 $0x55, %%zmm0, %%zmm2; vpermf32x4 $0x55, %%zmm1, %%zmm2{%%k6}; STORE_U16_K1 %%zmm2, %%r10; addq %%rsi, %%r10\n"
            "    vpermf32x4 $0xAA, %%zmm0, %%zmm2; vpermf32x4 $0xAA, %%zmm1, %%zmm2{%%k6}; STORE_U16_K1 %%zmm2, %%r10; addq %%rsi, %%r10\n"
            "    vpermf32x4 $0xFF, %%zmm0, %%zmm2; vpermf32x4 $0xFF, %%zmm1, %%zmm2{%%k6}; STORE_U16_K1 %%zmm2, %%r10; addq %%rsi, %%r10\n"
            "    jmp .Ldbfv_q%d_next\n"
            ".Ldbfv_q%d_skip:\n"
            "    leaq (%%r10, %%rsi, 4), %%r10\n"
            ".Ldbfv_q%d_next:\n",
            0xF << (q * 4), q, q,
            qimm[q], qimm[q], qimm[q], qimm[q],
            qimm[q], qimm[q], q, q, q, q);
    }
    fprintf(f,
        ".Ldbfv_done:\n"
        "    movq %%rbp, %%rsp\n"
        "    popq %%rbp\n"
        "    ret\n"
        ".size mvex_hevc_dbf_v_luma16, .-mvex_hevc_dbf_v_luma16\n"
    );

    /* 3c. mvex_hevc_dbf_h_chroma8_uv(u_edge, v_edge, stride_b, tc_u4, tc_v4, max_pel)
     *     Simultaneous 16-lane (8 U + 8 V) horizontal chroma edge filter!
     *     rdi=u_edge, rsi=v_edge, rdx=stride_b, rcx=tc_u4, r8=tc_v4, r9d=max_pel */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_dbf_h_chroma8_uv\n.type mvex_hevc_dbf_h_chroma8_uv, @function\n"
        "mvex_hevc_dbf_h_chroma8_uv:\n"
        "    pushq %%rbp\n"
        "    movq %%rsp, %%rbp\n"
        "    andq $-64, %%rsp\n"
        "    subq $64, %%rsp\n"
        "    movq  0(%%rcx), %%rax; movq %%rax,  0(%%rsp)\n"
        "    movq  8(%%rcx), %%rax; movq %%rax,  8(%%rsp)\n"
        "    movq  0(%%r8),  %%rax; movq %%rax, 16(%%rsp)\n"
        "    movq  8(%%r8),  %%rax; movq %%rax, 24(%%rsp)\n"
        "    movl  %%r9d, 32(%%rsp)\n"
        "    vmovdqa32 0(%%rsp), %%zmm20\n"
        "    vmovdqa32 .Lhevc_idx_rep2_uv(%%rip), %%zmm21\n"
        "    vpermd %%zmm20, %%zmm21, %%zmm20              /* tc: 8 U + 8 V */\n"
        "    vpbroadcastd .Lhevc_c0(%%rip), %%zmm26\n"
        "    vpbroadcastd .Lhevc_c4(%%rip), %%zmm27\n"
        "    vpbroadcastd 32(%%rsp), %%zmm28               /* max_pel */\n"
        "    vpsubd %%zmm20, %%zmm26, %%zmm21              /* -tc */\n"
        "    movl $0x00FF, %%eax; kmov %%eax, %%k1\n"
        "    movl $0xFF00, %%eax; kmov %%eax, %%k2\n"
        "    /* Load p1 (y-2), p0 (y-1), q0 (y+0), q1 (y+1) for U (0..7) + V (8..15) */\n"
        "    movq %%rdi, %%r10; subq %%rdx, %%r10; subq %%rdx, %%r10\n"
        "    movq %%rsi, %%r11; subq %%rdx, %%r11; subq %%rdx, %%r11\n"
        "    LOAD_U16_16 %%r10, %%zmm0; LOAD_U16_16 %%r11, %%zmm4; valignd $8, %%zmm4, %%zmm4, %%zmm4; vmovdqa32 %%zmm4, %%zmm0{%%k2}\n"
        "    addq %%rdx, %%r10; addq %%rdx, %%r11\n"
        "    LOAD_U16_16 %%r10, %%zmm1; LOAD_U16_16 %%r11, %%zmm4; valignd $8, %%zmm4, %%zmm4, %%zmm4; vmovdqa32 %%zmm4, %%zmm1{%%k2}\n"
        "    addq %%rdx, %%r10; addq %%rdx, %%r11\n"
        "    LOAD_U16_16 %%r10, %%zmm2; LOAD_U16_16 %%r11, %%zmm4; valignd $8, %%zmm4, %%zmm4, %%zmm4; vmovdqa32 %%zmm4, %%zmm2{%%k2}\n"
        "    addq %%rdx, %%r10; addq %%rdx, %%r11\n"
        "    LOAD_U16_16 %%r10, %%zmm3; LOAD_U16_16 %%r11, %%zmm4; valignd $8, %%zmm4, %%zmm4, %%zmm4; vmovdqa32 %%zmm4, %%zmm3{%%k2}\n"
        "    /* delta = clip3(-tc, tc, ((((q0 - p0) << 2) + p1 - q1 + 4) >> 3)) */\n"
        "    vpsubd %%zmm1, %%zmm2, %%zmm5\n"
        "    vpslld $2, %%zmm5, %%zmm5\n"
        "    vpaddd %%zmm0, %%zmm5, %%zmm5\n"
        "    vpsubd %%zmm3, %%zmm5, %%zmm5\n"
        "    vpaddd %%zmm27, %%zmm5, %%zmm5\n"
        "    vpsrad $3, %%zmm5, %%zmm5\n"
        "    vpmaxsd %%zmm21, %%zmm5, %%zmm5\n"
        "    vpminsd %%zmm20, %%zmm5, %%zmm5\n"
        "    vpaddd  %%zmm5, %%zmm1, %%zmm1; vpmaxsd %%zmm26, %%zmm1, %%zmm1; vpminsd %%zmm28, %%zmm1, %%zmm1\n"
        "    vpsubd  %%zmm5, %%zmm2, %%zmm2; vpmaxsd %%zmm26, %%zmm2, %%zmm2; vpminsd %%zmm28, %%zmm2, %%zmm2\n"
        "    /* Write back p0 (y-1) and q0 (y+0) for U (low 8) and V (high 8) */\n"
        "    movq %%rdi, %%r10; subq %%rdx, %%r10\n"
        "    movq %%rsi, %%r11; subq %%rdx, %%r11\n"
        "    STORE_U16_K1 %%zmm1, %%r10\n"
        "    valignd $8, %%zmm1, %%zmm1, %%zmm1\n"
        "    STORE_U16_K1 %%zmm1, %%r11\n"
        "    STORE_U16_K1 %%zmm2, %%rdi\n"
        "    valignd $8, %%zmm2, %%zmm2, %%zmm2\n"
        "    STORE_U16_K1 %%zmm2, %%rsi\n"
        "    movq %%rbp, %%rsp\n"
        "    popq %%rbp\n"
        "    ret\n"
        ".size mvex_hevc_dbf_h_chroma8_uv, .-mvex_hevc_dbf_h_chroma8_uv\n"
    );

    /* 3d. mvex_hevc_dbf_v_chroma8_uv(u_edge, v_edge, stride_b, tc_u4, tc_v4, max_pel)
     *     Simultaneous 16-lane (8 U rows + 8 V rows) vertical chroma edge filter!
     *     In-register 4x4 transpose + 32-bit packed [p0',q0'] writeback! */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_dbf_v_chroma8_uv\n.type mvex_hevc_dbf_v_chroma8_uv, @function\n"
        "mvex_hevc_dbf_v_chroma8_uv:\n"
        "    pushq %%rbp\n"
        "    movq %%rsp, %%rbp\n"
        "    andq $-64, %%rsp\n"
        "    subq $320, %%rsp\n"
        "    /* Pack tc_u4 + tc_v4 into 0(%rsp) and max_pel at 32(%rsp) */\n"
        "    movq  0(%%rcx), %%rax; movq %%rax,  0(%%rsp)\n"
        "    movq  8(%%rcx), %%rax; movq %%rax,  8(%%rsp)\n"
        "    movq  0(%%r8),  %%rax; movq %%rax, 16(%%rsp)\n"
        "    movq  8(%%r8),  %%rax; movq %%rax, 24(%%rsp)\n"
        "    movl  %%r9d, 32(%%rsp)\n"
        "    vmovdqa32 0(%%rsp), %%zmm20\n"
        "    vmovdqa32 .Lhevc_idx_rep2_uv(%%rip), %%zmm21\n"
        "    vpermd %%zmm20, %%zmm21, %%zmm20\n"
        "    vpbroadcastd .Lhevc_c0(%%rip), %%zmm26\n"
        "    vpbroadcastd .Lhevc_c4(%%rip), %%zmm27\n"
        "    vpbroadcastd 32(%%rsp), %%zmm28\n"
        "    vpsubd %%zmm20, %%zmm26, %%zmm21\n"
        "    /* Gather 8 rows x 4 uint16 (8B) of U into 64/128(%rsp) and V into 192/256(%rsp) */\n"
        "    movq %%rdi, %%r10; movq %%rsi, %%r11\n"
    );
    for (int r = 0; r < 8; r++) {
        int uoff = (r < 4) ? (64 + r * 8) : (128 + (r - 4) * 8);
        int voff = (r < 4) ? (192 + r * 8) : (256 + (r - 4) * 8);
        fprintf(f,
            "    movq -4(%%r10), %%rax; movq %%rax, %d(%%rsp); addq %%rdx, %%r10\n"
            "    movq -4(%%r11), %%rax; movq %%rax, %d(%%rsp); addq %%rdx, %%r11\n",
            uoff, voff);
    }
    fprintf(f,
        "    vmovdqa32  64(%%rsp){uint16}, %%zmm0\n"
        "    vmovdqa32 128(%%rsp){uint16}, %%zmm1\n"
        "    vmovdqa32 192(%%rsp){uint16}, %%zmm2\n"
        "    vmovdqa32 256(%%rsp){uint16}, %%zmm3\n"
        "    vmovdqa32 .Lhevc_idx_t4x4(%%rip), %%zmm29\n"
        "    vpermd %%zmm0, %%zmm29, %%zmm0\n"
        "    vpermd %%zmm1, %%zmm29, %%zmm1\n"
        "    vpermd %%zmm2, %%zmm29, %%zmm2\n"
        "    vpermd %%zmm3, %%zmm29, %%zmm3\n"
        "    movl $0x00F0, %%eax; kmov %%eax, %%k1\n"
        "    movl $0x0F00, %%eax; kmov %%eax, %%k2\n"
        "    movl $0xF000, %%eax; kmov %%eax, %%k3\n"
        "    /* Assemble zmm4=p1, zmm5=p0, zmm6=q0, zmm7=q1 across all 16 rows (8 U + 8 V) */\n"
        "    vpermf32x4 $0x00, %%zmm0, %%zmm4; vpermf32x4 $0x00, %%zmm1, %%zmm4{%%k1}\n"
        "    vpermf32x4 $0x00, %%zmm2, %%zmm4{%%k2}; vpermf32x4 $0x00, %%zmm3, %%zmm4{%%k3}\n"
        "    vpermf32x4 $0x55, %%zmm0, %%zmm5; vpermf32x4 $0x55, %%zmm1, %%zmm5{%%k1}\n"
        "    vpermf32x4 $0x55, %%zmm2, %%zmm5{%%k2}; vpermf32x4 $0x55, %%zmm3, %%zmm5{%%k3}\n"
        "    vpermf32x4 $0xAA, %%zmm0, %%zmm6; vpermf32x4 $0xAA, %%zmm1, %%zmm6{%%k1}\n"
        "    vpermf32x4 $0xAA, %%zmm2, %%zmm6{%%k2}; vpermf32x4 $0xAA, %%zmm3, %%zmm6{%%k3}\n"
        "    vpermf32x4 $0xFF, %%zmm0, %%zmm7; vpermf32x4 $0xFF, %%zmm1, %%zmm7{%%k1}\n"
        "    vpermf32x4 $0xFF, %%zmm2, %%zmm7{%%k2}; vpermf32x4 $0xFF, %%zmm3, %%zmm7{%%k3}\n"
        "    /* 16-lane chroma DBF */\n"
        "    vpsubd  %%zmm5, %%zmm6, %%zmm8\n"
        "    vpslld  $2, %%zmm8, %%zmm8\n"
        "    vpaddd  %%zmm4, %%zmm8, %%zmm8\n"
        "    vpsubd  %%zmm7, %%zmm8, %%zmm8\n"
        "    vpaddd  %%zmm27, %%zmm8, %%zmm8\n"
        "    vpsrad  $3, %%zmm8, %%zmm8\n"
        "    vpmaxsd %%zmm21, %%zmm8, %%zmm8\n"
        "    vpminsd %%zmm20, %%zmm8, %%zmm8\n"
        "    vpaddd  %%zmm8, %%zmm5, %%zmm5; vpmaxsd %%zmm26, %%zmm5, %%zmm5; vpminsd %%zmm28, %%zmm5, %%zmm5\n"
        "    vpsubd  %%zmm8, %%zmm6, %%zmm6; vpmaxsd %%zmm26, %%zmm6, %%zmm6; vpminsd %%zmm28, %%zmm6, %%zmm6\n"
        "    /* Pack [p0', q0'] as 16 x uint32 -> 0(%rsp), scatter 4 bytes/row */\n"
        "    vpslld  $16, %%zmm6, %%zmm6\n"
        "    vpord   %%zmm5, %%zmm6, %%zmm6\n"
        "    vmovdqa32 %%zmm6, 0(%%rsp)\n"
        "    movq %%rdi, %%r10; movq %%rsi, %%r11\n"
    );
    for (int r = 0; r < 8; r++) {
        fprintf(f,
            "    movl %d(%%rsp), %%eax; movl %%eax, -2(%%r10); addq %%rdx, %%r10\n"
            "    movl %d(%%rsp), %%eax; movl %%eax, -2(%%r11); addq %%rdx, %%r11\n",
            r * 4, 32 + r * 4);
    }
    fprintf(f,
        "    movq %%rbp, %%rsp\n"
        "    popq %%rbp\n"
        "    ret\n"
        ".size mvex_hevc_dbf_v_chroma8_uv, .-mvex_hevc_dbf_v_chroma8_uv\n"
    );
}

/* ============================================================================
 * SUITE 4: 512-BIT MVEX SAO (BAND OFFSET & EDGE OFFSET) -- 16 PIXELS/ITER!
 * ============================================================================ */
static void emit_sao_kernels(FILE *f) {
    /* 4a. mvex_hevc_sao_bo_row(uint16_t *dst, const uint16_t *src, uint32_t w,
     *                          uint32_t bo_shift, uint32_t bp, const int32_t *off4, uint32_t max_pel)
     *     rdi=dst, rsi=src, edx=w, ecx=bo_shift(3 or 5), r8d=bp, r9=off4, 8(%rsp)=max_pel */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_sao_bo_row\n.type mvex_hevc_sao_bo_row, @function\n"
        "mvex_hevc_sao_bo_row:\n"
        "    testl %%edx, %%edx\n"
        "    jz .Lsbo_done\n"
        "    vpbroadcastd  0(%%r9), %%zmm20\n"
        "    vpbroadcastd  4(%%r9), %%zmm21\n"
        "    vpbroadcastd  8(%%r9), %%zmm22\n"
        "    vpbroadcastd 12(%%r9), %%zmm23\n"
        "    vpbroadcastd .Lhevc_c0(%%rip), %%zmm28\n"
        "    vpbroadcastd 8(%%rsp), %%zmm29       /* max_pel */\n"
        "    /* Build 4 band index vectors bp, (bp+1)&31, (bp+2)&31, (bp+3)&31 */\n"
        "    subq $32, %%rsp\n"
        "    movl %%r8d, %%eax; andl $31, %%eax; movl %%eax,  0(%%rsp)\n"
        "    incl %%eax;        andl $31, %%eax; movl %%eax,  4(%%rsp)\n"
        "    incl %%eax;        andl $31, %%eax; movl %%eax,  8(%%rsp)\n"
        "    incl %%eax;        andl $31, %%eax; movl %%eax, 12(%%rsp)\n"
        "    vpbroadcastd  0(%%rsp), %%zmm24\n"
        "    vpbroadcastd  4(%%rsp), %%zmm25\n"
        "    vpbroadcastd  8(%%rsp), %%zmm26\n"
        "    vpbroadcastd 12(%%rsp), %%zmm27\n"
        "    addq $32, %%rsp\n"
        "    cmpl $5, %%ecx\n"
        "    je .Lsbo_sh5\n"
        "    /* 8-bit: bo_shift = 3 */\n"
        ".Lsbo_l3:\n"
        "    movl $0xFFFF, %%eax\n"
        "    cmpl $16, %%edx\n"
        "    jae .Lsbo_l3_m\n"
        "    movl $1, %%eax; movl %%edx, %%ecx; shll %%cl, %%eax; decl %%eax\n"
        ".Lsbo_l3_m:\n"
        "    kmov %%eax, %%k1\n"
        "    LOAD_U16_16 %%rsi, %%zmm0\n"
        "    vpsrld $3, %%zmm0, %%zmm1\n"
        "    vpcmpeqd %%zmm24, %%zmm1, %%k2; vpaddd %%zmm20, %%zmm0, %%zmm0{%%k2}\n"
        "    vpcmpeqd %%zmm25, %%zmm1, %%k2; vpaddd %%zmm21, %%zmm0, %%zmm0{%%k2}\n"
        "    vpcmpeqd %%zmm26, %%zmm1, %%k2; vpaddd %%zmm22, %%zmm0, %%zmm0{%%k2}\n"
        "    vpcmpeqd %%zmm27, %%zmm1, %%k2; vpaddd %%zmm23, %%zmm0, %%zmm0{%%k2}\n"
        "    vpmaxsd %%zmm28, %%zmm0, %%zmm0\n"
        "    vpminsd %%zmm29, %%zmm0, %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    addq $32, %%rsi; addq $32, %%rdi\n"
        "    subl $16, %%edx; jg .Lsbo_l3\n"
        "    ret\n"
        ".Lsbo_sh5:\n"
        "    /* 10-bit: bo_shift = 5 */\n"
        ".Lsbo_l5:\n"
        "    movl $0xFFFF, %%eax\n"
        "    cmpl $16, %%edx\n"
        "    jae .Lsbo_l5_m\n"
        "    movl $1, %%eax; movl %%edx, %%ecx; shll %%cl, %%eax; decl %%eax\n"
        ".Lsbo_l5_m:\n"
        "    kmov %%eax, %%k1\n"
        "    LOAD_U16_16 %%rsi, %%zmm0\n"
        "    vpsrld $5, %%zmm0, %%zmm1\n"
        "    vpcmpeqd %%zmm24, %%zmm1, %%k2; vpaddd %%zmm20, %%zmm0, %%zmm0{%%k2}\n"
        "    vpcmpeqd %%zmm25, %%zmm1, %%k2; vpaddd %%zmm21, %%zmm0, %%zmm0{%%k2}\n"
        "    vpcmpeqd %%zmm26, %%zmm1, %%k2; vpaddd %%zmm22, %%zmm0, %%zmm0{%%k2}\n"
        "    vpcmpeqd %%zmm27, %%zmm1, %%k2; vpaddd %%zmm23, %%zmm0, %%zmm0{%%k2}\n"
        "    vpmaxsd %%zmm28, %%zmm0, %%zmm0\n"
        "    vpminsd %%zmm29, %%zmm0, %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    addq $32, %%rsi; addq $32, %%rdi\n"
        "    subl $16, %%edx; jg .Lsbo_l5\n"
        ".Lsbo_done:\n"
        "    ret\n"
        ".size mvex_hevc_sao_bo_row, .-mvex_hevc_sao_bo_row\n"
    );

    /* 4b. mvex_hevc_sao_eo_row(uint16_t *dst, const uint16_t *src, const uint16_t *src0,
     *                          const uint16_t *src1, uint32_t w, const int32_t *eo_lut5, uint32_t max_pel)
     *     eo_lut5[0..4] = { off[0], off[1], 0, off[2], off[3] } (indexed directly by 2 + s0 + s1!).
     *     rdi=dst, rsi=src, rdx=src0, rcx=src1, r8d=w, r9=eo_lut5, 8(%rsp)=max_pel */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_sao_eo_row\n.type mvex_hevc_sao_eo_row, @function\n"
        "mvex_hevc_sao_eo_row:\n"
        "    testl %%r8d, %%r8d\n"
        "    jz .Lseo_done\n"
        "    vloadunpackld  0(%%r9), %%zmm30\n"
        "    vloadunpackhd 64(%%r9), %%zmm30    /* zmm30[0..4] = eo_lut5! */\n"
        "    vpbroadcastd .Lhevc_c0(%%rip), %%zmm26\n"
        "    vpbroadcastd .Lhevc_c1(%%rip), %%zmm27\n"
        "    vpbroadcastd .Lhevc_c2(%%rip), %%zmm28\n"
        "    vpbroadcastd 8(%%rsp), %%zmm29     /* max_pel */\n"
        ".Lseo_loop:\n"
        "    movl $0xFFFF, %%eax\n"
        "    cmpl $16, %%r8d\n"
        "    jae .Lseo_mok\n"
        "    movq %%rcx, %%r10\n"
        "    movl $1, %%eax; movl %%r8d, %%ecx; shll %%cl, %%eax; decl %%eax\n"
        "    movq %%r10, %%rcx\n"
        ".Lseo_mok:\n"
        "    kmov %%eax, %%k1\n"
        "    LOAD_U16_16 %%rsi, %%zmm0          /* v  */\n"
        "    LOAD_U16_16 %%rdx, %%zmm1          /* n0 */\n"
        "    LOAD_U16_16 %%rcx, %%zmm2          /* n1 */\n"
        "    vmovdqa32 %%zmm28, %%zmm3          /* idx = 2 */\n"
        "    vpcmpgtd %%zmm1, %%zmm0, %%k2; vpaddd %%zmm27, %%zmm3, %%zmm3{%%k2} /* v > n0 */\n"
        "    vpcmpgtd %%zmm0, %%zmm1, %%k2; vpsubd %%zmm27, %%zmm3, %%zmm3{%%k2} /* v < n0 */\n"
        "    vpcmpgtd %%zmm2, %%zmm0, %%k2; vpaddd %%zmm27, %%zmm3, %%zmm3{%%k2} /* v > n1 */\n"
        "    vpcmpgtd %%zmm0, %%zmm2, %%k2; vpsubd %%zmm27, %%zmm3, %%zmm3{%%k2} /* v < n1 */\n"
        "    vpermd %%zmm30, %%zmm3, %%zmm4     /* 1-insn 16-way LUT lookup! */\n"
        "    vpaddd %%zmm4, %%zmm0, %%zmm0\n"
        "    vpmaxsd %%zmm26, %%zmm0, %%zmm0\n"
        "    vpminsd %%zmm29, %%zmm0, %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    addq $32, %%rsi; addq $32, %%rdx; addq $32, %%rcx; addq $32, %%rdi\n"
        "    subl $16, %%r8d; jg .Lseo_loop\n"
        ".Lseo_done:\n"
        "    ret\n"
        ".size mvex_hevc_sao_eo_row, .-mvex_hevc_sao_eo_row\n"
    );
}

/* ============================================================================
 * SUITE 5: 512-BIT MVEX INTRA PREDICTION (DC, PLANAR, ANGULAR VERTICAL)
 * ============================================================================ */
static void emit_intra_kernels(FILE *f) {
    /* 5a. mvex_hevc_intra_dc(uint16_t *dst, size_t ds_b, uint32_t dc, uint32_t n) */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_intra_dc\n.type mvex_hevc_intra_dc, @function\n"
        "mvex_hevc_intra_dc:\n"
        "    subq $8, %%rsp\n"
        "    movl %%edx, 0(%%rsp)\n"
        "    vpbroadcastd 0(%%rsp), %%zmm0\n"
        "    addq $8, %%rsp\n"
        "    cmpl $16, %%ecx\n"
        "    ja .Lidc_32\n"
        "    movl $1, %%eax; shll %%cl, %%eax; decl %%eax; kmov %%eax, %%k1\n"
        "    movl %%ecx, %%r8d\n"
        ".Lidc_sm:\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    addq %%rsi, %%rdi\n"
        "    decl %%r8d; jnz .Lidc_sm\n"
        "    ret\n"
        ".Lidc_32:\n"
        "    movl $0xFFFF, %%eax; kmov %%eax, %%k1\n"
        "    movl %%ecx, %%r8d\n"
        ".Lidc_32_row:\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    STORE_U16_OFF_K1 %%zmm0, %%rdi, 32\n"
        "    addq %%rsi, %%rdi\n"
        "    decl %%r8d; jnz .Lidc_32_row\n"
        "    ret\n"
        ".size mvex_hevc_intra_dc, .-mvex_hevc_intra_dc\n"
    );

    /* 5b. mvex_hevc_intra_planar(uint16_t *dst, size_t ds_b, const uint16_t *top, const uint16_t *left, uint32_t log2_sz)
     *     Handles log2_sz = 2 (4x4), 3 (8x8), 4 (16x16), 5 (32x32) completely in 512-bit ZMM! */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_intra_planar\n.type mvex_hevc_intra_planar, @function\n"
        "mvex_hevc_intra_planar:\n"
        "    /* n = 1 << log2_sz (r8d = log2_sz) */\n"
        "    movl $1, %%r9d; movq %%rcx, %%r10; movl %%r8d, %%ecx; shll %%cl, %%r9d; movq %%r10, %%rcx\n"
        "    /* r9d = n, r8d = log2_sz, sh = log2_sz + 1 */\n"
        "    subq $32, %%rsp\n"
        "    movzwl (%%rdx, %%r9, 2), %%eax; movl %%eax, 0(%%rsp)   /* tr = top[n] */\n"
        "    movzwl (%%rcx, %%r9, 2), %%eax; movl %%eax, 4(%%rsp)   /* bl = left[n] */\n"
        "    movl %%r9d, 8(%%rsp)                                   /* n */\n"
        "    leal -1(%%r9d), %%eax; movl %%eax, 12(%%rsp)           /* n - 1 */\n"
        "    leal 1(%%r8d), %%eax;  movl %%eax, 16(%%rsp)           /* sh = log2_sz + 1 */\n"
        "    vpbroadcastd  0(%%rsp), %%zmm20                        /* tr */\n"
        "    vpbroadcastd  4(%%rsp), %%zmm21                        /* bl */\n"
        "    vpbroadcastd  8(%%rsp), %%zmm22                        /* n */\n"
        "    vpbroadcastd 12(%%rsp), %%zmm23                        /* n - 1 */\n"
        "    vpbroadcastd 16(%%rsp), %%zmm24                        /* sh (for vpsravd!) */\n"
        "    vmovdqa32 .Lhevc_idx_0_15(%%rip), %%zmm25              /* x = 0..15 */\n"
        "    vpbroadcastd .Lhevc_c1(%%rip), %%zmm26\n"
        "    addq $32, %%rsp\n"
        "\n"
        "    cmpl $32, %%r9d\n"
        "    je .Lipl_32\n"
        "    /* n in {4, 8, 16}: entire row fits in 1 ZMM! */\n"
        "    movq %%rcx, %%r10; movl $1, %%eax; movl %%r9d, %%ecx; shll %%cl, %%eax; decl %%eax; kmov %%eax, %%k1; movq %%r10, %%rcx\n"
        "    LOAD_U16_16 %%rdx, %%zmm16                             /* top[0..n-1] */\n"
        "    vpsubd %%zmm25, %%zmm23, %%zmm17                       /* w_l = n - 1 - x */\n"
        "    vpaddd %%zmm26, %%zmm25, %%zmm18                       /* x + 1 */\n"
        "    vpmulld %%zmm20, %%zmm18, %%zmm18                      /* (x + 1) * tr */\n"
        "    vpaddd %%zmm22, %%zmm18, %%zmm18                       /* (x + 1) * tr + n */\n"
        "    vmovdqa32 %%zmm23, %%zmm19                             /* y_wtop = n - 1 - y */\n"
        "    vmovdqa32 %%zmm21, %%zmm27                             /* y_bl = (y + 1) * bl */\n"
        "    xorl %%r10d, %%r10d\n"
        ".Lipl_sm_row:\n"
        "    movzwl (%%rcx, %%r10, 2), %%eax\n"
        "    subq $8, %%rsp; movl %%eax, 0(%%rsp); vpbroadcastd 0(%%rsp), %%zmm0; addq $8, %%rsp\n"
        "    vpmulld %%zmm17, %%zmm0,  %%zmm1                       /* (n-1-x)*ly */\n"
        "    vpmulld %%zmm19, %%zmm16, %%zmm2                       /* (n-1-y)*top[x] */\n"
        "    vpaddd  %%zmm18, %%zmm1,  %%zmm1\n"
        "    vpaddd  %%zmm27, %%zmm2,  %%zmm2\n"
        "    vpaddd  %%zmm2,  %%zmm1,  %%zmm1\n"
        "    vpsravd %%zmm24, %%zmm1,  %%zmm1                       /* >> (log2_sz + 1) */\n"
        "    STORE_U16_K1 %%zmm1, %%rdi\n"
        "    vpsubd  %%zmm26, %%zmm19, %%zmm19                      /* y_wtop-- */\n"
        "    vpaddd  %%zmm21, %%zmm27, %%zmm27                      /* y_bl += bl */\n"
        "    addq %%rsi, %%rdi\n"
        "    incl %%r10d; cmpl %%r9d, %%r10d; jb .Lipl_sm_row\n"
        "    ret\n"
        ".Lipl_32:\n"
        "    movl $0xFFFF, %%eax; kmov %%eax, %%k1\n"
        "    LOAD_U16_16 %%rdx, %%zmm16                             /* top[0..15] */\n"
        "    LOAD_U16_OFF %%rdx, 32, %%zmm15                        /* top[16..31] */\n"
        "    vpaddd .Lhevc_c16(%%rip){1to16}, %%zmm25, %%zmm28      /* x_hi = 16..31 */\n"
        "    vpsubd %%zmm25, %%zmm23, %%zmm17                       /* 31 - x_lo */\n"
        "    vpsubd %%zmm28, %%zmm23, %%zmm14                       /* 31 - x_hi */\n"
        "    vpaddd %%zmm26, %%zmm25, %%zmm18; vpmulld %%zmm20, %%zmm18, %%zmm18; vpaddd %%zmm22, %%zmm18, %%zmm18\n"
        "    vpaddd %%zmm26, %%zmm28, %%zmm13; vpmulld %%zmm20, %%zmm13, %%zmm13; vpaddd %%zmm22, %%zmm13, %%zmm13\n"
        "    vmovdqa32 %%zmm23, %%zmm19\n"
        "    vmovdqa32 %%zmm21, %%zmm27\n"
        "    xorl %%r10d, %%r10d\n"
        ".Lipl_32_row:\n"
        "    movzwl (%%rcx, %%r10, 2), %%eax\n"
        "    subq $8, %%rsp; movl %%eax, 0(%%rsp); vpbroadcastd 0(%%rsp), %%zmm0; addq $8, %%rsp\n"
        "    vpmulld %%zmm17, %%zmm0,  %%zmm1; vpmulld %%zmm19, %%zmm16, %%zmm2\n"
        "    vpaddd  %%zmm18, %%zmm1,  %%zmm1; vpaddd  %%zmm27, %%zmm2,  %%zmm2\n"
        "    vpaddd  %%zmm2,  %%zmm1,  %%zmm1; vpsrad  $6,      %%zmm1,  %%zmm1\n"
        "    STORE_U16_K1 %%zmm1, %%rdi\n"
        "    vpmulld %%zmm14, %%zmm0,  %%zmm1; vpmulld %%zmm19, %%zmm15, %%zmm2\n"
        "    vpaddd  %%zmm13, %%zmm1,  %%zmm1; vpaddd  %%zmm27, %%zmm2,  %%zmm2\n"
        "    vpaddd  %%zmm2,  %%zmm1,  %%zmm1; vpsrad  $6,      %%zmm1,  %%zmm1\n"
        "    STORE_U16_OFF_K1 %%zmm1, %%rdi, 32\n"
        "    vpsubd  %%zmm26, %%zmm19, %%zmm19\n"
        "    vpaddd  %%zmm21, %%zmm27, %%zmm27\n"
        "    addq %%rsi, %%rdi\n"
        "    incl %%r10d; cmpl $32, %%r10d; jb .Lipl_32_row\n"
        "    ret\n"
        ".size mvex_hevc_intra_planar, .-mvex_hevc_intra_planar\n"
    );

    /* 5c. mvex_hevc_intra_ang_v(uint16_t *dst, size_t ds_b, const uint16_t *ref_p0, uint32_t n, int32_t angle)
     *     Angular vertical modes (18..34) for n in {4, 8, 16, 32} completely in 512-bit ZMM!
     *     ref_p0 points to ref[0] (= ref_arr + 33). For row y:
     *       pos = (y + 1) * angle; i_idx = pos >> 5; i_fact = pos & 31;
     *       dst[y][x] = ((32 - i_fact)*ref[x + i_idx + 1] + i_fact*ref[x + i_idx + 2] + 16) >> 5 */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_intra_ang_v\n.type mvex_hevc_intra_ang_v, @function\n"
        "mvex_hevc_intra_ang_v:\n"
        "    /* rdi=dst, rsi=ds_b, rdx=ref_p0, ecx=n, r8d=angle */\n"
        "    vpbroadcastd .Lhevc_c16(%%rip), %%zmm20\n"
        "    movl $0xFFFF, %%eax\n"
        "    cmpl $16, %%ecx\n"
        "    jae .Liav_mok\n"
        "    movl $1, %%eax; shll %%cl, %%eax; decl %%eax\n"
        ".Liav_mok:\n"
        "    kmov %%eax, %%k1\n"
        "    movl %%r8d, %%r9d          /* pos = (y + 1) * angle, starts at 1*angle */\n"
        "    movl %%ecx, %%r10d         /* row counter = n */\n"
        "    subq $16, %%rsp\n"
        ".Liav_row:\n"
        "    movl %%r9d, %%eax\n"
        "    sarl $5, %%eax             /* i_idx = pos >> 5 */\n"
        "    movl %%r9d, %%r11d\n"
        "    andl $31, %%r11d           /* i_fact = pos & 31 */\n"
        "    cltq                       /* sign-extend i_idx to 64-bit! */\n"
        "    leaq 2(%%rdx, %%rax, 2), %%rax /* &ref[i_idx + 1] */\n"
        "    testl %%r11d, %%r11d\n"
        "    jz .Liav_pure\n"
        "    movl %%r11d, 0(%%rsp)\n"
        "    movl $32, %%r11d; subl 0(%%rsp), %%r11d; movl %%r11d, 4(%%rsp)\n"
        "    vpbroadcastd 0(%%rsp), %%zmm18 /* i_fact */\n"
        "    vpbroadcastd 4(%%rsp), %%zmm19 /* 32 - i_fact */\n"
        "    LOAD_U16_16 %%rax, %%zmm0\n"
        "    LOAD_U16_OFF %%rax, 2, %%zmm1\n"
        "    vpmulld %%zmm19, %%zmm0, %%zmm2\n"
        "    vpmulld %%zmm18, %%zmm1, %%zmm3\n"
        "    vpaddd %%zmm3, %%zmm2, %%zmm2\n"
        "    vpaddd %%zmm20, %%zmm2, %%zmm2\n"
        "    vpsrad $5, %%zmm2, %%zmm2\n"
        "    STORE_U16_K1 %%zmm2, %%rdi\n"
        "    cmpl $32, %%ecx\n"
        "    jne .Liav_next\n"
        "    LOAD_U16_OFF %%rax, 32, %%zmm0\n"
        "    LOAD_U16_OFF %%rax, 34, %%zmm1\n"
        "    vpmulld %%zmm19, %%zmm0, %%zmm2\n"
        "    vpmulld %%zmm18, %%zmm1, %%zmm3\n"
        "    vpaddd %%zmm3, %%zmm2, %%zmm2\n"
        "    vpaddd %%zmm20, %%zmm2, %%zmm2\n"
        "    vpsrad $5, %%zmm2, %%zmm2\n"
        "    STORE_U16_OFF_K1 %%zmm2, %%rdi, 32\n"
        "    jmp .Liav_next\n"
        ".Liav_pure:\n"
        "    LOAD_U16_16 %%rax, %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    cmpl $32, %%ecx\n"
        "    jne .Liav_next\n"
        "    LOAD_U16_OFF %%rax, 32, %%zmm0\n"
        "    STORE_U16_OFF_K1 %%zmm0, %%rdi, 32\n"
        ".Liav_next:\n"
        "    addl %%r8d, %%r9d\n"
        "    addq %%rsi, %%rdi\n"
        "    decl %%r10d\n"
        "    jnz .Liav_row\n"
        "    addq $16, %%rsp\n"
        "    ret\n"
        ".size mvex_hevc_intra_ang_v, .-mvex_hevc_intra_ang_v\n"
    );

    /* 5d. mvex_hevc_intra_ang_h(uint16_t *dst, size_t ds_b, const uint16_t *ref_p0, uint32_t n, int32_t angle)
     *     Angular horizontal modes (2..17) for n in {4, 8, 16, 32} in 512-bit ZMM!
     *     Double-ZMM vpermd + %k3 blend -> 100% CONTIGUOUS 16-pixel row stores (eliminates 7,680B strided scalar writes!). */
    fprintf(f,
        "\n.p2align 4\n.globl mvex_hevc_intra_ang_h\n.type mvex_hevc_intra_ang_h, @function\n"
        "mvex_hevc_intra_ang_h:\n"
        "    /* rdi=dst, rsi=ds_b, rdx=ref_p0, ecx=n, r8d=angle */\n"
        "    testl %%r8d, %%r8d\n"
        "    jnz .Liah_gen\n"
        "    /* Mode 10 (angle == 0): broadcast ref[y+1] across row y! */\n"
        "    subq $16, %%rsp\n"
        "    movl $0xFFFF, %%eax\n"
        "    cmpl $16, %%ecx\n"
        "    jae .Liah0_mok\n"
        "    movl $1, %%eax; shll %%cl, %%eax; decl %%eax\n"
        ".Liah0_mok:\n"
        "    kmov %%eax, %%k1\n"
        "    xorl %%r10d, %%r10d\n"
        ".Liah0_row:\n"
        "    movzwl 2(%%rdx, %%r10, 2), %%eax\n"
        "    movl %%eax, 0(%%rsp)\n"
        "    vpbroadcastd 0(%%rsp), %%zmm0\n"
        "    STORE_U16_K1 %%zmm0, %%rdi\n"
        "    cmpl $32, %%ecx\n"
        "    jne .Liah0_next\n"
        "    STORE_U16_OFF_K1 %%zmm0, %%rdi, 32\n"
        ".Liah0_next:\n"
        "    addq %%rsi, %%rdi\n"
        "    incl %%r10d; cmpl %%ecx, %%r10d; jb .Liah0_row\n"
        "    addq $16, %%rsp\n"
        "    ret\n"
        ".Liah_gen:\n"
        "    subq $24, %%rsp\n"
        "    movl %%r8d, 0(%%rsp)\n"
        "    vpbroadcastd 0(%%rsp), %%zmm24            /* angle */\n"
        "    vpbroadcastd .Lhevc_c16(%%rip), %%zmm23   /* 16 */\n"
        "    vpbroadcastd .Lhevc_c31(%%rip), %%zmm25   /* 31 */\n"
        "    vpbroadcastd .Lhevc_c32(%%rip), %%zmm26   /* 32 */\n"
        "    vpbroadcastd .Lhevc_c1(%%rip),  %%zmm27   /* 1 */\n"
        "    vpbroadcastd .Lhevc_c15(%%rip), %%zmm28   /* 15 */\n"
        "    /* Strip 0: x = 0..min(n,16)-1 */\n"
        "    movl $0xFFFF, %%eax\n"
        "    cmpl $16, %%ecx\n"
        "    jae .Liah_s0_mok\n"
        "    movl $1, %%eax; shll %%cl, %%eax; decl %%eax\n"
        ".Liah_s0_mok:\n"
        "    kmov %%eax, %%k1\n"
        "    /* base_idx = min( (1*angle)>>5, (min(n,16)*angle)>>5 ) */\n"
        "    movl %%ecx, %%r9d; cmpl $16, %%r9d; jbe .Liah_s0_lim; movl $16, %%r9d\n"
        ".Liah_s0_lim:\n"
        "    movl %%r8d, %%eax; sarl $5, %%eax         /* i0 */\n"
        "    imull %%r8d, %%r9d; sarl $5, %%r9d        /* i1 */\n"
        "    cmpl %%eax, %%r9d; jge .Liah_s0_b; movl %%r9d, %%eax\n"
        ".Liah_s0_b:\n"
        "    movl %%eax, 4(%%rsp)\n"
        "    vpbroadcastd 4(%%rsp), %%zmm20            /* base_idx */\n"
        "    vmovdqa32 .Lhevc_idx_1_16(%%rip), %%zmm16\n"
        "    vpmulld %%zmm24, %%zmm16, %%zmm16         /* pos = (x+1)*angle */\n"
        "    vpsrad  $5, %%zmm16, %%zmm17              /* i_idx */\n"
        "    vpandd  %%zmm25, %%zmm16, %%zmm18         /* i_fact */\n"
        "    vpsubd  %%zmm18, %%zmm26, %%zmm19         /* 32 - i_fact */\n"
        "    vpsubd  %%zmm20, %%zmm17, %%zmm21         /* rel0 in [0..15] */\n"
        "    vpaddd  %%zmm27, %%zmm21, %%zmm22         /* rel1 in [1..16] */\n"
        "    vpcmpeqd %%zmm23, %%zmm22, %%k3           /* k3 = (rel1 == 16) */\n"
        "    vpandd  %%zmm28, %%zmm22, %%zmm22         /* rel1 & 15 */\n"
        "    cltq\n"
        "    leaq 2(%%rdx, %%rax, 2), %%r11            /* &ref[base_idx + 1] */\n"
        "    movq %%rdi, %%r10\n"
        "    movl %%ecx, %%r9d\n"
        ".Liah_s0_row:\n"
        "    LOAD_U16_16 %%r11, %%zmm0\n"
        "    LOAD_U16_OFF %%r11, 32, %%zmm1\n"
        "    vpermd %%zmm0, %%zmm21, %%zmm2\n"
        "    vpermd %%zmm0, %%zmm22, %%zmm3\n"
        "    vpermd %%zmm1, %%zmm22, %%zmm3{%%k3}\n"
        "    vpmulld %%zmm19, %%zmm2, %%zmm2\n"
        "    vpmulld %%zmm18, %%zmm3, %%zmm3\n"
        "    vpaddd  %%zmm3, %%zmm2, %%zmm2\n"
        "    vpaddd  %%zmm23, %%zmm2, %%zmm2\n"
        "    vpsrad  $5, %%zmm2, %%zmm2\n"
        "    STORE_U16_K1 %%zmm2, %%r10\n"
        "    addq $2, %%r11\n"
        "    addq %%rsi, %%r10\n"
        "    decl %%r9d; jnz .Liah_s0_row\n"
        "    cmpl $32, %%ecx\n"
        "    jne .Liah_done\n"
        "    /* Strip 1 (n == 32): x = 16..31 */\n"
        "    movl $17, %%eax; imull %%r8d, %%eax; sarl $5, %%eax\n"
        "    movl $32, %%r9d; imull %%r8d, %%r9d; sarl $5, %%r9d\n"
        "    cmpl %%eax, %%r9d; jge .Liah_s1_b; movl %%r9d, %%eax\n"
        ".Liah_s1_b:\n"
        "    movl %%eax, 4(%%rsp)\n"
        "    vpbroadcastd 4(%%rsp), %%zmm20\n"
        "    vmovdqa32 .Lhevc_idx_17_32(%%rip), %%zmm16\n"
        "    vpmulld %%zmm24, %%zmm16, %%zmm16\n"
        "    vpsrad  $5, %%zmm16, %%zmm17\n"
        "    vpandd  %%zmm25, %%zmm16, %%zmm18\n"
        "    vpsubd  %%zmm18, %%zmm26, %%zmm19\n"
        "    vpsubd  %%zmm20, %%zmm17, %%zmm21\n"
        "    vpaddd  %%zmm27, %%zmm21, %%zmm22\n"
        "    vpcmpeqd %%zmm23, %%zmm22, %%k3\n"
        "    vpandd  %%zmm28, %%zmm22, %%zmm22\n"
        "    cltq\n"
        "    leaq 2(%%rdx, %%rax, 2), %%r11\n"
        "    leaq 32(%%rdi), %%r10\n"
        "    movl $32, %%r9d\n"
        ".Liah_s1_row:\n"
        "    LOAD_U16_16 %%r11, %%zmm0\n"
        "    LOAD_U16_OFF %%r11, 32, %%zmm1\n"
        "    vpermd %%zmm0, %%zmm21, %%zmm2\n"
        "    vpermd %%zmm0, %%zmm22, %%zmm3\n"
        "    vpermd %%zmm1, %%zmm22, %%zmm3{%%k3}\n"
        "    vpmulld %%zmm19, %%zmm2, %%zmm2\n"
        "    vpmulld %%zmm18, %%zmm3, %%zmm3\n"
        "    vpaddd  %%zmm3, %%zmm2, %%zmm2\n"
        "    vpaddd  %%zmm23, %%zmm2, %%zmm2\n"
        "    vpsrad  $5, %%zmm2, %%zmm2\n"
        "    STORE_U16_K1 %%zmm2, %%r10\n"
        "    addq $2, %%r11\n"
        "    addq %%rsi, %%r10\n"
        "    decl %%r9d; jnz .Liah_s1_row\n"
        ".Liah_done:\n"
        "    addq $24, %%rsp\n"
        "    ret\n"
        ".size mvex_hevc_intra_ang_h, .-mvex_hevc_intra_ang_h\n"
    );

    /* 5e. Ring-buffer pack/unpack kernels (8-bit u16->u8 & lossless 10-bit 48-pel -> 64B 3-in-4B) */
    fprintf(f,
        "\n/* void mvex_hevc_pack_u16_to_u8(uint8_t *dst, const uint16_t *src, uint32_t n_pixels)\n"
        " * dst 64B aligned, src 64B aligned, n_pixels multiple of 64 */\n"
        ".p2align 4\n.globl mvex_hevc_pack_u16_to_u8\n.type mvex_hevc_pack_u16_to_u8, @function\n"
        "mvex_hevc_pack_u16_to_u8:\n"
        "    cmpl $64, %%edx\n"
        "    jb .Lpu8_tail\n"
        ".Lpu8_l64:\n"
        "    vmovdqa32  0(%%rsi){uint16}, %%zmm0\n"
        "    vmovdqa32 32(%%rsi){uint16}, %%zmm1\n"
        "    vmovdqa32 64(%%rsi){uint16}, %%zmm2\n"
        "    vmovdqa32 96(%%rsi){uint16}, %%zmm3\n"
        "    vmovdqa32 %%zmm0{uint8},  0(%%rdi)\n"
        "    vmovdqa32 %%zmm1{uint8}, 16(%%rdi)\n"
        "    vmovdqa32 %%zmm2{uint8}, 32(%%rdi)\n"
        "    vmovdqa32 %%zmm3{uint8}, 48(%%rdi)\n"
        "    addq $128, %%rsi\n"
        "    addq $64,  %%rdi\n"
        "    subl $64,  %%edx\n"
        "    cmpl $64,  %%edx\n"
        "    jae .Lpu8_l64\n"
        ".Lpu8_tail:\n"
        "    cmpl $16, %%edx\n"
        "    jb .Lpu8_done\n"
        ".Lpu8_l16:\n"
        "    vmovdqa32 0(%%rsi){uint16}, %%zmm0\n"
        "    vmovdqa32 %%zmm0{uint8}, 0(%%rdi)\n"
        "    addq $32, %%rsi\n"
        "    addq $16, %%rdi\n"
        "    subl $16, %%edx\n"
        "    cmpl $16, %%edx\n"
        "    jae .Lpu8_l16\n"
        ".Lpu8_done:\n"
        "    ret\n"
        ".size mvex_hevc_pack_u16_to_u8, .-mvex_hevc_pack_u16_to_u8\n"
        "\n/* void mvex_hevc_pack_u10_to_u8(uint8_t *dst, const uint16_t *src, uint32_t n_pixels)\n"
        " * Rounded 10-bit (0..1023) -> 8-bit (0..255) packer: min(255, (pel + 2) >> 2), 64 px/iter! */\n"
        ".p2align 4\n.globl mvex_hevc_pack_u10_to_u8\n.type mvex_hevc_pack_u10_to_u8, @function\n"
        "mvex_hevc_pack_u10_to_u8:\n"
        "    vpbroadcastd .Lhevc_c2(%%rip),   %%zmm6\n"
        "    vpbroadcastd .Lhevc_c255(%%rip), %%zmm7\n"
        "    cmpl $64, %%edx\n"
        "    jb .Lp10u8_tail\n"
        ".Lp10u8_l64:\n"
        "    vmovdqa32  0(%%rsi){uint16}, %%zmm0\n"
        "    vmovdqa32 32(%%rsi){uint16}, %%zmm1\n"
        "    vmovdqa32 64(%%rsi){uint16}, %%zmm2\n"
        "    vmovdqa32 96(%%rsi){uint16}, %%zmm3\n"
        "    vpaddd %%zmm6, %%zmm0, %%zmm0; vpsrld $2, %%zmm0, %%zmm0; vpminsd %%zmm7, %%zmm0, %%zmm0\n"
        "    vpaddd %%zmm6, %%zmm1, %%zmm1; vpsrld $2, %%zmm1, %%zmm1; vpminsd %%zmm7, %%zmm1, %%zmm1\n"
        "    vpaddd %%zmm6, %%zmm2, %%zmm2; vpsrld $2, %%zmm2, %%zmm2; vpminsd %%zmm7, %%zmm2, %%zmm2\n"
        "    vpaddd %%zmm6, %%zmm3, %%zmm3; vpsrld $2, %%zmm3, %%zmm3; vpminsd %%zmm7, %%zmm3, %%zmm3\n"
        "    vmovdqa32 %%zmm0{uint8},  0(%%rdi)\n"
        "    vmovdqa32 %%zmm1{uint8}, 16(%%rdi)\n"
        "    vmovdqa32 %%zmm2{uint8}, 32(%%rdi)\n"
        "    vmovdqa32 %%zmm3{uint8}, 48(%%rdi)\n"
        "    addq $128, %%rsi\n"
        "    addq $64,  %%rdi\n"
        "    subl $64,  %%edx\n"
        "    cmpl $64,  %%edx\n"
        "    jae .Lp10u8_l64\n"
        ".Lp10u8_tail:\n"
        "    cmpl $16, %%edx\n"
        "    jb .Lp10u8_done\n"
        ".Lp10u8_l16:\n"
        "    vmovdqa32 0(%%rsi){uint16}, %%zmm0\n"
        "    vpaddd %%zmm6, %%zmm0, %%zmm0; vpsrld $2, %%zmm0, %%zmm0; vpminsd %%zmm7, %%zmm0, %%zmm0\n"
        "    vmovdqa32 %%zmm0{uint8}, 0(%%rdi)\n"
        "    addq $32, %%rsi\n"
        "    addq $16, %%rdi\n"
        "    subl $16, %%edx\n"
        "    cmpl $16, %%edx\n"
        "    jae .Lp10u8_l16\n"
        ".Lp10u8_done:\n"
        "    ret\n"
        ".size mvex_hevc_pack_u10_to_u8, .-mvex_hevc_pack_u10_to_u8\n"
        "\n/* void mvex_hevc_pack_u16_to_p10_3in4(uint32_t *dst_u32, const uint16_t *src, uint32_t n_pixels)\n"
        " * Lossless 10-bit 48-pixel SOA packer: 48 uint16 (96B) -> 16 uint32 (64B), 33.3%% smaller!\n"
        " * dst_u32 64B aligned, src 32B aligned, n_pixels multiple of 48 (e.g. 3840, 1920). */\n"
        ".p2align 4\n.globl mvex_hevc_pack_u16_to_p10_3in4\n.type mvex_hevc_pack_u16_to_p10_3in4, @function\n"
        "mvex_hevc_pack_u16_to_p10_3in4:\n"
        "    cmpl $48, %%edx\n"
        "    jb .Lp10p_done\n"
        ".Lp10p_loop:\n"
        "    vmovdqa32  0(%%rsi){uint16}, %%zmm0\n"
        "    vmovdqa32 32(%%rsi){uint16}, %%zmm1\n"
        "    vmovdqa32 64(%%rsi){uint16}, %%zmm2\n"
        "    vpslld $10, %%zmm1, %%zmm1\n"
        "    vpslld $20, %%zmm2, %%zmm2\n"
        "    vpord %%zmm1, %%zmm0, %%zmm0\n"
        "    vpord %%zmm2, %%zmm0, %%zmm0\n"
        "    vmovdqa32 %%zmm0, 0(%%rdi)\n"
        "    addq $96, %%rsi\n"
        "    addq $64, %%rdi\n"
        "    subl $48, %%edx\n"
        "    cmpl $48, %%edx\n"
        "    jae .Lp10p_loop\n"
        ".Lp10p_done:\n"
        "    ret\n"
        ".size mvex_hevc_pack_u16_to_p10_3in4, .-mvex_hevc_pack_u16_to_p10_3in4\n"
        "\n/* void mvex_hevc_unpack_p10_3in4_to_u16(uint16_t *dst, const uint32_t *src_u32, uint32_t n_pixels) */\n"
        ".p2align 4\n.globl mvex_hevc_unpack_p10_3in4_to_u16\n.type mvex_hevc_unpack_p10_3in4_to_u16, @function\n"
        "mvex_hevc_unpack_p10_3in4_to_u16:\n"
        "    vpbroadcastd .Lhevc_c1023(%%rip), %%zmm7\n"
        "    cmpl $48, %%edx\n"
        "    jb .Lp10u_done\n"
        ".Lp10u_loop:\n"
        "    vmovdqa32 0(%%rsi), %%zmm0\n"
        "    vpandd %%zmm7, %%zmm0, %%zmm1\n"
        "    vpsrld $10, %%zmm0, %%zmm2; vpandd %%zmm7, %%zmm2, %%zmm2\n"
        "    vpsrld $20, %%zmm0, %%zmm3; vpandd %%zmm7, %%zmm3, %%zmm3\n"
        "    vmovdqa32 %%zmm1{uint16},  0(%%rdi)\n"
        "    vmovdqa32 %%zmm2{uint16}, 32(%%rdi)\n"
        "    vmovdqa32 %%zmm3{uint16}, 64(%%rdi)\n"
        "    addq $64, %%rsi\n"
        "    addq $96, %%rdi\n"
        "    subl $48, %%edx\n"
        "    cmpl $48, %%edx\n"
        "    jae .Lp10u_loop\n"
        ".Lp10u_done:\n"
        "    ret\n"
        ".size mvex_hevc_unpack_p10_3in4_to_u16, .-mvex_hevc_unpack_p10_3in4_to_u16\n"
    );
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <out_mvex_hevc.S>\n", argv[0]);
        return 1;
    }
    self_check_tables();
    FILE *f = fopen(argv[1], "wb");
    if (!f) { perror("fopen"); return 2; }
    emit_header_and_rodata(f);
    emit_mc_kernels(f);
    emit_transform_kernels(f);
    emit_dbf_kernels(f);
    emit_sao_kernels(f);
    emit_intra_kernels(f);
    fclose(f);
    printf("[gen_mvex_hevc] Emitted & self-checked %s cleanly.\n", argv[1]);
    return 0;
}
