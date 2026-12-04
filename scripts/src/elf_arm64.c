/*
 * elf_arm64.c — ELF64 / AArch64 inspection, RX cave allocation & instruction encoding.
 */
#include "patcher.h"

int validate_elf64_aarch64(const uint8_t *buf, size_t sz) {
    if (sz < 64 || memcmp(buf, "\x7f""ELF", 4) != 0) return 0;
    if (buf[4] != 2 || buf[5] != 1) return 0; /* ELF64, little-endian */
    if (rd16(buf + 18) != 183) return 0;      /* EM_AARCH64 */
    uint64_t phoff = rd64(buf + 32);
    uint16_t phent = rd16(buf + 54);
    uint16_t phnum = rd16(buf + 56);
    return (phent >= 56 && phnum != 0 && phoff <= sz && (uint64_t)phnum * phent <= sz - phoff);
}

int elf_has_str(const uint8_t *buf, size_t sz, const char *s) {
    return find_bytes(buf, sz, (const uint8_t *)s, xstrlen(s), 0) != (size_t)-1;
}

int is_in_rx_seg(const uint8_t *buf, size_t sz, uint64_t off, uint64_t len) {
    (void)sz;
    uint64_t phoff = rd64(buf + 32);
    uint16_t phent = rd16(buf + 54), phnum = rd16(buf + 56);
    for (uint16_t i = 0; i < phnum; i++) {
        uint64_t po = phoff + (uint64_t)i * phent;
        if (rd32(buf + po) == 1 && (rd32(buf + po + 4) & 1)) {
            uint64_t p_off = rd64(buf + po + 8), p_fsz = rd64(buf + po + 32);
            if (off >= p_off && off + len <= p_off + p_fsz) return 1;
        }
    }
    return 0;
}

int alloc_rx_cave_for(uint8_t *buf, size_t sz, uint64_t hook_off, uint64_t align, uint64_t need, uint64_t *out_cave_off) {
    if (!validate_elf64_aarch64(buf, sz)) return -1;
    uint64_t phoff = rd64(buf + 32);
    uint16_t phent = rd16(buf + 54), phnum = rd16(buf + 56);
    for (uint16_t i = 0; i < phnum; i++) {
        uint64_t po = phoff + (uint64_t)i * phent;
        if (rd32(buf + po) != 1 || !(rd32(buf + po + 4) & 1)) continue;
        uint64_t p_off = rd64(buf + po + 8),  p_vaddr = rd64(buf + po + 16);
        uint64_t p_fsz = rd64(buf + po + 32), p_msz   = rd64(buf + po + 40);
        if (hook_off < p_off || hook_off >= p_off + p_fsz) continue;
        if (p_fsz != p_msz) return -1;
        uint64_t end = p_off + p_fsz;
        uint64_t cave = (end + align - 1) & ~(align - 1);
        uint64_t new_end = cave + need;
        if (new_end > sz) return -1;
        uint64_t dist = (cave > hook_off) ? (cave - hook_off) : (hook_off - cave);
        if (dist >= 0x07F00000ULL) return -1; /* ARM64 B/BL +/-128MB reach */
        uint64_t v_cave = p_vaddr + (cave - p_off);
        uint64_t v_new_end = p_vaddr + (new_end - p_off);
        for (uint16_t j = 0; j < phnum; j++) {
            if (j == i) continue;
            uint64_t q = phoff + (uint64_t)j * phent;
            if (rd32(buf + q) != 1) continue;
            uint64_t qo = rd64(buf + q + 8),  qv  = rd64(buf + q + 16);
            uint64_t qfs = rd64(buf + q + 32), qms = rd64(buf + q + 40);
            if (cave < qo + qfs && new_end > qo) return -1;
            if (v_cave < qv + qms && v_new_end > (qv & ~0xFFFULL)) return -1;
        }
        for (uint64_t k = cave; k < new_end; k++) if (buf[k] != 0) return -1;
        uint64_t grow = new_end - end;
        wr64(buf + po + 32, p_fsz + grow);
        wr64(buf + po + 40, p_msz + grow);
        *out_cave_off = cave;
        return 0;
    }
    return -1;
}

