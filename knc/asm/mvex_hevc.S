/*
 * knc/asm/mvex_hevc.S -- Pure 512-bit KNC MVEX-ASM ITU-T H.265 HEVC DSP Suite.
 * Auto-generated & mathematically self-checked by tools/gen_mvex_hevc.c.
 * ZERO x87, ZERO SSE/AVX, ZERO CMOV, ZERO scalar floats.
 */
.section .note.GNU-stack,"",@progbits

.section .rodata
.balign 64
.Lhevc_c0:        .long 0
.Lhevc_c1:        .long 1
.Lhevc_c2:        .long 2
.Lhevc_c4:        .long 4
.Lhevc_c8:        .long 8
.Lhevc_c16:       .long 16
.Lhevc_c32:       .long 32
.Lhevc_c64:       .long 64
.Lhevc_c31:       .long 31
.Lhevc_c255:      .long 255
.Lhevc_c1023:     .long 1023
.Lhevc_cm32768:   .long -32768
.Lhevc_c32767:    .long 32767
.Lhevc_c9:        .long 9
.Lhevc_c3:        .long 3
.Lhevc_c10:       .long 10
.Lhevc_c5:        .long 5
.Lhevc_c15:       .long 15

.balign 64
.Lhevc_idx_0_15:   .long 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
.Lhevc_idx_1_16:   .long 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16
.Lhevc_idx_17_32:  .long 17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32
.Lhevc_idx_rep2_uv:.long 0,0,1,1,2,2,3,3, 4,4,5,5,6,6,7,7
.Lhevc_idx_t4x4:   .long 0,4,8,12, 1,5,9,13, 2,6,10,14, 3,7,11,15
.Lhevc_idx_rev16:  .long 15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0
.Lhevc_idx_rev8:   .long 7,6,5,4,3,2,1,0, 15,14,13,12,11,10,9,8
.Lhevc_idx_q03:    .long 0,0,0,0, 1,1,1,1, 2,2,2,2, 3,3,3,3
.Lhevc_idx_hi2lo8: .long 8,9,10,11,12,13,14,15, 0,1,2,3,4,5,6,7
.Lhevc_idx_lo8rev: .long 0,1,2,3,4,5,6,7, 7,6,5,4,3,2,1,0
.Lhevc_idx_hi8rev: .long 8,9,10,11,12,13,14,15, 15,14,13,12,11,10,9,8
.Lhevc_idx_dbl_lo: .long 0,1,2,3,4,5,6,7, 0,1,2,3,4,5,6,7
.Lhevc_idx_dbl_hi: .long 8,9,10,11,12,13,14,15, 8,9,10,11,12,13,14,15
.Lhevc_idx_tr4_0:  .long 0,4,8,12, 1,5,9,13, 2,6,10,14, 3,7,11,15

.balign 64
.Lhevc_dst4_v:
    .long 29,29,29,29,55,55,55,55,74,74,74,74,84,84,84,84
    .long 74,74,74,74,74,74,74,74,0,0,0,0,-74,-74,-74,-74
    .long 84,84,84,84,-29,-29,-29,-29,-74,-74,-74,-74,55,55,55,55
    .long 55,55,55,55,-84,-84,-84,-84,74,74,74,74,-29,-29,-29,-29
.Lhevc_dst4_h:
    .long 29,55,74,84,29,55,74,84,29,55,74,84,29,55,74,84
    .long 74,74,0,-74,74,74,0,-74,74,74,0,-74,74,74,0,-74
    .long 84,-29,-74,55,84,-29,-74,55,84,-29,-74,55,84,-29,-74,55
    .long 55,-84,74,-29,55,-84,74,-29,55,-84,74,-29,55,-84,74,-29
.Lhevc_dct4_v:
    .long 64,64,64,64,64,64,64,64,64,64,64,64,64,64,64,64
    .long 83,83,83,83,36,36,36,36,-36,-36,-36,-36,-83,-83,-83,-83
    .long 64,64,64,64,-64,-64,-64,-64,-64,-64,-64,-64,64,64,64,64
    .long 36,36,36,36,-83,-83,-83,-83,83,83,83,83,-36,-36,-36,-36
.Lhevc_dct4_h:
    .long 64,64,64,64,64,64,64,64,64,64,64,64,64,64,64,64
    .long 83,36,-36,-83,83,36,-36,-83,83,36,-36,-83,83,36,-36,-83
    .long 64,-64,-64,64,64,-64,-64,64,64,-64,-64,64,64,-64,-64,64
    .long 36,-83,83,-36,36,-83,83,-36,36,-83,83,-36,36,-83,83,-36
.Lhevc_dct8_h_pairs:
    .long 64,64,64,64,89,75,50,18,64,64,64,64,89,75,50,18
    .long 83,36,-36,-83,75,-18,-89,-50,83,36,-36,-83,75,-18,-89,-50
    .long 64,-64,-64,64,50,-89,18,75,64,-64,-64,64,50,-89,18,75
    .long 36,-83,83,-36,18,-50,75,-89,36,-83,83,-36,18,-50,75,-89
.Lhevc_dct8_scalar:
    .long 64,64,64,64
    .long 89,75,50,18
    .long 83,36,-36,-83
    .long 75,-18,-89,-50
    .long 64,-64,-64,64
    .long 50,-89,18,75
    .long 36,-83,83,-36
    .long 18,-50,75,-89
.balign 64
.Lhevc_dct16_h_pairs:
    .long 64,64,64,64,64,64,64,64,90,87,80,70,57,43,25,9
    .long 89,75,50,18,-18,-50,-75,-89,87,57,9,-43,-80,-90,-70,-25
    .long 83,36,-36,-83,-83,-36,36,83,80,9,-70,-87,-25,57,90,43
    .long 75,-18,-89,-50,50,89,18,-75,70,-43,-87,9,90,25,-80,-57
    .long 64,-64,-64,64,64,-64,-64,64,57,-80,-25,90,-9,-87,43,70
    .long 50,-89,18,75,-75,-18,89,-50,43,-90,57,25,-87,70,9,-80
    .long 36,-83,83,-36,-36,83,-83,36,25,-70,90,-80,43,9,-57,87
    .long 18,-50,75,-89,89,-75,50,-18,9,-25,43,-57,70,-80,87,-90
.balign 64
.Lhevc_dct32_half:
    .long 64,64,64,64,64,64,64,64,64,64,64,64,64,64,64,64
    .long 90,90,88,85,82,78,73,67,61,54,46,38,31,22,13,4
    .long 90,87,80,70,57,43,25,9,-9,-25,-43,-57,-70,-80,-87,-90
    .long 90,82,67,46,22,-4,-31,-54,-73,-85,-90,-88,-78,-61,-38,-13
    .long 89,75,50,18,-18,-50,-75,-89,-89,-75,-50,-18,18,50,75,89
    .long 88,67,31,-13,-54,-82,-90,-78,-46,-4,38,73,90,85,61,22
    .long 87,57,9,-43,-80,-90,-70,-25,25,70,90,80,43,-9,-57,-87
    .long 85,46,-13,-67,-90,-73,-22,38,82,88,54,-4,-61,-90,-78,-31
    .long 83,36,-36,-83,-83,-36,36,83,83,36,-36,-83,-83,-36,36,83
    .long 82,22,-54,-90,-61,13,78,85,31,-46,-90,-67,4,73,88,38
    .long 80,9,-70,-87,-25,57,90,43,-43,-90,-57,25,87,70,-9,-80
    .long 78,-4,-82,-73,13,85,67,-22,-88,-61,31,90,54,-38,-90,-46
    .long 75,-18,-89,-50,50,89,18,-75,-75,18,89,50,-50,-89,-18,75
    .long 73,-31,-90,-22,78,67,-38,-90,-13,82,61,-46,-88,-4,85,54
    .long 70,-43,-87,9,90,25,-80,-57,57,80,-25,-90,-9,87,43,-70
    .long 67,-54,-78,38,85,-22,-90,4,90,13,-88,-31,82,46,-73,-61
    .long 64,-64,-64,64,64,-64,-64,64,64,-64,-64,64,64,-64,-64,64
    .long 61,-73,-46,82,31,-88,-13,90,-4,-90,22,85,-38,-78,54,67
    .long 57,-80,-25,90,-9,-87,43,70,-70,-43,87,9,-90,25,80,-57
    .long 54,-85,-4,88,-46,-61,82,13,-90,38,67,-78,-22,90,-31,-73
    .long 50,-89,18,75,-75,-18,89,-50,-50,89,-18,-75,75,18,-89,50
    .long 46,-90,38,54,-90,31,61,-88,22,67,-85,13,73,-82,4,78
    .long 43,-90,57,25,-87,70,9,-80,80,-9,-70,87,-25,-57,90,-43
    .long 38,-88,73,-4,-67,90,-46,-31,85,-78,13,61,-90,54,22,-82
    .long 36,-83,83,-36,-36,83,-83,36,36,-83,83,-36,-36,83,-83,36
    .long 31,-78,90,-61,4,54,-88,82,-38,-22,73,-90,67,-13,-46,85
    .long 25,-70,90,-80,43,9,-57,87,-87,57,-9,-43,80,-90,70,-25
    .long 22,-61,85,-90,73,-38,-4,46,-78,90,-82,54,-13,-31,67,-88
    .long 18,-50,75,-89,89,-75,50,-18,-18,50,-75,89,-89,75,-50,18
    .long 13,-38,61,-78,88,-90,85,-73,54,-31,4,22,-46,67,-82,90
    .long 9,-25,43,-57,70,-80,87,-90,90,-87,80,-70,57,-43,25,-9
    .long 4,-13,22,-31,38,-46,54,-61,67,-73,78,-82,85,-88,90,-90

.macro LOAD_U16_16 reg, z_dst
    vloadunpackld  0(\reg){uint16}, \z_dst
    vloadunpackhd 64(\reg){uint16}, \z_dst
.endm
.macro LOAD_U16_OFF reg, off, z_dst
    vloadunpackld (\off)(\reg){uint16}, \z_dst
    vloadunpackhd (\off + 64)(\reg){uint16}, \z_dst
.endm
.macro STORE_U16_K1 z_src, reg
    vpackstoreld \z_src{uint16},  0(\reg){%k1}
    vpackstorehd \z_src{uint16}, 64(\reg){%k1}
.endm
.macro STORE_U16_OFF_K1 z_src, reg, off
    vpackstoreld \z_src{uint16}, (\off)(\reg){%k1}
    vpackstorehd \z_src{uint16}, (\off + 64)(\reg){%k1}
.endm

.text

/* void mvex_hevc_mc_copy(uint16_t *dst, size_t ds_b, const uint16_t *src, size_t ss_b, uint32_t w, uint32_t h) */
.p2align 4
.globl mvex_hevc_mc_copy
.type mvex_hevc_mc_copy, @function
mvex_hevc_mc_copy:
    cmpl $16, %r8d
    ja .Lmcc_wide
    movq %rcx, %r10
    movl $1, %eax
    movl %r8d, %ecx
    shll %cl, %eax
    decl %eax
    kmov %eax, %k1
    movq %r10, %rcx
.Lmcc_small_row:
    LOAD_U16_16 %rdx, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rcx, %rdx
    addq %rsi, %rdi
    decl %r9d
    jnz .Lmcc_small_row
    ret
.Lmcc_wide:
    movl $0xFFFF, %eax
    kmov %eax, %k1
    /* Compute tail mask in %k2 if w & 15 != 0 (e.g. w=24 -> 16+8, w=12 handled above) */
    movl %r8d, %r11d
    andl $15, %r11d
    movq %rcx, %r10
    movl $1, %eax
    movl %r11d, %ecx
    shll %cl, %eax
    decl %eax
    kmov %eax, %k2
    movq %r10, %rcx
.Lmcc_wide_row:
    movq %rdx, %r10
    movq %rdi, %rax
    movl %r8d, %r11d
.Lmcc_wide_col:
    cmpl $16, %r11d
    jb .Lmcc_wide_tail
    LOAD_U16_16 %r10, %zmm0
    STORE_U16_K1 %zmm0, %rax
    addq $32, %r10
    addq $32, %rax
    subl $16, %r11d
    jnz .Lmcc_wide_col
    jmp .Lmcc_wide_next
.Lmcc_wide_tail:
    LOAD_U16_16 %r10, %zmm0
    vpackstoreld %zmm0{uint16},  0(%rax){%k2}
    vpackstorehd %zmm0{uint16}, 64(%rax){%k2}
.Lmcc_wide_next:
    addq %rcx, %rdx
    addq %rsi, %rdi
    decl %r9d
    jnz .Lmcc_wide_row
    ret
.size mvex_hevc_mc_copy, .-mvex_hevc_mc_copy

.macro HEVC_H8_RAW z_lo, z_hi, z_out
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
.endm
.macro HEVC_V8_RAW r0, r1, r2, r3, r4, r5, r6, r7, z_out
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
    vpaddd  %zmm4, %zmm3, \z_out
.endm
.macro HEVC_H4_RAW z_lo, z_hi, z_out
    vpmulld %zmm24, \z_lo, %zmm3
    valignd $1, \z_lo, \z_hi, %zmm2
    vpmulld %zmm25, %zmm2, %zmm4
    valignd $2, \z_lo, \z_hi, %zmm2
    vpmulld %zmm26, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3
    valignd $3, \z_lo, \z_hi, %zmm2
    vpmulld %zmm27, %zmm2, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4
    vpaddd  %zmm4, %zmm3, \z_out
.endm
.macro HEVC_V4_RAW r0, r1, r2, r3, z_out
    vpmulld %zmm16, \r0, %zmm3
    vpmulld %zmm17, \r1, %zmm4
    vpmulld %zmm18, \r2, %zmm5
    vpaddd  %zmm5, %zmm3, %zmm3
    vpmulld %zmm19, \r3, %zmm5
    vpaddd  %zmm5, %zmm4, %zmm4
    vpaddd  %zmm4, %zmm3, \z_out
.endm

.p2align 4
.globl mvex_hevc_qpel_h_uni
.type mvex_hevc_qpel_h_uni, @function
mvex_hevc_qpel_h_uni:
    movq 8(%rsp), %rax
    vpbroadcastd  0(%rax), %zmm24
    vpbroadcastd  4(%rax), %zmm25
    vpbroadcastd  8(%rax), %zmm26
    vpbroadcastd 12(%rax), %zmm27
    vpbroadcastd 16(%rax), %zmm28
    vpbroadcastd 20(%rax), %zmm29
    vpbroadcastd 24(%rax), %zmm30
    vpbroadcastd 28(%rax), %zmm31
    vpbroadcastd .Lhevc_c32(%rip), %zmm6
    vpbroadcastd .Lhevc_c0(%rip),  %zmm7
    vpbroadcastd 16(%rsp), %zmm16   /* max_pel (255 or 1023) */

    cmpl $8, %r8d
    ja .Lqh_wide
    /* w <= 8 (4 or 8): all w+7 <= 15 pixels fit in ONE 16-lane load! */
    movq %rcx, %r10
    movl $1, %eax
    movl %r8d, %ecx
    shll %cl, %eax
    decl %eax
    kmov %eax, %k1
    movq %r10, %rcx
.Lqh_sm_row:
    LOAD_U16_16 %rdx, %zmm0
    HEVC_H8_RAW %zmm0, %zmm0, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $6, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpminsd %zmm16, %zmm3, %zmm3
    STORE_U16_K1 %zmm3, %rdi
    addq %rcx, %rdx
    addq %rsi, %rdi
    decl %r9d
    jnz .Lqh_sm_row
    ret
.Lqh_wide:
    /* w in {12, 16, 24, 32, 48, 64}: 16-lane chunks + optional tail mask in %k2 */
    movl $0xFFFF, %eax
    kmov %eax, %k1
    movl %r8d, %r11d
    andl $15, %r11d
    movq %rcx, %r10
    movl $1, %eax
    movl %r11d, %ecx
    shll %cl, %eax
    decl %eax
    kmov %eax, %k2
    movq %r10, %rcx
.Lqh_w_row:
    movq %rdx, %r10
    movq %rdi, %rax
    movl %r8d, %r11d
    LOAD_U16_16 %r10, %zmm0
.Lqh_w_col:
    LOAD_U16_OFF %r10, 32, %zmm1
    HEVC_H8_RAW %zmm0, %zmm1, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $6, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpminsd %zmm16, %zmm3, %zmm3
    cmpl $16, %r11d
    jb .Lqh_w_tail
    STORE_U16_K1 %zmm3, %rax
    vmovdqa32 %zmm1, %zmm0
    addq $32, %r10
    addq $32, %rax
    subl $16, %r11d
    jnz .Lqh_w_col
    jmp .Lqh_w_next
.Lqh_w_tail:
    vpackstoreld %zmm3{uint16},  0(%rax){%k2}
    vpackstorehd %zmm3{uint16}, 64(%rax){%k2}
.Lqh_w_next:
    addq %rcx, %rdx
    addq %rsi, %rdi
    decl %r9d
    jnz .Lqh_w_row
    ret
.size mvex_hevc_qpel_h_uni, .-mvex_hevc_qpel_h_uni

.macro HEVC_QV_STEP r0, r1, r2, r3, r4, r5, r6, r_new
    LOAD_U16_16 %r10, \r_new
    addq %rcx, %r10
    HEVC_V8_RAW \r0, \r1, \r2, \r3, \r4, \r5, \r6, \r_new, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $6, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpminsd %zmm24, %zmm3, %zmm3
    STORE_U16_K1 %zmm3, %r11
    addq %rsi, %r11
.endm

.p2align 4
.globl mvex_hevc_qpel_v_uni
.type mvex_hevc_qpel_v_uni, @function
mvex_hevc_qpel_v_uni:
    movq 8(%rsp), %rax
    vpbroadcastd  0(%rax), %zmm16
    vpbroadcastd  4(%rax), %zmm17
    vpbroadcastd  8(%rax), %zmm18
    vpbroadcastd 12(%rax), %zmm19
    vpbroadcastd 16(%rax), %zmm20
    vpbroadcastd 20(%rax), %zmm21
    vpbroadcastd 24(%rax), %zmm22
    vpbroadcastd 28(%rax), %zmm23
    vpbroadcastd .Lhevc_c32(%rip), %zmm6
    vpbroadcastd .Lhevc_c0(%rip),  %zmm7
    vpbroadcastd 16(%rsp), %zmm24   /* max_pel */
.Lqv_strip:
    movl $0xFFFF, %eax
    cmpl $16, %r8d
    jae .Lqv_m_ok
    movq %rcx, %r10
    movl $1, %eax
    movl %r8d, %ecx
    shll %cl, %eax
    decl %eax
    movq %r10, %rcx
.Lqv_m_ok:
    kmov %eax, %k1
    movq %rdx, %r10
    movq %rdi, %r11
    movl %r9d, %eax
    LOAD_U16_16 %r10, %zmm8;  addq %rcx, %r10
    LOAD_U16_16 %r10, %zmm9;  addq %rcx, %r10
    LOAD_U16_16 %r10, %zmm10; addq %rcx, %r10
    LOAD_U16_16 %r10, %zmm11; addq %rcx, %r10
    LOAD_U16_16 %r10, %zmm12; addq %rcx, %r10
    LOAD_U16_16 %r10, %zmm13; addq %rcx, %r10
    LOAD_U16_16 %r10, %zmm14; addq %rcx, %r10
    cmpl $8, %eax
    jb .Lqv_tail
.Lqv_r8:
    HEVC_QV_STEP %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15
    HEVC_QV_STEP %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8
    HEVC_QV_STEP %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9
    HEVC_QV_STEP %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10
    HEVC_QV_STEP %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11
    HEVC_QV_STEP %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12
    HEVC_QV_STEP %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13
    HEVC_QV_STEP %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14
    subl $8, %eax
    cmpl $8, %eax
    jae .Lqv_r8
