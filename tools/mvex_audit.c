/*
 * mvex_audit.c -- Direct ELF64 KNC-MVEX + Zero-x87 Binary Auditor
 * Compiled & executed with tcc (zero Python).
 *
 * Dual-layer verification:
 *   1. Invokes `phi-isa-audit` on the ELF binary and requires:
 *      - 0 illegal instructions (catches SSE, AVX, AVX-512 EVEX, CMOV, PAUSE, etc.)
 *      - parses exact KNC vector count reported by Intel-spec decoder.
 *   2. Directly decodes the ELF64 executable sections' machine-code bytes using a
 *      KNC-accurate x86-64 + 4-byte MVEX (0x62) + VEX k-mask (0xC4/0xC5) decoder
 *      to enforce:
 *      - ZERO x87 FPU instructions (0xD8..0xDF, 0x9B FWAIT) anywhere in the binary!
 *      - Exact per-symbol 512-bit MVEX (0x62) and k-mask instruction tallies!
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <elf.h>

typedef struct {
    char name[128];
    uint64_t addr;
    uint64_t size;
    uint64_t total_insns;
    uint64_t mvex_insns;
    uint64_t mask_insns;
    uint64_t x87_insns;
} sym_stat_t;

/* Decode ModRM + SIB + disp length; returns bytes consumed after ModRM byte */
static size_t decode_modrm(const uint8_t *p, size_t rem, int is_mvex) {
    if (rem == 0) return 0;
    uint8_t modrm = p[0];
    uint8_t mod = modrm >> 6;
    uint8_t rm  = modrm & 7;
    size_t len = 1;
    if (mod == 3) return len;
    if (rm == 4) { /* SIB present */
        if (len >= rem) return rem;
        uint8_t sib = p[len++];
        uint8_t base = sib & 7;
        if (mod == 0 && base == 5) len += 4;
    } else if (mod == 0 && rm == 5) {
        len += 4; /* RIP-relative disp32 */
    }
    if (mod == 1) len += 1;      /* disp8 (compressed disp8*N in MVEX) */
    else if (mod == 2) len += 4; /* disp32 */
    (void)is_mvex;
    return len > rem ? rem : len;
}

/* Classify & measure length of one x86-64/KNC instruction at code[0..rem-1]
 * kind: 0=scalar, 1=mvex(0x62), 2=kmask(VEX), 3=x87(FORBIDDEN) */