uint64_t elf_file_to_vaddr(const uint8_t *buf, size_t sz, uint64_t foff) {
    (void)sz;
    uint64_t phoff = rd64(buf + 32);
    uint16_t phent = rd16(buf + 54), phnum = rd16(buf + 56);
    for (uint16_t i = 0; i < phnum; i++) {
        uint64_t po = phoff + (uint64_t)i * phent;
        if (rd32(buf + po) != 1) continue;
        uint64_t p_off = rd64(buf + po + 8), p_va = rd64(buf + po + 16), p_fsz = rd64(buf + po + 32);
        if (foff >= p_off && foff < p_off + p_fsz) return p_va + (foff - p_off);
    }
    return (uint64_t)-1;
}

uint64_t elf_vaddr_to_file(const uint8_t *buf, size_t sz, uint64_t vaddr) {
    (void)sz;
    uint64_t phoff = rd64(buf + 32);
    uint16_t phent = rd16(buf + 54), phnum = rd16(buf + 56);
    for (uint16_t i = 0; i < phnum; i++) {
        uint64_t po = phoff + (uint64_t)i * phent;
        if (rd32(buf + po) != 1) continue;
        uint64_t p_off = rd64(buf + po + 8), p_va = rd64(buf + po + 16), p_fsz = rd64(buf + po + 32);
        if (vaddr >= p_va && vaddr < p_va + p_fsz) return p_off + (vaddr - p_va);
    }
    return (uint64_t)-1;
}

int elf_cstr_eq(const uint8_t *buf, size_t sz, uint64_t vaddr, const char *s) {
    uint64_t foff = elf_vaddr_to_file(buf, sz, vaddr);
    if (foff == (uint64_t)-1) return 0;
    size_t slen = xstrlen(s);
    if (foff + slen + 1 > sz) return 0;
    return memcmp(buf + foff, s, slen + 1) == 0;
}

int elf_is_bss_vaddr(const uint8_t *buf, size_t sz, uint64_t vaddr) {
    (void)sz;
    uint64_t phoff = rd64(buf + 32);
    uint16_t phent = rd16(buf + 54), phnum = rd16(buf + 56);
    for (uint16_t i = 0; i < phnum; i++) {
        uint64_t po = phoff + (uint64_t)i * phent;
        if (rd32(buf + po) != 1) continue;
        uint64_t p_va = rd64(buf + po + 16), p_fsz = rd64(buf + po + 32), p_msz = rd64(buf + po + 40);
        if (p_msz > p_fsz && vaddr >= p_va + p_fsz && vaddr < p_va + p_msz) return 1;
    }
    return 0;
}

uint32_t arm64_b(uint64_t pc, uint64_t target, int is_bl) {
    int64_t diff = ((int64_t)target - (int64_t)pc) >> 2;
    return (is_bl ? 0x94000000u : 0x14000000u) | ((uint32_t)diff & 0x03FFFFFFu);
}

int arm64_dec_adrp(uint64_t pc_va, uint32_t insn, uint64_t *out_page, uint32_t *out_rd) {
    if ((insn & 0x9F000000u) != 0x90000000u) return 0;
    int64_t imm = (int64_t)((((insn >> 5) & 0x7FFFFu) << 2) | ((insn >> 29) & 3u));
    if (imm & 0x100000) imm -= 0x200000;
    *out_page = (pc_va & ~0xFFFULL) + (uint64_t)(imm << 12);
    *out_rd = insn & 31u;
    return 1;
}

int arm64_enc_adrp(uint64_t pc_va, uint64_t target_va, uint32_t rd, uint32_t *out_insn) {
    int64_t delta = ((int64_t)(target_va & ~0xFFFULL) - (int64_t)(pc_va & ~0xFFFULL)) >> 12;
    if (delta < -0x100000 || delta > 0xFFFFF) return 0;
    uint32_t u = (uint32_t)delta & 0x1FFFFFu;
    *out_insn = 0x90000000u | ((u & 3u) << 29) | (((u >> 2) & 0x7FFFFu) << 5) | (rd & 31u);
    return 1;
}

uint32_t arm64_enc_add12(uint32_t rd, uint32_t rn, uint32_t imm12) {
    return 0x91000000u | ((imm12 & 0xFFFu) << 10) | ((rn & 31u) << 5) | (rd & 31u);
}