.Lqv_tail:
    testl %eax, %eax
    jz .Lqv_next_strip
    /* Tail 1..7 rows (in HEVC always 4, but handle exact count cleanly via 4+tail) */
    HEVC_QV_STEP %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15
    decl %eax; jz .Lqv_next_strip
    HEVC_QV_STEP %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8
    decl %eax; jz .Lqv_next_strip
    HEVC_QV_STEP %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9
    decl %eax; jz .Lqv_next_strip
    HEVC_QV_STEP %zmm11, %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10
    decl %eax; jz .Lqv_next_strip
    HEVC_QV_STEP %zmm12, %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11
    decl %eax; jz .Lqv_next_strip
    HEVC_QV_STEP %zmm13, %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12
    decl %eax; jz .Lqv_next_strip
    HEVC_QV_STEP %zmm14, %zmm15, %zmm8,  %zmm9,  %zmm10, %zmm11, %zmm12, %zmm13
.Lqv_next_strip:
    addq $32, %rdx
    addq $32, %rdi
    subl $16, %r8d
    jg .Lqv_strip
    ret
.size mvex_hevc_qpel_v_uni, .-mvex_hevc_qpel_v_uni

.macro HEVC_QHV8_HROW z_dst
    LOAD_U16_16 %r10, %zmm0
    LOAD_U16_OFF %r10, 32, %zmm1
    addq %rcx, %r10
    HEVC_H8_RAW %zmm0, %zmm1, \z_dst
.endm
.macro HEVC_QHV8_HROW_SM z_dst
    LOAD_U16_16 %r10, %zmm0
    addq %rcx, %r10
    HEVC_H8_RAW %zmm0, %zmm0, \z_dst
.endm
.macro HEVC_QHV8_STEP r0, r1, r2, r3, r4, r5, r6, r_new
    HEVC_QHV8_HROW \r_new
    HEVC_V8_RAW \r0, \r1, \r2, \r3, \r4, \r5, \r6, \r_new, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $12, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpbroadcastd .Lhevc_c255(%rip), %zmm2
    vpminsd %zmm2, %zmm3, %zmm3
    STORE_U16_K1 %zmm3, %r11
    addq %rsi, %r11
.endm
.macro HEVC_QHV8_STEP_SM r0, r1, r2, r3, r4, r5, r6, r_new
    HEVC_QHV8_HROW_SM \r_new
    HEVC_V8_RAW \r0, \r1, \r2, \r3, \r4, \r5, \r6, \r_new, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $12, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpbroadcastd .Lhevc_c255(%rip), %zmm2
    vpminsd %zmm2, %zmm3, %zmm3
    STORE_U16_K1 %zmm3, %r11
    addq %rsi, %r11
.endm

.macro HEVC_QHV10_HROW z_dst
    LOAD_U16_16 %r10, %zmm0
    LOAD_U16_OFF %r10, 32, %zmm1
    addq %rcx, %r10
    HEVC_H8_RAW %zmm0, %zmm1, \z_dst
    vpsrad $2, \z_dst, \z_dst
.endm
.macro HEVC_QHV10_HROW_SM z_dst
    LOAD_U16_16 %r10, %zmm0
    addq %rcx, %r10
    HEVC_H8_RAW %zmm0, %zmm0, \z_dst
    vpsrad $2, \z_dst, \z_dst
.endm
.macro HEVC_QHV10_STEP r0, r1, r2, r3, r4, r5, r6, r_new
    HEVC_QHV10_HROW \r_new
    HEVC_V8_RAW \r0, \r1, \r2, \r3, \r4, \r5, \r6, \r_new, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $10, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpbroadcastd .Lhevc_c1023(%rip), %zmm2
    vpminsd %zmm2, %zmm3, %zmm3
    STORE_U16_K1 %zmm3, %r11
    addq %rsi, %r11
.endm
.macro HEVC_QHV10_STEP_SM r0, r1, r2, r3, r4, r5, r6, r_new
    HEVC_QHV10_HROW_SM \r_new
    HEVC_V8_RAW \r0, \r1, \r2, \r3, \r4, \r5, \r6, \r_new, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $10, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpbroadcastd .Lhevc_c1023(%rip), %zmm2
    vpminsd %zmm2, %zmm3, %zmm3
    STORE_U16_K1 %zmm3, %r11
    addq %rsi, %r11
.endm

.section .rodata
.balign 64
.Lhevc_c512:  .long 512
.Lhevc_c2048: .long 2048
.text
.p2align 4
.globl mvex_hevc_qpel_hv_uni
.type mvex_hevc_qpel_hv_uni, @function
mvex_hevc_qpel_hv_uni:
    movq 8(%rsp), %rax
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
    vpbroadcastd .Lhevc_c0(%rip), %zmm7
    cmpl $10, 24(%rsp)
    je .Lqhv10_entry
.Lqhv8_entry:
    vpbroadcastd .Lhevc_c2048(%rip), %zmm6
    cmpl $8, %r8d
    ja .Lqhv8_strip
    /* Compact L1i-resident w <= 8 loop (1 load/row, ~1.1 KiB total -> fits L1i!) */
    movq %rcx, %r10; movl $1, %eax; movl %r8d, %ecx; shll %cl, %eax; decl %eax; movq %r10, %rcx
    kmov %eax, %k1
    movq %rdx, %r10; movq %rdi, %r11; movl %r9d, %eax
    HEVC_QHV8_HROW_SM %zmm8
    HEVC_QHV8_HROW_SM %zmm9
    HEVC_QHV8_HROW_SM %zmm10
    HEVC_QHV8_HROW_SM %zmm11
    HEVC_QHV8_HROW_SM %zmm12
    HEVC_QHV8_HROW_SM %zmm13
    HEVC_QHV8_HROW_SM %zmm14
.Lqhv8_sm_loop:
    HEVC_QHV8_STEP_SM %zmm8, %zmm9, %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15
    vmovdqa32 %zmm9,  %zmm8
    vmovdqa32 %zmm10, %zmm9
    vmovdqa32 %zmm11, %zmm10
    vmovdqa32 %zmm12, %zmm11
    vmovdqa32 %zmm13, %zmm12
    vmovdqa32 %zmm14, %zmm13
    vmovdqa32 %zmm15, %zmm14
    decl %eax
    jnz .Lqhv8_sm_loop
    ret
.Lqhv8_strip:
    movl $0xFFFF, %eax
    cmpl $16, %r8d
    jae .Lqhv8_mok
    movq %rcx, %r10
    movl $1, %eax
    movl %r8d, %ecx
    shll %cl, %eax
    decl %eax
    movq %r10, %rcx
.Lqhv8_mok:
    kmov %eax, %k1
    movq %rdx, %r10
    movq %rdi, %r11
    movl %r9d, %eax
    HEVC_QHV8_HROW %zmm8
    HEVC_QHV8_HROW %zmm9
    HEVC_QHV8_HROW %zmm10
    HEVC_QHV8_HROW %zmm11
    HEVC_QHV8_HROW %zmm12
    HEVC_QHV8_HROW %zmm13
    HEVC_QHV8_HROW %zmm14
.Lqhv8_loop:
    HEVC_QHV8_STEP %zmm8, %zmm9, %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15
    vmovdqa32 %zmm9,  %zmm8
    vmovdqa32 %zmm10, %zmm9
    vmovdqa32 %zmm11, %zmm10
    vmovdqa32 %zmm12, %zmm11
    vmovdqa32 %zmm13, %zmm12
    vmovdqa32 %zmm14, %zmm13
    vmovdqa32 %zmm15, %zmm14
    decl %eax
    jnz .Lqhv8_loop
    addq $32, %rdx
    addq $32, %rdi
    subl $16, %r8d
    jg .Lqhv8_strip
    ret
.Lqhv10_entry:
    vpbroadcastd .Lhevc_c512(%rip), %zmm6
    cmpl $8, %r8d
    ja .Lqhv10_strip
    /* Compact L1i-resident w <= 8 loop (1 load/row, ~1.1 KiB total -> fits L1i!) */
    movq %rcx, %r10; movl $1, %eax; movl %r8d, %ecx; shll %cl, %eax; decl %eax; movq %r10, %rcx
    kmov %eax, %k1
    movq %rdx, %r10; movq %rdi, %r11; movl %r9d, %eax
    HEVC_QHV10_HROW_SM %zmm8
    HEVC_QHV10_HROW_SM %zmm9
    HEVC_QHV10_HROW_SM %zmm10
    HEVC_QHV10_HROW_SM %zmm11
    HEVC_QHV10_HROW_SM %zmm12
    HEVC_QHV10_HROW_SM %zmm13
    HEVC_QHV10_HROW_SM %zmm14
.Lqhv10_sm_loop:
    HEVC_QHV10_STEP_SM %zmm8, %zmm9, %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15
    vmovdqa32 %zmm9,  %zmm8
    vmovdqa32 %zmm10, %zmm9
    vmovdqa32 %zmm11, %zmm10
    vmovdqa32 %zmm12, %zmm11
    vmovdqa32 %zmm13, %zmm12
    vmovdqa32 %zmm14, %zmm13
    vmovdqa32 %zmm15, %zmm14
    decl %eax
    jnz .Lqhv10_sm_loop
    ret
.Lqhv10_strip:
    movl $0xFFFF, %eax
    cmpl $16, %r8d
    jae .Lqhv10_mok
    movq %rcx, %r10
    movl $1, %eax
    movl %r8d, %ecx
    shll %cl, %eax
    decl %eax
    movq %r10, %rcx
.Lqhv10_mok:
    kmov %eax, %k1
    movq %rdx, %r10
    movq %rdi, %r11
    movl %r9d, %eax
    HEVC_QHV10_HROW %zmm8
    HEVC_QHV10_HROW %zmm9
    HEVC_QHV10_HROW %zmm10
    HEVC_QHV10_HROW %zmm11
    HEVC_QHV10_HROW %zmm12
    HEVC_QHV10_HROW %zmm13
    HEVC_QHV10_HROW %zmm14
.Lqhv10_loop:
    HEVC_QHV10_STEP %zmm8, %zmm9, %zmm10, %zmm11, %zmm12, %zmm13, %zmm14, %zmm15
    vmovdqa32 %zmm9,  %zmm8
    vmovdqa32 %zmm10, %zmm9
    vmovdqa32 %zmm11, %zmm10
    vmovdqa32 %zmm12, %zmm11
    vmovdqa32 %zmm13, %zmm12
    vmovdqa32 %zmm14, %zmm13
    vmovdqa32 %zmm15, %zmm14
    decl %eax
    jnz .Lqhv10_loop
    addq $32, %rdx
    addq $32, %rdi
    subl $16, %r8d
    jg .Lqhv10_strip
    ret
.size mvex_hevc_qpel_hv_uni, .-mvex_hevc_qpel_hv_uni

.p2align 4
.globl mvex_hevc_epel_h_uni
.type mvex_hevc_epel_h_uni, @function
mvex_hevc_epel_h_uni:
    movq 8(%rsp), %rax
    vpbroadcastd  0(%rax), %zmm24
    vpbroadcastd  4(%rax), %zmm25
    vpbroadcastd  8(%rax), %zmm26
    vpbroadcastd 12(%rax), %zmm27
    vpbroadcastd .Lhevc_c32(%rip), %zmm6
    vpbroadcastd .Lhevc_c0(%rip),  %zmm7
    vpbroadcastd 16(%rsp), %zmm16
    cmpl $12, %r8d
    ja .Leh_wide
    /* w <= 12: w + 3 <= 15 pixels fit in ONE 16-lane load! */
    movq %rcx, %r10
    movl $1, %eax
    movl %r8d, %ecx
    shll %cl, %eax
    decl %eax
    kmov %eax, %k1
    movq %r10, %rcx
.Leh_sm_row:
    LOAD_U16_16 %rdx, %zmm0
    HEVC_H4_RAW %zmm0, %zmm0, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $6, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpminsd %zmm16, %zmm3, %zmm3
    STORE_U16_K1 %zmm3, %rdi
    addq %rcx, %rdx
    addq %rsi, %rdi
    decl %r9d
    jnz .Leh_sm_row
    ret
.Leh_wide:
    movl $0xFFFF, %eax
    kmov %eax, %k1
    movl %r8d, %r11d
    andl $15, %r11d
    movq %rcx, %r10
    movl $1, %eax
    movl %r11d, %ecx
    shll %cl, %eax
    decl %eax
    kmov %eax, %k2
    movq %r10, %rcx
.Leh_w_row:
    movq %rdx, %r10
    movq %rdi, %rax
    movl %r8d, %r11d
    LOAD_U16_16 %r10, %zmm0
.Leh_w_col:
    LOAD_U16_OFF %r10, 32, %zmm1
    HEVC_H4_RAW %zmm0, %zmm1, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $6, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpminsd %zmm16, %zmm3, %zmm3
    cmpl $16, %r11d
    jb .Leh_w_tail
    STORE_U16_K1 %zmm3, %rax
    vmovdqa32 %zmm1, %zmm0
    addq $32, %r10
    addq $32, %rax
    subl $16, %r11d
    jnz .Leh_w_col
    jmp .Leh_w_next
.Leh_w_tail:
    vpackstoreld %zmm3{uint16},  0(%rax){%k2}
    vpackstorehd %zmm3{uint16}, 64(%rax){%k2}
.Leh_w_next:
    addq %rcx, %rdx
    addq %rsi, %rdi
    decl %r9d
    jnz .Leh_w_row
    ret
.size mvex_hevc_epel_h_uni, .-mvex_hevc_epel_h_uni

.macro HEVC_EV_STEP r0, r1, r2, r_new
    LOAD_U16_16 %r10, \r_new
    addq %rcx, %r10
    HEVC_V4_RAW \r0, \r1, \r2, \r_new, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $6, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpminsd %zmm24, %zmm3, %zmm3
    STORE_U16_K1 %zmm3, %r11
    addq %rsi, %r11
.endm
.p2align 4
.globl mvex_hevc_epel_v_uni
.type mvex_hevc_epel_v_uni, @function
mvex_hevc_epel_v_uni:
    movq 8(%rsp), %rax
    vpbroadcastd  0(%rax), %zmm16
    vpbroadcastd  4(%rax), %zmm17
    vpbroadcastd  8(%rax), %zmm18
    vpbroadcastd 12(%rax), %zmm19
    vpbroadcastd .Lhevc_c32(%rip), %zmm6
    vpbroadcastd .Lhevc_c0(%rip),  %zmm7
    vpbroadcastd 16(%rsp), %zmm24
.Lev_strip:
    movl $0xFFFF, %eax
    cmpl $16, %r8d
    jae .Lev_mok
    movq %rcx, %r10
    movl $1, %eax
    movl %r8d, %ecx
    shll %cl, %eax
    decl %eax
    movq %r10, %rcx
.Lev_mok:
    kmov %eax, %k1
    movq %rdx, %r10
    movq %rdi, %r11
    movl %r9d, %eax
    LOAD_U16_16 %r10, %zmm8;  addq %rcx, %r10
    LOAD_U16_16 %r10, %zmm9;  addq %rcx, %r10
    LOAD_U16_16 %r10, %zmm10; addq %rcx, %r10
    cmpl $4, %eax
    jb .Lev_tail
.Lev_r4:
    HEVC_EV_STEP %zmm8,  %zmm9,  %zmm10, %zmm11
    HEVC_EV_STEP %zmm9,  %zmm10, %zmm11, %zmm8
    HEVC_EV_STEP %zmm10, %zmm11, %zmm8,  %zmm9
    HEVC_EV_STEP %zmm11, %zmm8,  %zmm9,  %zmm10
    subl $4, %eax
    cmpl $4, %eax
    jae .Lev_r4
.Lev_tail:
    testl %eax, %eax; jz .Lev_next
    HEVC_EV_STEP %zmm8,  %zmm9,  %zmm10, %zmm11
    decl %eax; jz .Lev_next
    HEVC_EV_STEP %zmm9,  %zmm10, %zmm11, %zmm8
    decl %eax; jz .Lev_next
    HEVC_EV_STEP %zmm10, %zmm11, %zmm8,  %zmm9
.Lev_next:
    addq $32, %rdx
    addq $32, %rdi
    subl $16, %r8d
    jg .Lev_strip
    ret
.size mvex_hevc_epel_v_uni, .-mvex_hevc_epel_v_uni

.macro HEVC_EHV8_HROW z_dst
    LOAD_U16_16 %r10, %zmm0
    LOAD_U16_OFF %r10, 32, %zmm1
    addq %rcx, %r10
    HEVC_H4_RAW %zmm0, %zmm1, \z_dst
.endm
.macro HEVC_EHV8_STEP r0, r1, r2, r_new
    HEVC_EHV8_HROW \r_new
    HEVC_V4_RAW \r0, \r1, \r2, \r_new, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $12, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpminsd %zmm20, %zmm3, %zmm3
    STORE_U16_K1 %zmm3, %r11
    addq %rsi, %r11
.endm

.macro HEVC_EHV10_HROW z_dst
    LOAD_U16_16 %r10, %zmm0
    LOAD_U16_OFF %r10, 32, %zmm1
    addq %rcx, %r10
    HEVC_H4_RAW %zmm0, %zmm1, \z_dst
    vpsrad $2, \z_dst, \z_dst
.endm
.macro HEVC_EHV10_STEP r0, r1, r2, r_new
    HEVC_EHV10_HROW \r_new
    HEVC_V4_RAW \r0, \r1, \r2, \r_new, %zmm3
    vpaddd  %zmm6, %zmm3, %zmm3
    vpsrad  $10, %zmm3, %zmm3
    vpmaxsd %zmm7, %zmm3, %zmm3
    vpminsd %zmm20, %zmm3, %zmm3
    STORE_U16_K1 %zmm3, %r11
    addq %rsi, %r11
.endm

.p2align 4
.globl mvex_hevc_epel_hv_uni
.type mvex_hevc_epel_hv_uni, @function
mvex_hevc_epel_hv_uni:
    movq 8(%rsp), %rax
    vpbroadcastd  0(%rax), %zmm24
    vpbroadcastd  4(%rax), %zmm25
    vpbroadcastd  8(%rax), %zmm26
    vpbroadcastd 12(%rax), %zmm27
    movq 16(%rsp), %rax
    vpbroadcastd  0(%rax), %zmm16
    vpbroadcastd  4(%rax), %zmm17
    vpbroadcastd  8(%rax), %zmm18
    vpbroadcastd 12(%rax), %zmm19
    vpbroadcastd .Lhevc_c0(%rip), %zmm7
    cmpl $10, 24(%rsp)
    je .Lehv10_entry
.Lehv8_entry:
    vpbroadcastd .Lhevc_c2048(%rip), %zmm6
    vpbroadcastd .Lhevc_c255(%rip), %zmm20
.Lehv8_strip:
    movl $0xFFFF, %eax
    cmpl $16, %r8d
    jae .Lehv8_mok
    movq %rcx, %r10
    movl $1, %eax
    movl %r8d, %ecx
    shll %cl, %eax
    decl %eax
    movq %r10, %rcx
.Lehv8_mok:
    kmov %eax, %k1
    movq %rdx, %r10
    movq %rdi, %r11
    movl %r9d, %eax
    HEVC_EHV8_HROW %zmm8
    HEVC_EHV8_HROW %zmm9
    HEVC_EHV8_HROW %zmm10
    cmpl $4, %eax
    jb .Lehv8_tail
.Lehv8_r4:
    HEVC_EHV8_STEP %zmm8,  %zmm9,  %zmm10, %zmm11
    HEVC_EHV8_STEP %zmm9,  %zmm10, %zmm11, %zmm8
    HEVC_EHV8_STEP %zmm10, %zmm11, %zmm8,  %zmm9
    HEVC_EHV8_STEP %zmm11, %zmm8,  %zmm9,  %zmm10
    subl $4, %eax
    cmpl $4, %eax
    jae .Lehv8_r4
.Lehv8_tail:
    testl %eax, %eax; jz .Lehv8_next
    HEVC_EHV8_STEP %zmm8,  %zmm9,  %zmm10, %zmm11
    decl %eax; jz .Lehv8_next
    HEVC_EHV8_STEP %zmm9,  %zmm10, %zmm11, %zmm8
    decl %eax; jz .Lehv8_next
    HEVC_EHV8_STEP %zmm10, %zmm11, %zmm8,  %zmm9