static size_t decode_knc_insn(const uint8_t *c, size_t rem, int *kind) {
    *kind = 0;
    if (rem == 0) return 0;
    size_t i = 0;
    int has_66 = 0, rex_w = 0;

    /* Legacy prefixes */
    while (i < rem) {
        uint8_t b = c[i];
        if (b == 0x66) { has_66 = 1; i++; }
        else if (b == 0x67 || b == 0xF0 || b == 0xF2 || b == 0xF3 ||
                 b == 0x2E || b == 0x3E || b == 0x26 || b == 0x36 ||
                 b == 0x64 || b == 0x65) { i++; }
        else break;
    }
    if (i >= rem) return rem;

    /* 4-byte KNC MVEX prefix: 0x62 P1 P2 P3 opcode ModRM [SIB] [disp] [imm8] */
    if (c[i] == 0x62 && i + 5 <= rem) {
        *kind = 1;
        uint8_t mmmm = c[i + 1] & 0x0F;
        uint8_t op   = c[i + 4];
        size_t pos = i + 5;
        pos += decode_modrm(c + pos, rem - pos, 1);
        /* MVEX instructions with imm8: map 0F3A (mmmm==3), map 0F op 0xC2 (vcmpps/pd),
         * map 0F op 0x70 (vpshufd imm8), or map 0F op 0x72/0x73 (vpslld/vpsrld/vpsrad imm8) */
        if (mmmm == 3 || (mmmm == 1 && (op == 0xC2 || op == 0x70 || op == 0x72 || op == 0x73))) {
            if (pos < rem) pos++;
        }
        return pos <= rem ? pos : rem;
    }

    /* VEX 2-byte (0xC5) / 3-byte (0xC4): KNC mask ops (kmov/kand/kor/kortest/...) */
    if (c[i] == 0xC5 && i + 3 <= rem) {
        *kind = 2;
        size_t pos = i + 3;
        pos += decode_modrm(c + pos, rem - pos, 0);
        return pos <= rem ? pos : rem;
    }
    if (c[i] == 0xC4 && i + 4 <= rem) {
        *kind = 2;
        uint8_t mmmmm = c[i + 1] & 0x1F;
        size_t pos = i + 4;
        pos += decode_modrm(c + pos, rem - pos, 0);
        if (mmmmm == 3 && pos < rem) pos++;
        return pos <= rem ? pos : rem;
    }

    /* REX prefix */
    if ((c[i] & 0xF0) == 0x40) {
        if (c[i] & 0x08) rex_w = 1;
        i++;
        if (i >= rem) return rem;
    }

    uint8_t op = c[i++];

    /* FORBIDDEN x87 FPU opcodes: 0xD8..0xDF and 0x9B (FWAIT) */
    if (op == 0x9B) {
        *kind = 3;
        return i;
    }
    if (op >= 0xD8 && op <= 0xDF) {
        *kind = 3;
        i += decode_modrm(c + i, rem - i, 0);
        return i <= rem ? i : rem;
    }

    /* Two-byte opcode 0x0F ... */
    if (op == 0x0F && i < rem) {
        uint8_t op2 = c[i++];
        if (op2 == 0x05 || op2 == 0x0B || op2 == 0x31 || op2 == 0xA2) return i; /* syscall, ud2, rdtsc, cpuid */
        if (op2 >= 0x80 && op2 <= 0x8F) return (i + 4 <= rem) ? i + 4 : rem;   /* jcc rel32 */
        if (op2 >= 0x90 && op2 <= 0x9F) return i + decode_modrm(c + i, rem - i, 0); /* setcc */
        if (op2 == 0xAF || op2 == 0xB6 || op2 == 0xB7 || op2 == 0xBE || op2 == 0xBF ||
            op2 == 0xBC || op2 == 0xBD || op2 == 0xA3 || op2 == 0xAB || op2 == 0xB3 ||
            op2 == 0xB1 || op2 == 0xC1 || op2 == 0x1F || op2 == 0x18 || op2 == 0x0D) {
            return i + decode_modrm(c + i, rem - i, 0);
        }
        if (op2 == 0xBA || op2 == 0xA4 || op2 == 0xAC) {
            i += decode_modrm(c + i, rem - i, 0);
            return (i + 1 <= rem) ? i + 1 : rem;
        }
        if (op2 == 0xA5 || op2 == 0xAD) return i + decode_modrm(c + i, rem - i, 0);
        if (op2 >= 0xC8 && op2 <= 0xCF) return i; /* bswap */
        if (op2 == 0x38 && i < rem) { i++; return i + decode_modrm(c + i, rem - i, 0); }
        if (op2 == 0x3A && i < rem) { i++; i += decode_modrm(c + i, rem - i, 0); return (i < rem) ? i + 1 : rem; }
        return i + decode_modrm(c + i, rem - i, 0);
    }

    /* 1-byte opcodes */
    /* ALU r/m, r & r, r/m: 00..03, 08..0B, 10..13, 18..1B, 20..23, 28..2B, 30..33, 38..3B */
    if (op < 0x40) {
        uint8_t low = op & 7;
        if (low <= 3) return i + decode_modrm(c + i, rem - i, 0);
        if (low == 4) return (i + 1 <= rem) ? i + 1 : rem;
        if (low == 5) { size_t imm = has_66 ? 2 : 4; return (i + imm <= rem) ? i + imm : rem; }
        return i;
    }
    if (op >= 0x50 && op <= 0x5F) return i; /* push/pop r64 */
    if (op == 0x63) return i + decode_modrm(c + i, rem - i, 0); /* movsxd */
    if (op == 0x68) { size_t imm = has_66 ? 2 : 4; return (i + imm <= rem) ? i + imm : rem; }
    if (op == 0x69) { i += decode_modrm(c + i, rem - i, 0); size_t imm = has_66 ? 2 : 4; return (i + imm <= rem) ? i + imm : rem; }
    if (op == 0x6A) return (i + 1 <= rem) ? i + 1 : rem;
    if (op == 0x6B) { i += decode_modrm(c + i, rem - i, 0); return (i + 1 <= rem) ? i + 1 : rem; }
    if (op >= 0x70 && op <= 0x7F) return (i + 1 <= rem) ? i + 1 : rem; /* jcc rel8 */
    if (op == 0x80 || op == 0x83) { i += decode_modrm(c + i, rem - i, 0); return (i + 1 <= rem) ? i + 1 : rem; }
    if (op == 0x81) { i += decode_modrm(c + i, rem - i, 0); size_t imm = has_66 ? 2 : 4; return (i + imm <= rem) ? i + imm : rem; }
    if ((op >= 0x84 && op <= 0x8E) || op == 0x8F) return i + decode_modrm(c + i, rem - i, 0);
    if (op >= 0x90 && op <= 0x9F) return i; /* nop, xchg, cdqe, cqo, pushf, popf... (9B handled above) */
    if (op == 0xA0 || op == 0xA1 || op == 0xA2 || op == 0xA3) return (i + 8 <= rem) ? i + 8 : rem;
    if (op >= 0xA4 && op <= 0xA7) return i;
    if (op == 0xA8) return (i + 1 <= rem) ? i + 1 : rem;
    if (op == 0xA9) { size_t imm = has_66 ? 2 : 4; return (i + imm <= rem) ? i + imm : rem; }
    if (op >= 0xAA && op <= 0xAF) return i;
    if (op >= 0xB0 && op <= 0xB7) return (i + 1 <= rem) ? i + 1 : rem;
    if (op >= 0xB8 && op <= 0xBF) {
        size_t imm = rex_w ? 8 : (has_66 ? 2 : 4);
        return (i + imm <= rem) ? i + imm : rem;
    }
    if (op == 0xC0 || op == 0xC1) { i += decode_modrm(c + i, rem - i, 0); return (i + 1 <= rem) ? i + 1 : rem; }
    if (op == 0xC2) return (i + 2 <= rem) ? i + 2 : rem;
    if (op == 0xC3 || op == 0xC9) return i; /* ret, leave */
    if (op == 0xC6) { i += decode_modrm(c + i, rem - i, 0); return (i + 1 <= rem) ? i + 1 : rem; }
    if (op == 0xC7) { i += decode_modrm(c + i, rem - i, 0); size_t imm = has_66 ? 2 : 4; return (i + imm <= rem) ? i + imm : rem; }
    if (op == 0xCC || op == 0xCF || (op >= 0xD0 && op <= 0xD3)) {
        if (op >= 0xD0 && op <= 0xD3) i += decode_modrm(c + i, rem - i, 0);
        return i;
    }
    if (op == 0xE0 || op == 0xE1 || op == 0xE2 || op == 0xE3 || op == 0xEB) return (i + 1 <= rem) ? i + 1 : rem;
    if (op == 0xE8 || op == 0xE9) return (i + 4 <= rem) ? i + 4 : rem;
    if (op == 0xF4 || op == 0xF5 || (op >= 0xF8 && op <= 0xFD)) return i;
    if (op == 0xF6) {
        uint8_t reg = (i < rem) ? ((c[i] >> 3) & 7) : 0;
        i += decode_modrm(c + i, rem - i, 0);
        if (reg == 0 || reg == 1) i += 1; /* test r/m8, imm8 */
        return i <= rem ? i : rem;
    }
    if (op == 0xF7) {
        uint8_t reg = (i < rem) ? ((c[i] >> 3) & 7) : 0;
        i += decode_modrm(c + i, rem - i, 0);
        if (reg == 0 || reg == 1) i += (has_66 ? 2 : 4); /* test r/m, imm */
        return i <= rem ? i : rem;
    }
    if (op == 0xFE || op == 0xFF) return i + decode_modrm(c + i, rem - i, 0);
    return i;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: mvex_audit <knc-elf-binary> [--allow-no-mvex]\n");
        return 2;
    }
    const char *elf_path = argv[1];
    int allow_no_mvex = (argc >= 3 && strcmp(argv[2], "--allow-no-mvex") == 0);

    /* 1. Run phi-isa-audit */
    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "phi-isa-audit '%s' 2>&1", elf_path);
    FILE *fp = popen(cmd, "r");
    if (!fp) { perror("popen phi-isa-audit"); return 2; }
    char line[1024];
    int phi_illegal = -1, phi_suspect = -1, phi_knc_vec = -1;
    printf("=== [1/2] phi-isa-audit (%s) ===\n", elf_path);
    while (fgets(line, sizeof(line), fp)) {
        fputs(line, stdout);
        if (strncmp(line, "result:", 7) == 0) {
            sscanf(line + 7, "%d illegal, %d suspect, %d KNC vector",
                   &phi_illegal, &phi_suspect, &phi_knc_vec);
        }
    }
    int rc = pclose(fp);
    if (rc != 0 || phi_illegal != 0) {
        fprintf(stderr, "AUDIT FAIL: phi-isa-audit rc=%d illegal=%d\n", rc, phi_illegal);
        return 1;
    }

    /* 2. Direct ELF64 KNC-MVEX & Zero-x87 binary audit */
    FILE *ef = fopen(elf_path, "rb");
    if (!ef) { perror("fopen elf"); return 2; }
    fseek(ef, 0, SEEK_END);
    long fsz = ftell(ef);
    fseek(ef, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)fsz);
    if (!buf || fread(buf, 1, (size_t)fsz, ef) != (size_t)fsz) {
        fprintf(stderr, "read elf failed\n"); return 2;
    }
    fclose(ef);

    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)buf;
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 || eh->e_ident[EI_CLASS] != ELFCLASS64) {
        fprintf(stderr, "not ELF64\n"); return 2;
    }
    const Elf64_Shdr *sh = (const Elf64_Shdr *)(buf + eh->e_shoff);

    /* Collect function symbols from .symtab */
    sym_stat_t syms[1024];
    int nsyms = 0;
    for (int s = 0; s < eh->e_shnum; s++) {
        if (sh[s].sh_type == SHT_SYMTAB) {
            const Elf64_Sym *st = (const Elf64_Sym *)(buf + sh[s].sh_offset);
            size_t cnt = sh[s].sh_size / sizeof(Elf64_Sym);
            const char *strtab = (const char *)(buf + sh[sh[s].sh_link].sh_offset);
            for (size_t k = 0; k < cnt && nsyms < 1024; k++) {
                if (ELF64_ST_TYPE(st[k].st_info) == STT_FUNC && st[k].st_size > 0) {
                    const char *nm = strtab + st[k].st_name;
                    strncpy(syms[nsyms].name, nm, sizeof(syms[nsyms].name) - 1);
                    syms[nsyms].name[sizeof(syms[nsyms].name) - 1] = '\0';
                    syms[nsyms].addr = st[k].st_value;
                    syms[nsyms].size = st[k].st_size;
                    syms[nsyms].total_insns = 0;
                    syms[nsyms].mvex_insns = 0;
                    syms[nsyms].mask_insns = 0;
                    syms[nsyms].x87_insns = 0;
                    nsyms++;
                }
            }
        }
    }

    uint64_t total_insns = 0, total_mvex = 0, total_mask = 0, total_x87 = 0;
    uint64_t mvex_kern_total = 0, mvex_kern_vec = 0;

    for (int s = 0; s < eh->e_shnum; s++) {
        if (!(sh[s].sh_flags & SHF_EXECINSTR) || sh[s].sh_type == SHT_NOBITS) continue;
        const uint8_t *code = buf + sh[s].sh_offset;
        size_t sz = (size_t)sh[s].sh_size;
        uint64_t base = sh[s].sh_addr;
        size_t off = 0;
        while (off < sz) {
            int kind = 0;
            size_t len = decode_knc_insn(code + off, sz - off, &kind);
            if (len == 0) len = 1;
            uint64_t pc = base + off;
            total_insns++;
            if (kind == 1) total_mvex++;
            else if (kind == 2) total_mask++;
            else if (kind == 3) {
                total_x87++;
                fprintf(stderr, "FORBIDDEN x87 opcode 0x%02x at 0x%llx\n",
                        code[off], (unsigned long long)pc);
            }
            for (int j = 0; j < nsyms; j++) {
                if (pc >= syms[j].addr && pc < syms[j].addr + syms[j].size) {
                    syms[j].total_insns++;
                    if (kind == 1) syms[j].mvex_insns++;
                    else if (kind == 2) syms[j].mask_insns++;
                    else if (kind == 3) syms[j].x87_insns++;
                    if (strncmp(syms[j].name, "mvex_", 5) == 0) {
                        mvex_kern_total++;
                        if (kind == 1 || kind == 2) mvex_kern_vec++;
                    }
                    break;
                }
            }
            off += len;
        }
    }

    printf("\n=== [2/2] DIRECT ELF64 KNC-MVEX & ZERO-X87 AUDIT ===\n");
    printf("Total instructions decoded : %llu\n", (unsigned long long)total_insns);
    printf("512-bit MVEX (0x62 prefix) : %llu (phi-isa-audit KNC vector: %d)\n",
           (unsigned long long)total_mvex, phi_knc_vec);
    printf("KNC k-mask (VEX) insns     : %llu\n", (unsigned long long)total_mask);
    printf("x87 FPU (D8..DF/9B) insns  : %llu (REQUIRED: 0)\n", (unsigned long long)total_x87);
    printf("Illegal KNC insns          : %d (REQUIRED: 0)\n", phi_illegal);
    if (mvex_kern_total > 0) {
        printf("mvex_* kernel vector ratio : %llu / %llu (%.2f%% pure MVEX+mask)\n",
               (unsigned long long)mvex_kern_vec,
               (unsigned long long)mvex_kern_total,
               100.0 * (double)mvex_kern_vec / (double)mvex_kern_total);
    }
    printf("\n--- MVEX Kernel Breakdown ---\n");
    for (int j = 0; j < nsyms; j++) {
        if (syms[j].mvex_insns > 0 || strncmp(syms[j].name, "mvex_", 5) == 0) {
            double pct = syms[j].total_insns ?
                100.0 * (double)(syms[j].mvex_insns + syms[j].mask_insns) / (double)syms[j].total_insns : 0.0;
            printf("  %-34s total=%5llu  mvex=%5llu  mask=%4llu  x87=%llu  (%.1f%% vec)\n",
                   syms[j].name,
                   (unsigned long long)syms[j].total_insns,
                   (unsigned long long)syms[j].mvex_insns,
                   (unsigned long long)syms[j].mask_insns,
                   (unsigned long long)syms[j].x87_insns,
                   pct);
        }
    }

    free(buf);

    if (total_x87 != 0) {
        fprintf(stderr, "AUDIT FAIL: %llu forbidden x87 instructions found!\n",
                (unsigned long long)total_x87);
        return 1;
    }
    if (!allow_no_mvex && total_mvex == 0) {
        fprintf(stderr, "AUDIT FAIL: zero MVEX instructions found!\n");
        return 1;
    }
    printf("\nAUDIT VERDICT: PASS (0 illegal, 0 x87, %llu 512-bit MVEX + %llu k-mask insns)\n",
           (unsigned long long)total_mvex, (unsigned long long)total_mask);
    return 0;
}