int arm64_match_adrp_add_cstr(const uint8_t *buf, size_t sz, uint64_t f, uint64_t va,
                              uint64_t max_add_steps, const char *cstr) {
    uint64_t page = 0;
    uint32_t rd = 0;
    if (!arm64_dec_adrp(va, rd32(buf + f), &page, &rd)) return 0;
    uint32_t add_pat = 0x91000000u | (rd << 5) | rd;
    for (uint64_t k = 1; k <= max_add_steps; k++) {
        uint32_t wk = rd32(buf + f + k * 4);
        if ((wk & 0xFFC003FFu) == add_pat) {
            return elf_cstr_eq(buf, sz, page + ((wk >> 10) & 0xFFFu), cstr);
        }
    }
    return 0;
}

int is_cam_entry(const uint8_t *buf, size_t sz, uint64_t foff,
                 const char *name, uint32_t c1, uint32_t c2, uint32_t c3) {
    if (foff + 32 > sz) return 0;
    if (rd32(buf + foff + 8) != c1 || rd32(buf + foff + 12) != c2 || rd32(buf + foff + 16) != c3) return 0;
    return elf_cstr_eq(buf, sz, rd64(buf + foff), name);
}

int find_masked_unique_rx(const uint8_t *buf, size_t sz, const uint32_t *words,
                          const uint32_t *masks, size_t nwords, uint64_t *out_foff) {
    uint64_t phoff = rd64(buf + 32);
    uint16_t phent = rd16(buf + 54), phnum = rd16(buf + 56);
    uint64_t hit = 0;
    int count = 0;
    size_t nbytes = nwords * 4;
    for (uint16_t i = 0; i < phnum; i++) {
        uint64_t po = phoff + (uint64_t)i * phent;
        if (rd32(buf + po) != 1 || !(rd32(buf + po + 4) & 1)) continue;
        uint64_t p_off = rd64(buf + po + 8), p_fsz = rd64(buf + po + 32);
        if (p_fsz < nbytes || p_off + p_fsz > sz) continue;
        uint64_t end = p_off + p_fsz - nbytes;
        uint32_t w0 = words[0], m0 = masks[0];
        for (uint64_t f = p_off; f <= end; f += 4) {
            if ((rd32(buf + f) & m0) != w0) continue;
            int ok = 1;
            for (size_t k = 1; k < nwords; k++) {
                if ((rd32(buf + f + k * 4) & masks[k]) != words[k]) { ok = 0; break; }
            }
            if (ok) {
                hit = f;
                if (++count > 1) return 2;
            }
        }
    }
    if (count == 1) *out_foff = hit;
    return count;
}

int find_rx_unique(const uint8_t *buf, size_t sz, const uint8_t *ctx, size_t clen, size_t *out_pos) {
    size_t pos = 0;
    if (find_unique(buf, sz, ctx, clen, &pos) != 1 || (pos & 3) != 0 || !is_in_rx_seg(buf, sz, pos, clen))
        return 0;
    *out_pos = pos;
    return 1;
}

int patch_rx_unique(uint8_t *buf, size_t sz, const uint8_t *ctx, size_t clen,
                    size_t rel, const uint8_t *rep, size_t rlen) {
    size_t pos = 0;
    if (!find_rx_unique(buf, sz, ctx, clen, &pos)) return 0;
    memcpy(buf + pos + rel, rep, rlen);
    return 1;
}

int install_rx_cave_u32(uint8_t *buf, size_t sz, uint64_t hook_pc, uint64_t align,
                        uint64_t need, const uint32_t *words, size_t nwords) {
    uint64_t cave = 0;
    if (alloc_rx_cave_for(buf, sz, hook_pc, align, need, &cave) != 0) return 0;
    for (size_t i = 0; i < nwords; i++) wr32(buf + cave + (uint64_t)i * 4, words[i]);
    wr32(buf + cave + (uint64_t)nwords * 4, arm64_b(cave + (uint64_t)nwords * 4, hook_pc + 4, 0));
    wr32(buf + hook_pc, arm64_b(hook_pc, cave, 0));
    return 1;
}