.Lehv8_next:
    addq $32, %rdx
    addq $32, %rdi
    subl $16, %r8d
    jg .Lehv8_strip
    ret
.Lehv10_entry:
    vpbroadcastd .Lhevc_c512(%rip), %zmm6
    vpbroadcastd .Lhevc_c1023(%rip), %zmm20
.Lehv10_strip:
    movl $0xFFFF, %eax
    cmpl $16, %r8d
    jae .Lehv10_mok
    movq %rcx, %r10
    movl $1, %eax
    movl %r8d, %ecx
    shll %cl, %eax
    decl %eax
    movq %r10, %rcx
.Lehv10_mok:
    kmov %eax, %k1
    movq %rdx, %r10
    movq %rdi, %r11
    movl %r9d, %eax
    HEVC_EHV10_HROW %zmm8
    HEVC_EHV10_HROW %zmm9
    HEVC_EHV10_HROW %zmm10
    cmpl $4, %eax
    jb .Lehv10_tail
.Lehv10_r4:
    HEVC_EHV10_STEP %zmm8,  %zmm9,  %zmm10, %zmm11
    HEVC_EHV10_STEP %zmm9,  %zmm10, %zmm11, %zmm8
    HEVC_EHV10_STEP %zmm10, %zmm11, %zmm8,  %zmm9
    HEVC_EHV10_STEP %zmm11, %zmm8,  %zmm9,  %zmm10
    subl $4, %eax
    cmpl $4, %eax
    jae .Lehv10_r4
.Lehv10_tail:
    testl %eax, %eax; jz .Lehv10_next
    HEVC_EHV10_STEP %zmm8,  %zmm9,  %zmm10, %zmm11
    decl %eax; jz .Lehv10_next
    HEVC_EHV10_STEP %zmm9,  %zmm10, %zmm11, %zmm8
    decl %eax; jz .Lehv10_next
    HEVC_EHV10_STEP %zmm10, %zmm11, %zmm8,  %zmm9
.Lehv10_next:
    addq $32, %rdx
    addq $32, %rdi
    subl $16, %r8d
    jg .Lehv10_strip
    ret
.size mvex_hevc_epel_hv_uni, .-mvex_hevc_epel_hv_uni

.p2align 4
.globl mvex_hevc_idst4_add
.type mvex_hevc_idst4_add, @function
mvex_hevc_idst4_add:
    /* Load all 16 int16 coeffs in ONE 64B-aligned instruction! */
    vmovdqa32 0(%rdx){sint16}, %zmm0
    leaq .Lhevc_dst4_v(%rip), %rax
    leaq .Lhevc_dst4_h(%rip), %r8
    /* Pass 1: Vertical 4-point transform on all 4 columns in 1 ZMM! */
    vpermf32x4 $0x00, %zmm0, %zmm1
    vpermf32x4 $0x55, %zmm0, %zmm2
    vpermf32x4 $0xAA, %zmm0, %zmm3
    vpermf32x4 $0xFF, %zmm0, %zmm4
    vpmulld   0(%rax), %zmm1, %zmm5
    vpmulld  64(%rax), %zmm2, %zmm6
    vpmulld 128(%rax), %zmm3, %zmm7
    vpmulld 192(%rax), %zmm4, %zmm8
    vpaddd %zmm6, %zmm5, %zmm5
    vpaddd %zmm8, %zmm7, %zmm7
    vpaddd %zmm7, %zmm5, %zmm5
    vpaddd .Lhevc_c64(%rip){1to16}, %zmm5, %zmm5
    vpsrad $7, %zmm5, %zmm5
    vpmaxsd .Lhevc_cm32768(%rip){1to16}, %zmm5, %zmm5
    vpminsd .Lhevc_c32767(%rip){1to16},  %zmm5, %zmm5
    /* Pass 2: Horizontal 4-point transform on all 4 rows in 1 ZMM! */
    vpshufd $0x00, %zmm5, %zmm1
    vpshufd $0x55, %zmm5, %zmm2
    vpshufd $0xAA, %zmm5, %zmm3
    vpshufd $0xFF, %zmm5, %zmm4
    vpmulld   0(%r8), %zmm1, %zmm5
    vpmulld  64(%r8), %zmm2, %zmm6
    vpmulld 128(%r8), %zmm3, %zmm7
    vpmulld 192(%r8), %zmm4, %zmm8
    vpaddd %zmm6, %zmm5, %zmm5
    vpaddd %zmm8, %zmm7, %zmm7
    vpaddd %zmm7, %zmm5, %zmm5
    /* bd_shift = 20 - bd (12 for 8-bit, 10 for 10-bit) */
    cmpl $10, %ecx
    je .Lt4_0_10
    vpaddd .Lhevc_c2048(%rip){1to16}, %zmm5, %zmm5
    vpsrad $12, %zmm5, %zmm5
    vpbroadcastd .Lhevc_c255(%rip), %zmm9
    jmp .Lt4_0_add
.Lt4_0_10:
    vpaddd .Lhevc_c512(%rip){1to16}, %zmm5, %zmm5
    vpsrad $10, %zmm5, %zmm5
    vpbroadcastd .Lhevc_c1023(%rip), %zmm9
.Lt4_0_add:
    vpbroadcastd .Lhevc_c0(%rip), %zmm10
    movl $0x000F, %eax
    kmov %eax, %k1
    /* Add each 4-lane quarter of zmm5 to 4 rows of dst */
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm5, %zmm0, %zmm0
    vpmaxsd %zmm10, %zmm0, %zmm0
    vpminsd %zmm9,  %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    vpermf32x4 $0x55, %zmm5, %zmm1
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm1, %zmm0, %zmm0
    vpmaxsd %zmm10, %zmm0, %zmm0
    vpminsd %zmm9,  %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    vpermf32x4 $0xAA, %zmm5, %zmm1
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm1, %zmm0, %zmm0
    vpmaxsd %zmm10, %zmm0, %zmm0
    vpminsd %zmm9,  %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    vpermf32x4 $0xFF, %zmm5, %zmm1
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm1, %zmm0, %zmm0
    vpmaxsd %zmm10, %zmm0, %zmm0
    vpminsd %zmm9,  %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    ret
.size mvex_hevc_idst4_add, .-mvex_hevc_idst4_add

.p2align 4
.globl mvex_hevc_idct4_add
.type mvex_hevc_idct4_add, @function
mvex_hevc_idct4_add:
    /* Load all 16 int16 coeffs in ONE 64B-aligned instruction! */
    vmovdqa32 0(%rdx){sint16}, %zmm0
    leaq .Lhevc_dct4_v(%rip), %rax
    leaq .Lhevc_dct4_h(%rip), %r8
    /* Pass 1: Vertical 4-point transform on all 4 columns in 1 ZMM! */
    vpermf32x4 $0x00, %zmm0, %zmm1
    vpermf32x4 $0x55, %zmm0, %zmm2
    vpermf32x4 $0xAA, %zmm0, %zmm3
    vpermf32x4 $0xFF, %zmm0, %zmm4
    vpmulld   0(%rax), %zmm1, %zmm5
    vpmulld  64(%rax), %zmm2, %zmm6
    vpmulld 128(%rax), %zmm3, %zmm7
    vpmulld 192(%rax), %zmm4, %zmm8
    vpaddd %zmm6, %zmm5, %zmm5
    vpaddd %zmm8, %zmm7, %zmm7
    vpaddd %zmm7, %zmm5, %zmm5
    vpaddd .Lhevc_c64(%rip){1to16}, %zmm5, %zmm5
    vpsrad $7, %zmm5, %zmm5
    vpmaxsd .Lhevc_cm32768(%rip){1to16}, %zmm5, %zmm5
    vpminsd .Lhevc_c32767(%rip){1to16},  %zmm5, %zmm5
    /* Pass 2: Horizontal 4-point transform on all 4 rows in 1 ZMM! */
    vpshufd $0x00, %zmm5, %zmm1
    vpshufd $0x55, %zmm5, %zmm2
    vpshufd $0xAA, %zmm5, %zmm3
    vpshufd $0xFF, %zmm5, %zmm4
    vpmulld   0(%r8), %zmm1, %zmm5
    vpmulld  64(%r8), %zmm2, %zmm6
    vpmulld 128(%r8), %zmm3, %zmm7
    vpmulld 192(%r8), %zmm4, %zmm8
    vpaddd %zmm6, %zmm5, %zmm5
    vpaddd %zmm8, %zmm7, %zmm7
    vpaddd %zmm7, %zmm5, %zmm5
    /* bd_shift = 20 - bd (12 for 8-bit, 10 for 10-bit) */
    cmpl $10, %ecx
    je .Lt4_1_10
    vpaddd .Lhevc_c2048(%rip){1to16}, %zmm5, %zmm5
    vpsrad $12, %zmm5, %zmm5
    vpbroadcastd .Lhevc_c255(%rip), %zmm9
    jmp .Lt4_1_add
.Lt4_1_10:
    vpaddd .Lhevc_c512(%rip){1to16}, %zmm5, %zmm5
    vpsrad $10, %zmm5, %zmm5
    vpbroadcastd .Lhevc_c1023(%rip), %zmm9
.Lt4_1_add:
    vpbroadcastd .Lhevc_c0(%rip), %zmm10
    movl $0x000F, %eax
    kmov %eax, %k1
    /* Add each 4-lane quarter of zmm5 to 4 rows of dst */
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm5, %zmm0, %zmm0
    vpmaxsd %zmm10, %zmm0, %zmm0
    vpminsd %zmm9,  %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    vpermf32x4 $0x55, %zmm5, %zmm1
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm1, %zmm0, %zmm0
    vpmaxsd %zmm10, %zmm0, %zmm0
    vpminsd %zmm9,  %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    vpermf32x4 $0xAA, %zmm5, %zmm1
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm1, %zmm0, %zmm0
    vpmaxsd %zmm10, %zmm0, %zmm0
    vpminsd %zmm9,  %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    vpermf32x4 $0xFF, %zmm5, %zmm1
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm1, %zmm0, %zmm0
    vpmaxsd %zmm10, %zmm0, %zmm0
    vpminsd %zmm9,  %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    ret
.size mvex_hevc_idct4_add, .-mvex_hevc_idct4_add

.p2align 4
.globl mvex_hevc_idct8_add
.type mvex_hevc_idct8_add, @function
mvex_hevc_idct8_add:
    pushq %rbp
    movq %rsp, %rbp
    subq $320, %rsp
    andq $-64, %rsp
    leaq .Lhevc_dct8_scalar(%rip), %r8
    /* Load 8 rows of 8 int16 coeffs from 64B-aligned rdx (4 aligned 32B loads -> 8 rows in zmm8..zmm15) */
    vmovdqa32 .Lhevc_idx_hi2lo8(%rip), %zmm28
    vmovdqa32  0(%rdx){sint16}, %zmm8
    vpermd %zmm8,  %zmm28, %zmm9
    vmovdqa32 32(%rdx){sint16}, %zmm10
    vpermd %zmm10, %zmm28, %zmm11
    vmovdqa32 64(%rdx){sint16}, %zmm12
    vpermd %zmm12, %zmm28, %zmm13
    vmovdqa32 96(%rdx){sint16}, %zmm14
    vpermd %zmm14, %zmm28, %zmm15
    /* Vertical even[0..3] -> zmm16..19 (from rows 0,2,4,6 = zmm8,10,12,14) */
    /* Vertical odd[0..3]  -> zmm20..23 (from rows 1,3,5,7 = zmm9,11,13,15) */
    vpmulld (0)(%r8){1to16}, %zmm8,  %zmm16
    vpmulld (32)(%r8){1to16}, %zmm10, %zmm0
    vpaddd %zmm0, %zmm16, %zmm16
    vpmulld (64)(%r8){1to16}, %zmm12, %zmm0
    vpaddd %zmm0, %zmm16, %zmm16
    vpmulld (96)(%r8){1to16}, %zmm14, %zmm0
    vpaddd %zmm0, %zmm16, %zmm16
    vpmulld (16)(%r8){1to16}, %zmm9,  %zmm20
    vpmulld (48)(%r8){1to16}, %zmm11, %zmm0
    vpaddd %zmm0, %zmm20, %zmm20
    vpmulld (80)(%r8){1to16}, %zmm13, %zmm0
    vpaddd %zmm0, %zmm20, %zmm20
    vpmulld (112)(%r8){1to16}, %zmm15, %zmm0
    vpaddd %zmm0, %zmm20, %zmm20
    vpmulld (4)(%r8){1to16}, %zmm8,  %zmm17
    vpmulld (36)(%r8){1to16}, %zmm10, %zmm0
    vpaddd %zmm0, %zmm17, %zmm17
    vpmulld (68)(%r8){1to16}, %zmm12, %zmm0
    vpaddd %zmm0, %zmm17, %zmm17
    vpmulld (100)(%r8){1to16}, %zmm14, %zmm0
    vpaddd %zmm0, %zmm17, %zmm17
    vpmulld (20)(%r8){1to16}, %zmm9,  %zmm21
    vpmulld (52)(%r8){1to16}, %zmm11, %zmm0
    vpaddd %zmm0, %zmm21, %zmm21
    vpmulld (84)(%r8){1to16}, %zmm13, %zmm0
    vpaddd %zmm0, %zmm21, %zmm21
    vpmulld (116)(%r8){1to16}, %zmm15, %zmm0
    vpaddd %zmm0, %zmm21, %zmm21
    vpmulld (8)(%r8){1to16}, %zmm8,  %zmm18
    vpmulld (40)(%r8){1to16}, %zmm10, %zmm0
    vpaddd %zmm0, %zmm18, %zmm18
    vpmulld (72)(%r8){1to16}, %zmm12, %zmm0
    vpaddd %zmm0, %zmm18, %zmm18
    vpmulld (104)(%r8){1to16}, %zmm14, %zmm0
    vpaddd %zmm0, %zmm18, %zmm18
    vpmulld (24)(%r8){1to16}, %zmm9,  %zmm22
    vpmulld (56)(%r8){1to16}, %zmm11, %zmm0
    vpaddd %zmm0, %zmm22, %zmm22
    vpmulld (88)(%r8){1to16}, %zmm13, %zmm0
    vpaddd %zmm0, %zmm22, %zmm22
    vpmulld (120)(%r8){1to16}, %zmm15, %zmm0
    vpaddd %zmm0, %zmm22, %zmm22
    vpmulld (12)(%r8){1to16}, %zmm8,  %zmm19
    vpmulld (44)(%r8){1to16}, %zmm10, %zmm0
    vpaddd %zmm0, %zmm19, %zmm19
    vpmulld (76)(%r8){1to16}, %zmm12, %zmm0
    vpaddd %zmm0, %zmm19, %zmm19
    vpmulld (108)(%r8){1to16}, %zmm14, %zmm0
    vpaddd %zmm0, %zmm19, %zmm19
    vpmulld (28)(%r8){1to16}, %zmm9,  %zmm23
    vpmulld (60)(%r8){1to16}, %zmm11, %zmm0
    vpaddd %zmm0, %zmm23, %zmm23
    vpmulld (92)(%r8){1to16}, %zmm13, %zmm0
    vpaddd %zmm0, %zmm23, %zmm23
    vpmulld (124)(%r8){1to16}, %zmm15, %zmm0
    vpaddd %zmm0, %zmm23, %zmm23
    vpbroadcastd .Lhevc_c64(%rip),     %zmm24
    vpbroadcastd .Lhevc_cm32768(%rip), %zmm25
    vpbroadcastd .Lhevc_c32767(%rip),  %zmm26
    movl $0x00FF, %eax
    kmov %eax, %k1
    vpaddd %zmm20, %zmm16, %zmm0
    vpaddd %zmm24, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm25, %zmm0, %zmm0
    vpminsd %zmm26, %zmm0, %zmm0
    vpackstoreld %zmm0, (0)(%rsp){%k1}
    vpsubd %zmm20, %zmm16, %zmm1
    vpaddd %zmm24, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm25, %zmm1, %zmm1
    vpminsd %zmm26, %zmm1, %zmm1
    vpackstoreld %zmm1, (224)(%rsp){%k1}
    vpaddd %zmm21, %zmm17, %zmm0
    vpaddd %zmm24, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm25, %zmm0, %zmm0
    vpminsd %zmm26, %zmm0, %zmm0
    vpackstoreld %zmm0, (32)(%rsp){%k1}
    vpsubd %zmm21, %zmm17, %zmm1
    vpaddd %zmm24, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm25, %zmm1, %zmm1
    vpminsd %zmm26, %zmm1, %zmm1
    vpackstoreld %zmm1, (192)(%rsp){%k1}
    vpaddd %zmm22, %zmm18, %zmm0
    vpaddd %zmm24, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm25, %zmm0, %zmm0
    vpminsd %zmm26, %zmm0, %zmm0
    vpackstoreld %zmm0, (64)(%rsp){%k1}
    vpsubd %zmm22, %zmm18, %zmm1
    vpaddd %zmm24, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm25, %zmm1, %zmm1
    vpminsd %zmm26, %zmm1, %zmm1
    vpackstoreld %zmm1, (160)(%rsp){%k1}
    vpaddd %zmm23, %zmm19, %zmm0
    vpaddd %zmm24, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm25, %zmm0, %zmm0
    vpminsd %zmm26, %zmm0, %zmm0
    vpackstoreld %zmm0, (96)(%rsp){%k1}
    vpsubd %zmm23, %zmm19, %zmm1
    vpaddd %zmm24, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm25, %zmm1, %zmm1
    vpminsd %zmm26, %zmm1, %zmm1
    vpackstoreld %zmm1, (128)(%rsp){%k1}
    leaq .Lhevc_dct8_h_pairs(%rip), %r9
    vmovdqa32   0(%r9), %zmm20
    vmovdqa32  64(%r9), %zmm21
    vmovdqa32 128(%r9), %zmm22
    vmovdqa32 192(%r9), %zmm23
    vpbroadcastd .Lhevc_c0(%rip), %zmm27
    movl $0x000F, %eax; kmov %eax, %k2
    movl $0x00F0, %eax; kmov %eax, %k3
    movl $0x0F00, %eax; kmov %eax, %k4
    movl $0xF000, %eax; kmov %eax, %k5
    movl $0x00FF, %eax; kmov %eax, %k1
    movq %rsp, %r10
    movl $4, %r11d
    /* Pre-set shift/round/max via branch to 8-bit or 10-bit tail */
    cmpl $10, %ecx
    je .Lidct8_h10_loop
    vpbroadcastd .Lhevc_c2048(%rip), %zmm25
    vpbroadcastd .Lhevc_c255(%rip),  %zmm26
