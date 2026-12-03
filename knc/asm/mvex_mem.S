/*
 * mvex_mem.S -- Pure 512-bit KNC MVEX memory copy, zero-fill, PCIe non-temporal
 *               streaming flush (vmovnrngoaps + sfence), and 16-lane RGBA hash.
 * Zero x87, zero SSE/AVX.
 */
.section .note.GNU-stack,"",@progbits

.section .rodata
.balign 64
.Lhash_prime:
    .long 0x01000193, 0x01000193, 0x01000193, 0x01000193
    .long 0x01000193, 0x01000193, 0x01000193, 0x01000193
    .long 0x01000193, 0x01000193, 0x01000193, 0x01000193
    .long 0x01000193, 0x01000193, 0x01000193, 0x01000193
.Lhash_seed:
    .long 0x811c9dc5, 0x9e3779b9, 0x85ebca6b, 0xc2b2ae35
    .long 0x27d4eb2f, 0x165667b1, 0xd3a2646c, 0xfd7046c5
    .long 0xb55a4f09, 0x1b873593, 0xcc9e2d51, 0xeb1c641b
    .long 0x45d9f3b7, 0x7f4a7c15, 0x94d049bb, 0xbf58476d

.text

/* void mvex_memset_zero(void *dst, size_t bytes)
 * dst must be 64-byte aligned, bytes multiple of 64. */
.globl mvex_memset_zero
.type mvex_memset_zero, @function
mvex_memset_zero:
    vpxord %zmm0, %zmm0, %zmm0
    cmpq $256, %rsi
    jb .Lmz_tail
.Lmz_loop256:
    vmovdqa32 %zmm0, 0(%rdi)
    vmovdqa32 %zmm0, 64(%rdi)
    vmovdqa32 %zmm0, 128(%rdi)
    vmovdqa32 %zmm0, 192(%rdi)
    addq $256, %rdi
    subq $256, %rsi
    cmpq $256, %rsi
    jae .Lmz_loop256
.Lmz_tail:
    cmpq $64, %rsi
    jb .Lmz_done
.Lmz_loop64:
    vmovdqa32 %zmm0, 0(%rdi)
    addq $64, %rdi
    subq $64, %rsi
    cmpq $64, %rsi
    jae .Lmz_loop64
.Lmz_done:
    ret

/* void mvex_memcpy_aligned(void *dst, const void *src, size_t bytes)
 * dst and src must be 64-byte aligned, bytes multiple of 64. */
.globl mvex_memcpy_aligned
.type mvex_memcpy_aligned, @function
mvex_memcpy_aligned:
    cmpq $256, %rdx
    jb .Lmc_tail
.Lmc_loop256:
    vprefetch0 512(%rsi)
    vprefetch0 576(%rsi)
    vmovaps 0(%rsi), %zmm0
    vmovaps 64(%rsi), %zmm1
    vmovaps 128(%rsi), %zmm2
    vmovaps 192(%rsi), %zmm3
    vmovaps %zmm0, 0(%rdi)
    vmovaps %zmm1, 64(%rdi)
    vmovaps %zmm2, 128(%rdi)
    vmovaps %zmm3, 192(%rdi)
    addq $256, %rsi
    addq $256, %rdi
    subq $256, %rdx
    cmpq $256, %rdx
    jae .Lmc_loop256
.Lmc_tail:
    cmpq $64, %rdx
    jb .Lmc_done
.Lmc_loop64:
    vmovaps 0(%rsi), %zmm0
    vmovaps %zmm0, 0(%rdi)
    addq $64, %rsi
    addq $64, %rdi
    subq $64, %rdx
    cmpq $64, %rdx
    jae .Lmc_loop64
.Lmc_done:
    ret

/* void mvex_memcpy_nt(void *dst, const void *src, size_t bytes)
 * Non-globally-ordered streaming store (vmovnrngoaps) for PCIe /dev/phihost writes.
 * Avoids Read-For-Ownership cache-line stalls across PCIe Gen2 x8. */
.globl mvex_memcpy_nt
.type mvex_memcpy_nt, @function
mvex_memcpy_nt:
    cmpq $256, %rdx
    jb .Lnt_tail
.Lnt_loop256:
    vprefetch0 512(%rsi)
    vprefetch0 576(%rsi)
    vmovaps 0(%rsi), %zmm0
    vmovaps 64(%rsi), %zmm1
    vmovaps 128(%rsi), %zmm2
    vmovaps 192(%rsi), %zmm3
    vmovnrngoaps %zmm0, 0(%rdi)
    vmovnrngoaps %zmm1, 64(%rdi)
    vmovnrngoaps %zmm2, 128(%rdi)
    vmovnrngoaps %zmm3, 192(%rdi)
    addq $256, %rsi
    addq $256, %rdi
    subq $256, %rdx
    cmpq $256, %rdx
    jae .Lnt_loop256
.Lnt_tail:
    cmpq $64, %rdx
    jb .Lnt_fence
.Lnt_loop64:
    vmovaps 0(%rsi), %zmm0
    vmovnrngoaps %zmm0, 0(%rdi)
    addq $64, %rsi
    addq $64, %rdi
    subq $64, %rdx
    cmpq $64, %rdx
    jae .Lnt_loop64
.Lnt_fence:
    /* KNC lacks SSE1 sfence; Intel 327364-001 orders vmovnrngoaps via LOCK-prefixed op */
    lock addl $0, -4(%rsp)
    ret

/* uint32_t mvex_hash_rgba(const uint32_t *rgba, size_t num_pixels)
 * 16-lane parallel 512-bit FNV/xorshift hash folded via KNC swizzles + vpermf32x4. */
.globl mvex_hash_rgba
.type mvex_hash_rgba, @function
mvex_hash_rgba:
    pushq %rbp
    movq %rsp, %rbp
    subq $128, %rsp
    andq $-64, %rsp
    vmovdqa32 .Lhash_seed(%rip), %zmm0
    vmovdqa32 .Lhash_prime(%rip), %zmm1
    shrq $4, %rsi              /* count in 16-pixel (64B) vectors */
    testq %rsi, %rsi
    jz .Lhr_fold
.Lhr_loop:
    vmovdqa32 0(%rdi), %zmm2
    vpxord %zmm2, %zmm0, %zmm0
    vpmulld %zmm1, %zmm0, %zmm0
    vpsrld $13, %zmm0, %zmm3
    vpxord %zmm3, %zmm0, %zmm0
    addq $64, %rdi
    decq %rsi
    jnz .Lhr_loop
.Lhr_fold:
    /* Fold 16 lanes -> 1 lane using KNC vpermf32x4 + hardware swizzles */
    vpermf32x4 $0x4e, %zmm0, %zmm2      /* swap high/low 256-bit halves */
    vpxord %zmm2, %zmm0, %zmm0
    vpmulld %zmm1, %zmm0, %zmm0
    vpermf32x4 $0xb1, %zmm0, %zmm2      /* swap adjacent 128-bit lanes */
    vpxord %zmm2, %zmm0, %zmm0
    vpmulld %zmm1, %zmm0, %zmm0
    vpxord %zmm0{badc}, %zmm0, %zmm0    /* swap 64-bit halves inside 128-bit */
    vpmulld %zmm1, %zmm0, %zmm0
    vpxord %zmm0{cdab}, %zmm0, %zmm0    /* swap adjacent 32-bit lanes */
    vmovdqa32 %zmm0, 0(%rsp)
    movl 0(%rsp), %eax
    movq %rbp, %rsp
    popq %rbp
    ret