.Lidct8_h8_loop:
    /* Accumulate 4 frequency pairs k=0..3 for row y (lanes 0..7) and row y+1 (lanes 8..15) */
    vpbroadcastd  0(%r10), %zmm0{%k2}
    vpbroadcastd  4(%r10), %zmm0{%k3}
    vpbroadcastd 32(%r10), %zmm0{%k4}
    vpbroadcastd 36(%r10), %zmm0{%k5}
    vpmulld %zmm20, %zmm0, %zmm16
    vpbroadcastd  8(%r10), %zmm0{%k2}
    vpbroadcastd 12(%r10), %zmm0{%k3}
    vpbroadcastd 40(%r10), %zmm0{%k4}
    vpbroadcastd 44(%r10), %zmm0{%k5}
    vpmulld %zmm21, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 16(%r10), %zmm0{%k2}
    vpbroadcastd 20(%r10), %zmm0{%k3}
    vpbroadcastd 48(%r10), %zmm0{%k4}
    vpbroadcastd 52(%r10), %zmm0{%k5}
    vpmulld %zmm22, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 24(%r10), %zmm0{%k2}
    vpbroadcastd 28(%r10), %zmm0{%k3}
    vpbroadcastd 56(%r10), %zmm0{%k4}
    vpbroadcastd 60(%r10), %zmm0{%k5}
    vpmulld %zmm23, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    /* zmm16 = [E0(0..3), O0(0..3), E1(0..3), O1(0..3)] */
    vpermf32x4 $0xA0, %zmm16, %zmm2 /* [E0, E0, E1, E1] */
    vpermf32x4 $0xF5, %zmm16, %zmm3 /* [O0, O0, O1, O1] */
    vpaddd %zmm3, %zmm2, %zmm4     /* [E0+O0, *, E1+O1, *] */
    vpsubd %zmm3, %zmm2, %zmm5     /* [*, E0-O0, *, E1-O1] */
    vpshufd $0x1B, %zmm5, %zmm5     /* reverse 4-lane quarters: [*, rev(E0-O0), *, rev(E1-O1)] */
    vmovdqa32 %zmm5, %zmm4{%k3}
    vmovdqa32 %zmm5, %zmm4{%k5}    /* zmm4 = [row0(0..7), row1(0..7)]! */
    vpaddd %zmm25, %zmm4, %zmm4
    vpsrad $12, %zmm4, %zmm4
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpmaxsd %zmm27, %zmm0, %zmm0
    vpminsd %zmm26, %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    vpermd %zmm4, %zmm28, %zmm4    /* move row1(8..15) -> lanes 0..7 */
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpmaxsd %zmm27, %zmm0, %zmm0
    vpminsd %zmm26, %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    addq $64, %r10
    decl %r11d
    jnz .Lidct8_h8_loop
    movq %rbp, %rsp
    popq %rbp
    ret
.Lidct8_h10_loop:
    vpbroadcastd .Lhevc_c512(%rip),  %zmm25
    vpbroadcastd .Lhevc_c1023(%rip), %zmm26
.Lidct8_h10_it:
    vpbroadcastd  0(%r10), %zmm0{%k2}
    vpbroadcastd  4(%r10), %zmm0{%k3}
    vpbroadcastd 32(%r10), %zmm0{%k4}
    vpbroadcastd 36(%r10), %zmm0{%k5}
    vpmulld %zmm20, %zmm0, %zmm16
    vpbroadcastd  8(%r10), %zmm0{%k2}
    vpbroadcastd 12(%r10), %zmm0{%k3}
    vpbroadcastd 40(%r10), %zmm0{%k4}
    vpbroadcastd 44(%r10), %zmm0{%k5}
    vpmulld %zmm21, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 16(%r10), %zmm0{%k2}
    vpbroadcastd 20(%r10), %zmm0{%k3}
    vpbroadcastd 48(%r10), %zmm0{%k4}
    vpbroadcastd 52(%r10), %zmm0{%k5}
    vpmulld %zmm22, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 24(%r10), %zmm0{%k2}
    vpbroadcastd 28(%r10), %zmm0{%k3}
    vpbroadcastd 56(%r10), %zmm0{%k4}
    vpbroadcastd 60(%r10), %zmm0{%k5}
    vpmulld %zmm23, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpermf32x4 $0xA0, %zmm16, %zmm2
    vpermf32x4 $0xF5, %zmm16, %zmm3
    vpaddd %zmm3, %zmm2, %zmm4
    vpsubd %zmm3, %zmm2, %zmm5
    vpshufd $0x1B, %zmm5, %zmm5
    vmovdqa32 %zmm5, %zmm4{%k3}
    vmovdqa32 %zmm5, %zmm4{%k5}
    vpaddd %zmm25, %zmm4, %zmm4
    vpsrad $10, %zmm4, %zmm4
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpmaxsd %zmm27, %zmm0, %zmm0
    vpminsd %zmm26, %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    vpermd %zmm4, %zmm28, %zmm4
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpmaxsd %zmm27, %zmm0, %zmm0
    vpminsd %zmm26, %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    addq $64, %r10
    decl %r11d
    jnz .Lidct8_h10_it
    movq %rbp, %rsp
    popq %rbp
    ret
.size mvex_hevc_idct8_add, .-mvex_hevc_idct8_add

.p2align 4
.globl mvex_hevc_idct16_add
.type mvex_hevc_idct16_add, @function
mvex_hevc_idct16_add:
    pushq %rbp
    movq %rsp, %rbp
    subq $1088, %rsp
    andq $-64, %rsp
    /* Zero accumulators zmm16..31 (even[0..7], odd[0..7]) */
    vpxord %zmm16, %zmm16, %zmm16; vpxord %zmm17, %zmm17, %zmm17
    vpxord %zmm18, %zmm18, %zmm18; vpxord %zmm19, %zmm19, %zmm19
    vpxord %zmm20, %zmm20, %zmm20; vpxord %zmm21, %zmm21, %zmm21
    vpxord %zmm22, %zmm22, %zmm22; vpxord %zmm23, %zmm23, %zmm23
    vpxord %zmm24, %zmm24, %zmm24; vpxord %zmm25, %zmm25, %zmm25
    vpxord %zmm26, %zmm26, %zmm26; vpxord %zmm27, %zmm27, %zmm27
    vpxord %zmm28, %zmm28, %zmm28; vpxord %zmm29, %zmm29, %zmm29
    vpxord %zmm30, %zmm30, %zmm30; vpxord %zmm31, %zmm31, %zmm31
    vpxord %zmm7, %zmm7, %zmm7
    leaq .Lhevc_dct32_half(%rip), %r8
    /* Even frequency rows j = 0,2,...,14 (coeffs offset j*32, dct32 row j*2 -> offset j*128) */
    movq %rdx, %r9
    movq %r8, %r10
    movl $8, %r11d
.Lidct16_ve:
    vmovdqa32 0(%r9){sint16}, %zmm0
    vpcmpeqd %zmm7, %zmm0, %k1
    kmov %k1, %eax
    cmpl $0xFFFF, %eax
    je .Lidct16_ve_skip
    vpmulld 0(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpmulld 4(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm17, %zmm17
    vpmulld 8(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm18, %zmm18
    vpmulld 12(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm19, %zmm19
    vpmulld 16(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm20, %zmm20
    vpmulld 20(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm21, %zmm21
    vpmulld 24(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm22, %zmm22
    vpmulld 28(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm23, %zmm23
.Lidct16_ve_skip:
    addq $64, %r9
    addq $256, %r10
    decl %r11d
    jnz .Lidct16_ve
    /* Odd frequency rows j = 1,3,...,15 */
    leaq 32(%rdx), %r9
    leaq 128(%r8), %r10
    movl $8, %r11d
.Lidct16_vo:
    vmovdqa32 0(%r9){sint16}, %zmm0
    vpcmpeqd %zmm7, %zmm0, %k1
    kmov %k1, %eax
    cmpl $0xFFFF, %eax
    je .Lidct16_vo_skip
    vpmulld 0(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm24, %zmm24
    vpmulld 4(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm25, %zmm25
    vpmulld 8(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm26, %zmm26
    vpmulld 12(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm27, %zmm27
    vpmulld 16(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm28, %zmm28
    vpmulld 20(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm29, %zmm29
    vpmulld 24(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm30, %zmm30
    vpmulld 28(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm31, %zmm31
.Lidct16_vo_skip:
    addq $64, %r9
    addq $256, %r10
    decl %r11d
    jnz .Lidct16_vo
    /* Butterfly + clamp16 -> 1024 B stack scratch (16 rows x 64 B) */
    vpbroadcastd .Lhevc_c64(%rip),     %zmm4
    vpbroadcastd .Lhevc_cm32768(%rip), %zmm5
    vpbroadcastd .Lhevc_c32767(%rip),  %zmm6
    vpaddd %zmm24, %zmm16, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 0(%rsp)
    vpsubd %zmm24, %zmm16, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, 960(%rsp)
    vpaddd %zmm25, %zmm17, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 64(%rsp)
    vpsubd %zmm25, %zmm17, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, 896(%rsp)
    vpaddd %zmm26, %zmm18, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 128(%rsp)
    vpsubd %zmm26, %zmm18, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, 832(%rsp)
    vpaddd %zmm27, %zmm19, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 192(%rsp)
    vpsubd %zmm27, %zmm19, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, 768(%rsp)
    vpaddd %zmm28, %zmm20, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 256(%rsp)
    vpsubd %zmm28, %zmm20, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, 704(%rsp)
    vpaddd %zmm29, %zmm21, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 320(%rsp)
    vpsubd %zmm29, %zmm21, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, 640(%rsp)
    vpaddd %zmm30, %zmm22, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 384(%rsp)
    vpsubd %zmm30, %zmm22, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, 576(%rsp)
    vpaddd %zmm31, %zmm23, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 448(%rsp)
    vpsubd %zmm31, %zmm23, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, 512(%rsp)
    leaq .Lhevc_dct16_h_pairs(%rip), %r8
    vmovdqa32   0(%r8), %zmm20
    vmovdqa32  64(%r8), %zmm21
    vmovdqa32 128(%r8), %zmm22
    vmovdqa32 192(%r8), %zmm23
    vmovdqa32 256(%r8), %zmm24
    vmovdqa32 320(%r8), %zmm25
    vmovdqa32 384(%r8), %zmm26
    vmovdqa32 448(%r8), %zmm27
    vmovdqa32 .Lhevc_idx_dbl_lo(%rip), %zmm28
    vmovdqa32 .Lhevc_idx_dbl_hi(%rip), %zmm29
    vmovdqa32 .Lhevc_idx_rev8(%rip),   %zmm30
    vpbroadcastd .Lhevc_c0(%rip),      %zmm31
    movl $0x00FF, %eax; kmov %eax, %k2
    movl $0xFF00, %eax; kmov %eax, %k3
    movl $0xFFFF, %eax; kmov %eax, %k1
    movq %rsp, %r10
    movl $16, %r11d
    cmpl $10, %ecx
    je .Lidct16_h10
    vpbroadcastd .Lhevc_c2048(%rip), %zmm18
    vpbroadcastd .Lhevc_c255(%rip),  %zmm19
.Lidct16_h8_row:
    vpbroadcastd  0(%r10), %zmm0{%k2}
    vpbroadcastd  4(%r10), %zmm0{%k3}
    vpmulld %zmm20, %zmm0, %zmm16
    vpbroadcastd 8(%r10), %zmm0{%k2}
    vpbroadcastd 12(%r10), %zmm0{%k3}
    vpmulld %zmm21, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 16(%r10), %zmm0{%k2}
    vpbroadcastd 20(%r10), %zmm0{%k3}
    vpmulld %zmm22, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 24(%r10), %zmm0{%k2}
    vpbroadcastd 28(%r10), %zmm0{%k3}
    vpmulld %zmm23, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 32(%r10), %zmm0{%k2}
    vpbroadcastd 36(%r10), %zmm0{%k3}
    vpmulld %zmm24, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 40(%r10), %zmm0{%k2}
    vpbroadcastd 44(%r10), %zmm0{%k3}
    vpmulld %zmm25, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 48(%r10), %zmm0{%k2}
    vpbroadcastd 52(%r10), %zmm0{%k3}
    vpmulld %zmm26, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 56(%r10), %zmm0{%k2}
    vpbroadcastd 60(%r10), %zmm0{%k3}
    vpmulld %zmm27, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpermd %zmm16, %zmm28, %zmm2  /* [E(0..7), E(0..7)] */
    vpermd %zmm16, %zmm29, %zmm3  /* [O(0..7), O(0..7)] */
    vpaddd %zmm3, %zmm2, %zmm4    /* [E+O (0..7), *] */
    vpsubd %zmm3, %zmm2, %zmm5    /* [*, E-O (0..7)] */
    vpermd %zmm5, %zmm30, %zmm5   /* [*, rev(E-O) (8..15)] */
    vmovdqa32 %zmm5, %zmm4{%k3}   /* zmm4 = full 16-pixel row! */
    vpaddd %zmm18, %zmm4, %zmm4
    vpsrad $12, %zmm4, %zmm4
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpmaxsd %zmm31, %zmm0, %zmm0
    vpminsd %zmm19, %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    addq $64, %r10
    decl %r11d
    jnz .Lidct16_h8_row
    movq %rbp, %rsp
    popq %rbp
    ret
.Lidct16_h10:
    vpbroadcastd .Lhevc_c512(%rip),  %zmm18
    vpbroadcastd .Lhevc_c1023(%rip), %zmm19
.Lidct16_h10_row:
    vpbroadcastd  0(%r10), %zmm0{%k2}
    vpbroadcastd  4(%r10), %zmm0{%k3}
    vpmulld %zmm20, %zmm0, %zmm16
    vpbroadcastd 8(%r10), %zmm0{%k2}
    vpbroadcastd 12(%r10), %zmm0{%k3}
    vpmulld %zmm21, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 16(%r10), %zmm0{%k2}
    vpbroadcastd 20(%r10), %zmm0{%k3}
    vpmulld %zmm22, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 24(%r10), %zmm0{%k2}
    vpbroadcastd 28(%r10), %zmm0{%k3}
    vpmulld %zmm23, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 32(%r10), %zmm0{%k2}
    vpbroadcastd 36(%r10), %zmm0{%k3}
    vpmulld %zmm24, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 40(%r10), %zmm0{%k2}
    vpbroadcastd 44(%r10), %zmm0{%k3}
    vpmulld %zmm25, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 48(%r10), %zmm0{%k2}
    vpbroadcastd 52(%r10), %zmm0{%k3}
    vpmulld %zmm26, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpbroadcastd 56(%r10), %zmm0{%k2}
    vpbroadcastd 60(%r10), %zmm0{%k3}
    vpmulld %zmm27, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpermd %zmm16, %zmm28, %zmm2
    vpermd %zmm16, %zmm29, %zmm3
    vpaddd %zmm3, %zmm2, %zmm4
    vpsubd %zmm3, %zmm2, %zmm5
    vpermd %zmm5, %zmm30, %zmm5
    vmovdqa32 %zmm5, %zmm4{%k3}
    vpaddd %zmm18, %zmm4, %zmm4
    vpsrad $10, %zmm4, %zmm4
    LOAD_U16_16 %rdi, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpmaxsd %zmm31, %zmm0, %zmm0
    vpminsd %zmm19, %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    addq $64, %r10
    decl %r11d
    jnz .Lidct16_h10_row
    movq %rbp, %rsp
    popq %rbp
    ret
.size mvex_hevc_idct16_add, .-mvex_hevc_idct16_add

.p2align 4
.globl mvex_hevc_idct32_add
.type mvex_hevc_idct32_add, @function
mvex_hevc_idct32_add:
    pushq %rbp
    movq %rsp, %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $4160, %rsp
    andq $-64, %rsp
    /* Save dst=r12, dstride_b=r13, coeffs=r14, bd=r15d */
    movq %rdi, %r12
    movq %rsi, %r13
    movq %rdx, %r14
    movl %ecx, %r15d
    leaq .Lhevc_dct32_half(%rip), %rbx
    vpxord %zmm7, %zmm7, %zmm7
    vpbroadcastd .Lhevc_c64(%rip),     %zmm4
    vpbroadcastd .Lhevc_cm32768(%rip), %zmm5
    vpbroadcastd .Lhevc_c32767(%rip),  %zmm6

    /* 4 vertical passes: (col_half=0,1) x (i_batch=0: i=0..7, i_batch=1: i=8..15) */
    xorl %ecx, %ecx          /* pass = 0..3: col_half = pass>>1, i_batch = pass&1 */
.Lidct32_vpass:
    vpxord %zmm16, %zmm16, %zmm16; vpxord %zmm17, %zmm17, %zmm17
    vpxord %zmm18, %zmm18, %zmm18; vpxord %zmm19, %zmm19, %zmm19
    vpxord %zmm20, %zmm20, %zmm20; vpxord %zmm21, %zmm21, %zmm21
    vpxord %zmm22, %zmm22, %zmm22; vpxord %zmm23, %zmm23, %zmm23
    vpxord %zmm24, %zmm24, %zmm24; vpxord %zmm25, %zmm25, %zmm25
    vpxord %zmm26, %zmm26, %zmm26; vpxord %zmm27, %zmm27, %zmm27
    vpxord %zmm28, %zmm28, %zmm28; vpxord %zmm29, %zmm29, %zmm29
    vpxord %zmm30, %zmm30, %zmm30; vpxord %zmm31, %zmm31, %zmm31
    movl %ecx, %eax; shrl $1, %eax; shll $5, %eax /* col_byte_off = col_half * 32 */
    leaq (%r14, %rax, 1), %r9
    movl %ecx, %edx; andl $1, %edx; shll $5, %edx /* i_byte_off = i_batch * 32 */
    leaq (%rbx, %rdx, 1), %r10
    /* Even rows j = 0,2,...,30 (stride in coeffs = 128 B, stride in dct32_half = 128 B) */
    movl $16, %r11d
.Lidct32_ve:
    vmovdqa32 0(%r9){sint16}, %zmm0
    vpcmpeqd %zmm7, %zmm0, %k1
    kmov %k1, %eax
    cmpl $0xFFFF, %eax
    je .Lidct32_ve_sk
    vpmulld 0(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
    vpmulld 4(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm17, %zmm17
    vpmulld 8(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm18, %zmm18
    vpmulld 12(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm19, %zmm19
    vpmulld 16(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm20, %zmm20
    vpmulld 20(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm21, %zmm21
    vpmulld 24(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm22, %zmm22
    vpmulld 28(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm23, %zmm23
.Lidct32_ve_sk:
    addq $128, %r9
    addq $128, %r10
    decl %r11d
    jnz .Lidct32_ve
    /* Odd rows j = 1,3,...,31 */
    movl %ecx, %eax; shrl $1, %eax; shll $5, %eax
    leaq 64(%r14, %rax, 1), %r9
    movl %ecx, %edx; andl $1, %edx; shll $5, %edx
    leaq 64(%rbx, %rdx, 1), %r10
    movl $16, %r11d
.Lidct32_vo:
    vmovdqa32 0(%r9){sint16}, %zmm0
    vpcmpeqd %zmm7, %zmm0, %k1
    kmov %k1, %eax
    cmpl $0xFFFF, %eax
    je .Lidct32_vo_sk
    vpmulld 0(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm24, %zmm24
    vpmulld 4(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm25, %zmm25
    vpmulld 8(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm26, %zmm26
    vpmulld 12(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm27, %zmm27
    vpmulld 16(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm28, %zmm28
    vpmulld 20(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm29, %zmm29
    vpmulld 24(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm30, %zmm30
    vpmulld 28(%r10){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm31, %zmm31
.Lidct32_vo_sk:
    addq $128, %r9
    addq $128, %r10
    decl %r11d
    jnz .Lidct32_vo
    /* Butterfly & store 8 top rows + 8 mirrored bottom rows into tmp[32][32] (128 B/row!) */
    /* Top base:  rsp + (i_batch*8)*128 + col_half*64  */
    /* Bot base:  rsp + (31 - i_batch*8)*128 + col_half*64 (descending by -128!) */
    movl %ecx, %eax; shrl $1, %eax; shll $6, %eax /* col_half * 64 */
    movl %ecx, %edx; andl $1, %edx; shll $10, %edx /* i_batch * 1024 */
    leaq (%rsp, %rax, 1), %r9
    addq %rdx, %r9
    movq $3968, %r10; subq %rdx, %r10; addq %rax, %r10; addq %rsp, %r10
    vpaddd %zmm24, %zmm16, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 0(%r9)
    vpsubd %zmm24, %zmm16, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, 0(%r10)
    vpaddd %zmm25, %zmm17, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 128(%r9)
    vpsubd %zmm25, %zmm17, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, -128(%r10)
    vpaddd %zmm26, %zmm18, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 256(%r9)
    vpsubd %zmm26, %zmm18, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, -256(%r10)
    vpaddd %zmm27, %zmm19, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 384(%r9)
    vpsubd %zmm27, %zmm19, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, -384(%r10)
    vpaddd %zmm28, %zmm20, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 512(%r9)
    vpsubd %zmm28, %zmm20, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, -512(%r10)
    vpaddd %zmm29, %zmm21, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 640(%r9)
    vpsubd %zmm29, %zmm21, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, -640(%r10)
    vpaddd %zmm30, %zmm22, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 768(%r9)
    vpsubd %zmm30, %zmm22, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, -768(%r10)
    vpaddd %zmm31, %zmm23, %zmm0
    vpaddd %zmm4, %zmm0, %zmm0
    vpsrad $7, %zmm0, %zmm0
    vpmaxsd %zmm5, %zmm0, %zmm0
    vpminsd %zmm6, %zmm0, %zmm0
    vmovdqa32 %zmm0, 896(%r9)
    vpsubd %zmm31, %zmm23, %zmm1
    vpaddd %zmm4, %zmm1, %zmm1
    vpsrad $7, %zmm1, %zmm1
    vpmaxsd %zmm5, %zmm1, %zmm1
    vpminsd %zmm6, %zmm1, %zmm1
    vmovdqa32 %zmm1, -896(%r10)
    incl %ecx
    cmpl $4, %ecx
    jb .Lidct32_vpass

    /* Pass 2: Horizontal 32-point IDCT on 32 rows (16-lane even=zmm16, 16-lane odd=zmm17) */
    vmovdqa32 .Lhevc_idx_rev16(%rip), %zmm28
    vpbroadcastd .Lhevc_c0(%rip),     %zmm29
    movl $0xFFFF, %eax; kmov %eax, %k1
    movq %rsp, %r9          /* row ptr into tmp[32][32] */
    movq %r12, %rdi         /* dst row ptr */
    movl $32, %r11d
    cmpl $10, %r15d
    je .Lidct32_h10_init
    vpbroadcastd .Lhevc_c2048(%rip), %zmm26
    vpbroadcastd .Lhevc_c255(%rip),  %zmm27
    jmp .Lidct32_h_row
.Lidct32_h10_init:
    vpbroadcastd .Lhevc_c512(%rip),  %zmm26
    vpbroadcastd .Lhevc_c1023(%rip), %zmm27
.Lidct32_h_row:
    vpxord %zmm16, %zmm16, %zmm16
    vpxord %zmm17, %zmm17, %zmm17
    movq %rbx, %r10
    xorl %ecx, %ecx
.Lidct32_h_j:
    movl 0(%r9, %rcx, 4), %eax
    testl %eax, %eax
    jz .Lidct32_h_j1
    vmovdqa32 0(%r10), %zmm0
    vpmulld 0(%r9, %rcx, 4){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm16, %zmm16
.Lidct32_h_j1:
    movl 4(%r9, %rcx, 4), %eax
    testl %eax, %eax
    jz .Lidct32_h_jnext
    vmovdqa32 64(%r10), %zmm0
    vpmulld 4(%r9, %rcx, 4){1to16}, %zmm0, %zmm1
    vpaddd %zmm1, %zmm17, %zmm17
.Lidct32_h_jnext:
    addq $128, %r10
    addl $2, %ecx
    cmpl $32, %ecx
    jb .Lidct32_h_j
    /* Butterfly + shift + add to dst[0..15] and dst[16..31] */
    vpaddd %zmm17, %zmm16, %zmm2   /* r[0..15] */
    vpsubd %zmm17, %zmm16, %zmm3   /* rev(r[16..31]) */
    vpermd %zmm3, %zmm28, %zmm3    /* r[16..31] */
    vpaddd %zmm26, %zmm2, %zmm2
    vpaddd %zmm26, %zmm3, %zmm3
    cmpl $10, %r15d
    je .Lidct32_sh10
    vpsrad $12, %zmm2, %zmm2
    vpsrad $12, %zmm3, %zmm3
    jmp .Lidct32_add
.Lidct32_sh10:
    vpsrad $10, %zmm2, %zmm2
    vpsrad $10, %zmm3, %zmm3
.Lidct32_add:
    LOAD_U16_16 %rdi, %zmm0
    LOAD_U16_OFF %rdi, 32, %zmm1
    vpaddd %zmm2, %zmm0, %zmm0
    vpaddd %zmm3, %zmm1, %zmm1
    vpmaxsd %zmm29, %zmm0, %zmm0
    vpmaxsd %zmm29, %zmm1, %zmm1
    vpminsd %zmm27, %zmm0, %zmm0
    vpminsd %zmm27, %zmm1, %zmm1
    STORE_U16_K1 %zmm0, %rdi
    STORE_U16_OFF_K1 %zmm1, %rdi, 32
    addq %r13, %rdi
    addq $128, %r9
    decl %r11d
    jnz .Lidct32_h_row
    leaq -40(%rbp), %rsp
    popq %r15; popq %r14; popq %r13; popq %r12; popq %rbx; popq %rbp
    ret
.size mvex_hevc_idct32_add, .-mvex_hevc_idct32_add

/* Helper: |a| -> dst via vpmaxsd(a, -a) (2 MVEX insns, 0 branches!) */
.macro VABS32 src, dst, zero
    vpsubd \src, \zero, \dst
    vpmaxsd \src, \dst, \dst
.endm

.macro HEVC_DBF16_CORE
    vpxord %zmm19, %zmm19, %zmm19       /* zero */
    /* dp = |p2 - 2*p1 + p0|, dq = |q2 - 2*q1 + q0| */
    vpaddd %zmm10, %zmm10, %zmm0        /* 2*p1 */
    vpaddd %zmm9,  %zmm11, %zmm1        /* p2 + p0 */
    vpsubd %zmm0,  %zmm1,  %zmm1
    VABS32 %zmm1,  %zmm20, %zmm19       /* zmm20 = dp_all */
    vpaddd %zmm13, %zmm13, %zmm0        /* 2*q1 */
    vpaddd %zmm14, %zmm12, %zmm1        /* q2 + q0 */
    vpsubd %zmm0,  %zmm1,  %zmm1
    VABS32 %zmm1,  %zmm21, %zmm19       /* zmm21 = dq_all */

    /* Broadcast line 0 (lane 0 of each 4-lane quarter) and line 3 (lane 3) */
    vpshufd $0x00, %zmm20, %zmm22        /* dp0 */
    vpshufd $0xFF, %zmm20, %zmm23        /* dp3 */
    vpshufd $0x00, %zmm21, %zmm24        /* dq0 */
    vpshufd $0xFF, %zmm21, %zmm25        /* dq3 */
    vpaddd %zmm24, %zmm22, %zmm26       /* dpq0 = dp0 + dq0 */
    vpaddd %zmm25, %zmm23, %zmm27       /* dpq3 = dp3 + dq3 */
    vpaddd %zmm27, %zmm26, %zmm28       /* d = dpq0 + dpq3 */
    vpaddd %zmm23, %zmm22, %zmm20       /* dp = dp0 + dp3 */
    vpaddd %zmm25, %zmm24, %zmm21       /* dq = dq0 + dq3 */

    /* Active mask k2 = (d < beta) & (beta > 0) & (tc > 0) */
    vpcmpgtd %zmm28, %zmm16, %k2        /* beta > d */
    vpcmpgtd %zmm19, %zmm17, %k3        /* tc > 0 */
    kand %k3, %k2                        /* k2 = active! */

    /* Strong decision: dsam0 & dsam3 on lines 0 and 3 */
    /* c1: 2*dpq < (beta >> 2) */
    vpsrad $2, %zmm16, %zmm0             /* beta >> 2 */
    vpaddd %zmm26, %zmm26, %zmm1        /* 2*dpq0 */
    vpcmpgtd %zmm1, %zmm0, %k3          /* 2*dpq0 < beta>>2 */
    vpaddd %zmm27, %zmm27, %zmm1        /* 2*dpq3 */
    vpcmpgtd %zmm1, %zmm0, %k4
    kand %k4, %k3
    /* c2: |p3-p0| + |q0-q3| < (beta >> 3) on line 0 and line 3 */
    vpsubd %zmm11, %zmm8,  %zmm0; VABS32 %zmm0, %zmm1, %zmm19
    vpsubd %zmm15, %zmm12, %zmm0; VABS32 %zmm0, %zmm2, %zmm19
    vpaddd %zmm2,  %zmm1,  %zmm1        /* |p3-p0|+|q0-q3| per line */
    vpsrad $3, %zmm16, %zmm0             /* beta >> 3 */
    vpshufd $0x00, %zmm1, %zmm2; vpcmpgtd %zmm2, %zmm0, %k4; kand %k4, %k3
    vpshufd $0xFF, %zmm1, %zmm2; vpcmpgtd %zmm2, %zmm0, %k4; kand %k4, %k3
    /* c3: |p0-q0| < ((5*tc + 1) >> 1) on line 0 and line 3 */
    vpsubd %zmm12, %zmm11, %zmm0; VABS32 %zmm0, %zmm1, %zmm19
    vpmulld .Lhevc_c5(%rip){1to16}, %zmm17, %zmm0
    vpaddd  .Lhevc_c1(%rip){1to16}, %zmm0, %zmm0
    vpsrad  $1, %zmm0, %zmm0
    vpshufd $0x00, %zmm1, %zmm2; vpcmpgtd %zmm2, %zmm0, %k4; kand %k4, %k3
    vpshufd $0xFF, %zmm1, %zmm2; vpcmpgtd %zmm2, %zmm0, %k4; kand %k4, %k3
    /* k3 = active & strong ; k4 = active & !strong (weak!) */
    kand %k2, %k3
    knot %k3, %k4
    kand %k2, %k4

    /* ---- WEAK FILTER (written into zmm22..25 = p1_w, p0_w, q0_w, q1_w) ---- */
    /* delta = (9*(q0-p0) - 3*(q1-p1) + 8) >> 4 */
    vpsubd  %zmm11, %zmm12, %zmm0       /* q0 - p0 */
    vpmulld .Lhevc_c9(%rip){1to16}, %zmm0, %zmm0
    vpsubd  %zmm10, %zmm13, %zmm1       /* q1 - p1 */
    vpmulld .Lhevc_c3(%rip){1to16}, %zmm1, %zmm1
    vpsubd  %zmm1,  %zmm0,  %zmm0
    vpaddd  .Lhevc_c8(%rip){1to16}, %zmm0, %zmm0
    vpsrad  $4, %zmm0, %zmm0             /* delta_raw */
    VABS32  %zmm0, %zmm1, %zmm19
    vpmulld .Lhevc_c10(%rip){1to16}, %zmm17, %zmm2 /* 10*tc */
    vpcmpgtd %zmm1, %zmm2, %k5          /* |delta| < 10*tc */
    kand %k5, %k4                        /* k4 = weak & (|delta| < 10*tc)! */
    vpsubd  %zmm17, %zmm19, %zmm2       /* -tc */
    vpmaxsd %zmm2,  %zmm0,  %zmm0
    vpminsd %zmm17, %zmm0,  %zmm0       /* delta = clip3(-tc, tc, delta) */
    vpaddd  %zmm0,  %zmm11, %zmm23      /* p0_w = clip(0, max, p0 + delta) */
    vpmaxsd %zmm19, %zmm23, %zmm23; vpminsd %zmm18, %zmm23, %zmm23
    vpsubd  %zmm0,  %zmm12, %zmm24      /* q0_w = clip(0, max, q0 - delta) */
    vpmaxsd %zmm19, %zmm24, %zmm24; vpminsd %zmm18, %zmm24, %zmm24
    /* dep = dp < ((beta + (beta>>1)) >> 3) -> k5; deq -> k6 */
    vpsrad  $1, %zmm16, %zmm1
    vpaddd  %zmm16, %zmm1, %zmm1
    vpsrad  $3, %zmm1,  %zmm1            /* th_de */
    vpcmpgtd %zmm20, %zmm1, %k5; kand %k4, %k5
    vpcmpgtd %zmm21, %zmm1, %k6; kand %k4, %k6
    vpsrad  $1, %zmm17, %zmm2            /* tc_half */
    vpsubd  %zmm2, %zmm19, %zmm3        /* -tc_half */
    /* dp1 = clip3(-tc_half, tc_half, (((p2+p0+1)>>1) - p1 + delta) >> 1) */
    vpaddd  %zmm9,  %zmm11, %zmm1
    vpaddd  .Lhevc_c1(%rip){1to16}, %zmm1, %zmm1
    vpsrad  $1, %zmm1, %zmm1
    vpsubd  %zmm10, %zmm1, %zmm1
    vpaddd  %zmm0,  %zmm1, %zmm1
    vpsrad  $1, %zmm1, %zmm1
    vpmaxsd %zmm3, %zmm1, %zmm1; vpminsd %zmm2, %zmm1, %zmm1
    vpaddd  %zmm10, %zmm1, %zmm22
    vpmaxsd %zmm19, %zmm22, %zmm22; vpminsd %zmm18, %zmm22, %zmm22
    /* dq1 = clip3(-tc_half, tc_half, (((q2+q0+1)>>1) - q1 - delta) >> 1) */
    vpaddd  %zmm14, %zmm12, %zmm1
    vpaddd  .Lhevc_c1(%rip){1to16}, %zmm1, %zmm1
    vpsrad  $1, %zmm1, %zmm1
    vpsubd  %zmm13, %zmm1, %zmm1
    vpsubd  %zmm0,  %zmm1, %zmm1
    vpsrad  $1, %zmm1, %zmm1
    vpmaxsd %zmm3, %zmm1, %zmm1; vpminsd %zmm2, %zmm1, %zmm1
    vpaddd  %zmm13, %zmm1, %zmm25
    vpmaxsd %zmm19, %zmm25, %zmm25; vpminsd %zmm18, %zmm25, %zmm25

    /* ---- STRONG FILTER (written under k3 directly after saving originals or into zmm26..31) ---- */
    kmov %k3, %eax
    testl %eax, %eax
    jz .Ldbf_skip_strong_\@
    vpaddd %zmm17, %zmm17, %zmm7        /* tc2 = 2*tc */
    /* p0_s = clip(p0-tc2, p0+tc2, (p2 + 2*p1 + 2*p0 + 2*q0 + q1 + 4) >> 3) */
    vpaddd %zmm10, %zmm11, %zmm0; vpaddd %zmm12, %zmm0, %zmm0; vpaddd %zmm0, %zmm0, %zmm0
    vpaddd %zmm9,  %zmm0, %zmm0; vpaddd %zmm13, %zmm0, %zmm0
    vpaddd .Lhevc_c4(%rip){1to16}, %zmm0, %zmm0; vpsrad $3, %zmm0, %zmm26
    vpsubd %zmm7, %zmm11, %zmm1; vpaddd %zmm7, %zmm11, %zmm2
    vpmaxsd %zmm1, %zmm26, %zmm26; vpminsd %zmm2, %zmm26, %zmm26
    /* p1_s = clip(p1-tc2, p1+tc2, (p2 + p1 + p0 + q0 + 2) >> 2) */
    vpaddd %zmm9, %zmm10, %zmm0; vpaddd %zmm11, %zmm0, %zmm0; vpaddd %zmm12, %zmm0, %zmm0
    vpaddd .Lhevc_c2(%rip){1to16}, %zmm0, %zmm0; vpsrad $2, %zmm0, %zmm27
    vpsubd %zmm7, %zmm10, %zmm1; vpaddd %zmm7, %zmm10, %zmm2
    vpmaxsd %zmm1, %zmm27, %zmm27; vpminsd %zmm2, %zmm27, %zmm27
    /* p2_s = clip(p2-tc2, p2+tc2, (2*p3 + 3*p2 + p1 + p0 + q0 + 4) >> 3) */
    vpaddd %zmm8, %zmm8, %zmm0; vpaddd %zmm9, %zmm0, %zmm0; vpaddd %zmm9, %zmm0, %zmm0
    vpaddd %zmm9, %zmm0, %zmm0; vpaddd %zmm10, %zmm0, %zmm0; vpaddd %zmm11, %zmm0, %zmm0
    vpaddd %zmm12, %zmm0, %zmm0; vpaddd .Lhevc_c4(%rip){1to16}, %zmm0, %zmm0; vpsrad $3, %zmm0, %zmm28
    vpsubd %zmm7, %zmm9, %zmm1; vpaddd %zmm7, %zmm9, %zmm2
    vpmaxsd %zmm1, %zmm28, %zmm28; vpminsd %zmm2, %zmm28, %zmm28
    /* q0_s = clip(q0-tc2, q0+tc2, (p1 + 2*p0 + 2*q0 + 2*q1 + q2 + 4) >> 3) */
    vpaddd %zmm11, %zmm12, %zmm0; vpaddd %zmm13, %zmm0, %zmm0; vpaddd %zmm0, %zmm0, %zmm0
    vpaddd %zmm10, %zmm0, %zmm0; vpaddd %zmm14, %zmm0, %zmm0
    vpaddd .Lhevc_c4(%rip){1to16}, %zmm0, %zmm0; vpsrad $3, %zmm0, %zmm29
    vpsubd %zmm7, %zmm12, %zmm1; vpaddd %zmm7, %zmm12, %zmm2
    vpmaxsd %zmm1, %zmm29, %zmm29; vpminsd %zmm2, %zmm29, %zmm29
    /* q1_s = clip(q1-tc2, q1+tc2, (p0 + q0 + q1 + q2 + 2) >> 2) */
    vpaddd %zmm11, %zmm12, %zmm0; vpaddd %zmm13, %zmm0, %zmm0; vpaddd %zmm14, %zmm0, %zmm0
    vpaddd .Lhevc_c2(%rip){1to16}, %zmm0, %zmm0; vpsrad $2, %zmm0, %zmm30
    vpsubd %zmm7, %zmm13, %zmm1; vpaddd %zmm7, %zmm13, %zmm2
    vpmaxsd %zmm1, %zmm30, %zmm30; vpminsd %zmm2, %zmm30, %zmm30
    /* q2_s = clip(q2-tc2, q2+tc2, (p0 + q0 + q1 + 3*q2 + 2*q3 + 4) >> 3) */
    vpaddd %zmm15, %zmm15, %zmm0; vpaddd %zmm14, %zmm0, %zmm0; vpaddd %zmm14, %zmm0, %zmm0
    vpaddd %zmm14, %zmm0, %zmm0; vpaddd %zmm13, %zmm0, %zmm0; vpaddd %zmm12, %zmm0, %zmm0
    vpaddd %zmm11, %zmm0, %zmm0; vpaddd .Lhevc_c4(%rip){1to16}, %zmm0, %zmm0; vpsrad $3, %zmm0, %zmm31
    vpsubd %zmm7, %zmm14, %zmm1; vpaddd %zmm7, %zmm14, %zmm2
    vpmaxsd %zmm1, %zmm31, %zmm31; vpminsd %zmm2, %zmm31, %zmm31
    /* Commit strong lanes under k3 */
    vmovdqa32 %zmm28, %zmm9{%k3}
    vmovdqa32 %zmm27, %zmm10{%k3}
    vmovdqa32 %zmm26, %zmm11{%k3}
    vmovdqa32 %zmm29, %zmm12{%k3}
    vmovdqa32 %zmm30, %zmm13{%k3}
    vmovdqa32 %zmm31, %zmm14{%k3}
.Ldbf_skip_strong_\@:
    /* Commit weak lanes under k4/k5/k6 */
    vmovdqa32 %zmm23, %zmm11{%k4}
    vmovdqa32 %zmm24, %zmm12{%k4}
    vmovdqa32 %zmm22, %zmm10{%k5}
    vmovdqa32 %zmm25, %zmm13{%k6}
.endm

.p2align 4
.globl mvex_hevc_dbf_h_luma16
.type mvex_hevc_dbf_h_luma16, @function
mvex_hevc_dbf_h_luma16:
    /* Load beta4 & tc4 and expand each of 4 segments to 4 lanes via .Lhevc_idx_q03 */
    vmovdqa32 .Lhevc_idx_q03(%rip), %zmm0
    vloadunpackld  0(%rdx), %zmm1; vloadunpackhd 64(%rdx), %zmm1
    vpermd %zmm1, %zmm0, %zmm16
    vloadunpackld  0(%rcx), %zmm1; vloadunpackhd 64(%rcx), %zmm1
    vpermd %zmm1, %zmm0, %zmm17
    movl %r8d, %eax
    subq $8, %rsp
    movl %eax, 0(%rsp)
    vpbroadcastd 0(%rsp), %zmm18
    addq $8, %rsp
    /* Load 8 rows: r10 = p_y0 - 4*stride_b */
    movq %rsi, %r9; shlq $2, %r9
    movq %rdi, %r10; subq %r9, %r10
    LOAD_U16_16 %r10, %zmm8;  addq %rsi, %r10  /* p3 */
    movq %r10, %r11                              /* save p2 ptr for writeback! */
    LOAD_U16_16 %r10, %zmm9;  addq %rsi, %r10  /* p2 */
    LOAD_U16_16 %r10, %zmm10; addq %rsi, %r10  /* p1 */
    LOAD_U16_16 %r10, %zmm11; addq %rsi, %r10  /* p0 */
    LOAD_U16_16 %r10, %zmm12; addq %rsi, %r10  /* q0 */
    LOAD_U16_16 %r10, %zmm13; addq %rsi, %r10  /* q1 */
    LOAD_U16_16 %r10, %zmm14; addq %rsi, %r10  /* q2 */
    LOAD_U16_16 %r10, %zmm15                     /* q3 */
    HEVC_DBF16_CORE
    /* Only store if any lane in k2 was active; use contiguous 0xFFFF mask (vpackstore packs holes!) */
    kmov %k2, %eax
    testl %eax, %eax
    jz .Ldbfh_done
    movl $0xFFFF, %eax
    kmov %eax, %k1
    STORE_U16_K1 %zmm9,  %r11; addq %rsi, %r11
    STORE_U16_K1 %zmm10, %r11; addq %rsi, %r11
    STORE_U16_K1 %zmm11, %r11; addq %rsi, %r11
    STORE_U16_K1 %zmm12, %r11; addq %rsi, %r11
    STORE_U16_K1 %zmm13, %r11; addq %rsi, %r11
    STORE_U16_K1 %zmm14, %r11
.Ldbfh_done:
    ret
.size mvex_hevc_dbf_h_luma16, .-mvex_hevc_dbf_h_luma16

.section .rodata
.balign 64
/* Stage 1: pack 2 rows (lanes 0..7, 8..15) cols 0..3 or 4..7 into lanes {0,1,4,5,8,9,12,13} or {2,3,6,7,10,11,14,15} */
.Lhevc_tr_lo_e: .long 0,8,0,0, 1,9,0,0, 2,10,0,0, 3,11,0,0
.Lhevc_tr_lo_o: .long 0,0,0,8, 0,0,1,9, 0,0,2,10, 0,0,3,11
.Lhevc_tr_hi_e: .long 4,12,0,0, 5,13,0,0, 6,14,0,0, 7,15,0,0
.Lhevc_tr_hi_o: .long 0,0,4,12, 0,0,5,13, 0,0,6,14, 0,0,7,15
/* Inverse transpose for 16 rows x 4 cols (col0..3 in zmm) -> 4-row quads -> 2 rows/ZMM */
.Lhevc_itr_0: .long 0,4,8,12, 1,5,9,13, 2,6,10,14, 3,7,11,15
.text
.p2align 4
.globl mvex_hevc_dbf_v_luma16
.type mvex_hevc_dbf_v_luma16, @function
mvex_hevc_dbf_v_luma16:
    pushq %rbp
    movq %rsp, %rbp
    subq $576, %rsp
    andq $-64, %rsp         /* 512 B L1 scratch only for saving zmm0..7 rows temporarily */
    vmovdqa32 .Lhevc_idx_q03(%rip), %zmm0
    vloadunpackld  0(%rdx), %zmm1; vloadunpackhd 64(%rdx), %zmm1
    vpermd %zmm1, %zmm0, %zmm16
    vloadunpackld  0(%rcx), %zmm1; vloadunpackhd 64(%rcx), %zmm1
    vpermd %zmm1, %zmm0, %zmm17
    movl %r8d, 512(%rsp)
    vpbroadcastd 512(%rsp), %zmm18

    /* Load 16 rows x 8 uint16 into 8 ZMMs (zmm0..zmm7: each holds [row_2k(0..7), row_2k+1(0..7)]) */
    leaq -8(%rdi), %r10
    movl $0xFF00, %eax; kmov %eax, %k1
    vmovdqa32 .Lhevc_idx_hi2lo8(%rip), %zmm28
    LOAD_U16_16 %r10, %zmm0; addq %rsi, %r10
    LOAD_U16_16 %r10, %zmm8;  addq %rsi, %r10
    vpermd %zmm8, %zmm28, %zmm0{%k1}
    LOAD_U16_16 %r10, %zmm1; addq %rsi, %r10
    LOAD_U16_16 %r10, %zmm8;  addq %rsi, %r10
    vpermd %zmm8, %zmm28, %zmm1{%k1}
    LOAD_U16_16 %r10, %zmm2; addq %rsi, %r10
    LOAD_U16_16 %r10, %zmm8;  addq %rsi, %r10
    vpermd %zmm8, %zmm28, %zmm2{%k1}
    LOAD_U16_16 %r10, %zmm3; addq %rsi, %r10
    LOAD_U16_16 %r10, %zmm8;  addq %rsi, %r10
    vpermd %zmm8, %zmm28, %zmm3{%k1}
    LOAD_U16_16 %r10, %zmm4; addq %rsi, %r10
    LOAD_U16_16 %r10, %zmm8;  addq %rsi, %r10
    vpermd %zmm8, %zmm28, %zmm4{%k1}
    LOAD_U16_16 %r10, %zmm5; addq %rsi, %r10
    LOAD_U16_16 %r10, %zmm8;  addq %rsi, %r10
    vpermd %zmm8, %zmm28, %zmm5{%k1}
    LOAD_U16_16 %r10, %zmm6; addq %rsi, %r10
    LOAD_U16_16 %r10, %zmm8;  addq %rsi, %r10
    vpermd %zmm8, %zmm28, %zmm6{%k1}
    LOAD_U16_16 %r10, %zmm7; addq %rsi, %r10
    LOAD_U16_16 %r10, %zmm8;  addq %rsi, %r10
    vpermd %zmm8, %zmm28, %zmm7{%k1}
    /* Save zmm0..7? No! Compute cols 0..3 -> zmm8..11 AND cols 4..7 -> zmm12..15 directly! */
    movl $0xCCCC, %eax; kmov %eax, %k1
    movl $0x00F0, %eax; kmov %eax, %k2
    movl $0x0F00, %eax; kmov %eax, %k3
    movl $0xF000, %eax; kmov %eax, %k4
    vmovdqa32 .Lhevc_tr_lo_e(%rip), %zmm24
    vmovdqa32 .Lhevc_tr_lo_o(%rip), %zmm25
    vmovdqa32 .Lhevc_tr_hi_e(%rip), %zmm26
    vmovdqa32 .Lhevc_tr_hi_o(%rip), %zmm27
    /* Cols 0..3: quads a0..a3 in zmm20..23 */
    vpermd %zmm0, %zmm24, %zmm20; vpermd %zmm1, %zmm25, %zmm20{%k1}
    vpermd %zmm2, %zmm24, %zmm21; vpermd %zmm3, %zmm25, %zmm21{%k1}
    vpermd %zmm4, %zmm24, %zmm22; vpermd %zmm5, %zmm25, %zmm22{%k1}
    vpermd %zmm6, %zmm24, %zmm23; vpermd %zmm7, %zmm25, %zmm23{%k1}
    vpermf32x4 $0x00, %zmm20, %zmm8;  vpermf32x4 $0x00, %zmm21, %zmm8{%k2};  vpermf32x4 $0x00, %zmm22, %zmm8{%k3};  vpermf32x4 $0x00, %zmm23, %zmm8{%k4}
    vpermf32x4 $0x55, %zmm20, %zmm9;  vpermf32x4 $0x55, %zmm21, %zmm9{%k2};  vpermf32x4 $0x55, %zmm22, %zmm9{%k3};  vpermf32x4 $0x55, %zmm23, %zmm9{%k4}
    vpermf32x4 $0xAA, %zmm20, %zmm10; vpermf32x4 $0xAA, %zmm21, %zmm10{%k2}; vpermf32x4 $0xAA, %zmm22, %zmm10{%k3}; vpermf32x4 $0xAA, %zmm23, %zmm10{%k4}
    vpermf32x4 $0xFF, %zmm20, %zmm11; vpermf32x4 $0xFF, %zmm21, %zmm11{%k2}; vpermf32x4 $0xFF, %zmm22, %zmm11{%k3}; vpermf32x4 $0xFF, %zmm23, %zmm11{%k4}
    /* Cols 4..7: quads b0..b3 in zmm20..23 */
    vpermd %zmm0, %zmm26, %zmm20; vpermd %zmm1, %zmm27, %zmm20{%k1}
    vpermd %zmm2, %zmm26, %zmm21; vpermd %zmm3, %zmm27, %zmm21{%k1}
    vpermd %zmm4, %zmm26, %zmm22; vpermd %zmm5, %zmm27, %zmm22{%k1}
    vpermd %zmm6, %zmm26, %zmm23; vpermd %zmm7, %zmm27, %zmm23{%k1}
    vpermf32x4 $0x00, %zmm20, %zmm12; vpermf32x4 $0x00, %zmm21, %zmm12{%k2}; vpermf32x4 $0x00, %zmm22, %zmm12{%k3}; vpermf32x4 $0x00, %zmm23, %zmm12{%k4}
    vpermf32x4 $0x55, %zmm20, %zmm13; vpermf32x4 $0x55, %zmm21, %zmm13{%k2}; vpermf32x4 $0x55, %zmm22, %zmm13{%k3}; vpermf32x4 $0x55, %zmm23, %zmm13{%k4}
    vpermf32x4 $0xAA, %zmm20, %zmm14; vpermf32x4 $0xAA, %zmm21, %zmm14{%k2}; vpermf32x4 $0xAA, %zmm22, %zmm14{%k3}; vpermf32x4 $0xAA, %zmm23, %zmm14{%k4}
    vpermf32x4 $0xFF, %zmm20, %zmm15; vpermf32x4 $0xFF, %zmm21, %zmm15{%k2}; vpermf32x4 $0xFF, %zmm22, %zmm15{%k3}; vpermf32x4 $0xFF, %zmm23, %zmm15{%k4}

    HEVC_DBF16_CORE
    kmov %k2, %eax
    testl %eax, %eax
    jz .Ldbfv_done

    /* Inverse transpose 6 modified cols (zmm9=p2, zmm10=p1, zmm11=p0, zmm12=q0, zmm13=q1, zmm14=q2)
     * into 16 rows x 6 uint16! Process 4-row quads q=0..3 using 2x 4x4 in-register transposes! */
    vmovdqa32 .Lhevc_itr_0(%rip), %zmm28
    movl $0x00F0, %edx; kmov %edx, %k2
    movl $0x0F00, %edx; kmov %edx, %k3
    movl $0xF000, %edx; kmov %edx, %k4
    movl $0x000F, %edx; kmov %edx, %k5
    movl $0x0030, %edx; kmov %edx, %k6   /* lanes 4..5 for q1,q2! */
    movl $0x003F, %edx; kmov %edx, %k1   /* 6 pixels p2..q2 */
    leaq -6(%rdi), %r10
    testl $0xF, %eax
    jz .Ldbfv_q0_skip
    /* Quad 0: pack [p2(q), p1(q), p0(q), q0(q)] into zmm0 and [q1(q), q2(q), 0, 0] into zmm1 */
    vpermf32x4 $0x00, %zmm9,  %zmm0
    vpermf32x4 $0x00, %zmm10, %zmm0{%k2}
    vpermf32x4 $0x00, %zmm11, %zmm0{%k3}
    vpermf32x4 $0x00, %zmm12, %zmm0{%k4}
    vpermd %zmm0, %zmm28, %zmm0           /* 4x4 transpose: quarter r = [p2,p1,p0,q0] of row r! */
    vpermf32x4 $0x00, %zmm13, %zmm1
    vpermf32x4 $0x00, %zmm14, %zmm1{%k2}
    vpermd %zmm1, %zmm28, %zmm1           /* quarter r = [q1,q2,*,*] of row r! */
    /* Emit 4 rows of quad 0 */
    vpermf32x4 $0x00, %zmm0, %zmm2; vpermf32x4 $0x00, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    vpermf32x4 $0x55, %zmm0, %zmm2; vpermf32x4 $0x55, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    vpermf32x4 $0xAA, %zmm0, %zmm2; vpermf32x4 $0xAA, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    vpermf32x4 $0xFF, %zmm0, %zmm2; vpermf32x4 $0xFF, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    jmp .Ldbfv_q0_next
.Ldbfv_q0_skip:
    leaq (%r10, %rsi, 4), %r10
.Ldbfv_q0_next:
    testl $0xF0, %eax
    jz .Ldbfv_q1_skip
    /* Quad 1: pack [p2(q), p1(q), p0(q), q0(q)] into zmm0 and [q1(q), q2(q), 0, 0] into zmm1 */
    vpermf32x4 $0x55, %zmm9,  %zmm0
    vpermf32x4 $0x55, %zmm10, %zmm0{%k2}
    vpermf32x4 $0x55, %zmm11, %zmm0{%k3}
    vpermf32x4 $0x55, %zmm12, %zmm0{%k4}
    vpermd %zmm0, %zmm28, %zmm0           /* 4x4 transpose: quarter r = [p2,p1,p0,q0] of row r! */
    vpermf32x4 $0x55, %zmm13, %zmm1
    vpermf32x4 $0x55, %zmm14, %zmm1{%k2}
    vpermd %zmm1, %zmm28, %zmm1           /* quarter r = [q1,q2,*,*] of row r! */
    /* Emit 4 rows of quad 1 */
    vpermf32x4 $0x00, %zmm0, %zmm2; vpermf32x4 $0x00, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    vpermf32x4 $0x55, %zmm0, %zmm2; vpermf32x4 $0x55, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    vpermf32x4 $0xAA, %zmm0, %zmm2; vpermf32x4 $0xAA, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    vpermf32x4 $0xFF, %zmm0, %zmm2; vpermf32x4 $0xFF, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    jmp .Ldbfv_q1_next
.Ldbfv_q1_skip:
    leaq (%r10, %rsi, 4), %r10
.Ldbfv_q1_next:
    testl $0xF00, %eax
    jz .Ldbfv_q2_skip
    /* Quad 2: pack [p2(q), p1(q), p0(q), q0(q)] into zmm0 and [q1(q), q2(q), 0, 0] into zmm1 */
    vpermf32x4 $0xAA, %zmm9,  %zmm0
    vpermf32x4 $0xAA, %zmm10, %zmm0{%k2}
    vpermf32x4 $0xAA, %zmm11, %zmm0{%k3}
    vpermf32x4 $0xAA, %zmm12, %zmm0{%k4}
    vpermd %zmm0, %zmm28, %zmm0           /* 4x4 transpose: quarter r = [p2,p1,p0,q0] of row r! */
    vpermf32x4 $0xAA, %zmm13, %zmm1
    vpermf32x4 $0xAA, %zmm14, %zmm1{%k2}
    vpermd %zmm1, %zmm28, %zmm1           /* quarter r = [q1,q2,*,*] of row r! */
    /* Emit 4 rows of quad 2 */
    vpermf32x4 $0x00, %zmm0, %zmm2; vpermf32x4 $0x00, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    vpermf32x4 $0x55, %zmm0, %zmm2; vpermf32x4 $0x55, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    vpermf32x4 $0xAA, %zmm0, %zmm2; vpermf32x4 $0xAA, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    vpermf32x4 $0xFF, %zmm0, %zmm2; vpermf32x4 $0xFF, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    jmp .Ldbfv_q2_next
.Ldbfv_q2_skip:
    leaq (%r10, %rsi, 4), %r10
.Ldbfv_q2_next:
    testl $0xF000, %eax
    jz .Ldbfv_q3_skip
    /* Quad 3: pack [p2(q), p1(q), p0(q), q0(q)] into zmm0 and [q1(q), q2(q), 0, 0] into zmm1 */
    vpermf32x4 $0xFF, %zmm9,  %zmm0
    vpermf32x4 $0xFF, %zmm10, %zmm0{%k2}
    vpermf32x4 $0xFF, %zmm11, %zmm0{%k3}
    vpermf32x4 $0xFF, %zmm12, %zmm0{%k4}
    vpermd %zmm0, %zmm28, %zmm0           /* 4x4 transpose: quarter r = [p2,p1,p0,q0] of row r! */
    vpermf32x4 $0xFF, %zmm13, %zmm1
    vpermf32x4 $0xFF, %zmm14, %zmm1{%k2}
    vpermd %zmm1, %zmm28, %zmm1           /* quarter r = [q1,q2,*,*] of row r! */
    /* Emit 4 rows of quad 3 */
    vpermf32x4 $0x00, %zmm0, %zmm2; vpermf32x4 $0x00, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    vpermf32x4 $0x55, %zmm0, %zmm2; vpermf32x4 $0x55, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    vpermf32x4 $0xAA, %zmm0, %zmm2; vpermf32x4 $0xAA, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    vpermf32x4 $0xFF, %zmm0, %zmm2; vpermf32x4 $0xFF, %zmm1, %zmm2{%k6}; STORE_U16_K1 %zmm2, %r10; addq %rsi, %r10
    jmp .Ldbfv_q3_next
.Ldbfv_q3_skip:
    leaq (%r10, %rsi, 4), %r10
.Ldbfv_q3_next:
.Ldbfv_done:
    movq %rbp, %rsp
    popq %rbp
    ret
.size mvex_hevc_dbf_v_luma16, .-mvex_hevc_dbf_v_luma16

.p2align 4
.globl mvex_hevc_dbf_h_chroma8_uv
.type mvex_hevc_dbf_h_chroma8_uv, @function
mvex_hevc_dbf_h_chroma8_uv:
    pushq %rbp
    movq %rsp, %rbp
    andq $-64, %rsp
    subq $64, %rsp
    movq  0(%rcx), %rax; movq %rax,  0(%rsp)
    movq  8(%rcx), %rax; movq %rax,  8(%rsp)
    movq  0(%r8),  %rax; movq %rax, 16(%rsp)
    movq  8(%r8),  %rax; movq %rax, 24(%rsp)
    movl  %r9d, 32(%rsp)
    vmovdqa32 0(%rsp), %zmm20
    vmovdqa32 .Lhevc_idx_rep2_uv(%rip), %zmm21
    vpermd %zmm20, %zmm21, %zmm20              /* tc: 8 U + 8 V */
    vpbroadcastd .Lhevc_c0(%rip), %zmm26
    vpbroadcastd .Lhevc_c4(%rip), %zmm27
    vpbroadcastd 32(%rsp), %zmm28               /* max_pel */
    vpsubd %zmm20, %zmm26, %zmm21              /* -tc */
    movl $0x00FF, %eax; kmov %eax, %k1
    movl $0xFF00, %eax; kmov %eax, %k2
    /* Load p1 (y-2), p0 (y-1), q0 (y+0), q1 (y+1) for U (0..7) + V (8..15) */
    movq %rdi, %r10; subq %rdx, %r10; subq %rdx, %r10
    movq %rsi, %r11; subq %rdx, %r11; subq %rdx, %r11
    LOAD_U16_16 %r10, %zmm0; LOAD_U16_16 %r11, %zmm4; valignd $8, %zmm4, %zmm4, %zmm4; vmovdqa32 %zmm4, %zmm0{%k2}
    addq %rdx, %r10; addq %rdx, %r11
    LOAD_U16_16 %r10, %zmm1; LOAD_U16_16 %r11, %zmm4; valignd $8, %zmm4, %zmm4, %zmm4; vmovdqa32 %zmm4, %zmm1{%k2}
    addq %rdx, %r10; addq %rdx, %r11
    LOAD_U16_16 %r10, %zmm2; LOAD_U16_16 %r11, %zmm4; valignd $8, %zmm4, %zmm4, %zmm4; vmovdqa32 %zmm4, %zmm2{%k2}
    addq %rdx, %r10; addq %rdx, %r11
    LOAD_U16_16 %r10, %zmm3; LOAD_U16_16 %r11, %zmm4; valignd $8, %zmm4, %zmm4, %zmm4; vmovdqa32 %zmm4, %zmm3{%k2}
    /* delta = clip3(-tc, tc, ((((q0 - p0) << 2) + p1 - q1 + 4) >> 3)) */
    vpsubd %zmm1, %zmm2, %zmm5
    vpslld $2, %zmm5, %zmm5
    vpaddd %zmm0, %zmm5, %zmm5
    vpsubd %zmm3, %zmm5, %zmm5
    vpaddd %zmm27, %zmm5, %zmm5
    vpsrad $3, %zmm5, %zmm5
    vpmaxsd %zmm21, %zmm5, %zmm5
    vpminsd %zmm20, %zmm5, %zmm5
    vpaddd  %zmm5, %zmm1, %zmm1; vpmaxsd %zmm26, %zmm1, %zmm1; vpminsd %zmm28, %zmm1, %zmm1
    vpsubd  %zmm5, %zmm2, %zmm2; vpmaxsd %zmm26, %zmm2, %zmm2; vpminsd %zmm28, %zmm2, %zmm2
    /* Write back p0 (y-1) and q0 (y+0) for U (low 8) and V (high 8) */
    movq %rdi, %r10; subq %rdx, %r10
    movq %rsi, %r11; subq %rdx, %r11
    STORE_U16_K1 %zmm1, %r10
    valignd $8, %zmm1, %zmm1, %zmm1
    STORE_U16_K1 %zmm1, %r11
    STORE_U16_K1 %zmm2, %rdi
    valignd $8, %zmm2, %zmm2, %zmm2
    STORE_U16_K1 %zmm2, %rsi
    movq %rbp, %rsp
    popq %rbp
    ret
.size mvex_hevc_dbf_h_chroma8_uv, .-mvex_hevc_dbf_h_chroma8_uv

.p2align 4
.globl mvex_hevc_dbf_v_chroma8_uv
.type mvex_hevc_dbf_v_chroma8_uv, @function
mvex_hevc_dbf_v_chroma8_uv:
    pushq %rbp
    movq %rsp, %rbp
    andq $-64, %rsp
    subq $320, %rsp
    /* Pack tc_u4 + tc_v4 into 0(%rsp) and max_pel at 32(%rsp) */
    movq  0(%rcx), %rax; movq %rax,  0(%rsp)
    movq  8(%rcx), %rax; movq %rax,  8(%rsp)
    movq  0(%r8),  %rax; movq %rax, 16(%rsp)
    movq  8(%r8),  %rax; movq %rax, 24(%rsp)
    movl  %r9d, 32(%rsp)
    vmovdqa32 0(%rsp), %zmm20
    vmovdqa32 .Lhevc_idx_rep2_uv(%rip), %zmm21
    vpermd %zmm20, %zmm21, %zmm20
    vpbroadcastd .Lhevc_c0(%rip), %zmm26
    vpbroadcastd .Lhevc_c4(%rip), %zmm27
    vpbroadcastd 32(%rsp), %zmm28
    vpsubd %zmm20, %zmm26, %zmm21
    /* Gather 8 rows x 4 uint16 (8B) of U into 64/128(%rsp) and V into 192/256(%rsp) */
    movq %rdi, %r10; movq %rsi, %r11
    movq -4(%r10), %rax; movq %rax, 64(%rsp); addq %rdx, %r10
    movq -4(%r11), %rax; movq %rax, 192(%rsp); addq %rdx, %r11
    movq -4(%r10), %rax; movq %rax, 72(%rsp); addq %rdx, %r10
    movq -4(%r11), %rax; movq %rax, 200(%rsp); addq %rdx, %r11
    movq -4(%r10), %rax; movq %rax, 80(%rsp); addq %rdx, %r10
    movq -4(%r11), %rax; movq %rax, 208(%rsp); addq %rdx, %r11
    movq -4(%r10), %rax; movq %rax, 88(%rsp); addq %rdx, %r10
    movq -4(%r11), %rax; movq %rax, 216(%rsp); addq %rdx, %r11
    movq -4(%r10), %rax; movq %rax, 128(%rsp); addq %rdx, %r10
    movq -4(%r11), %rax; movq %rax, 256(%rsp); addq %rdx, %r11
    movq -4(%r10), %rax; movq %rax, 136(%rsp); addq %rdx, %r10
    movq -4(%r11), %rax; movq %rax, 264(%rsp); addq %rdx, %r11
    movq -4(%r10), %rax; movq %rax, 144(%rsp); addq %rdx, %r10
    movq -4(%r11), %rax; movq %rax, 272(%rsp); addq %rdx, %r11
    movq -4(%r10), %rax; movq %rax, 152(%rsp); addq %rdx, %r10
    movq -4(%r11), %rax; movq %rax, 280(%rsp); addq %rdx, %r11
    vmovdqa32  64(%rsp){uint16}, %zmm0
    vmovdqa32 128(%rsp){uint16}, %zmm1
    vmovdqa32 192(%rsp){uint16}, %zmm2
    vmovdqa32 256(%rsp){uint16}, %zmm3
    vmovdqa32 .Lhevc_idx_t4x4(%rip), %zmm29
    vpermd %zmm0, %zmm29, %zmm0
    vpermd %zmm1, %zmm29, %zmm1
    vpermd %zmm2, %zmm29, %zmm2
    vpermd %zmm3, %zmm29, %zmm3
    movl $0x00F0, %eax; kmov %eax, %k1
    movl $0x0F00, %eax; kmov %eax, %k2
    movl $0xF000, %eax; kmov %eax, %k3
    /* Assemble zmm4=p1, zmm5=p0, zmm6=q0, zmm7=q1 across all 16 rows (8 U + 8 V) */
    vpermf32x4 $0x00, %zmm0, %zmm4; vpermf32x4 $0x00, %zmm1, %zmm4{%k1}
    vpermf32x4 $0x00, %zmm2, %zmm4{%k2}; vpermf32x4 $0x00, %zmm3, %zmm4{%k3}
    vpermf32x4 $0x55, %zmm0, %zmm5; vpermf32x4 $0x55, %zmm1, %zmm5{%k1}
    vpermf32x4 $0x55, %zmm2, %zmm5{%k2}; vpermf32x4 $0x55, %zmm3, %zmm5{%k3}
    vpermf32x4 $0xAA, %zmm0, %zmm6; vpermf32x4 $0xAA, %zmm1, %zmm6{%k1}
    vpermf32x4 $0xAA, %zmm2, %zmm6{%k2}; vpermf32x4 $0xAA, %zmm3, %zmm6{%k3}
    vpermf32x4 $0xFF, %zmm0, %zmm7; vpermf32x4 $0xFF, %zmm1, %zmm7{%k1}
    vpermf32x4 $0xFF, %zmm2, %zmm7{%k2}; vpermf32x4 $0xFF, %zmm3, %zmm7{%k3}
    /* 16-lane chroma DBF */
    vpsubd  %zmm5, %zmm6, %zmm8
    vpslld  $2, %zmm8, %zmm8
    vpaddd  %zmm4, %zmm8, %zmm8
    vpsubd  %zmm7, %zmm8, %zmm8
    vpaddd  %zmm27, %zmm8, %zmm8
    vpsrad  $3, %zmm8, %zmm8
    vpmaxsd %zmm21, %zmm8, %zmm8
    vpminsd %zmm20, %zmm8, %zmm8
    vpaddd  %zmm8, %zmm5, %zmm5; vpmaxsd %zmm26, %zmm5, %zmm5; vpminsd %zmm28, %zmm5, %zmm5
    vpsubd  %zmm8, %zmm6, %zmm6; vpmaxsd %zmm26, %zmm6, %zmm6; vpminsd %zmm28, %zmm6, %zmm6
    /* Pack [p0', q0'] as 16 x uint32 -> 0(%rsp), scatter 4 bytes/row */
    vpslld  $16, %zmm6, %zmm6
    vpord   %zmm5, %zmm6, %zmm6
    vmovdqa32 %zmm6, 0(%rsp)
    movq %rdi, %r10; movq %rsi, %r11
    movl 0(%rsp), %eax; movl %eax, -2(%r10); addq %rdx, %r10
    movl 32(%rsp), %eax; movl %eax, -2(%r11); addq %rdx, %r11
    movl 4(%rsp), %eax; movl %eax, -2(%r10); addq %rdx, %r10
    movl 36(%rsp), %eax; movl %eax, -2(%r11); addq %rdx, %r11
    movl 8(%rsp), %eax; movl %eax, -2(%r10); addq %rdx, %r10
    movl 40(%rsp), %eax; movl %eax, -2(%r11); addq %rdx, %r11
    movl 12(%rsp), %eax; movl %eax, -2(%r10); addq %rdx, %r10
    movl 44(%rsp), %eax; movl %eax, -2(%r11); addq %rdx, %r11
    movl 16(%rsp), %eax; movl %eax, -2(%r10); addq %rdx, %r10
    movl 48(%rsp), %eax; movl %eax, -2(%r11); addq %rdx, %r11
    movl 20(%rsp), %eax; movl %eax, -2(%r10); addq %rdx, %r10
    movl 52(%rsp), %eax; movl %eax, -2(%r11); addq %rdx, %r11
    movl 24(%rsp), %eax; movl %eax, -2(%r10); addq %rdx, %r10
    movl 56(%rsp), %eax; movl %eax, -2(%r11); addq %rdx, %r11
    movl 28(%rsp), %eax; movl %eax, -2(%r10); addq %rdx, %r10
    movl 60(%rsp), %eax; movl %eax, -2(%r11); addq %rdx, %r11
    movq %rbp, %rsp
    popq %rbp
    ret
.size mvex_hevc_dbf_v_chroma8_uv, .-mvex_hevc_dbf_v_chroma8_uv

.p2align 4
.globl mvex_hevc_sao_bo_row
.type mvex_hevc_sao_bo_row, @function
mvex_hevc_sao_bo_row:
    testl %edx, %edx
    jz .Lsbo_done
    vpbroadcastd  0(%r9), %zmm20
    vpbroadcastd  4(%r9), %zmm21
    vpbroadcastd  8(%r9), %zmm22
    vpbroadcastd 12(%r9), %zmm23
    vpbroadcastd .Lhevc_c0(%rip), %zmm28
    vpbroadcastd 8(%rsp), %zmm29       /* max_pel */
    /* Build 4 band index vectors bp, (bp+1)&31, (bp+2)&31, (bp+3)&31 */
    subq $32, %rsp
    movl %r8d, %eax; andl $31, %eax; movl %eax,  0(%rsp)
    incl %eax;        andl $31, %eax; movl %eax,  4(%rsp)
    incl %eax;        andl $31, %eax; movl %eax,  8(%rsp)
    incl %eax;        andl $31, %eax; movl %eax, 12(%rsp)
    vpbroadcastd  0(%rsp), %zmm24
    vpbroadcastd  4(%rsp), %zmm25
    vpbroadcastd  8(%rsp), %zmm26
    vpbroadcastd 12(%rsp), %zmm27
    addq $32, %rsp
    cmpl $5, %ecx
    je .Lsbo_sh5
    /* 8-bit: bo_shift = 3 */
.Lsbo_l3:
    movl $0xFFFF, %eax
    cmpl $16, %edx
    jae .Lsbo_l3_m
    movl $1, %eax; movl %edx, %ecx; shll %cl, %eax; decl %eax
.Lsbo_l3_m:
    kmov %eax, %k1
    LOAD_U16_16 %rsi, %zmm0
    vpsrld $3, %zmm0, %zmm1
    vpcmpeqd %zmm24, %zmm1, %k2; vpaddd %zmm20, %zmm0, %zmm0{%k2}
    vpcmpeqd %zmm25, %zmm1, %k2; vpaddd %zmm21, %zmm0, %zmm0{%k2}
    vpcmpeqd %zmm26, %zmm1, %k2; vpaddd %zmm22, %zmm0, %zmm0{%k2}
    vpcmpeqd %zmm27, %zmm1, %k2; vpaddd %zmm23, %zmm0, %zmm0{%k2}
    vpmaxsd %zmm28, %zmm0, %zmm0
    vpminsd %zmm29, %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq $32, %rsi; addq $32, %rdi
    subl $16, %edx; jg .Lsbo_l3
    ret
.Lsbo_sh5:
    /* 10-bit: bo_shift = 5 */
.Lsbo_l5:
    movl $0xFFFF, %eax
    cmpl $16, %edx
    jae .Lsbo_l5_m
    movl $1, %eax; movl %edx, %ecx; shll %cl, %eax; decl %eax
.Lsbo_l5_m:
    kmov %eax, %k1
    LOAD_U16_16 %rsi, %zmm0
    vpsrld $5, %zmm0, %zmm1
    vpcmpeqd %zmm24, %zmm1, %k2; vpaddd %zmm20, %zmm0, %zmm0{%k2}
    vpcmpeqd %zmm25, %zmm1, %k2; vpaddd %zmm21, %zmm0, %zmm0{%k2}
    vpcmpeqd %zmm26, %zmm1, %k2; vpaddd %zmm22, %zmm0, %zmm0{%k2}
    vpcmpeqd %zmm27, %zmm1, %k2; vpaddd %zmm23, %zmm0, %zmm0{%k2}
    vpmaxsd %zmm28, %zmm0, %zmm0
    vpminsd %zmm29, %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq $32, %rsi; addq $32, %rdi
    subl $16, %edx; jg .Lsbo_l5
.Lsbo_done:
    ret
.size mvex_hevc_sao_bo_row, .-mvex_hevc_sao_bo_row

.p2align 4
.globl mvex_hevc_sao_eo_row
.type mvex_hevc_sao_eo_row, @function
mvex_hevc_sao_eo_row:
    testl %r8d, %r8d
    jz .Lseo_done
    vloadunpackld  0(%r9), %zmm30
    vloadunpackhd 64(%r9), %zmm30    /* zmm30[0..4] = eo_lut5! */
    vpbroadcastd .Lhevc_c0(%rip), %zmm26
    vpbroadcastd .Lhevc_c1(%rip), %zmm27
    vpbroadcastd .Lhevc_c2(%rip), %zmm28
    vpbroadcastd 8(%rsp), %zmm29     /* max_pel */
.Lseo_loop:
    movl $0xFFFF, %eax
    cmpl $16, %r8d
    jae .Lseo_mok
    movq %rcx, %r10
    movl $1, %eax; movl %r8d, %ecx; shll %cl, %eax; decl %eax
    movq %r10, %rcx
.Lseo_mok:
    kmov %eax, %k1
    LOAD_U16_16 %rsi, %zmm0          /* v  */
    LOAD_U16_16 %rdx, %zmm1          /* n0 */
    LOAD_U16_16 %rcx, %zmm2          /* n1 */
    vmovdqa32 %zmm28, %zmm3          /* idx = 2 */
    vpcmpgtd %zmm1, %zmm0, %k2; vpaddd %zmm27, %zmm3, %zmm3{%k2} /* v > n0 */
    vpcmpgtd %zmm0, %zmm1, %k2; vpsubd %zmm27, %zmm3, %zmm3{%k2} /* v < n0 */
    vpcmpgtd %zmm2, %zmm0, %k2; vpaddd %zmm27, %zmm3, %zmm3{%k2} /* v > n1 */
    vpcmpgtd %zmm0, %zmm2, %k2; vpsubd %zmm27, %zmm3, %zmm3{%k2} /* v < n1 */
    vpermd %zmm30, %zmm3, %zmm4     /* 1-insn 16-way LUT lookup! */
    vpaddd %zmm4, %zmm0, %zmm0
    vpmaxsd %zmm26, %zmm0, %zmm0
    vpminsd %zmm29, %zmm0, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    addq $32, %rsi; addq $32, %rdx; addq $32, %rcx; addq $32, %rdi
    subl $16, %r8d; jg .Lseo_loop
.Lseo_done:
    ret
.size mvex_hevc_sao_eo_row, .-mvex_hevc_sao_eo_row

.p2align 4
.globl mvex_hevc_intra_dc
.type mvex_hevc_intra_dc, @function
mvex_hevc_intra_dc:
    subq $8, %rsp
    movl %edx, 0(%rsp)
    vpbroadcastd 0(%rsp), %zmm0
    addq $8, %rsp
    cmpl $16, %ecx
    ja .Lidc_32
    movl $1, %eax; shll %cl, %eax; decl %eax; kmov %eax, %k1
    movl %ecx, %r8d
.Lidc_sm:
    STORE_U16_K1 %zmm0, %rdi
    addq %rsi, %rdi
    decl %r8d; jnz .Lidc_sm
    ret
.Lidc_32:
    movl $0xFFFF, %eax; kmov %eax, %k1
    movl %ecx, %r8d
.Lidc_32_row:
    STORE_U16_K1 %zmm0, %rdi
    STORE_U16_OFF_K1 %zmm0, %rdi, 32
    addq %rsi, %rdi
    decl %r8d; jnz .Lidc_32_row
    ret
.size mvex_hevc_intra_dc, .-mvex_hevc_intra_dc

.p2align 4
.globl mvex_hevc_intra_planar
.type mvex_hevc_intra_planar, @function
mvex_hevc_intra_planar:
    /* n = 1 << log2_sz (r8d = log2_sz) */
    movl $1, %r9d; movq %rcx, %r10; movl %r8d, %ecx; shll %cl, %r9d; movq %r10, %rcx
    /* r9d = n, r8d = log2_sz, sh = log2_sz + 1 */
    subq $32, %rsp
    movzwl (%rdx, %r9, 2), %eax; movl %eax, 0(%rsp)   /* tr = top[n] */
    movzwl (%rcx, %r9, 2), %eax; movl %eax, 4(%rsp)   /* bl = left[n] */
    movl %r9d, 8(%rsp)                                   /* n */
    leal -1(%r9d), %eax; movl %eax, 12(%rsp)           /* n - 1 */
    leal 1(%r8d), %eax;  movl %eax, 16(%rsp)           /* sh = log2_sz + 1 */
    vpbroadcastd  0(%rsp), %zmm20                        /* tr */
    vpbroadcastd  4(%rsp), %zmm21                        /* bl */
    vpbroadcastd  8(%rsp), %zmm22                        /* n */
    vpbroadcastd 12(%rsp), %zmm23                        /* n - 1 */
    vpbroadcastd 16(%rsp), %zmm24                        /* sh (for vpsravd!) */
    vmovdqa32 .Lhevc_idx_0_15(%rip), %zmm25              /* x = 0..15 */
    vpbroadcastd .Lhevc_c1(%rip), %zmm26
    addq $32, %rsp

    cmpl $32, %r9d
    je .Lipl_32
    /* n in {4, 8, 16}: entire row fits in 1 ZMM! */
    movq %rcx, %r10; movl $1, %eax; movl %r9d, %ecx; shll %cl, %eax; decl %eax; kmov %eax, %k1; movq %r10, %rcx
    LOAD_U16_16 %rdx, %zmm16                             /* top[0..n-1] */
    vpsubd %zmm25, %zmm23, %zmm17                       /* w_l = n - 1 - x */
    vpaddd %zmm26, %zmm25, %zmm18                       /* x + 1 */
    vpmulld %zmm20, %zmm18, %zmm18                      /* (x + 1) * tr */
    vpaddd %zmm22, %zmm18, %zmm18                       /* (x + 1) * tr + n */
    vmovdqa32 %zmm23, %zmm19                             /* y_wtop = n - 1 - y */
    vmovdqa32 %zmm21, %zmm27                             /* y_bl = (y + 1) * bl */
    xorl %r10d, %r10d
.Lipl_sm_row:
    movzwl (%rcx, %r10, 2), %eax
    subq $8, %rsp; movl %eax, 0(%rsp); vpbroadcastd 0(%rsp), %zmm0; addq $8, %rsp
    vpmulld %zmm17, %zmm0,  %zmm1                       /* (n-1-x)*ly */
    vpmulld %zmm19, %zmm16, %zmm2                       /* (n-1-y)*top[x] */
    vpaddd  %zmm18, %zmm1,  %zmm1
    vpaddd  %zmm27, %zmm2,  %zmm2
    vpaddd  %zmm2,  %zmm1,  %zmm1
    vpsravd %zmm24, %zmm1,  %zmm1                       /* >> (log2_sz + 1) */
    STORE_U16_K1 %zmm1, %rdi
    vpsubd  %zmm26, %zmm19, %zmm19                      /* y_wtop-- */
    vpaddd  %zmm21, %zmm27, %zmm27                      /* y_bl += bl */
    addq %rsi, %rdi
    incl %r10d; cmpl %r9d, %r10d; jb .Lipl_sm_row
    ret
.Lipl_32:
    movl $0xFFFF, %eax; kmov %eax, %k1
    LOAD_U16_16 %rdx, %zmm16                             /* top[0..15] */
    LOAD_U16_OFF %rdx, 32, %zmm15                        /* top[16..31] */
    vpaddd .Lhevc_c16(%rip){1to16}, %zmm25, %zmm28      /* x_hi = 16..31 */
    vpsubd %zmm25, %zmm23, %zmm17                       /* 31 - x_lo */
    vpsubd %zmm28, %zmm23, %zmm14                       /* 31 - x_hi */
    vpaddd %zmm26, %zmm25, %zmm18; vpmulld %zmm20, %zmm18, %zmm18; vpaddd %zmm22, %zmm18, %zmm18
    vpaddd %zmm26, %zmm28, %zmm13; vpmulld %zmm20, %zmm13, %zmm13; vpaddd %zmm22, %zmm13, %zmm13
    vmovdqa32 %zmm23, %zmm19
    vmovdqa32 %zmm21, %zmm27
    xorl %r10d, %r10d
.Lipl_32_row:
    movzwl (%rcx, %r10, 2), %eax
    subq $8, %rsp; movl %eax, 0(%rsp); vpbroadcastd 0(%rsp), %zmm0; addq $8, %rsp
    vpmulld %zmm17, %zmm0,  %zmm1; vpmulld %zmm19, %zmm16, %zmm2
    vpaddd  %zmm18, %zmm1,  %zmm1; vpaddd  %zmm27, %zmm2,  %zmm2
    vpaddd  %zmm2,  %zmm1,  %zmm1; vpsrad  $6,      %zmm1,  %zmm1
    STORE_U16_K1 %zmm1, %rdi
    vpmulld %zmm14, %zmm0,  %zmm1; vpmulld %zmm19, %zmm15, %zmm2
    vpaddd  %zmm13, %zmm1,  %zmm1; vpaddd  %zmm27, %zmm2,  %zmm2
    vpaddd  %zmm2,  %zmm1,  %zmm1; vpsrad  $6,      %zmm1,  %zmm1
    STORE_U16_OFF_K1 %zmm1, %rdi, 32
    vpsubd  %zmm26, %zmm19, %zmm19
    vpaddd  %zmm21, %zmm27, %zmm27
    addq %rsi, %rdi
    incl %r10d; cmpl $32, %r10d; jb .Lipl_32_row
    ret
.size mvex_hevc_intra_planar, .-mvex_hevc_intra_planar

.p2align 4
.globl mvex_hevc_intra_ang_v
.type mvex_hevc_intra_ang_v, @function
mvex_hevc_intra_ang_v:
    /* rdi=dst, rsi=ds_b, rdx=ref_p0, ecx=n, r8d=angle */
    vpbroadcastd .Lhevc_c16(%rip), %zmm20
    movl $0xFFFF, %eax
    cmpl $16, %ecx
    jae .Liav_mok
    movl $1, %eax; shll %cl, %eax; decl %eax
.Liav_mok:
    kmov %eax, %k1
    movl %r8d, %r9d          /* pos = (y + 1) * angle, starts at 1*angle */
    movl %ecx, %r10d         /* row counter = n */
    subq $16, %rsp
.Liav_row:
    movl %r9d, %eax
    sarl $5, %eax             /* i_idx = pos >> 5 */
    movl %r9d, %r11d
    andl $31, %r11d           /* i_fact = pos & 31 */
    cltq                       /* sign-extend i_idx to 64-bit! */
    leaq 2(%rdx, %rax, 2), %rax /* &ref[i_idx + 1] */
    testl %r11d, %r11d
    jz .Liav_pure
    movl %r11d, 0(%rsp)
    movl $32, %r11d; subl 0(%rsp), %r11d; movl %r11d, 4(%rsp)
    vpbroadcastd 0(%rsp), %zmm18 /* i_fact */
    vpbroadcastd 4(%rsp), %zmm19 /* 32 - i_fact */
    LOAD_U16_16 %rax, %zmm0
    LOAD_U16_OFF %rax, 2, %zmm1
    vpmulld %zmm19, %zmm0, %zmm2
    vpmulld %zmm18, %zmm1, %zmm3
    vpaddd %zmm3, %zmm2, %zmm2
    vpaddd %zmm20, %zmm2, %zmm2
    vpsrad $5, %zmm2, %zmm2
    STORE_U16_K1 %zmm2, %rdi
    cmpl $32, %ecx
    jne .Liav_next
    LOAD_U16_OFF %rax, 32, %zmm0
    LOAD_U16_OFF %rax, 34, %zmm1
    vpmulld %zmm19, %zmm0, %zmm2
    vpmulld %zmm18, %zmm1, %zmm3
    vpaddd %zmm3, %zmm2, %zmm2
    vpaddd %zmm20, %zmm2, %zmm2
    vpsrad $5, %zmm2, %zmm2
    STORE_U16_OFF_K1 %zmm2, %rdi, 32
    jmp .Liav_next
.Liav_pure:
    LOAD_U16_16 %rax, %zmm0
    STORE_U16_K1 %zmm0, %rdi
    cmpl $32, %ecx
    jne .Liav_next
    LOAD_U16_OFF %rax, 32, %zmm0
    STORE_U16_OFF_K1 %zmm0, %rdi, 32
.Liav_next:
    addl %r8d, %r9d
    addq %rsi, %rdi
    decl %r10d
    jnz .Liav_row
    addq $16, %rsp
    ret
.size mvex_hevc_intra_ang_v, .-mvex_hevc_intra_ang_v

.p2align 4
.globl mvex_hevc_intra_ang_h
.type mvex_hevc_intra_ang_h, @function
mvex_hevc_intra_ang_h:
    /* rdi=dst, rsi=ds_b, rdx=ref_p0, ecx=n, r8d=angle */
    testl %r8d, %r8d
    jnz .Liah_gen
    /* Mode 10 (angle == 0): broadcast ref[y+1] across row y! */
    subq $16, %rsp
    movl $0xFFFF, %eax
    cmpl $16, %ecx
    jae .Liah0_mok
    movl $1, %eax; shll %cl, %eax; decl %eax
.Liah0_mok:
    kmov %eax, %k1
    xorl %r10d, %r10d
.Liah0_row:
    movzwl 2(%rdx, %r10, 2), %eax
    movl %eax, 0(%rsp)
    vpbroadcastd 0(%rsp), %zmm0
    STORE_U16_K1 %zmm0, %rdi
    cmpl $32, %ecx
    jne .Liah0_next
    STORE_U16_OFF_K1 %zmm0, %rdi, 32
.Liah0_next:
    addq %rsi, %rdi
    incl %r10d; cmpl %ecx, %r10d; jb .Liah0_row
    addq $16, %rsp
    ret
.Liah_gen:
    subq $24, %rsp
    movl %r8d, 0(%rsp)
    vpbroadcastd 0(%rsp), %zmm24            /* angle */
    vpbroadcastd .Lhevc_c16(%rip), %zmm23   /* 16 */
    vpbroadcastd .Lhevc_c31(%rip), %zmm25   /* 31 */
    vpbroadcastd .Lhevc_c32(%rip), %zmm26   /* 32 */
    vpbroadcastd .Lhevc_c1(%rip),  %zmm27   /* 1 */
    vpbroadcastd .Lhevc_c15(%rip), %zmm28   /* 15 */
    /* Strip 0: x = 0..min(n,16)-1 */
    movl $0xFFFF, %eax
    cmpl $16, %ecx
    jae .Liah_s0_mok
    movl $1, %eax; shll %cl, %eax; decl %eax
.Liah_s0_mok:
    kmov %eax, %k1
    /* base_idx = min( (1*angle)>>5, (min(n,16)*angle)>>5 ) */
    movl %ecx, %r9d; cmpl $16, %r9d; jbe .Liah_s0_lim; movl $16, %r9d
.Liah_s0_lim:
    movl %r8d, %eax; sarl $5, %eax         /* i0 */
    imull %r8d, %r9d; sarl $5, %r9d        /* i1 */
    cmpl %eax, %r9d; jge .Liah_s0_b; movl %r9d, %eax
.Liah_s0_b:
    movl %eax, 4(%rsp)
    vpbroadcastd 4(%rsp), %zmm20            /* base_idx */
    vmovdqa32 .Lhevc_idx_1_16(%rip), %zmm16
    vpmulld %zmm24, %zmm16, %zmm16         /* pos = (x+1)*angle */
    vpsrad  $5, %zmm16, %zmm17              /* i_idx */
    vpandd  %zmm25, %zmm16, %zmm18         /* i_fact */
    vpsubd  %zmm18, %zmm26, %zmm19         /* 32 - i_fact */
    vpsubd  %zmm20, %zmm17, %zmm21         /* rel0 in [0..15] */
    vpaddd  %zmm27, %zmm21, %zmm22         /* rel1 in [1..16] */
    vpcmpeqd %zmm23, %zmm22, %k3           /* k3 = (rel1 == 16) */
    vpandd  %zmm28, %zmm22, %zmm22         /* rel1 & 15 */
    cltq
    leaq 2(%rdx, %rax, 2), %r11            /* &ref[base_idx + 1] */
    movq %rdi, %r10
    movl %ecx, %r9d
.Liah_s0_row:
    LOAD_U16_16 %r11, %zmm0
    LOAD_U16_OFF %r11, 32, %zmm1
    vpermd %zmm0, %zmm21, %zmm2
    vpermd %zmm0, %zmm22, %zmm3
    vpermd %zmm1, %zmm22, %zmm3{%k3}
    vpmulld %zmm19, %zmm2, %zmm2
    vpmulld %zmm18, %zmm3, %zmm3
    vpaddd  %zmm3, %zmm2, %zmm2
    vpaddd  %zmm23, %zmm2, %zmm2
    vpsrad  $5, %zmm2, %zmm2
    STORE_U16_K1 %zmm2, %r10
    addq $2, %r11
    addq %rsi, %r10
    decl %r9d; jnz .Liah_s0_row
    cmpl $32, %ecx
    jne .Liah_done
    /* Strip 1 (n == 32): x = 16..31 */
    movl $17, %eax; imull %r8d, %eax; sarl $5, %eax
    movl $32, %r9d; imull %r8d, %r9d; sarl $5, %r9d
    cmpl %eax, %r9d; jge .Liah_s1_b; movl %r9d, %eax
.Liah_s1_b:
    movl %eax, 4(%rsp)
    vpbroadcastd 4(%rsp), %zmm20
    vmovdqa32 .Lhevc_idx_17_32(%rip), %zmm16
    vpmulld %zmm24, %zmm16, %zmm16
    vpsrad  $5, %zmm16, %zmm17
    vpandd  %zmm25, %zmm16, %zmm18
    vpsubd  %zmm18, %zmm26, %zmm19
    vpsubd  %zmm20, %zmm17, %zmm21
    vpaddd  %zmm27, %zmm21, %zmm22
    vpcmpeqd %zmm23, %zmm22, %k3
    vpandd  %zmm28, %zmm22, %zmm22
    cltq
    leaq 2(%rdx, %rax, 2), %r11
    leaq 32(%rdi), %r10
    movl $32, %r9d
.Liah_s1_row:
    LOAD_U16_16 %r11, %zmm0
    LOAD_U16_OFF %r11, 32, %zmm1
    vpermd %zmm0, %zmm21, %zmm2
    vpermd %zmm0, %zmm22, %zmm3
    vpermd %zmm1, %zmm22, %zmm3{%k3}
    vpmulld %zmm19, %zmm2, %zmm2
    vpmulld %zmm18, %zmm3, %zmm3
    vpaddd  %zmm3, %zmm2, %zmm2
    vpaddd  %zmm23, %zmm2, %zmm2
    vpsrad  $5, %zmm2, %zmm2
    STORE_U16_K1 %zmm2, %r10
    addq $2, %r11
    addq %rsi, %r10
    decl %r9d; jnz .Liah_s1_row
.Liah_done:
    addq $24, %rsp
    ret
.size mvex_hevc_intra_ang_h, .-mvex_hevc_intra_ang_h

/* void mvex_hevc_pack_u16_to_u8(uint8_t *dst, const uint16_t *src, uint32_t n_pixels)
 * dst 64B aligned, src 64B aligned, n_pixels multiple of 64 */
.p2align 4
.globl mvex_hevc_pack_u16_to_u8
.type mvex_hevc_pack_u16_to_u8, @function
mvex_hevc_pack_u16_to_u8:
    cmpl $64, %edx
    jb .Lpu8_tail
.Lpu8_l64:
    vmovdqa32  0(%rsi){uint16}, %zmm0
    vmovdqa32 32(%rsi){uint16}, %zmm1
    vmovdqa32 64(%rsi){uint16}, %zmm2
    vmovdqa32 96(%rsi){uint16}, %zmm3
    vmovdqa32 %zmm0{uint8},  0(%rdi)
    vmovdqa32 %zmm1{uint8}, 16(%rdi)
    vmovdqa32 %zmm2{uint8}, 32(%rdi)
    vmovdqa32 %zmm3{uint8}, 48(%rdi)
    addq $128, %rsi
    addq $64,  %rdi
    subl $64,  %edx
    cmpl $64,  %edx
    jae .Lpu8_l64
.Lpu8_tail:
    cmpl $16, %edx
    jb .Lpu8_done
.Lpu8_l16:
    vmovdqa32 0(%rsi){uint16}, %zmm0
    vmovdqa32 %zmm0{uint8}, 0(%rdi)
    addq $32, %rsi
    addq $16, %rdi
    subl $16, %edx
    cmpl $16, %edx
    jae .Lpu8_l16
.Lpu8_done:
    ret
.size mvex_hevc_pack_u16_to_u8, .-mvex_hevc_pack_u16_to_u8

/* void mvex_hevc_pack_u10_to_u8(uint8_t *dst, const uint16_t *src, uint32_t n_pixels)
 * Rounded 10-bit (0..1023) -> 8-bit (0..255) packer: min(255, (pel + 2) >> 2), 64 px/iter! */
.p2align 4
.globl mvex_hevc_pack_u10_to_u8
.type mvex_hevc_pack_u10_to_u8, @function
mvex_hevc_pack_u10_to_u8:
    vpbroadcastd .Lhevc_c2(%rip),   %zmm6
    vpbroadcastd .Lhevc_c255(%rip), %zmm7
    cmpl $64, %edx
    jb .Lp10u8_tail
.Lp10u8_l64:
    vmovdqa32  0(%rsi){uint16}, %zmm0
    vmovdqa32 32(%rsi){uint16}, %zmm1
    vmovdqa32 64(%rsi){uint16}, %zmm2
    vmovdqa32 96(%rsi){uint16}, %zmm3
    vpaddd %zmm6, %zmm0, %zmm0; vpsrld $2, %zmm0, %zmm0; vpminsd %zmm7, %zmm0, %zmm0
    vpaddd %zmm6, %zmm1, %zmm1; vpsrld $2, %zmm1, %zmm1; vpminsd %zmm7, %zmm1, %zmm1
    vpaddd %zmm6, %zmm2, %zmm2; vpsrld $2, %zmm2, %zmm2; vpminsd %zmm7, %zmm2, %zmm2
    vpaddd %zmm6, %zmm3, %zmm3; vpsrld $2, %zmm3, %zmm3; vpminsd %zmm7, %zmm3, %zmm3
    vmovdqa32 %zmm0{uint8},  0(%rdi)
    vmovdqa32 %zmm1{uint8}, 16(%rdi)
    vmovdqa32 %zmm2{uint8}, 32(%rdi)
    vmovdqa32 %zmm3{uint8}, 48(%rdi)
    addq $128, %rsi
    addq $64,  %rdi
    subl $64,  %edx
    cmpl $64,  %edx
    jae .Lp10u8_l64
.Lp10u8_tail:
    cmpl $16, %edx
    jb .Lp10u8_done
.Lp10u8_l16:
    vmovdqa32 0(%rsi){uint16}, %zmm0
    vpaddd %zmm6, %zmm0, %zmm0; vpsrld $2, %zmm0, %zmm0; vpminsd %zmm7, %zmm0, %zmm0
    vmovdqa32 %zmm0{uint8}, 0(%rdi)
    addq $32, %rsi
    addq $16, %rdi
    subl $16, %edx
    cmpl $16, %edx
    jae .Lp10u8_l16
.Lp10u8_done:
    ret
.size mvex_hevc_pack_u10_to_u8, .-mvex_hevc_pack_u10_to_u8

/* void mvex_hevc_pack_u16_to_p10_3in4(uint32_t *dst_u32, const uint16_t *src, uint32_t n_pixels)
 * Lossless 10-bit 48-pixel SOA packer: 48 uint16 (96B) -> 16 uint32 (64B), 33.3% smaller!
 * dst_u32 64B aligned, src 32B aligned, n_pixels multiple of 48 (e.g. 3840, 1920). */
.p2align 4
.globl mvex_hevc_pack_u16_to_p10_3in4
.type mvex_hevc_pack_u16_to_p10_3in4, @function
mvex_hevc_pack_u16_to_p10_3in4:
    cmpl $48, %edx
    jb .Lp10p_done
.Lp10p_loop:
    vmovdqa32  0(%rsi){uint16}, %zmm0
    vmovdqa32 32(%rsi){uint16}, %zmm1
    vmovdqa32 64(%rsi){uint16}, %zmm2
    vpslld $10, %zmm1, %zmm1
    vpslld $20, %zmm2, %zmm2
    vpord %zmm1, %zmm0, %zmm0
    vpord %zmm2, %zmm0, %zmm0
    vmovdqa32 %zmm0, 0(%rdi)
    addq $96, %rsi
    addq $64, %rdi
    subl $48, %edx
    cmpl $48, %edx
    jae .Lp10p_loop
.Lp10p_done:
    ret
.size mvex_hevc_pack_u16_to_p10_3in4, .-mvex_hevc_pack_u16_to_p10_3in4

/* void mvex_hevc_unpack_p10_3in4_to_u16(uint16_t *dst, const uint32_t *src_u32, uint32_t n_pixels) */
.p2align 4
.globl mvex_hevc_unpack_p10_3in4_to_u16
.type mvex_hevc_unpack_p10_3in4_to_u16, @function
mvex_hevc_unpack_p10_3in4_to_u16:
    vpbroadcastd .Lhevc_c1023(%rip), %zmm7
    cmpl $48, %edx
    jb .Lp10u_done
.Lp10u_loop:
    vmovdqa32 0(%rsi), %zmm0
    vpandd %zmm7, %zmm0, %zmm1
    vpsrld $10, %zmm0, %zmm2; vpandd %zmm7, %zmm2, %zmm2
    vpsrld $20, %zmm0, %zmm3; vpandd %zmm7, %zmm3, %zmm3
    vmovdqa32 %zmm1{uint16},  0(%rdi)
    vmovdqa32 %zmm2{uint16}, 32(%rdi)
    vmovdqa32 %zmm3{uint16}, 64(%rdi)
    addq $64, %rsi
    addq $96, %rdi
    subl $48, %edx
    cmpl $48, %edx
    jae .Lp10u_loop
.Lp10u_done:
    ret
.size mvex_hevc_unpack_p10_3in4_to_u16, .-mvex_hevc_unpack_p10_3in4_to_u16
