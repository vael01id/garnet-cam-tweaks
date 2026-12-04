/*
 * garnet_patcher.c — Universal zero-dependency, zero-relocation static-PIE ARM64
 * pattern patcher for garnet (Poco X6 5G / Redmi Note 13 Pro 5G).
 *
 * Works across OxygenOS 16 / ColorOS ports, HyperOS 1/2/3/4, and AOSP / Lunaris.
 *
 * Build (zero relocations):
 *   clang --target=aarch64-linux-gnu -fuse-ld=lld -O2 -Wall -Wextra -Werror \
 *     -nostdlib -ffreestanding -fno-builtin -static-pie -fno-stack-protector \
 *     -fno-asynchronous-unwind-tables -fPIE -Wl,-e,_start -Wl,--strip-all \
 *     scripts/garnet_patcher.c -o module/bin/arm64/garnet_patcher
 *
 * Commands:
 *   garnet_patcher patch-camx  <src_or_dash> <dst>
 *   garnet_patcher patch-hal   <camera_qcom|chi_override|mcreprocrt|feature2_generic> <src> <dst>
 *   garnet_patcher patch-tuned <wide|ultra> <src.bin> <dst.bin>
 *   garnet_patcher patch-apk        <src.apk> <dst.apk>
 *   garnet_patcher patch-apk-direct <src.apk> <dst.apk>  (AOSP direct-HAL JPEG fix)
 */
#include <stdint.h>
#include <stddef.h>

#include "patch_rules.h"
#include "zoom_smoother_dex.h"

/* =========================================================================
 * 1. Freestanding Linux Syscalls & Memory / I/O Primitives
 * ========================================================================= */
#if defined(__aarch64__)
#define SYS_openat      56
#define SYS_close       57
#define SYS_read        63
#define SYS_write       64
#define SYS_lseek       62
#define SYS_mmap        222
#define SYS_munmap      215
#define SYS_exit_group  94

static inline long sc1(long n, long a) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8) : "memory");
    return x0;
}
static inline long sc2(long n, long a, long b) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1) : "memory");
    return x0;
}
static inline long sc3(long n, long a, long b, long c) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
    return x0;
}
static inline long sc4(long n, long a, long b, long c, long d) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}
static inline long sc6(long n, long a, long b, long c, long d, long e, long f) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    register long x4 __asm__("x4") = e;
    register long x5 __asm__("x5") = f;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
    return x0;
}
#elif defined(__x86_64__)
#define SYS_read        0
#define SYS_write       1
#define SYS_close       3
#define SYS_lseek       8
#define SYS_mmap        9
#define SYS_munmap      11
#define SYS_exit_group  231
#define SYS_openat      257

static inline long sc1(long n, long a) {
    long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a) : "rcx", "r11", "memory");
    return r;
}
static inline long sc2(long n, long a, long b) {
    long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b) : "rcx", "r11", "memory");
    return r;
}
static inline long sc3(long n, long a, long b, long c) {
    long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory");
    return r;
}
static inline long sc4(long n, long a, long b, long c, long d) {
    long r;
    register long r10 __asm__("r10") = d;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
    return r;
}
static inline long sc6(long n, long a, long b, long c, long d, long e, long f) {
    long r;
    register long r10 __asm__("r10") = d;
    register long r8  __asm__("r8")  = e;
    register long r9  __asm__("r9")  = f;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return r;
}
#else
#error "Unsupported architecture"
#endif

#define AT_FDCWD       (-100)
#define O_RDONLY        0
#define O_WRONLY_CT     0x241
#define SEEK_END        2
#define PROT_RW         3
#define MAP_PRIV_ANON   0x22
#define ARRAY_LEN(a)    (sizeof(a) / sizeof((a)[0]))

void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = (uint8_t)c;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *p = (const uint8_t *)a, *q = (const uint8_t *)b;
    while (n--) {
        if (*p != *q) return (int)*p - (int)*q;
        p++; q++;
    }
    return 0;
}

static size_t xstrlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }

static int xstrcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

static void xputs(int fd, const char *s) { sc3(SYS_write, fd, (long)s, (long)xstrlen(s)); }

static void xput_u32(int fd, uint32_t v) {
    char b[16], r[16];
    int i = 0;
    if (v == 0) b[i++] = '0';
    else while (v) { b[i++] = (char)('0' + (v % 10)); v /= 10; }
    for (int j = 0; j < i; j++) r[j] = b[i - 1 - j];
    sc3(SYS_write, fd, (long)r, i);
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32); }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void wr64(uint8_t *p, uint64_t v) { wr32(p, (uint32_t)v); wr32(p + 4, (uint32_t)(v >> 32)); }

static uint8_t *alloc_buf(size_t sz) {
    if (sz == 0) sz = 4096;
    long p = sc6(SYS_mmap, 0, (long)sz, PROT_RW, MAP_PRIV_ANON, -1, 0);
    if (p < 0 && p > -4096) return (uint8_t *)0;
    return (uint8_t *)p;
}

static void free_buf(uint8_t *p, size_t sz) {
    if (p) sc2(SYS_munmap, (long)p, (long)(sz ? sz : 4096));
}

static uint8_t *read_file_all(const char *path, size_t *out_sz) {
    long fd = sc4(SYS_openat, AT_FDCWD, (long)path, O_RDONLY, 0);
    if (fd < 0) return (uint8_t *)0;
    long sz = sc3(SYS_lseek, fd, 0, SEEK_END);
    if (sz < 0) { sc1(SYS_close, fd); return (uint8_t *)0; }
    sc3(SYS_lseek, fd, 0, 0);
    uint8_t *buf = alloc_buf((size_t)sz + 4096);
    if (!buf) { sc1(SYS_close, fd); return (uint8_t *)0; }
    size_t pos = 0;
    while (pos < (size_t)sz) {
        size_t chunk = (size_t)sz - pos;
        if (chunk > (16u << 20)) chunk = (16u << 20);
        long r = sc3(SYS_read, fd, (long)(buf + pos), (long)chunk);
        if (r <= 0) { sc1(SYS_close, fd); free_buf(buf, (size_t)sz + 4096); return (uint8_t *)0; }
        pos += (size_t)r;
    }
    sc1(SYS_close, fd);
    *out_sz = (size_t)sz;
    return buf;
}

static int write_file_all(const char *path, const uint8_t *buf, size_t sz) {
    long fd = sc4(SYS_openat, AT_FDCWD, (long)path, O_WRONLY_CT, 0644);
    if (fd < 0) return -1;
    size_t pos = 0;
    while (pos < sz) {
        size_t chunk = sz - pos;
        if (chunk > (16u << 20)) chunk = (16u << 20);
        long w = sc3(SYS_write, fd, (long)(buf + pos), (long)chunk);
        if (w <= 0) { sc1(SYS_close, fd); return -1; }
        pos += (size_t)w;
    }
    sc1(SYS_close, fd);
    return 0;
}

/* =========================================================================
 * 2. Pattern Matching & Checksums (CRC32, Adler32, SHA-1)
 * ========================================================================= */
static size_t find_bytes(const uint8_t *hay, size_t hlen, const uint8_t *ned, size_t nlen, size_t start) {
    if (nlen == 0 || start + nlen > hlen) return (size_t)-1;
    uint8_t first = ned[0], last = ned[nlen - 1];
    size_t limit = hlen - nlen;
    for (size_t i = start; i <= limit; i++) {
        if (hay[i] == first && hay[i + nlen - 1] == last) {
            if (nlen <= 2 || memcmp(hay + i, ned, nlen) == 0) return i;
        }
    }
    return (size_t)-1;
}

static int find_unique(const uint8_t *hay, size_t hlen, const uint8_t *ned, size_t nlen, size_t *out_pos) {
    size_t p1 = find_bytes(hay, hlen, ned, nlen, 0);
    if (p1 == (size_t)-1) return 0;
    if (find_bytes(hay, hlen, ned, nlen, p1 + 1) != (size_t)-1) return 2;
    *out_pos = p1;
    return 1;
}

static int apply_pat_rules(uint8_t *buf, size_t sz, const PatRule *rules, size_t nrules) {
    size_t hits[64];
    uint8_t ok[64];
    int applied = 0;
    /* Two-pass resolve-then-write so overlapping context checks see unmodified bytes */
    for (size_t i = 0; i < nrules && i < 64; i++) {
        hits[i] = 0;
        ok[i] = (find_unique(buf, sz, RULE_BLOB + rules[i].ctx_off, rules[i].ctx_len, &hits[i]) == 1) ? 1 : 0;
    }
    for (size_t i = 0; i < nrules && i < 64; i++) {
        if (ok[i]) {
            memcpy(buf + hits[i] + rules[i].rel, RULE_BLOB + rules[i].rep_off, rules[i].rep_len);
            applied++;
        }
    }
    return applied;
}

static uint32_t crc32_calc(const uint8_t *buf, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    return ~crc;
}

static uint32_t adler32_calc(const uint8_t *buf, size_t len) {
    uint32_t a = 1, b = 0;
    const uint32_t MOD = 65521u;
    size_t i = 0;
    while (i < len) {
        size_t blk = len - i;
        if (blk > 5552) blk = 5552;
        for (size_t j = 0; j < blk; j++) { a += buf[i + j]; b += a; }
        a %= MOD; b %= MOD;
        i += blk;
    }
    return (b << 16) | a;
}

static inline uint32_t rol32(uint32_t v, int bits) { return (v << bits) | (v >> (32 - bits)); }

static void sha1_block(uint32_t h[5], const uint8_t blk[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)blk[i*4]<<24)|((uint32_t)blk[i*4+1]<<16)|((uint32_t)blk[i*4+2]<<8)|blk[i*4+3];
    for (int i = 16; i < 80; i++) w[i] = rol32(w[i-3]^w[i-8]^w[i-14]^w[i-16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20)      { f = (b & c) | ((~b) & d); k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d;            k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else             { f = b ^ c ^ d;            k = 0xCA62C1D6u; }
        uint32_t t = rol32(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol32(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

static void sha1_calc(const uint8_t *data, size_t len, uint8_t out[20]) {
    uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    size_t pos = 0;
    while (pos + 64 <= len) { sha1_block(h, data + pos); pos += 64; }
    uint8_t tail[128];
    memset(tail, 0, sizeof(tail));
    size_t rem = len - pos;
    memcpy(tail, data + pos, rem);
    tail[rem] = 0x80;
    size_t total_blk = (rem < 56) ? 64 : 128;
    uint64_t bitlen = (uint64_t)len * 8u;
    for (int i = 0; i < 8; i++) tail[total_blk - 1 - i] = (uint8_t)(bitlen >> (i * 8));
    sha1_block(h, tail);
    if (total_blk == 128) sha1_block(h, tail + 64);
    for (int i = 0; i < 5; i++) {
        out[i*4]   = (uint8_t)(h[i] >> 24); out[i*4+1] = (uint8_t)(h[i] >> 16);
        out[i*4+2] = (uint8_t)(h[i] >> 8);  out[i*4+3] = (uint8_t)h[i];
    }
}

/* =========================================================================
 * 3. ELF64 / AArch64 Inspection, Cave Allocation & Instruction Encoding
 * ========================================================================= */
static int validate_elf64_aarch64(const uint8_t *buf, size_t sz) {
    if (sz < 64 || memcmp(buf, "\x7f""ELF", 4) != 0) return 0;
    if (buf[4] != 2 || buf[5] != 1) return 0; /* ELF64, little-endian */
    if (rd16(buf + 18) != 183) return 0;      /* EM_AARCH64 */
    uint64_t phoff = rd64(buf + 32);
    uint16_t phent = rd16(buf + 54);
    uint16_t phnum = rd16(buf + 56);
    return (phent >= 56 && phnum != 0 && phoff <= sz && (uint64_t)phnum * phent <= sz - phoff);
}

static int elf_has_str(const uint8_t *buf, size_t sz, const char *s) {
    return find_bytes(buf, sz, (const uint8_t *)s, xstrlen(s), 0) != (size_t)-1;
}

static int is_in_rx_seg(const uint8_t *buf, size_t sz, uint64_t off, uint64_t len) {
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

static int alloc_rx_cave_for(uint8_t *buf, size_t sz, uint64_t hook_off, uint64_t align, uint64_t need, uint64_t *out_cave_off) {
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

static uint64_t elf_file_to_vaddr(const uint8_t *buf, size_t sz, uint64_t foff) {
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

static uint64_t elf_vaddr_to_file(const uint8_t *buf, size_t sz, uint64_t vaddr) {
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

static int elf_cstr_eq(const uint8_t *buf, size_t sz, uint64_t vaddr, const char *s) {
    uint64_t foff = elf_vaddr_to_file(buf, sz, vaddr);
    if (foff == (uint64_t)-1) return 0;
    size_t slen = xstrlen(s);
    if (foff + slen + 1 > sz) return 0;
    return memcmp(buf + foff, s, slen + 1) == 0;
}

static int elf_is_bss_vaddr(const uint8_t *buf, size_t sz, uint64_t vaddr) {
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

static uint32_t arm64_b(uint64_t pc, uint64_t target, int is_bl) {
    int64_t diff = ((int64_t)target - (int64_t)pc) >> 2;
    return (is_bl ? 0x94000000u : 0x14000000u) | ((uint32_t)diff & 0x03FFFFFFu);
}

static int arm64_dec_adrp(uint64_t pc_va, uint32_t insn, uint64_t *out_page, uint32_t *out_rd) {
    if ((insn & 0x9F000000u) != 0x90000000u) return 0;
    int64_t imm = (int64_t)((((insn >> 5) & 0x7FFFFu) << 2) | ((insn >> 29) & 3u));
    if (imm & 0x100000) imm -= 0x200000;
    *out_page = (pc_va & ~0xFFFULL) + (uint64_t)(imm << 12);
    *out_rd = insn & 31u;
    return 1;
}

static int arm64_enc_adrp(uint64_t pc_va, uint64_t target_va, uint32_t rd, uint32_t *out_insn) {
    int64_t delta = ((int64_t)(target_va & ~0xFFFULL) - (int64_t)(pc_va & ~0xFFFULL)) >> 12;
    if (delta < -0x100000 || delta > 0xFFFFF) return 0;
    uint32_t u = (uint32_t)delta & 0x1FFFFFu;
    *out_insn = 0x90000000u | ((u & 3u) << 29) | (((u >> 2) & 0x7FFFFu) << 5) | (rd & 31u);
    return 1;
}

static uint32_t arm64_enc_add12(uint32_t rd, uint32_t rn, uint32_t imm12) {
    return 0x91000000u | ((imm12 & 0xFFFu) << 10) | ((rn & 31u) << 5) | (rd & 31u);
}

static int arm64_match_adrp_add_cstr(const uint8_t *buf, size_t sz, uint64_t f, uint64_t va,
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

static int is_cam_entry(const uint8_t *buf, size_t sz, uint64_t foff,
                        const char *name, uint32_t c1, uint32_t c2, uint32_t c3) {
    if (foff + 32 > sz) return 0;
    if (rd32(buf + foff + 8) != c1 || rd32(buf + foff + 12) != c2 || rd32(buf + foff + 16) != c3) return 0;
    return elf_cstr_eq(buf, sz, rd64(buf + foff), name);
}

static int find_masked_unique_rx(const uint8_t *buf, size_t sz, const uint32_t *words,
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

/* =========================================================================
 * 4. CamX Override Configuration Patcher
 * ========================================================================= */
static const char *get_camx_key(int idx) {
    const char *p = CAMX_KEYS_FLAT;
    for (int i = 0; i < idx; i++) p += xstrlen(p) + 1;
    return p;
}

static int key_matches_line(const char *line, size_t llen, const char *kv) {
    size_t klen = 0;
    while (kv[klen] && kv[klen] != '=') klen++;
    return (llen > klen && memcmp(line, kv, klen) == 0 && line[klen] == '=');
}

static int cmd_patch_camx(const char *src, const char *dst) {
    size_t ssz = 0;
    uint8_t *sbuf = (xstrcmp(src, "-") == 0) ? (uint8_t *)0 : read_file_all(src, &ssz);
    uint8_t *out = alloc_buf(ssz + 8192);
    if (!out) return 1;
    size_t opos = 0;
    uint8_t seen[NCAMX_KEYS];
    memset(seen, 0, sizeof(seen));

    if (sbuf) {
        size_t pos = 0;
        while (pos < ssz) {
            size_t eol = pos;
            while (eol < ssz && sbuf[eol] != '\n') eol++;
            size_t llen = eol - pos;
            if (llen > 0 && sbuf[pos + llen - 1] == '\r') llen--;
            int replaced = 0;
            for (int k = 0; k < NCAMX_KEYS; k++) {
                const char *kv = get_camx_key(k);
                if (key_matches_line((const char *)(sbuf + pos), llen, kv)) {
                    size_t nlen = xstrlen(kv);
                    memcpy(out + opos, kv, nlen); opos += nlen;
                    out[opos++] = '\n';
                    seen[k] = 1;
                    replaced = 1;
                    break;
                }
            }
            if (!replaced) {
                memcpy(out + opos, sbuf + pos, llen); opos += llen;
                out[opos++] = '\n';
            }
            pos = (eol < ssz) ? (eol + 1) : ssz;
        }
        free_buf(sbuf, ssz + 4096);
    }
    for (int k = 0; k < NCAMX_KEYS; k++) {
        if (!seen[k]) {
            const char *kv = get_camx_key(k);
            size_t nlen = xstrlen(kv);
            memcpy(out + opos, kv, nlen); opos += nlen;
            out[opos++] = '\n';
        }
    }
    int rc = write_file_all(dst, out, opos);
    free_buf(out, ssz + 8192);
    if (rc == 0) xputs(1, "[OK] patched camxoverridesettingsOfUltra.txt\n");
    return rc == 0 ? 0 : 1;
}

/* =========================================================================
 * 5. Modular Vendor HAL Patchers
 * ========================================================================= */
typedef struct {
    uint64_t pc_strd, pc_tbl_adrp, pc_tbl_add, t_vt_va;
    uint64_t pc_mov8, pc_b0, pc_b1, pc_b2, pc_str8;
    uint32_t orig_strd, tbl_reg;
} ChiMcBlock;

static int find_garnet_mc_block(const uint8_t *buf, size_t sz, ChiMcBlock *out) {
    uint64_t phoff = rd64(buf + 32);
    uint16_t phent = rd16(buf + 54), phnum = rd16(buf + 56);
    int matches = 0;
    ChiMcBlock found;
    memset(&found, 0, sizeof(found));

    for (uint16_t i = 0; i < phnum; i++) {
        uint64_t po = phoff + (uint64_t)i * phent;
        if (rd32(buf + po) != 1 || !(rd32(buf + po + 4) & 1)) continue;
        uint64_t p_off = rd64(buf + po + 8), p_va = rd64(buf + po + 16), p_fsz = rd64(buf + po + 32);
        if (p_fsz < 256 || p_off + p_fsz > sz) continue;
        uint64_t end = p_off + p_fsz - 256;

        for (uint64_t f = p_off; f <= end; f += 4) {
            uint64_t va = p_va + (f - p_off);
            if (!arm64_match_adrp_add_cstr(buf, sz, f, va, 2, "MultiCamera")) continue;

            /* 1. str dN, [x0, #8] within +8..+24 */
            uint64_t pc_strd = 0;
            uint32_t orig_strd = 0;
            for (uint64_t d = 8; d <= 24; d += 4) {
                uint32_t w = rd32(buf + f + d);
                if ((w & 0xFFFFFFE0u) == 0xFD000400u) { pc_strd = f + d; orig_strd = w; break; }
            }
            if (!pc_strd) continue;

            /* 2. adrp+add rTbl -> t_mc ([UW, Wide]) followed by t_vt = t_mc+0x40 ([Wide, UW, Front]) */
            uint64_t pc_ta = 0, pc_td = 0, t_vt_va = 0;
            uint32_t rtbl = 0;
            for (uint64_t d = 24; d <= 80; d += 4) {
                uint64_t tpage = 0; uint32_t trd = 0;
                if (!arm64_dec_adrp(va + d, rd32(buf + f + d), &tpage, &trd)) continue;
                uint32_t add_pat = 0x91000000u | (trd << 5) | trd;
                for (uint64_t k = 1; k <= 3; k++) {
                    uint32_t wk = rd32(buf + f + d + k * 4);
                    if ((wk & 0xFFC003FFu) != add_pat) continue;
                    uint64_t t_mc_va = tpage + ((wk >> 10) & 0xFFFu);
                    uint64_t t_mc_fo = elf_vaddr_to_file(buf, sz, t_mc_va);
                    if (t_mc_fo != (uint64_t)-1 &&
                        is_cam_entry(buf, sz, t_mc_fo + 0x00, "UltrawidePhysicalCam", 2, 1, 2) &&
                        is_cam_entry(buf, sz, t_mc_fo + 0x20, "WidePhysicalCam",      0, 1, 0) &&
                        is_cam_entry(buf, sz, t_mc_fo + 0x40, "WidePhysicalCam",      0, 1, 0) &&
                        is_cam_entry(buf, sz, t_mc_fo + 0x60, "UltrawidePhysicalCam", 2, 1, 2) &&
                        is_cam_entry(buf, sz, t_mc_fo + 0x80, "FrontPhysicalCam",     1, 1, 1)) {
                        pc_ta = f + d; pc_td = f + d + k * 4; rtbl = trd; t_vt_va = t_mc_va + 0x40;
                    }
                    break;
                }
                if (pc_ta) break;
            }
            if (!pc_ta) continue;

            /* 3. mov w1, #8 within +4..+16 after pc_tbl_add */
            uint64_t pc_mov8 = 0;
            for (uint64_t d = 4; d <= 16; d += 4) {
                if (rd32(buf + pc_td + d) == 0x52800101u) { pc_mov8 = pc_td + d; break; }
            }
            if (!pc_mov8) continue;

            /* 4. adrp x8,<bss>; add x8,x8,#imm1; add x8,x8,#imm2; mov w1,#0x40; str x8,[x0],#8; VTCamera */
            uint64_t pc_b0 = 0, pc_b1 = 0, pc_b2 = 0, pc_str8 = 0;
            for (uint64_t d = 16; d <= 80; d += 4) {
                uint64_t q = pc_mov8 + d;
                uint64_t bpage = 0; uint32_t brd = 0;
                if (!arm64_dec_adrp(p_va + (q - p_off), rd32(buf + q), &bpage, &brd) || brd != 8) continue;
                uint64_t b1 = 0, b2 = 0;
                for (uint64_t k = 1; k <= 3; k++) {
                    if ((rd32(buf + q + k * 4) & 0xFFC003FFu) == 0x91000108u) { b1 = q + k * 4; break; }
                }
                if (!b1) continue;
                for (uint64_t k = 1; k <= 3; k++) {
                    if ((rd32(buf + b1 + k * 4) & 0xFFC003FFu) == 0x91000108u) { b2 = b1 + k * 4; break; }
                }
                if (!b2) continue;
                for (uint64_t s = 4; s <= 32; s += 4) {
                    if (rd32(buf + b2 + s) == 0xF8008408u) { pc_str8 = b2 + s; break; }
                }
                if (!pc_str8) continue;
                int has_mov64 = 0;
                for (uint64_t m = q; m < pc_str8; m += 4) {
                    if (rd32(buf + m) == 0x52800801u) { has_mov64 = 1; break; }
                }
                if (!has_mov64) { pc_str8 = 0; continue; }
                /* Confirm VTCamera string near pc_b0..pc_str8+24 (HyperOS 4 hoists it before pc_str8) */
                int has_vt = 0;
                uint64_t vt_end = pc_str8 + 24;
                if (vt_end > p_off + p_fsz - 16) vt_end = p_off + p_fsz - 16;
                for (uint64_t v = q; v <= vt_end; v += 4) {
                    if (arm64_match_adrp_add_cstr(buf, sz, v, p_va + (v - p_off), 3, "VTCamera")) {
                        has_vt = 1; break;
                    }
                }
                if (!has_vt) { pc_str8 = 0; continue; }
                pc_b0 = q; pc_b1 = b1; pc_b2 = b2;
                break;
            }
            if (!pc_b0) continue;

            found.pc_strd = pc_strd;     found.orig_strd = orig_strd;
            found.pc_tbl_adrp = pc_ta;   found.pc_tbl_add = pc_td;
            found.tbl_reg = rtbl;        found.t_vt_va = t_vt_va;
            found.pc_mov8 = pc_mov8;     found.pc_b0 = pc_b0;
            found.pc_b1 = pc_b1;         found.pc_b2 = pc_b2;
            found.pc_str8 = pc_str8;
            if (++matches > 1) return 2;
        }
    }
    if (matches == 1) *out = found;
    return matches;
}

static int find_pair_arr(const uint8_t *buf, size_t sz, uint64_t *out_va) {
    uint64_t phoff = rd64(buf + 32);
    uint16_t phent = rd16(buf + 54), phnum = rd16(buf + 56);
    uint64_t strict_va = 0, base_va = 0;
    int strict_cnt = 0, base_cnt = 0;

    for (uint16_t i = 0; i < phnum; i++) {
        uint64_t po = phoff + (uint64_t)i * phent;
        if (rd32(buf + po) != 1 || rd32(buf + po + 4) != 6) continue; /* RW PT_LOAD (.data.rel.ro) */
        uint64_t p_off = rd64(buf + po + 8), p_va = rd64(buf + po + 16), p_fsz = rd64(buf + po + 32);
        if (p_fsz < 0x120 || p_off + p_fsz > sz) continue;
        uint64_t start = (p_off + 0x80 + 7) & ~7ULL;
        uint64_t end = p_off + p_fsz - 0x88;

        for (uint64_t a = start; a <= end; a += 8) {
            uint64_t q0 = rd64(buf + a);
            if (!elf_is_bss_vaddr(buf, sz, q0)) continue;
            int seq_ok = 1;
            for (int k = 1; k < 5; k++) {
                uint64_t qk = rd64(buf + a + (uint64_t)k * 8);
                if (qk != q0 + (uint64_t)k * 0x38ULL || !elf_is_bss_vaddr(buf, sz, qk)) { seq_ok = 0; break; }
            }
            if (!seq_ok) continue;
            if (!is_cam_entry(buf, sz, a - 0x40, "UltrawidePhysicalCam", 2, 1, 2)) continue;
            if (!is_cam_entry(buf, sz, a - 0x20, "WidePhysicalCam",      0, 1, 0)) continue;
            if (!is_cam_entry(buf, sz, a + 0x28, "WidePhysicalCam",      0, 1, 0)) continue;
            if (!is_cam_entry(buf, sz, a + 0x48, "UltrawidePhysicalCam", 2, 1, 2)) continue;
            if (!is_cam_entry(buf, sz, a + 0x68, "FrontPhysicalCam",     1, 1, 1)) continue;

            uint64_t cand_va = p_va + (a - p_off);
            base_va = cand_va;
            base_cnt++;
            if (elf_cstr_eq(buf, sz, rd64(buf + a - 0x80), "RearTOFSensor") &&
                is_cam_entry(buf, sz, a - 0x60, "UltrawidePhysicalCam", 6, 1, 4)) {
                strict_va = cand_va;
                strict_cnt++;
            }
        }
    }
    if (strict_cnt == 1) { *out_va = strict_va; return 1; }
    if (strict_cnt == 0 && base_cnt == 1) { *out_va = base_va; return 1; }
    return 0;
}

static int patch_hal_camera_qcom(uint8_t *buf, size_t sz) {
    if (!elf_has_str(buf, sz, "CamX") || !elf_has_str(buf, sz, "ConstructDefaultRequestSettings")) {
        xputs(1, "[SKIP] camera_qcom: CamX marker not found (unsupported vendor)\n");
        return -1;
    }
    int edits = 0;
    for (size_t i = 0; i < ARRAY_LEN(CAMQCOM_RULES); i++) {
        size_t h = 0;
        if (find_unique(buf, sz, RULE_BLOB + CAMQCOM_RULES[i].ctx_off, CAMQCOM_RULES[i].ctx_len, &h) == 1 &&
            (h & 3) == 0 && is_in_rx_seg(buf, sz, h, CAMQCOM_RULES[i].ctx_len)) {
            memcpy(buf + h + CAMQCOM_RULES[i].rel, RULE_BLOB + CAMQCOM_RULES[i].rep_off, CAMQCOM_RULES[i].rep_len);
            edits++;
        }
    }
    /* Template-aware EDGE_MODE: Photo/Preview/ZSL -> OFF (0), Video (3/4) -> FAST (1) */
    size_t epos = 0;
    if (find_unique(buf, sz, CAMQCOM_EDGE_CTX, sizeof(CAMQCOM_EDGE_CTX), &epos) == 1 &&
        (epos & 3) == 0 && is_in_rx_seg(buf, sz, epos, sizeof(CAMQCOM_EDGE_CTX))) {
        memcpy(buf + epos + 16, CAMQCOM_EDGE_REP, sizeof(CAMQCOM_EDGE_REP));
        edits++;
    }
    /* TF20/TF201 Luma-Only temporal blend = 0 (Chroma temporal denoising untouched) */
    size_t pos = 0;
    while ((pos = find_bytes(buf, sz, TF201_LUMA_CTX, sizeof(TF201_LUMA_CTX), pos)) != (size_t)-1) {
        if ((pos & 3) == 0 && is_in_rx_seg(buf, sz, pos, sizeof(TF201_LUMA_CTX))) {
            memcpy(buf + pos + 16, TF201_LUMA_REP, sizeof(TF201_LUMA_REP));
            edits++;
        }
        pos += sizeof(TF201_LUMA_CTX);
    }
    /* ANR101 Luma-Only spatial bypass RX cave (Chroma CLPF + CNR 100% active) */
    size_t hpos = 0;
    if (find_unique(buf, sz, ANR101_HOOK_CTX, sizeof(ANR101_HOOK_CTX), &hpos) == 1 &&
        (hpos & 3) == 0 && is_in_rx_seg(buf, sz, hpos, sizeof(ANR101_HOOK_CTX))) {
        uint64_t hook_pc = hpos + 12, cave = 0;
        if (alloc_rx_cave_for(buf, sz, hook_pc, 16, 0x50, &cave) == 0) {
            static const uint32_t anr_cave[15] = {
                0xf9402fe8u, /* ldr  x8, [sp, #0x58] */
                0xf9401908u, /* ldr  x8, [x8, #0x30] */
                0xb4000188u, /* cbz  x8, done        */
                0xf94037e9u, /* ldr  x9, [sp, #0x68] */
                0xb4000149u, /* cbz  x9, done        */
                0xb941150au, /* ldr  w10, [x8, #0x114] */
                0x321f014au, /* orr  w10, w10, #0x2  */
                0xb901150au, /* str  w10, [x8, #0x114] */
                0xb940b90au, /* ldr  w10, [x8, #0xb8]  */
                0x3200014au, /* orr  w10, w10, #0x1  */
                0xb900b90au, /* str  w10, [x8, #0xb8]  */
                0x91147108u, /* add  x8, x8, #0x51c  */
                0xf1000529u, /* subs x9, x9, #1      */
                0x54ffff01u, /* b.ne loop            */
                0x2a1f03f3u  /* mov  w19, wzr (done) */
            };
            for (int i = 0; i < 15; i++) wr32(buf + cave + (uint64_t)i * 4, anr_cave[i]);
            wr32(buf + cave + 60, arm64_b(cave + 60, hook_pc + 4, 0));
            wr32(buf + hook_pc, arm64_b(hook_pc, cave, 0));
            edits++;
        }
    }
    /* Titan640 (SM7435 / garnet) IPETF121Titan640: keep 100% stock temporal NR across all passes
     * so indoor/low-light 1080p/4K/Open Gate video stays clean while ANR121 anti-watercolor stays active. */
    /* Keep OIS in active mode 0 above ZoomThreshold in both OIS_MANAGER & APOIS */
    size_t ois_pos = 0;
    if (find_unique(buf, sz, OIS_MGR_ZOOM_CTX, sizeof(OIS_MGR_ZOOM_CTX), &ois_pos) == 1 &&
        (ois_pos & 3) == 0 && is_in_rx_seg(buf, sz, ois_pos, sizeof(OIS_MGR_ZOOM_CTX))) {
        memcpy(buf + ois_pos + 12, OIS_MODE0_REP, sizeof(OIS_MODE0_REP));
        edits++;
    }
    if (find_unique(buf, sz, APOIS_ZOOM_CTX, sizeof(APOIS_ZOOM_CTX), &ois_pos) == 1 &&
        (ois_pos & 3) == 0 && is_in_rx_seg(buf, sz, ois_pos, sizeof(APOIS_ZOOM_CTX))) {
        memcpy(buf + ois_pos + 12, OIS_MODE0_REP, sizeof(OIS_MODE0_REP));
        edits++;
    }
    /* IPEASF331 anti-oversharpening: guaranteed EDGE_MODE=OFF bypass + Layer1=0.25x + Layer2=0.0x */
    size_t asf_pos = 0;
    if (find_unique(buf, sz, ASF331_BYPASS_CTX, sizeof(ASF331_BYPASS_CTX), &asf_pos) == 1 &&
        (asf_pos & 3) == 0 && is_in_rx_seg(buf, sz, asf_pos, sizeof(ASF331_BYPASS_CTX))) {
        memcpy(buf + asf_pos + 28, ASF331_BYPASS_REP, sizeof(ASF331_BYPASS_REP));
        edits++;
    }
    if (find_unique(buf, sz, ASF331_L1_CTX, sizeof(ASF331_L1_CTX), &asf_pos) == 1 &&
        (asf_pos & 3) == 0 && is_in_rx_seg(buf, sz, asf_pos, sizeof(ASF331_L1_CTX))) {
        memcpy(buf + asf_pos + 8, ASF331_L1_REP, sizeof(ASF331_L1_REP));
        edits++;
    }
    if (find_unique(buf, sz, ASF331_L2_CTX, sizeof(ASF331_L2_CTX), &asf_pos) == 1 &&
        (asf_pos & 3) == 0 && is_in_rx_seg(buf, sz, asf_pos, sizeof(ASF331_L2_CTX))) {
        memcpy(buf + asf_pos + 8, ASF331_L2_REP, sizeof(ASF331_L2_REP));
        edits++;
    }
    /* Titan640 (SM7435 / garnet) IPEANR121Titan640::PackIQRegisterSetting:
     * 1) All cams: bypass blurry CYLPF YLPF_FILTERING ([x8,#0x114] |= 0x2) on Pass 0 (Full) for crisp detail.
     * 2) UW (cam2) only: boost Chroma-only spatial NR (UYTb/VYTb shadows + TopLim=255 + keep RNF/DCBlend2/CLPF ON)
     *    across Pass 0..2 to eliminate low-light red/magenta chroma speckles without blurring Luma. */
    size_t a640_pos = 0;
    if (find_unique(buf, sz, ANR121_HOOK_CTX, sizeof(ANR121_HOOK_CTX), &a640_pos) == 1 &&
        (a640_pos & 3) == 0 && is_in_rx_seg(buf, sz, a640_pos, sizeof(ANR121_HOOK_CTX))) {
        uint64_t hook_pc = a640_pos + 16, cave = 0;
        if (alloc_rx_cave_for(buf, sz, hook_pc, 16, 0x120, &cave) == 0) {
            static const uint32_t anr121_cave[70] = {
                0xf9401a68u, 0xb4000888u, 0x34000879u, 0xb941150au, 0x321f014au,
                0xb901150au, 0xf9400e69u, 0xb40007c9u, 0x3840152au, 0x3400078au,
                0x71018d5fu, 0x54ffffa1u, 0x3940012au, 0x7101855fu, 0x54ffff41u,
                0x3940052au, 0x7101b55fu, 0x54fffee1u, 0x3940092au, 0x71017d5fu,
                0x540000a1u, 0x39400d2au, 0x7100c95fu, 0x54000080u, 0x17fffff0u,
                0x7100c95fu, 0x54fffdc1u, 0x2a1903ebu, 0x71000d7fu, 0x54000049u,
                0x5280006bu, 0xb940050au, 0x121e794au, 0xb900050au, 0xb940bd0au,
                0x121f794au, 0xb900bd0au, 0xb941150au, 0x121b714au, 0xb901150au,
                0x52801feeu, 0x390b510eu, 0x390be10eu, 0x910ad10cu, 0x910b610du,
                0xd280000fu, 0x386f6989u, 0x386f69aau, 0xf10021ffu, 0x540000c2u,
                0x0b090529u, 0x1100c129u, 0x0b0a054au, 0x1101014au, 0x14000003u,
                0x0b490529u, 0x0b4a054au, 0x7103fd3fu, 0x1a8981c9u, 0x7103fd5fu,
                0x1a8a81cau, 0x382f6989u, 0x382f69aau, 0x910005efu, 0xf10045ffu,
                0x54fffda3u, 0x91147108u, 0x7100056bu, 0x54fffb61u, 0x3940ab88u
            };
            for (int i = 0; i < 70; i++) wr32(buf + cave + (uint64_t)i * 4, anr121_cave[i]);
            wr32(buf + cave + 280, arm64_b(cave + 280, hook_pc + 4, 0));
            wr32(buf + hook_pc, arm64_b(hook_pc, cave, 0));
            edits++;
        }
    }
    /* Titan640 (SM7435 / garnet) IPELTM151CalculateSetting pre-CalcHW hook (0x996a98):
     * dark_boost(+0x19c) *= 1.15f (<=2.5f), bright_suppress(+0x1a0) *= 1.25f (<=2.5f),
     * lce_strength(+0x1a4) *= 0.72f (softens stock 1.30f LCE -> ~0.94f). Touches only valid x22 struct. */
    size_t ltm_pos = 0;
    if (find_unique(buf, sz, LTM151_HOOK_CTX, sizeof(LTM151_HOOK_CTX), &ltm_pos) == 1 &&
        (ltm_pos & 3) == 0 && is_in_rx_seg(buf, sz, ltm_pos, sizeof(LTM151_HOOK_CTX))) {
        uint64_t hook_pc = ltm_pos + 16, cave = 0;
        if (alloc_rx_cave_for(buf, sz, hook_pc, 16, 0x60, &cave) == 0) {
            static const uint32_t ltm151_cave[20] = {
                0x1e209002u, 0xbd419ec0u, 0x52866669u, 0x72a7f269u, 0x1e270121u,
                0x1e210800u, 0x1e225800u, 0xbd019ec0u, 0xbd41a2c0u, 0x1e2e9001u,
                0x1e210800u, 0x1e225800u, 0xbd01a2c0u, 0xbd41a6c0u, 0x528a3d89u,
                0x72a7e709u, 0x1e270121u, 0x1e210800u, 0xbd01a6c0u, 0xf9448708u
            };
            for (int i = 0; i < 20; i++) wr32(buf + cave + (uint64_t)i * 4, ltm151_cave[i]);
            wr32(buf + cave + 80, arm64_b(cave + 80, hook_pc + 4, 0));
            wr32(buf + hook_pc, arm64_b(hook_pc, cave, 0));
            edits++;
        }
    }
    return edits;
}


static int patch_hal_mcreprocrt(uint8_t *buf, size_t sz) {
    size_t h = 0;
    if (!elf_has_str(buf, sz, "MultiCameraSATWithQSAT") ||
        find_unique(buf, sz, RULE_BLOB + MCREPROCRT_RULES[0].ctx_off, MCREPROCRT_RULES[0].ctx_len, &h) != 1 ||
        (h & 3) != 0 || !is_in_rx_seg(buf, sz, h, MCREPROCRT_RULES[0].ctx_len)) {
        return 0;
    }
    uint64_t pc_va = elf_file_to_vaddr(buf, sz, h + 8), page = 0;
    uint32_t rd = 0, i_add = rd32(buf + h + 12);
    if (pc_va == (uint64_t)-1 || !arm64_dec_adrp(pc_va, rd32(buf + h + 8), &page, &rd) ||
        (i_add & 0xFFC00000u) != 0x91000000u) {
        return 0;
    }
    uint32_t old_imm12 = (i_add >> 10) & 0xFFFu;
    uint32_t new_add   = (i_add & ~(0xFFu << 8)) | ((uint32_t)RULE_BLOB[MCREPROCRT_RULES[0].rep_off] << 8);
    uint32_t new_imm12 = (new_add >> 10) & 0xFFFu;
    if (!elf_cstr_eq(buf, sz, page + old_imm12, "MultiCameraVideoSATNoGPU") ||
        !elf_cstr_eq(buf, sz, page + new_imm12, "MultiCameraSATWithQSAT")) {
        return 0;
    }
    memcpy(buf + h + MCREPROCRT_RULES[0].rel, RULE_BLOB + MCREPROCRT_RULES[0].rep_off, MCREPROCRT_RULES[0].rep_len);
    return 1;
}

static int patch_hal_feature2_generic(uint8_t *buf, size_t sz) {
    size_t hpos = 0;
    if (!elf_has_str(buf, sz, "Feature2Generic") ||
        find_unique(buf, sz, GEN_HOOK_CTX, sizeof(GEN_HOOK_CTX), &hpos) != 1 ||
        (hpos & 3) != 0 || !is_in_rx_seg(buf, sz, hpos, sizeof(GEN_HOOK_CTX))) {
        return 0;
    }
    uint64_t hook_pc = hpos + 12, cave = 0;
    if (alloc_rx_cave_for(buf, sz, hook_pc, 16, 0x20, &cave) != 0) return 0;
    static const uint8_t cbody[16] = {
        0xea,0x03,0x08,0xaa, 0x28,0x01,0x40,0xb9,
        0xaa,0x1e,0xc3,0xb4, 0x56,0x21,0x5e,0xf9
    };
    memcpy(buf + cave, cbody, 16);
    wr32(buf + cave + 16, arm64_b(cave + 16, hook_pc + 8, 0));
    wr32(buf + hook_pc, arm64_b(hook_pc, cave, 0));
    return 1;
}

/* Universal atomic 15/15 chi_override patcher (HyperOS 1/2/3/4, OOS16, Lunaris/AOSP). */
static int patch_hal_chi_override(uint8_t *buf, size_t sz) {
    if (!elf_has_str(buf, sz, "chi_hal_override_entry")) return 0;

    size_t z65_hit = 0, fixed_hits[4];
    if (find_unique(buf, sz, CHI_ZOOM65_CTX, sizeof(CHI_ZOOM65_CTX), &z65_hit) != 1) return 0;
    for (size_t i = 0; i < ARRAY_LEN(CHI_FIXED_RULES); i++) {
        if (find_unique(buf, sz, RULE_BLOB + CHI_FIXED_RULES[i].ctx_off, CHI_FIXED_RULES[i].ctx_len, &fixed_hits[i]) != 1)
            return 0;
    }

    /* HOOK1 + RULE12: CameraIdXiaomi logical camera list (BL immediates masked) */
    static const uint32_t h1_words[13] = {
        0x52800801u, 0xf9000a9fu, 0x94000000u, 0x528007f6u,
        0xaa0003f5u, 0x52800081u, 0xb9002016u, 0x52800020u,
        0x94000000u, 0xf90016a0u, 0xaa1403e8u, 0xb8004416u, 0xa90302a0u
    };
    static const uint32_t h1_masks[13] = {
        0xffffffffu, 0xffffffffu, 0xfc000000u, 0xffffffffu,
        0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
        0xfc000000u, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu
    };
    /* HOOK2: FinalizeFeatureInstances SWRemosaic guard ([x29, #-0xe0], BL masked) */
    static const uint32_t h2_words[9] = {
        0xf85203a0u, 0xd10243a2u, 0xa9377fbfu, 0xf81803bfu,
        0x94000000u, 0x2a0003f6u, 0x34000120u, 0xa941d353u, 0xeb13029fu
    };
    static const uint32_t h2_masks[9] = {
        0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
        0xfc000000u, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu
    };

    uint64_t h1_blk = 0, h2_blk = 0, pair_arr_va = 0;
    ChiMcBlock mc;
    memset(&mc, 0, sizeof(mc));
    if (find_masked_unique_rx(buf, sz, h1_words, h1_masks, 13, &h1_blk) != 1 ||
        find_masked_unique_rx(buf, sz, h2_words, h2_masks, 9, &h2_blk) != 1 ||
        find_garnet_mc_block(buf, sz, &mc) != 1 ||
        find_pair_arr(buf, sz, &pair_arr_va) != 1) {
        return 0;
    }

    uint64_t pc_tbl_adrp_va = elf_file_to_vaddr(buf, sz, mc.pc_tbl_adrp);
    uint64_t pc_b0_va       = elf_file_to_vaddr(buf, sz, mc.pc_b0);
    uint32_t insn_tbl_adrp = 0, insn_b0_adrp = 0;
    uint64_t h1_pc = h1_blk + 44, h2_pc = h2_blk + 20, cave_base = 0;
    if (pc_tbl_adrp_va == (uint64_t)-1 || pc_b0_va == (uint64_t)-1 ||
        !arm64_enc_adrp(pc_tbl_adrp_va, mc.t_vt_va, mc.tbl_reg, &insn_tbl_adrp) ||
        !arm64_enc_adrp(pc_b0_va, pair_arr_va, 8, &insn_b0_adrp) ||
        alloc_rx_cave_for(buf, sz, h1_pc, 32, 0x40, &cave_base) != 0) {
        return 0;
    }
    uint64_t cave2 = cave_base + 0x10;
    uint64_t d2 = (cave2 > h2_pc) ? (cave2 - h2_pc) : (h2_pc - cave2);
    if (d2 >= 0x07F00000ULL) return 0;

    /* Commit atomic 15/15 chi_override patches */
    memcpy(buf + z65_hit + 8, CHI_ZOOM65_REP, 3);
    for (size_t i = 0; i < ARRAY_LEN(CHI_FIXED_RULES); i++) {
        memcpy(buf + fixed_hits[i] + CHI_FIXED_RULES[i].rel,
               RULE_BLOB + CHI_FIXED_RULES[i].rep_off, CHI_FIXED_RULES[i].rep_len);
    }
    wr32(buf + mc.pc_strd,     0xBD000800u | (mc.orig_strd & 0x1Fu));
    wr32(buf + mc.pc_tbl_adrp, insn_tbl_adrp);
    wr32(buf + mc.pc_tbl_add,  arm64_enc_add12(mc.tbl_reg, mc.tbl_reg, (uint32_t)(mc.t_vt_va & 0xFFFu)));
    wr32(buf + mc.pc_mov8,     0x52800201u); /* mov w1, #0x10 */
    wr32(buf + mc.pc_b0,       insn_b0_adrp);
    wr32(buf + mc.pc_b1,       arm64_enc_add12(8, 8, (uint32_t)(pair_arr_va & 0xFFFu)));
    wr32(buf + mc.pc_b2,       0x3DC00100u); /* ldr q0, [x8] */
    wr32(buf + mc.pc_str8,     0x3C810400u); /* str q0, [x0], #16 */
    wr32(buf + h1_blk + 12,    0x528007d6u); /* mov w22, #0x3e */

    static const uint8_t c1[12] = {
        0xe9,0x07,0x80,0x52, 0x09,0x44,0x00,0xb8, 0xc0,0x03,0x5f,0xd6
    };
    memcpy(buf + cave_base, c1, sizeof(c1));
    wr32(buf + h1_pc, arm64_b(h1_pc, cave_base, 1));

    static const uint8_t c2[28] = {
        0xc0,0x00,0x00,0x34, 0xa8,0x03,0x52,0xf8,
        0x08,0x49,0x41,0xf9, 0x08,0x01,0x40,0xb9,
        0x1f,0x89,0x00,0x71, 0xe0,0x03,0x80,0x1a,
        0xf6,0x03,0x00,0x2a
    };
    memcpy(buf + cave2, c2, sizeof(c2));
    wr32(buf + cave2 + 28, arm64_b(cave2 + 28, h2_pc + 4, 0));
    wr32(buf + h2_pc, arm64_b(h2_pc, cave2, 0));

    int edits = 15;
    size_t ipa_pos = 0;
    if (find_unique(buf, sz, CHI_IPA_25FPS_CTX, sizeof(CHI_IPA_25FPS_CTX), &ipa_pos) == 1 &&
        (ipa_pos & 3) == 0 && is_in_rx_seg(buf, sz, ipa_pos, sizeof(CHI_IPA_25FPS_CTX))) {
        memcpy(buf + ipa_pos, CHI_IPA_30FPS_REP, sizeof(CHI_IPA_30FPS_REP));
        edits++;
    }
    size_t ipa2_pos = 0;
    if (find_unique(buf, sz, CHI_IPA2_25FPS_CTX, sizeof(CHI_IPA2_25FPS_CTX), &ipa2_pos) == 1 &&
        (ipa2_pos & 3) == 0 && is_in_rx_seg(buf, sz, ipa2_pos, sizeof(CHI_IPA2_25FPS_CTX))) {
        memcpy(buf + ipa2_pos + 12, CHI_IPA2_60FPS_REP, sizeof(CHI_IPA2_60FPS_REP));
        edits++;
    }
    /* Thermal IPA level-2 (45C): raise 20fps clamp -> 30fps (keep 48C+ 15fps safety intact) */
    static const uint8_t CHI_IPA_45C_20FPS_CTX[24] = {
        0xc8,0x26,0x40,0x29, 0x8a,0x02,0x80,0x52, 0x1f,0x51,0x00,0x71,
        0x18,0xb1,0x8a,0x1a, 0x3f,0x51,0x00,0x71, 0x06,0x00,0x00,0x14
    };
    static const uint8_t CHI_IPA_45C_30FPS_REP[16] = {
        0xca,0x03,0x80,0x52, 0x1f,0x79,0x00,0x71,
        0x18,0xb1,0x8a,0x1a, 0x3f,0x79,0x00,0x71
    };
    size_t ipa45_pos = 0;
    if (find_unique(buf, sz, CHI_IPA_45C_20FPS_CTX, sizeof(CHI_IPA_45C_20FPS_CTX), &ipa45_pos) == 1 &&
        (ipa45_pos & 3) == 0 && is_in_rx_seg(buf, sz, ipa45_pos, sizeof(CHI_IPA_45C_20FPS_CTX))) {
        memcpy(buf + ipa45_pos + 4, CHI_IPA_45C_30FPS_REP, sizeof(CHI_IPA_45C_30FPS_REP));
        edits++;
    }
    /* Route <=30fps 16:9 Video Wide(0)/UW(2) to matching-width 4:3 30fps mode (Open Gate IQ/color/NR) */
    size_t m0_pos = 0;
    if (find_unique(buf, sz, CHI_MODE0_CTX, sizeof(CHI_MODE0_CTX), &m0_pos) == 1 &&
        (m0_pos & 3) == 0 && is_in_rx_seg(buf, sz, m0_pos, sizeof(CHI_MODE0_CTX))) {
        uint64_t m0_pc = m0_pos + 12, cave3 = 0;
        if (alloc_rx_cave_for(buf, sz, m0_pc, 16, 0x80, &cave3) == 0) {
            static const uint32_t m0_cave[30] = {
                0xaa1803e0u, 0xb40003b8u, 0xb400039cu, 0x121e7a68u, 0x35000348u,
                0xb9403b09u, 0x71007d3fu, 0x540002e8u, 0x2942af0au, 0x0b0b056cu,
                0x6b0a059fu, 0x54000262u, 0xaa1c03e8u, 0xeb18011fu, 0x54000202u,
                0x2942ad09u, 0x6b0a013fu, 0x54000161u, 0x0b0b056cu, 0x6b09059fu,
                0x54000103u, 0xb940390cu, 0x7100719fu, 0x540000a3u, 0x7100819fu,
                0x54000068u, 0xaa0803e0u, 0x14000003u, 0x91070108u, 0x17fffff0u
            };
            for (int i = 0; i < 30; i++) wr32(buf + cave3 + (uint64_t)i * 4, m0_cave[i]);
            wr32(buf + cave3 + 120, arm64_b(cave3 + 120, m0_pc + 4, 0));
            wr32(buf + m0_pc, arm64_b(m0_pc, cave3, 0));
            edits++;
        }
    }
    return edits;
}


static int patch_hal_ov64b_drv(uint8_t *buf, size_t sz) {
    /* Unlock OV64B40 on-chip 14-bit pre-MIPI sensor digital gain (0x350A..0x350C):
     * stock CalculateExposure clamps dgain at 1.10f (0x3f8ccccd) in both long & short
     * exposure paths even though FillExposureReg writes full 4.10 fixed-point (1..15.99x).
     * Raising to 4.0f (0x40800000) shifts ISO 800->3187 into pre-MIPI 14-bit ADC domain. */
    static const uint8_t pat[12] = {
        0xa9,0x99,0x99,0x52, /* mov  w9, #0xcccd */
        0x89,0xf1,0xa7,0x72, /* movk w9, #0x3f8c, lsl #16 (1.10f) */
        0x63,0x08,0x24,0x1e  /* fmul s3, s3, s4 (long) -- short has 42 08 23 1e */
    };
    static const uint8_t pat_short[12] = {
        0xa9,0x99,0x99,0x52, /* mov  w9, #0xcccd */
        0x89,0xf1,0xa7,0x72, /* movk w9, #0x3f8c, lsl #16 (1.10f) */
        0x42,0x08,0x23,0x1e  /* fmul s2, s2, s3 (short) */
    };
    int edits = 0;
    size_t pos = find_bytes(buf, sz, pat, sizeof(pat), 0);
    if (pos != (size_t)-1 && find_bytes(buf, sz, pat, sizeof(pat), pos + 4) == (size_t)-1) {
        wr32(buf + pos,     0x52800009u); /* mov  w9, #0x0000 */
        wr32(buf + pos + 4, 0x72a81009u); /* movk w9, #0x4080, lsl #16 (4.0f) */
        edits++;
    }
    pos = find_bytes(buf, sz, pat_short, sizeof(pat_short), 0);
    if (pos != (size_t)-1 && find_bytes(buf, sz, pat_short, sizeof(pat_short), pos + 4) == (size_t)-1) {
        wr32(buf + pos,     0x52800009u);
        wr32(buf + pos + 4, 0x72a81009u);
        edits++;
    }
    return edits;
}

static int patch_hal_imx355_drv(uint8_t *buf, size_t sz) {
    /* Unlock IMX355 on-chip 8.8 pre-MIPI sensor digital gain (0x020E/0x020F):
     * stock CalculateExposure clamps dgain at 1.0f & truncates fraction via lsr #8,
     * while FillExposureReg already computes & writes full 8.8 fractional dgain up to 2.0f. */
    static const uint8_t pat[20] = {
        0x61,0x58,0x21,0x1e, /* fmin   s1, s3, s1 (1.0f) */
        0x29,0xe0,0x19,0x1e, /* fcvtzu w9, s1, #0x8 */
        0x2a,0x7d,0x08,0x53, /* lsr    w10, w9, #8 */
        0x09,0x0c,0x00,0xb9, /* str    w9, [x0, #0xc] */
        0x41,0x01,0x23,0x1e  /* ucvtf  s1, w10 */
    };
    size_t pos = find_bytes(buf, sz, pat, sizeof(pat), 0);
    if (pos == (size_t)-1 || find_bytes(buf, sz, pat, sizeof(pat), pos + 4) != (size_t)-1) return 0;
    wr32(buf + pos +  0, 0x1e201001u); /* fmov   s1, #2.0 */
    wr32(buf + pos +  4, 0x1e215861u); /* fmin   s1, s3, s1 */
    wr32(buf + pos +  8, 0x1e19e029u); /* fcvtzu w9, s1, #0x8 */
    wr32(buf + pos + 12, 0xb9000c09u); /* str    w9, [x0, #0xc] */
    wr32(buf + pos + 16, 0x1e03e121u); /* ucvtf  s1, w9, #0x8 */
    return 1;
}

static int cmd_patch_hal(const char *kind, const char *src, const char *dst) {
    size_t sz = 0;
    uint8_t *buf = read_file_all(src, &sz);
    if (!buf) { xputs(2, "[ERR] cannot read HAL file\n"); return 1; }
    if (!validate_elf64_aarch64(buf, sz)) {
        free_buf(buf, sz + 4096);
        xputs(2, "[SKIP] "); xputs(2, kind); xputs(2, ": not a valid ELF64 AArch64 binary\n");
        return 3;
    }

    int edits = 0;
    if      (xstrcmp(kind, "camera_qcom") == 0)      edits = patch_hal_camera_qcom(buf, sz);
    else if (xstrcmp(kind, "mcreprocrt") == 0)       edits = patch_hal_mcreprocrt(buf, sz);
    else if (xstrcmp(kind, "feature2_generic") == 0) edits = patch_hal_feature2_generic(buf, sz);
    else if (xstrcmp(kind, "chi_override") == 0)     edits = patch_hal_chi_override(buf, sz);
    else if (xstrcmp(kind, "ov64b_drv") == 0)        edits = patch_hal_ov64b_drv(buf, sz);
    else if (xstrcmp(kind, "imx355_drv") == 0)       edits = patch_hal_imx355_drv(buf, sz);
    else {
        free_buf(buf, sz + 4096);
        xputs(2, "ERR: unknown HAL kind\n");
        return 2;
    }

    if (edits <= 0) {
        free_buf(buf, sz + 4096);
        if (edits == 0) {
            xputs(1, "[SKIP] "); xputs(1, kind); xputs(1, ": 0 safe matches (keeping stock)\n");
        }
        return 3;
    }

    int rc = write_file_all(dst, buf, sz);
    free_buf(buf, sz + 4096);
    if (rc != 0) { xputs(2, "ERR: failed to write HAL output\n"); return 1; }
    xputs(1, "[OK] "); xputs(1, kind); xputs(1, ": applied "); xput_u32(1, (uint32_t)edits); xputs(1, " edits\n");
    return 0;
}

/* =========================================================================
 * 5b. Chromatix7 triglGAV1 AWB + cc13_ope CCM Patcher (OV64B40 Wide & IMX355 UW)
 * ========================================================================= */
typedef struct {
    char kind[8];
    size_t align_step;
    size_t min_cnt;
    double r_max, b_min;
    int check_cct_tail;
    double r_mul, b_mul;
    /* Row-sum-1.0 left-multiply residual CCM (C_new = ccm * C_stock) */
    double ccm[9];
} TunedWbSpec;

static const TunedWbSpec TUNED_WB_SPECS[] = {
    /* OV64B40 Main Cam: neutral WB + natural 0.90x Rec.709 CCM (row sum 1.0000; tames oversampled 4:3 outdoor neon greens) */
    { "wide",  4, 150, 1.25, 0.75, 0, 0.996, 0.996, {
        +0.9213, +0.0715, +0.0072,
        +0.0213, +0.9715, +0.0072,
        +0.0213, +0.0715, +0.9072
    }},
    /* IMX355 UltraWide Global: pure Yellow->Blue neutral WB ((R+B)/2=1.000, zero magenta) + balanced 0.90x Rec.709 CCM across all 4 triglGAV1 tables */
    { "ultra", 1, 15, 1.15, 0.80, 1, 0.985, 1.015, {
        +0.9050, +0.0700, +0.0250,
        -0.0150, +0.9950, +0.0200,
        +0.0200, +0.0650, +0.9150
    }},
};

static float rdf32(const uint8_t *p) {
    uint32_t u = rd32(p);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

static void wrf32(uint8_t *p, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    wr32(p, u);
}

static size_t patch_trigl_gav1_tables(uint8_t *buf, size_t sz, const TunedWbSpec *sp) {
    static const uint8_t ONE_F[4] = {0x00, 0x00, 0x80, 0x3f};
    size_t tables = 0, patched = 0;
    size_t pos = 0x100000;

    while (pos + 20 * sp->min_cnt + 4 <= sz) {
        size_t f1 = find_bytes(buf, sz - 4, ONE_F, 4, pos + 12);
        if (f1 == (size_t)-1) break;
        size_t off = f1 - 12;
        if (sp->align_step == 4 && (off & 3) != 0) {
            pos = off + (4 - (off & 3));
            continue;
        }
        size_t cnt = 0, non_unity = 0, j = off;
        while (j + 20 <= sz - 4) {
            float s = rdf32(buf + j), e = rdf32(buf + j + 4);
            float r = rdf32(buf + j + 8), g = rdf32(buf + j + 12), b = rdf32(buf + j + 16);
            if (s >= 0.0f && s <= e && e <= 1000.0f && !(s == 0.0f && e == 0.0f) &&
                g == 1.0f && r >= 0.95f && (double)r <= sp->r_max &&
                (double)b >= sp->b_min && b <= 1.08f) {
                if (r != 1.0f || b != 1.0f) non_unity++;
                cnt++;
                j += 20;
            } else {
                break;
            }
        }
        if (cnt >= sp->min_cnt && non_unity >= sp->min_cnt) {
            for (size_t k = 0; k < cnt; k++) {
                size_t eoff = off + k * 20;
                wrf32(buf + eoff + 8,  (float)((double)rdf32(buf + eoff + 8)  * sp->r_mul));
                wrf32(buf + eoff + 16, (float)((double)rdf32(buf + eoff + 16) * sp->b_mul));
                patched++;
            }
            if (sp->check_cct_tail && j + 36 <= sz - 4) {
                float s2 = rdf32(buf + j + 16), e2 = rdf32(buf + j + 20), g2 = rdf32(buf + j + 28);
                if (s2 == 1500.0f && e2 == 12000.0f && g2 == 1.0f) {
                    wrf32(buf + j + 24, (float)((double)rdf32(buf + j + 24) * sp->r_mul));
                    wrf32(buf + j + 32, (float)((double)rdf32(buf + j + 32) * sp->b_mul));
                    patched++;
                }
            }
            tables++;
            pos = j + 20;
            continue;
        }
        pos = off + sp->align_step;
    }
    if (tables == 0 || tables > 8) return 0;
    return patched;
}

static size_t patch_cc13_ope_matrices(uint8_t *buf, size_t sz, const double M[9]) {
    if (find_bytes(buf, sz, (const uint8_t *)"cc13_ope", 8, 0) == (size_t)-1) return 0;
    static const uint8_t ZERO12[12] = {0,0,0,0, 0,0,0,0, 0,0,0,0};
    size_t patched = 0, pos = 0x100000;
    while (pos + 12 <= sz - 4) {
        size_t z = find_bytes(buf, sz - 4, ZERO12, 12, pos);
        if (z == (size_t)-1) break;
        if (z >= 36) {
            size_t off = z - 36;
            float c[9];
            for (int i = 0; i < 9; i++) c[i] = rdf32(buf + off + (size_t)i * 4);
            if (c[0] >= 1.02f && c[0] <= 2.8f &&
                c[4] >= 1.02f && c[4] <= 2.8f &&
                c[8] >= 1.02f && c[8] <= 2.8f) {
                float r0 = c[0] + c[1] + c[2];
                float r1 = c[3] + c[4] + c[5];
                float r2 = c[6] + c[7] + c[8];
                if (r0 >= 0.985f && r0 <= 1.015f &&
                    r1 >= 0.985f && r1 <= 1.015f &&
                    r2 >= 0.985f && r2 <= 1.015f) {
                    int ok = 1, nz = 0;
                    static const int oidx[6] = {1, 2, 3, 5, 6, 7};
                    for (int k = 0; k < 6; k++) {
                        float v = c[oidx[k]];
                        if (v < -1.6f || v > 0.8f) { ok = 0; break; }
                        if (v > 0.01f || v < -0.01f) nz++;
                    }
                    if (ok && nz >= 4) {
                        for (int r = 0; r < 3; r++) {
                            for (int col = 0; col < 3; col++) {
                                double sum = M[r * 3 + 0] * (double)c[0 * 3 + col] +
                                             M[r * 3 + 1] * (double)c[1 * 3 + col] +
                                             M[r * 3 + 2] * (double)c[2 * 3 + col];
                                wrf32(buf + off + (size_t)(r * 3 + col) * 4, (float)sum);
                            }
                        }
                        patched++;
                        pos = z + 12;
                        continue;
                    }
                }
            }
        }
        pos = z + 1;
    }
    return patched;
}

static size_t patch_aec_knees(uint8_t *buf, size_t sz, const char *kind) {
    /* Retune AEC exposure knee tables (struct { float gain; uint64_t exp_ns; uint32_t prio; })
     * so shutter opens cleanly toward 16.67ms (180 deg) and 33.33ms (full 30fps) before
     * spiking ISO, cutting indoor/low-light video ISO by ~0.7-1.3 EV with pure physics. */
    int is_wide  = (xstrcmp(kind, "wide") == 0);
    int is_ultra = (xstrcmp(kind, "ultra") == 0);
    if (!is_wide && !is_ultra) return 0;

    size_t patched = 0;
    if (is_wide) {
        /* Stock 5-knee prefix across 7 wide.bin tables:
         * [0] g=1 @ ~0.07ms -> [1] g=2 @ 5ms -> [2] g=4 @ 10ms -> [3] g=8 @ 20ms -> [4] g=16 @ 30ms */
        for (size_t off = 0x500000; off + 80 <= sz - 4; off++) {
            float g0 = rdf32(buf + off +  0), g1 = rdf32(buf + off + 16),
                  g2 = rdf32(buf + off + 32), g3 = rdf32(buf + off + 48),
                  g4 = rdf32(buf + off + 64);
            if (g0 == 1.0f && g1 == 2.0f && g2 == 4.0f && g3 == 8.0f && g4 == 16.0f &&
                rd64(buf + off + 20) == 5000000ull &&
                rd64(buf + off + 36) == 10000000ull &&
                rd64(buf + off + 52) == 20000000ull &&
                rd64(buf + off + 68) == 30000000ull &&
                rd32(buf + off + 28) == 1u && rd32(buf + off + 76) == 1u) {
                wrf32(buf + off + 16, 1.25f); wr64(buf + off + 20,  8333333ull); /* 1/120s */
                wrf32(buf + off + 32, 2.0f);  wr64(buf + off + 36, 16666666ull); /* 1/60s */
                wrf32(buf + off + 48, 4.0f);  wr64(buf + off + 52, 25000000ull); /* 1/40s (OIS ON) */
                wrf32(buf + off + 64, 16.0f); wr64(buf + off + 68, 33333333ull); /* 1/30s (OIS ON) */
                patched++;
                off += 79;
            }
        }
    } else {
        /* ultra.bin (IMX355): eliminate brutal premature 12x-24x gain spikes at 10-20ms */
        for (size_t off = 0x680000; off + 80 <= sz - 4; off++) {
            float g0 = rdf32(buf + off +  0), g1 = rdf32(buf + off + 16), g2 = rdf32(buf + off + 32);
            /* Table 1: g=1@0.06ms, g=12@20ms, g=24@30ms -> g=4@20ms, g=16@33.33ms */
            if (g0 == 1.0f && g1 == 12.0f && g2 == 24.0f &&
                rd64(buf + off + 20) == 20000000ull && rd64(buf + off + 36) == 30000000ull) {
                wrf32(buf + off + 16, 4.0f);
                wrf32(buf + off + 32, 16.0f); wr64(buf + off + 36, 33333333ull);
                patched++; off += 47; continue;
            }
            /* Table 2: g=1@0.06ms, g=6@20ms, g=12@30ms -> g=3@20ms, g=10@33.33ms */
            if (g0 == 1.0f && g1 == 6.0f && g2 == 12.0f &&
                rd64(buf + off + 20) == 20000000ull && rd64(buf + off + 36) == 30000000ull) {
                wrf32(buf + off + 16, 3.0f);
                wrf32(buf + off + 32, 10.0f); wr64(buf + off + 36, 33333333ull);
                patched++; off += 47; continue;
            }
            /* Table 3: g=1@0.01ms, g=12@10ms, g=12@20ms, g=24@20ms, g=24@30ms ... g=62@30ms */
            if (off + 144 <= sz - 4 && g0 == 1.0f && g1 == 12.0f && g2 == 12.0f &&
                rdf32(buf + off + 48) == 24.0f && rdf32(buf + off + 64) == 24.0f &&
                rd64(buf + off + 20) == 10000000ull && rd64(buf + off + 36) == 20000000ull &&
                rd64(buf + off + 52) == 20000000ull && rd64(buf + off + 68) == 30000000ull) {
                wrf32(buf + off + 16, 3.0f);
                wrf32(buf + off + 32, 6.0f);
                wrf32(buf + off + 48, 10.0f);
                wrf32(buf + off + 64, 16.0f); wr64(buf + off + 68, 33333333ull);
                for (size_t k = 5; k <= 8; k++) {
                    if (rd64(buf + off + k * 16 + 4) == 30000000ull)
                        wr64(buf + off + k * 16 + 4, 33333333ull);
                }
                patched++; off += 143; continue;
            }
        }
    }
    return patched;
}

static size_t patch_eis14_sw(uint8_t *buf, size_t sz, const char *kind) {
    static const uint8_t HDR[16] = {
        1,0,0,0, 4,0,0,0, 0,0,0,0, 2,0,0,0
    };
    int is_wide  = (xstrcmp(kind, "wide") == 0);
    int is_ultra = (xstrcmp(kind, "ultra") == 0);
    if (!is_wide && !is_ultra) return 0;

    size_t patched = 0, pos = 0x500000;
    while (pos + 0xe400 <= sz - 4) {
        size_t off = find_bytes(buf, sz - 0xe400, HDR, sizeof(HDR), pos);
        if (off == (size_t)-1) break;
        float m0 = rdf32(buf + off + 0x14);
        uint32_t bm_en = rd32(buf + off + 0x2e4);
        float bm_exp = rdf32(buf + off + 0x2ec);
        if (m0 >= 0.05f && m0 <= 0.35f && (bm_en == 0u || bm_en == 1u) &&
            bm_exp >= 0.004f && bm_exp <= 0.05f) {
            /* #5 EISv3 Hidden Flagship Feature: Z-Lock Roll Stabilization
             * Bounds verified directly in eisv3.so: diff<=30, frames<=150, settling<=0.17453 rad */
            wrf32(buf + off + 0x1e0, 1.0f);  /* general__z_lock_enable */
            wrf32(buf + off + 0x1e4, 12.0f); /* general__z_lock_max_diff_angle_deg */
            wrf32(buf + off + 0x1e8, 15.0f); /* general__z_lock_min_num_frames */
            wrf32(buf + off + 0x1ec, 0.05f); /* general__z_lock_settling_ang_diff_rad */
            wrf32(buf + off + 0x1f0, 8.0f);  /* general__z_lock_max_filter_diff_angle_deg */

            if (is_wide) {
                /* #1 Smart Daytime OIS Center-Lock: lock OIS at center only when exp < 8000us (1/125s) & zoom < 1.5x */
                wr32(buf + off + 0xe2cc, 1u);       /* ois_center_command_enable */
                wr32(buf + off + 0xe2d0, 8000u);    /* ois_center_exposure_time_th (us) */
                wr32(buf + off + 0xe2d4, 100u);     /* ois_center_response_time_ms */
                wrf32(buf + off + 0xe3e0, 1.5f);    /* ois__center_command_effective_zoom_factor_th */
                /* #2 Boost FHD60 EIS margins (0.10 -> 0.18) on standard video block */
                float f60x = rdf32(buf + off + 0x1c), f60y = rdf32(buf + off + 0x20);
                if (f60x > 0.09f && f60x < 0.11f && f60y > 0.09f && f60y < 0.11f) {
                    wrf32(buf + off + 0x1c, 0.18f);
                    wrf32(buf + off + 0x20, 0.18f);
                }
                patched++;
            } else if (is_ultra) {
                /* #2 Boost UW EIS margins (0.20 -> 0.28) so ample warp headroom remains after LDC */
                for (size_t rel = 0x14; rel <= 0x40; rel += 4) {
                    float mv = rdf32(buf + off + rel);
                    if (mv > 0.19f && mv < 0.21f) wrf32(buf + off + rel, 0.28f);
                }
                float mmin = rdf32(buf + off + 0x14c);
                if (mmin > 0.19f && mmin < 0.21f) wrf32(buf + off + 0x14c, 0.28f);
                /* Relax UW indoor blur_masking threshold (9ms -> 19ms, matching Wide) */
                if (bm_exp < 0.015f) wrf32(buf + off + 0x2ec, 0.019f);
                patched++;
            }
            pos = off + 0xe400;
            continue;
        }
        pos = off + 4;
    }
    return patched;
}

/* =========================================================================
 * 5c. Chromatix7 V3.5.1 Tree Traversal: anr12_ope_v2 (Chroma NR) & asf33_ope_v2
 * ========================================================================= */
#define C7_MAX_SLOTS 2048u

typedef struct {
    uint32_t file_off;
    float    min_gain_start;
} C7RgnSlot;

typedef struct {
    uint8_t  *buf;
    size_t    sz;
    uint32_t  s0_off, s0_sz, nrec, max_nid;
    uint32_t  s1_off, s1_sz;
    uint32_t *id2rec; /* [max_nid + 1], 0xffffffffu = unmapped */
} C7Tree;

static int c7_tree_init(C7Tree *t, uint8_t *buf, size_t sz) {
    memset(t, 0, sizeof(*t));
    if (sz < 0x100 || memcmp(buf, "QTI Chromatix Header", 20) != 0) return -1;
    uint32_t tbl_off = rd32(buf + 0xa0), nsec = rd32(buf + 0xa4);
    if (nsec == 0 || nsec > 16 || (size_t)tbl_off + (size_t)nsec * 12 > sz - 4) return -1;
    for (uint32_t i = 0; i < nsec; i++) {
        uint32_t sid = rd32(buf + tbl_off + i * 12);
        uint32_t off = rd32(buf + tbl_off + i * 12 + 4);
        uint32_t ssz = rd32(buf + tbl_off + i * 12 + 8);
        if ((size_t)off + (size_t)ssz > sz - 4) return -1;
        if (sid == 0) { t->s0_off = off; t->s0_sz = ssz; }
        else if (sid == 1) { t->s1_off = off; t->s1_sz = ssz; }
    }
    if (t->s0_sz == 0 || (t->s0_sz % 60u) != 0 || t->s1_sz == 0) return -1;
    t->nrec = t->s0_sz / 60u;
    uint32_t max_nid = t->nrec;
    for (uint32_t k = 0; k < t->nrec; k++) {
        uint32_t nid = rd32(buf + t->s0_off + (size_t)k * 60u);
        if (nid > max_nid && nid <= 500000u) max_nid = nid;
    }
    if (max_nid > 500000u) return -1;
    t->max_nid = max_nid;
    t->id2rec = (uint32_t *)alloc_buf((size_t)(t->max_nid + 1u) * 4u);
    if (!t->id2rec) return -1;
    memset(t->id2rec, 0xff, (size_t)(t->max_nid + 1u) * 4u);
    for (uint32_t k = 0; k < t->nrec; k++) {
        uint32_t nid = rd32(buf + t->s0_off + (size_t)k * 60u);
        if (nid >= 1u && nid <= t->max_nid) t->id2rec[nid] = k;
    }
    t->buf = buf;
    t->sz = sz;
    return 0;
}

static void c7_tree_free(C7Tree *t) {
    if (t->id2rec) free_buf((uint8_t *)t->id2rec, (size_t)(t->max_nid + 1u) * 4u);
    t->id2rec = (uint32_t *)0;
}

static int c7_node_payload(const C7Tree *t, uint32_t nid, uint32_t *out_foff, uint32_t *out_sz) {
    if (nid < 1u || nid > t->max_nid) return -1;
    uint32_t k = t->id2rec[nid];
    if (k == 0xffffffffu) return -1;
    const uint8_t *rec = t->buf + t->s0_off + (size_t)k * 60u;
    uint32_t doff = rd32(rec + 48), dsz = rd32(rec + 52);
    if ((size_t)doff + (size_t)dsz > t->s1_sz) return -1;
    *out_foff = t->s1_off + doff;
    *out_sz = dsz;
    return 0;
}

static void c7_walk_triggers(const C7Tree *t, uint32_t tnid, uint32_t depth,
                             const uint32_t *cv, uint32_t cv_cnt,
                             int has_gain, float cur_gain_start,
                             uint32_t exp_rgn_sz,
                             C7RgnSlot *slots, uint32_t *nslots) {
    if (depth >= 12u) return;
    uint32_t foff = 0, dsz = 0;
    if (c7_node_payload(t, tnid, &foff, &dsz) != 0 || dsz < 24u) return;
    uint32_t cnt = dsz / 24u;
    for (uint32_t i = 0; i < cnt; i++) {
        const uint8_t *e = t->buf + foff + (size_t)i * 24u;
        float g_start = cur_gain_start;
        int hg = has_gain;
        if (depth < cv_cnt && cv[depth] == 1u) { /* TriggerControlGain */
            g_start = rdf32(e + 0);
            hg = 1;
        }
        uint32_t ccnt = rd32(e + 8),  cnid = rd32(e + 12);
        uint32_t rcnt = rd32(e + 16), rnid = rd32(e + 20);
        if (rcnt > 0u && hg) {
            uint32_t rfoff = 0, rsz = 0;
            if (c7_node_payload(t, rnid, &rfoff, &rsz) == 0 && rsz == exp_rgn_sz) {
                uint32_t idx = 0;
                for (; idx < *nslots; idx++) {
                    if (slots[idx].file_off == rfoff) {
                        if (g_start < slots[idx].min_gain_start)
                            slots[idx].min_gain_start = g_start;
                        break;
                    }
                }
                if (idx == *nslots && *nslots < C7_MAX_SLOTS) {
                    slots[*nslots].file_off = rfoff;
                    slots[*nslots].min_gain_start = g_start;
                    (*nslots)++;
                }
            }
        }
        if (ccnt > 0u)
            c7_walk_triggers(t, cnid, depth + 1u, cv, cv_cnt, hg, g_start, exp_rgn_sz, slots, nslots);
    }
}

static uint32_t c7_collect_module_regions(const C7Tree *t, const char *mod_name,
                                          uint32_t mod_sz, uint32_t cv_cnt_off,
                                          uint32_t cv_nid_off, uint32_t tr_nid_off,
                                          uint32_t exp_rgn_sz, C7RgnSlot *slots) {
    uint32_t nslots = 0;
    for (uint32_t k = 0; k < t->nrec; k++) {
        const uint8_t *rec = t->buf + t->s0_off + (size_t)k * 60u;
        if (rec[35] != 0) continue; /* ensure null-terminated 32B name */
        if (xstrcmp((const char *)(rec + 4), mod_name) != 0) continue;
        uint32_t doff = rd32(rec + 48), dsz = rd32(rec + 52);
        if (dsz != mod_sz || (size_t)doff + (size_t)dsz > t->s1_sz) continue;
        const uint8_t *mp = t->buf + t->s1_off + doff;
        uint32_t cv_cnt = rd32(mp + cv_cnt_off);
        uint32_t cv_nid = rd32(mp + cv_nid_off);
        uint32_t tr_nid = rd32(mp + tr_nid_off);
        if (cv_cnt == 0u || cv_cnt > 12u) continue;
        uint32_t cv_foff = 0, cv_sz = 0;
        if (c7_node_payload(t, cv_nid, &cv_foff, &cv_sz) != 0 || cv_sz != cv_cnt * 4u) continue;
        uint32_t cv[12];
        for (uint32_t i = 0; i < cv_cnt; i++) cv[i] = rd32(t->buf + cv_foff + (size_t)i * 4u);
        c7_walk_triggers(t, tr_nid, 0u, cv, cv_cnt, 0, 0.0f, exp_rgn_sz, slots, &nslots);
    }
    return nslots;
}

static float clampf_c7(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static size_t patch_anr12_ope_v2(const C7Tree *t, const char *kind) {
    int is_wide  = (xstrcmp(kind, "wide") == 0);
    int is_ultra = (xstrcmp(kind, "ultra") == 0);
    if (!is_wide && !is_ultra) return 0;

    C7RgnSlot *slots = (C7RgnSlot *)alloc_buf(C7_MAX_SLOTS * sizeof(C7RgnSlot));
    if (!slots) return 0;
    uint32_t nslots = c7_collect_module_regions(t, "anr12_ope_v2", 0x3c4u, 0x1cu, 0x20u, 0x3c0u, 0x21c0u, slots);
    size_t patched = 0;

    /* Per-pass [tier][pass] chroma-only tables (ZERO luma fields touched!) */
    static const float WIDE_CFG[3][4][11] = {
        { /* Tier 1: gain 14..27.9 (ISO 700-1000) */
            {1.35f,  6.0f, 1.45f,  8.0f, 1.15f, 0.0f, 1.20f, 0.0f, 220.0f, 1.20f, 110.0f},
            {1.45f,  6.0f, 1.55f,  8.0f, 1.20f, 2.0f, 1.25f, 2.0f, 180.0f, 1.15f,  70.0f},
            {1.60f,  5.0f, 1.70f,  6.0f, 1.30f, 2.0f, 1.35f, 2.0f, 140.0f, 1.10f,  45.0f},
            {1.50f,  3.0f, 1.50f,  3.0f, 1.50f, 3.0f, 1.50f, 3.0f,  64.0f, 1.00f,   0.0f},
        },
        { /* Tier 2: gain 28..55.9 (ISO 1400-2400) */
            {1.75f, 14.0f, 1.85f, 18.0f, 1.35f, 4.0f, 1.40f, 4.0f, 220.0f, 1.35f, 130.0f},
            {1.80f, 12.0f, 1.90f, 14.0f, 1.40f, 4.0f, 1.45f, 4.0f, 180.0f, 1.30f,  80.0f},
            {1.90f,  8.0f, 2.00f, 10.0f, 1.50f, 4.0f, 1.55f, 4.0f, 140.0f, 1.25f,  50.0f},
            {2.00f,  5.0f, 2.00f,  5.0f, 2.00f, 5.0f, 2.00f, 5.0f,  64.0f, 1.00f,   0.0f},
        },
        { /* Tier 3: gain >= 56 (ISO 2800-12800) */
            {2.00f, 20.0f, 2.15f, 24.0f, 1.50f, 6.0f, 1.55f, 6.0f, 235.0f, 1.45f, 145.0f},
            {2.00f, 16.0f, 2.15f, 18.0f, 1.55f, 6.0f, 1.60f, 6.0f, 200.0f, 1.35f,  90.0f},
            {2.10f, 12.0f, 2.20f, 14.0f, 1.65f, 6.0f, 1.70f, 6.0f, 160.0f, 1.30f,  60.0f},
            {2.20f,  8.0f, 2.20f,  8.0f, 2.20f, 8.0f, 2.20f, 8.0f,  80.0f, 1.00f,   0.0f},
        },
    };
    static const float ULTRA_CFG[2][4][6] = {
        { /* Tier 2: gain 28..55.9 (calibrated for anr121_cave on cam2 P0..P2) */
            {1.25f,  6.0f, 1.15f, 2.0f, 160.0f,  90.0f},
            {1.45f,  6.0f, 1.30f, 3.0f, 120.0f,  80.0f},
            {1.75f,  6.0f, 1.50f, 3.0f,  90.0f,  60.0f},
            {2.00f,  6.0f, 2.00f, 6.0f,  64.0f,  64.0f},
        },
        { /* Tier 3: gain >= 56 (ISO 2800-4800) */
            {1.35f, 10.0f, 1.25f, 4.0f, 180.0f, 105.0f},
            {1.65f, 10.0f, 1.45f, 5.0f, 140.0f,  95.0f},
            {2.00f, 10.0f, 1.70f, 5.0f, 110.0f,  75.0f},
            {2.20f,  8.0f, 2.20f, 8.0f,  80.0f,  80.0f},
        },
    };

    for (uint32_t s = 0; s < nslots; s++) {
        float mg = slots[s].min_gain_start;
        int tier = 0;
        if (is_wide) {
            if (mg < 14.0f) continue;
            tier = (mg < 28.0f) ? 1 : ((mg < 56.0f) ? 2 : 3);
        } else {
            if (mg < 28.0f) continue;
            tier = (mg < 56.0f) ? 2 : 3;
        }
        uint8_t *rgn = t->buf + slots[s].file_off;
        for (uint32_t p = 0; p < 4u; p++) {
            uint8_t *pb = rgn + (size_t)p * 0x870u;
            float uv_max = 0.0f;
            for (uint32_t i = 0; i < 17u; i++) {
                float u = rdf32(pb + 0x74cu + i * 4u);
                float v = rdf32(pb + 0x7c8u + i * 4u);
                if (u > uv_max) uv_max = u;
                if (v > uv_max) uv_max = v;
            }
            if (p >= 2u && uv_max <= 0.0f) continue;

            if (is_wide) {
                const float *c = WIDE_CFG[tier - 1][p];
                if (c[9] > 1.0f) { /* CFilter_YYTb: Chroma-filter luma edge gate only */
                    for (uint32_t i = 0; i < 17u; i++) {
                        float yv = rdf32(pb + 0x6d8u + i * 4u);
                        if (yv > 0.0f && yv < c[10]) {
                            float ny = yv * c[9];
                            wrf32(pb + 0x6d8u + i * 4u, ny > c[10] ? c[10] : ny);
                        }
                    }
                }
                for (uint32_t i = 0; i < 17u; i++) {
                    float u = rdf32(pb + 0x74cu + i * 4u);
                    float v = rdf32(pb + 0x7c8u + i * 4u);
                    float nu = (i < 8u) ? (u * c[0] + c[1]) : (u * c[4] + c[5]);
                    float nv = (i < 8u) ? (v * c[2] + c[3]) : (v * c[6] + c[7]);
                    wrf32(pb + 0x74cu + i * 4u, clampf_c7(nu, u, c[8]));
                    wrf32(pb + 0x7c8u + i * 4u, clampf_c7(nv, v, c[8]));
                }
            } else {
                const float *c = ULTRA_CFG[tier - 2][p];
                for (uint32_t i = 0; i < 17u; i++) {
                    float u = rdf32(pb + 0x74cu + i * 4u);
                    float v = rdf32(pb + 0x7c8u + i * 4u);
                    float nu = (i < 8u) ? clampf_c7(u * c[0] + c[1], u, c[4])
                                        : clampf_c7(u * c[2] + c[3], u, c[5]);
                    float nv = (i < 8u) ? clampf_c7(v * c[0] + c[1], v, c[4])
                                        : clampf_c7(v * c[2] + c[3], v, c[5]);
                    wrf32(pb + 0x74cu + i * 4u, nu);
                    wrf32(pb + 0x7c8u + i * 4u, nv);
                }
            }
            if (rdf32(pb + 0x7b0u) < 255.0f) wrf32(pb + 0x7b0u, 255.0f);
            if (rdf32(pb + 0x82cu) < 255.0f) wrf32(pb + 0x82cu, 255.0f);
            /* DCBlend2_CBlend[3..4] (7x7 & 9x9 Chroma-only DC blend, Q7 max 128) */
            if (tier >= 2 && rdf32(pb + 0x86cu) >= 64.0f) {
                float c7 = (tier == 2) ? 32.0f : 48.0f;
                float c9 = (tier == 2) ? 96.0f : 112.0f;
                if (rdf32(pb + 0x864u) < c7) wrf32(pb + 0x864u, c7);
                if (rdf32(pb + 0x868u) < c9) wrf32(pb + 0x868u, c9);
            }
        }
        patched++;
    }
    free_buf((uint8_t *)slots, C7_MAX_SLOTS * sizeof(C7RgnSlot));
    return patched;
}

static size_t patch_asf33_ope_v2(const C7Tree *t) {
    C7RgnSlot *slots = (C7RgnSlot *)alloc_buf(C7_MAX_SLOTS * sizeof(C7RgnSlot));
    if (!slots) return 0;
    uint32_t nslots = c7_collect_module_regions(t, "asf33_ope_v2", 0x70u, 0x18u, 0x1cu, 0x6cu, 0x7c4u, slots);
    size_t patched = 0;

    for (uint32_t s = 0; s < nslots; s++) {
        float mg = slots[s].min_gain_start;
        /* Strictly > ISO 800 (OV64B & IMX355 base ISO=50 -> gain 16.0x = ISO 800); <= 800 stays 100% stock */
        if (mg <= 16.5f) continue;
        float g_mul, c_mul, c_cap;
        if (mg < 50.0f)       { g_mul = 0.45f; c_mul = 0.60f; c_cap = 20.0f; }
        else if (mg < 100.0f) { g_mul = 0.25f; c_mul = 0.45f; c_cap = 14.0f; }
        else                  { g_mul = 0.15f; c_mul = 0.35f; c_cap = 10.0f; }

        uint8_t *rgn = t->buf + slots[s].file_off;
        for (uint32_t i = 0; i < 64u; i++) {
            wrf32(rgn + 0x350u + i * 4u, rdf32(rgn + 0x350u + i * 4u) * g_mul); /* gain_positive_lut_tab */
            wrf32(rgn + 0x450u + i * 4u, rdf32(rgn + 0x450u + i * 4u) * g_mul); /* gain_negative_lut_tab */
        }
        wrf32(rgn + 0x654u, rdf32(rgn + 0x654u) * g_mul); /* gain_cap */
        float ul = rdf32(rgn + 0x658u), ll = rdf32(rgn + 0x65cu);
        if (ul > 0.0f) { float nul = ul * c_mul; wrf32(rgn + 0x658u, nul > c_cap ? c_cap : nul); }
        if (ll < 0.0f) { float nll = ll * c_mul; wrf32(rgn + 0x65cu, nll < -c_cap ? -c_cap : nll); }
        for (uint32_t i = 0; i < 32u; i++) {
            wrf32(rgn + 0x6b0u + i * 4u, rdf32(rgn + 0x6b0u + i * 4u) * g_mul); /* gain_contrast_positive_tab */
            wrf32(rgn + 0x730u + i * 4u, rdf32(rgn + 0x730u + i * 4u) * g_mul); /* gain_contrast_negative_tab */
        }
        patched++;
    }
    free_buf((uint8_t *)slots, C7_MAX_SLOTS * sizeof(C7RgnSlot));
    return patched;
}

static size_t patch_tf12_ope_v2(const C7Tree *t, const char *kind) {
    int is_wide  = (xstrcmp(kind, "wide") == 0);
    int is_ultra = (xstrcmp(kind, "ultra") == 0);
    if (!is_wide && !is_ultra) return 0;

    C7RgnSlot *slots = (C7RgnSlot *)alloc_buf(C7_MAX_SLOTS * sizeof(C7RgnSlot));
    if (!slots) return 0;
    uint32_t nslots = c7_collect_module_regions(t, "tf12_ope_v2", 0x18cu, 0x18u, 0x1cu, 0x188u, 0x1190u, slots);
    size_t patched = 0;

    for (uint32_t s = 0; s < nslots; s++) {
        float mg = slots[s].min_gain_start;
        uint8_t *rgn = t->buf + slots[s].file_off;
        int changed = 0;

        /* 1. Clamp a2_max_c > 255 -> 255 across all gains/passes (fixes Titan640 8-bit bfi wrap 256 -> 0 in ultra.bin) */
        for (uint32_t p = 0; p < 4u; p++) {
            uint8_t *pb = rgn + (size_t)p * 0x464u;
            if (rdf32(pb + 0x158u) > 255.0f) {
                wrf32(pb + 0x158u, 255.0f);
                changed = 1;
            }
        }

        /* 2 & 3. High-ISO (>= 1600, min_gain_start >= 28.0) chroma-only TF tuning on active Video/Preview passes (P0..P2).
         * Luma (a1Y/a4Y/a2Y), motion thresholds (noise_params/fs_decision), MFNR (a2_max_c<245 or a2_min_c<100), and ISO<=800 stay 100% stock. */
        if (mg >= 28.0f) {
            int tier = (mg < 56.0f) ? 1 : ((mg < 100.0f) ? 2 : 3);
            for (uint32_t p = 0; p < 3u; p++) {
                uint8_t *pb = rgn + (size_t)p * 0x464u;
                if (rdf32(pb + 0x004u) <= 0.5f) continue;
                float mx  = rdf32(pb + 0x158u);
                float mn  = rdf32(pb + 0x15cu);
                float slp = rdf32(pb + 0x160u);
                if (mx < 245.0f || mn < 100.0f) continue;

                float tgt_min, tgt_a1;
                if (tier == 1) {
                    tgt_min = is_wide ? 215.0f : (p == 0u ? 200.0f : 210.0f);
                    tgt_a1  = (p == 0u) ? 210.0f : 212.0f;
                } else if (tier == 2) {
                    tgt_min = is_wide ? 228.0f : (p == 0u ? 220.0f : 224.0f);
                    tgt_a1  = (p == 0u) ? 222.0f : 224.0f;
                } else {
                    tgt_min = is_wide ? 235.0f : (p == 0u ? 228.0f : 230.0f);
                    tgt_a1  = 230.0f;
                }

                /* 2. Raise a2_min_c & scale a2_slope_c proportionally (reduces pre-ANR raw chroma bleed, 0% ghosting risk) */
                if (mn < tgt_min && tgt_min < mx) {
                    float new_slp = slp * ((mx - tgt_min) / (mx - mn));
                    new_slp = clampf_c7((float)(int)(new_slp + 0.5f), 1.0f, 255.0f);
                    wrf32(pb + 0x15cu, tgt_min);
                    wrf32(pb + 0x160u, new_slp);
                    changed = 1;
                }

                /* 3. Gently raise static-only chroma temporal blend a1C/a4C[5..8]; keep motion bins [0..4] 100% stock */
                for (uint32_t k = 0; k < 2u; k++) {
                    uint32_t off = (k == 0u) ? 0x18cu : 0x1d4u;
                    float v4 = rdf32(pb + off + 4u * 4u);
                    float v8 = rdf32(pb + off + 8u * 4u);
                    if (v8 >= 150.0f && v8 < tgt_a1 && v4 < tgt_a1) {
                        for (uint32_t i = 5u; i <= 8u; i++) {
                            float cur = rdf32(pb + off + i * 4u);
                            float nv  = v4 + (tgt_a1 - v4) * ((float)(i - 4u) * 0.25f);
                            nv = (float)(int)(nv + 0.5f);
                            if (nv > tgt_a1) nv = tgt_a1;
                            if (nv > cur) {
                                wrf32(pb + off + i * 4u, nv);
                                changed = 1;
                            }
                        }
                    }
                }
            }
        }
        if (changed) patched++;
    }
    free_buf((uint8_t *)slots, C7_MAX_SLOTS * sizeof(C7RgnSlot));
    return patched;
}

static int cmd_patch_tuned(const char *kind, const char *src, const char *dst) {
    const TunedWbSpec *sp = (const TunedWbSpec *)0;
    for (size_t i = 0; i < ARRAY_LEN(TUNED_WB_SPECS); i++) {
        if (xstrcmp(kind, TUNED_WB_SPECS[i].kind) == 0) { sp = &TUNED_WB_SPECS[i]; break; }
    }
    if (!sp) { xputs(2, "ERR: unknown tuned kind\n"); return 2; }

    size_t sz = 0;
    uint8_t *buf = read_file_all(src, &sz);
    if (!buf) { xputs(2, "[ERR] cannot read tuned file\n"); return 1; }
    if (sz < 0x200000 || memcmp(buf, "QTI Chromatix Header", 20) != 0 ||
        crc32_calc(buf, sz - 4) != rd32(buf + sz - 4)) {
        free_buf(buf, sz + 4096);
        xputs(1, "[SKIP] "); xputs(1, kind); xputs(1, ": invalid Chromatix header/CRC32 (keeping stock)\n");
        return 3;
    }

    size_t patched = patch_trigl_gav1_tables(buf, sz, sp);
    if (!patched) {
        free_buf(buf, sz + 4096);
        xputs(1, "[SKIP] "); xputs(1, kind); xputs(1, ": triglGAV1 WB table not matched (keeping stock)\n");
        return 3;
    }
    size_t ccm_patched = patch_cc13_ope_matrices(buf, sz, sp->ccm);
    size_t aec_patched = patch_aec_knees(buf, sz, kind);
    size_t eis_patched = patch_eis14_sw(buf, sz, kind);
    size_t anr_patched = 0, asf_patched = 0, tf_patched = 0;
    C7Tree c7;
    if (c7_tree_init(&c7, buf, sz) == 0) {
        anr_patched = patch_anr12_ope_v2(&c7, kind);
        asf_patched = patch_asf33_ope_v2(&c7);
        tf_patched  = patch_tf12_ope_v2(&c7, kind);
        c7_tree_free(&c7);
    }
    wr32(buf + sz - 4, crc32_calc(buf, sz - 4));

    int rc = write_file_all(dst, buf, sz);
    free_buf(buf, sz + 4096);
    if (rc != 0) { xputs(2, "ERR: failed to write tuned output\n"); return 1; }
    xputs(1, "[OK] tuned "); xputs(1, kind); xputs(1, ": patched ");
    xput_u32(1, (uint32_t)patched); xputs(1, " WB + ");
    xput_u32(1, (uint32_t)ccm_patched); xputs(1, " cc13_ope CCM + ");
    xput_u32(1, (uint32_t)aec_patched); xputs(1, " AEC + ");
    xput_u32(1, (uint32_t)eis_patched); xputs(1, " eis14_sw + ");
    xput_u32(1, (uint32_t)anr_patched); xputs(1, " anr12 + ");
    xput_u32(1, (uint32_t)asf_patched); xputs(1, " asf33 + ");
    xput_u32(1, (uint32_t)tf_patched); xputs(1, " tf12\n");
    return 0;
}

static int cmd_patch_sensormod(const char *kind, const char *src, const char *dst) {
    /* Update Chromatix sensormodule exposureControlInfo.maxDigitalGain (double)
     * so CamX advertises & uses unlocked pre-MIPI sensor digital gain from ov64b_drv / imx355_drv. */
    static const uint8_t pat_ov64b[16] = {
        0x00,0x00,0x00,0x00,0x00,0xe0,0x2f,0x40, /* double 15.9375 */
        0x9a,0x99,0x99,0x99,0x99,0x99,0xf1,0x3f  /* double 1.1 */
    };
    static const uint8_t pat_imx355[16] = {
        0x00,0x00,0x00,0x00,0x00,0x00,0x30,0x40, /* double 16.0 */
        0x00,0x00,0x00,0x00,0x00,0x00,0xf0,0x3f  /* double 1.0 */
    };
    const uint8_t *pat = (const uint8_t *)0;
    uint64_t new_dgain_bits = 0;
    if (xstrcmp(kind, "ov64b") == 0) {
        pat = pat_ov64b;
        new_dgain_bits = 0x4010000000000000ull; /* double 4.0 */
    } else if (xstrcmp(kind, "imx355") == 0) {
        pat = pat_imx355;
        new_dgain_bits = 0x4000000000000000ull; /* double 2.0 */
    } else {
        xputs(2, "ERR: unknown sensormod kind\n");
        return 2;
    }

    size_t sz = 0;
    uint8_t *buf = read_file_all(src, &sz);
    if (!buf) { xputs(2, "[ERR] cannot read sensormod file\n"); return 1; }
    if (sz < 4096 || memcmp(buf, "QTI Chromatix Header", 20) != 0 ||
        crc32_calc(buf, sz - 4) != rd32(buf + sz - 4)) {
        free_buf(buf, sz + 4096);
        xputs(1, "[SKIP] sensormod "); xputs(1, kind); xputs(1, ": invalid header/CRC32\n");
        return 3;
    }

    size_t pos = find_bytes(buf, sz - 4, pat, 16, 0);
    if (pos == (size_t)-1 || find_bytes(buf, sz - 4, pat, 16, pos + 8) != (size_t)-1) {
        free_buf(buf, sz + 4096);
        xputs(1, "[SKIP] sensormod "); xputs(1, kind); xputs(1, ": maxGain pair not uniquely matched\n");
        return 3;
    }
    wr64(buf + pos + 8, new_dgain_bits);
    wr32(buf + sz - 4, crc32_calc(buf, sz - 4));

    int rc = write_file_all(dst, buf, sz);
    free_buf(buf, sz + 4096);
    if (rc != 0) { xputs(2, "ERR: failed to write sensormod output\n"); return 1; }
    xputs(1, "[OK] sensormod "); xputs(1, kind); xputs(1, ": unlocked pre-MIPI maxDigitalGain\n");
    return 0;
}

/* =========================================================================
 * 6. DEX Parser, Tier-1 Method Rules & Tier-2 Universal Dynamic DEX Patcher
 * ========================================================================= */
typedef struct {
    uint32_t str_cnt, str_off;
    uint32_t type_cnt, type_off;
    uint32_t proto_cnt, proto_off;
    uint32_t fld_cnt, fld_off;
    uint32_t meth_cnt, meth_off;
    uint32_t cls_sz, cls_off;
} DexView;

/* Dalvik instruction widths in 16-bit code units (zero relocations) */
static const uint8_t DEX_INSN_W[256] = {
    1,1,2,3,1,2,3,1,2,3,1,1,1,1,1,1, 1,1,1,2,3,2,2,3,5,2,2,3,2,1,1,2,
    2,1,2,2,3,3,3,1,1,2,3,3,3,2,2,2, 2,2,2,2,2,2,2,2,2,2,2,2,2,2,1,1,
    1,1,1,1,2,2,2,2,2,2,2,2,2,2,2,2, 2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,
    2,2,2,2,2,2,2,2,2,2,2,2,2,2,3,3, 3,3,3,1,3,3,3,3,3,1,1,1,1,1,1,1,
    1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,
    2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
    1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,
    2,2,2,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,4,4,2,2,2,2,
};

static int dex_parse_view(const uint8_t *dex, size_t dlen, DexView *dv) {
    if (dlen < 112 || memcmp(dex, "dex\n", 4) != 0) return 0;
    dv->str_cnt   = rd32(dex + 56); dv->str_off   = rd32(dex + 60);
    dv->type_cnt  = rd32(dex + 64); dv->type_off  = rd32(dex + 68);
    dv->proto_cnt = rd32(dex + 72); dv->proto_off = rd32(dex + 76);
    dv->fld_cnt   = rd32(dex + 80); dv->fld_off   = rd32(dex + 84);
    dv->meth_cnt  = rd32(dex + 88); dv->meth_off  = rd32(dex + 92);
    dv->cls_sz    = rd32(dex + 96); dv->cls_off   = rd32(dex + 100);
    return 1;
}

static uint32_t read_uleb128(const uint8_t *b, size_t len, size_t *pos) {
    uint32_t res = 0, shift = 0;
    while (*pos < len) {
        uint8_t v = b[(*pos)++];
        res |= (uint32_t)(v & 0x7Fu) << shift;
        if (!(v & 0x80u)) break;
        shift += 7;
    }
    return res;
}

static const uint8_t *dex_get_str(const uint8_t *dex, size_t dlen, const DexView *dv, uint32_t idx, size_t *out_len) {
    if (idx >= dv->str_cnt) return (const uint8_t *)0;
    size_t so = (size_t)dv->str_off + (size_t)idx * 4;
    if (so + 4 > dlen) return (const uint8_t *)0;
    size_t off = rd32(dex + so);
    if (off >= dlen) return (const uint8_t *)0;
    read_uleb128(dex, dlen, &off);
    size_t p = off;
    while (p < dlen && dex[p] != 0) p++;
    *out_len = p - off;
    return dex + off;
}

static int dex_str_eq(const uint8_t *dex, size_t dlen, const DexView *dv, uint32_t idx, const char *s) {
    size_t len = 0;
    const uint8_t *p = dex_get_str(dex, dlen, dv, idx, &len);
    size_t slen = xstrlen(s);
    return (p && len == slen && memcmp(p, s, slen) == 0);
}

static uint32_t dex_find_str_id(const uint8_t *dex, size_t dlen, const DexView *dv, const char *s) {
    size_t slen = xstrlen(s);
    for (uint32_t i = 0; i < dv->str_cnt; i++) {
        size_t len = 0;
        const uint8_t *p = dex_get_str(dex, dlen, dv, i, &len);
        if (p && len == slen && memcmp(p, s, slen) == 0) return i;
    }
    return 0xFFFFFFFFu;
}

static uint32_t dex_find_type_id(const uint8_t *dex, size_t dlen, const DexView *dv, const char *desc) {
    uint32_t sid = dex_find_str_id(dex, dlen, dv, desc);
    if (sid == 0xFFFFFFFFu) return 0xFFFFFFFFu;
    for (uint32_t t = 0; t < dv->type_cnt; t++) {
        if ((size_t)dv->type_off + (size_t)t * 4 + 4 > dlen) break;
        if (rd32(dex + dv->type_off + (size_t)t * 4) == sid) return t;
    }
    return 0xFFFFFFFFu;
}

static uint32_t dex_find_field_id(const uint8_t *dex, size_t dlen, const DexView *dv,
                                  uint32_t cls_tid, const char *name, uint32_t *out_type_tid) {
    uint32_t sid = dex_find_str_id(dex, dlen, dv, name);
    if (cls_tid == 0xFFFFFFFFu || sid == 0xFFFFFFFFu) return 0xFFFFFFFFu;
    for (uint32_t f = 0; f < dv->fld_cnt; f++) {
        size_t fo = (size_t)dv->fld_off + (size_t)f * 8;
        if (fo + 8 > dlen) break;
        if (rd16(dex + fo) == cls_tid && rd32(dex + fo + 4) == sid) {
            if (out_type_tid) *out_type_tid = rd16(dex + fo + 2);
            return f;
        }
    }
    return 0xFFFFFFFFu;
}

static int dex_meth_shorty_eq(const uint8_t *dex, size_t dlen, const DexView *dv,
                              uint32_t midx, const char *shorty) {
    if (midx >= dv->meth_cnt || (size_t)dv->meth_off + (size_t)midx * 8 + 8 > dlen) return 0;
    uint16_t pidx = rd16(dex + dv->meth_off + (size_t)midx * 8 + 2);
    if (pidx >= dv->proto_cnt || (size_t)dv->proto_off + (size_t)pidx * 12 + 12 > dlen) return 0;
    uint32_t shorty_sid = rd32(dex + dv->proto_off + (size_t)pidx * 12);
    return dex_str_eq(dex, dlen, dv, shorty_sid, shorty);
}

static uint32_t dex_find_meth_id_shorty(const uint8_t *dex, size_t dlen, const DexView *dv,
                                        const char *cls, const char *mth, const char *shorty) {
    uint32_t cls_tid = dex_find_type_id(dex, dlen, dv, cls);
    uint32_t mth_sid = dex_find_str_id(dex, dlen, dv, mth);
    if (cls_tid == 0xFFFFFFFFu || mth_sid == 0xFFFFFFFFu) return 0xFFFFFFFFu;
    for (uint32_t m = 0; m < dv->meth_cnt; m++) {
        size_t mo = (size_t)dv->meth_off + (size_t)m * 8;
        if (mo + 8 > dlen) break;
        if (rd16(dex + mo) == cls_tid && rd32(dex + mo + 4) == mth_sid) {
            if (!shorty || dex_meth_shorty_eq(dex, dlen, dv, m, shorty)) return m;
        }
    }
    return 0xFFFFFFFFu;
}

static uint32_t dex_find_meth_id(const uint8_t *dex, size_t dlen, const DexView *dv, const char *cls, const char *mth) {
    return dex_find_meth_id_shorty(dex, dlen, dv, cls, mth, (const char *)0);
}

/* Match Xiaomi single-key XOR-obfuscated com.mi.device.* descriptors (e.g. com.mi.device.Garnet). */
static int dex_is_xor_device_cls(const uint8_t *dex, size_t dlen, const DexView *dv,
                                 uint32_t csidx, const char *expected) {
    size_t len = 0;
    const uint8_t *s = dex_get_str(dex, dlen, dv, csidx, &len);
    size_t elen = xstrlen(expected);
    if (!s || len < elen + 2 || s[0] != 'L' || s[len - 1] != ';') return 0;
    size_t p = 1, end = len - 1, idx = 0;
    uint16_t key = 0;
    while (p < end && idx < elen) {
        uint16_t cp = 0;
        uint8_t b0 = s[p++];
        if (b0 < 0x80u) {
            cp = b0;
        } else if ((b0 & 0xE0u) == 0xC0u && p < end) {
            cp = (uint16_t)(((b0 & 0x1Fu) << 6) | (s[p++] & 0x3Fu));
        } else if ((b0 & 0xF0u) == 0xE0u && p + 1 < end) {
            uint8_t b1 = s[p++], b2 = s[p++];
            cp = (uint16_t)(((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu));
        } else {
            return 0;
        }
        if (idx == 0) key = cp ^ (uint16_t)(uint8_t)expected[0];
        if ((cp ^ key) != (uint16_t)(uint8_t)expected[idx]) return 0;
        idx++;
    }
    return (p == end && idx == elen);
}

static const uint8_t *dex_class_type_str(const uint8_t *dex, size_t dlen, const DexView *dv,
                                         uint32_t cidx, size_t *out_len) {
    if ((size_t)dv->type_off + (size_t)cidx * 4 + 4 > dlen) return (const uint8_t *)0;
    return dex_get_str(dex, dlen, dv, rd32(dex + dv->type_off + (size_t)cidx * 4), out_len);
}

static const uint8_t *dex_method_name_str(const uint8_t *dex, size_t dlen, const DexView *dv,
                                          uint32_t midx, size_t *out_len) {
    if ((size_t)dv->meth_off + (size_t)midx * 8 + 8 > dlen) return (const uint8_t *)0;
    return dex_get_str(dex, dlen, dv, rd32(dex + dv->meth_off + (size_t)midx * 8 + 4), out_len);
}

static void dex_skip_fields(const uint8_t *dex, size_t dlen, size_t *p, uint32_t *out_dm, uint32_t *out_vm) {
    uint32_t sf = read_uleb128(dex, dlen, p);
    uint32_t if_ = read_uleb128(dex, dlen, p);
    *out_dm = read_uleb128(dex, dlen, p);
    *out_vm = read_uleb128(dex, dlen, p);
    for (uint32_t k = 0; k < sf + if_; k++) {
        read_uleb128(dex, dlen, p);
        read_uleb128(dex, dlen, p);
    }
}

static size_t dex_insn_step(const uint8_t *code, size_t clen, size_t i) {
    uint8_t op = code[i];
    if (op == 0x00 && i + 4 <= clen && (code[i + 1] == 1 || code[i + 1] == 2 || code[i + 1] == 3)) {
        uint8_t id = code[i + 1];
        if (id == 1) return ((size_t)rd16(code + i + 2) * 2 + 4) * 2;
        if (id == 2) return ((size_t)rd16(code + i + 2) * 4 + 2) * 2;
        if (i + 8 <= clen) {
            uint32_t ew = rd16(code + i + 2), cnt = rd32(code + i + 4);
            return (((size_t)cnt * ew + 1) / 2 + 4) * 2;
        }
    }
    return (size_t)DEX_INSN_W[op] * 2;
}

static int dex_code_has_str(const uint8_t *code, size_t clen, uint32_t sid, size_t *out_pos) {
    if (sid == 0xFFFFFFFFu) return 0;
    size_t i = 0;
    while (i < clen) {
        size_t st = dex_insn_step(code, clen, i);
        if (st == 0 || i + st > clen) break;
        if ((code[i] == 0x1a && st == 4 && rd16(code + i + 2) == sid) ||
            (code[i] == 0x1b && st == 6 && rd32(code + i + 2) == sid)) {
            if (out_pos) *out_pos = i;
            return 1;
        }
        i += st;
    }
    return 0;
}

static int dex_code_has_invoke(const uint8_t *code, size_t clen, uint32_t mid, size_t *out_pos) {
    if (mid == 0xFFFFFFFFu) return 0;
    size_t i = 0;
    while (i < clen) {
        size_t st = dex_insn_step(code, clen, i);
        if (st == 0 || i + st > clen) break;
        uint8_t op = code[i];
        if (((op >= 0x6e && op <= 0x72) || (op >= 0x74 && op <= 0x78)) && st == 6 && rd16(code + i + 2) == mid) {
            if (out_pos) *out_pos = i;
            return 1;
        }
        i += st;
    }
    return 0;
}

static int apply_dex_meth_rules(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;
    int edits = 0;

    for (uint32_t i = 0; i < dv.cls_sz; i++) {
        size_t co = (size_t)dv.cls_off + (size_t)i * 32;
        if (co + 32 > dlen) break;
        uint32_t cidx = rd32(dex + co), cdata = rd32(dex + co + 24);
        if (!cdata) continue;
        size_t clen = 0;
        const uint8_t *cstr = dex_class_type_str(dex, dlen, &dv, cidx, &clen);
        if (!cstr) continue;

        int match_cls = 0;
        for (size_t r = 0; r < ARRAY_LEN(DEX_METH_RULES); r++) {
            if (clen == DEX_METH_RULES[r].cls_len &&
                memcmp(cstr, RULE_BLOB + DEX_METH_RULES[r].cls_off, clen) == 0) {
                match_cls = 1; break;
            }
        }
        if (!match_cls) continue;

        size_t p = cdata;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        for (int grp = 0; grp < 2; grp++) {
            uint32_t cnt = (grp == 0) ? dm : vm, midx = 0;
            for (uint32_t k = 0; k < cnt; k++) {
                midx += read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t code_off = read_uleb128(dex, dlen, &p);
                if (!code_off) continue;
                size_t mlen = 0;
                const uint8_t *mstr = dex_method_name_str(dex, dlen, &dv, midx, &mlen);
                if (!mstr) continue;
                for (size_t r = 0; r < ARRAY_LEN(DEX_METH_RULES); r++) {
                    if (clen == DEX_METH_RULES[r].cls_len && mlen == DEX_METH_RULES[r].mth_len &&
                        memcmp(cstr, RULE_BLOB + DEX_METH_RULES[r].cls_off, clen) == 0 &&
                        memcmp(mstr, RULE_BLOB + DEX_METH_RULES[r].mth_off, mlen) == 0) {
                        size_t off = (size_t)code_off + 16 + DEX_METH_RULES[r].rel;
                        if (off + DEX_METH_RULES[r].len <= dlen &&
                            memcmp(dex + off, RULE_BLOB + DEX_METH_RULES[r].exp_off, DEX_METH_RULES[r].len) == 0) {
                            memcpy(dex + off, RULE_BLOB + DEX_METH_RULES[r].rep_off, DEX_METH_RULES[r].len);
                            edits++;
                        }
                    }
                }
            }
        }
    }
    return edits;
}


/* Bypass B0 vendor-tag availability gate before applySATUltraWideLDC() so
 * xiaomi.distortion.ultraWideDistortionEnable (0x81170002) is written on 0.6x SAT.
 * ProGuard-independent: resolves "applySATUltraWideLDC" method_id dynamically. */
static int apply_sat_uw_ldc_bypass(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;
    uint32_t sid_m = dex_find_str_id(dex, dlen, &dv, "applySATUltraWideLDC");
    if (sid_m == 0xFFFFFFFFu) return 0;

    int edits = 0;
    for (uint32_t i = 0; i < dv.cls_sz; i++) {
        size_t co = (size_t)dv.cls_off + (size_t)i * 32;
        if (co + 32 > dlen) break;
        uint32_t cdata = rd32(dex + co + 24);
        if (!cdata) continue;
        size_t p = cdata;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        for (int grp = 0; grp < 2; grp++) {
            uint32_t cnt = (grp == 0) ? dm : vm;
            for (uint32_t k = 0; k < cnt; k++) {
                read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t coff = read_uleb128(dex, dlen, &p);
                if (!coff || (size_t)coff + 16 > dlen) continue;
                size_t clen = (size_t)rd32(dex + coff + 12) * 2;
                if (clen < 40 || (size_t)coff + 16 + clen > dlen) continue;
                uint8_t *code = dex + coff + 16;
                for (size_t j = 0; j + 40 <= clen; ) {
                    if (code[j] == 0x38 && code[j + 2] == 0x15 && code[j + 3] == 0x00 &&
                        code[j + 4] == 0x62 &&
                        code[j + 8] == 0x6e && code[j + 9] == 0x10 && code[j + 13] == 0x00 &&
                        code[j + 14] == 0x0c &&
                        code[j + 16] == 0x6e && code[j + 17] == 0x20 && code[j + 21] == 0x00 &&
                        code[j + 22] == 0x0a &&
                        code[j + 24] == 0x38 && code[j + 26] == 0x09 && code[j + 27] == 0x00 &&
                        code[j + 28] == 0x71 && code[j + 29] == 0x00 &&
                        code[j + 32] == 0x00 && code[j + 33] == 0x00 &&
                        code[j + 34] == 0x0c &&
                        code[j + 36] == 0x6e && code[j + 37] == 0x30) {
                        uint32_t mid = rd16(code + j + 38);
                        if (mid < dv.meth_cnt && (size_t)dv.meth_off + (size_t)mid * 8 + 8 <= dlen &&
                            rd32(dex + dv.meth_off + (size_t)mid * 8 + 4) == sid_m) {
                            memset(code + j + 24, 0, 4);
                            edits++;
                            j += 40;
                            continue;
                        }
                    }
                    size_t step = dex_insn_step(code, clen, j);
                    if (!step) break;
                    j += step;
                }
            }
        }
    }
    return edits;
}


/* Keep OIS enabled across all SAT zoom ratios > 1.0x even when TeleOisSupported=0.
 * ProGuard-independent: resolves "isOISSupportedAfterZoom: " and replaces
 * const/high16 1.0f; cmpl-float v, zoom, 1.0f; if-lez v, +8 -> goto/16 +8. */
static int apply_sat_ois_zoom_fix(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;
    uint32_t sid_ois = dex_find_str_id(dex, dlen, &dv, "isOISSupportedAfterZoom: ");
    if (sid_ois == 0xFFFFFFFFu) return 0;

    int edits = 0;
    for (uint32_t i = 0; i < dv.cls_sz; i++) {
        size_t co = (size_t)dv.cls_off + (size_t)i * 32;
        if (co + 32 > dlen) break;
        uint32_t cdata = rd32(dex + co + 24);
        if (!cdata) continue;
        size_t p = cdata;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        for (int grp = 0; grp < 2; grp++) {
            uint32_t cnt = (grp == 0) ? dm : vm;
            for (uint32_t k = 0; k < cnt; k++) {
                read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t coff = read_uleb128(dex, dlen, &p);
                if (!coff || (size_t)coff + 16 > dlen) continue;
                size_t clen = (size_t)rd32(dex + coff + 12) * 2;
                size_t spos = 0;
                if (clen < 48 || (size_t)coff + 16 + clen > dlen) continue;
                uint8_t *code = dex + coff + 16;
                if (!dex_code_has_str(code, clen, sid_ois, &spos)) continue;
                for (size_t j = spos; j + 12 <= clen; ) {
                    if (code[j] == 0x15 && code[j + 2] == 0x80 && code[j + 3] == 0x3f &&
                        code[j + 4] == 0x2d && code[j + 8] == 0x3d &&
                        code[j + 10] == 0x08 && code[j + 11] == 0x00 &&
                        code[j + 1] == code[j + 7] && code[j + 5] == code[j + 9]) {
                        code[j + 8] = 0x29; /* if-lez -> goto/16 +8 (always C(true)) */
                        edits++;
                        break;
                    }
                    size_t step = dex_insn_step(code, clen, j);
                    if (!step) break;
                    j += step;
                }
            }
        }
    }
    return edits;
}


static int dex_branch_inside(const uint8_t *code, size_t clen, size_t lo, size_t hi) {
    size_t j = 0;
    while (j < clen) {
        size_t st = dex_insn_step(code, clen, j);
        if (st == 0 || j + st > clen) break;
        if (j >= lo && j < hi) { j += st; continue; }
        uint8_t op = code[j];
        int32_t tgt = -1;
        if (op == 0x28 && st == 2)                          tgt = (int32_t)j + (int32_t)(int8_t)code[j + 1] * 2;
        else if (op == 0x29 && st == 4)                     tgt = (int32_t)j + (int32_t)(int16_t)rd16(code + j + 2) * 2;
        else if (op == 0x2a && st == 6)                     tgt = (int32_t)j + (int32_t)rd32(code + j + 2) * 2;
        else if (op >= 0x32 && op <= 0x3d && st == 4)       tgt = (int32_t)j + (int32_t)(int16_t)rd16(code + j + 2) * 2;
        if (tgt > (int32_t)lo && tgt < (int32_t)hi) return 1;
        j += st;
    }
    return 0;
}

/* Universal Smart Bitrate passthrough (H.264/HEVC -> ZoomManager SDR vs LOG split)
 * + Optional 24fps Cinema Cadence + FHD24 VideoSAT (0.6x-10x + smooth zoom). */
static uint16_t dex_find_p0a_a(const uint8_t *dex, size_t dlen, uint32_t cdata, uint16_t mid_j) {
    size_t p = cdata;
    uint32_t dm = 0, vm = 0, midx = 0;
    dex_skip_fields(dex, dlen, &p, &dm, &vm);
    for (uint32_t k = 0; k < dm; k++) {
        midx += read_uleb128(dex, dlen, &p);
        read_uleb128(dex, dlen, &p);
        uint32_t coff = read_uleb128(dex, dlen, &p);
        if (midx != mid_j || !coff || (size_t)coff + 16 > dlen) continue;
        size_t clen = (size_t)rd32(dex + coff + 12) * 2;
        if (clen >= 26 && (size_t)coff + 16 + clen <= dlen) {
            const uint8_t *c = dex + coff + 16 + clen - 10;
            if (c[0] == 0x6e && c[1] == 0x20 && c[4] == 0x23 && c[5] == 0x00)
                return rd16(c + 2);
        }
        break;
    }
    return 0xFFFFu;
}

static int apply_bitrate_and_24fps_patches(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;
    uint32_t sid_h264 = dex_find_str_id(dex, dlen, &dv, "setupRecorder: H264 bitrate = ");
    uint32_t sid_hevc = dex_find_str_id(dex, dlen, &dv, "HEVC: no pre-defined bitrate for ");
    uint32_t sid_4k24 = dex_find_str_id(dex, dlen, &dv, "support4K24Fps.support is null");
    uint32_t sid_ccvq = dex_find_str_id(dex, dlen, &dv, "ComponentConfigVideoQuality");
    uint32_t sid_vssq = dex_find_str_id(dex, dlen, &dv, "getVideoSatSupportedQualities  = ");
    uint32_t sid_624  = dex_find_str_id(dex, dlen, &dv, "6,24");
    if (sid_h264 == 0xFFFFFFFFu && sid_hevc == 0xFFFFFFFFu &&
        sid_4k24 == 0xFFFFFFFFu && sid_ccvq == 0xFFFFFFFFu &&
        sid_vssq == 0xFFFFFFFFu) return 0;

    int edits = 0;
    for (uint32_t ci = 0; ci < dv.cls_sz; ci++) {
        size_t co = (size_t)dv.cls_off + (size_t)ci * 32;
        if (co + 32 > dlen) break;
        uint32_t cdata = rd32(dex + co + 24);
        if (!cdata) continue;
        size_t p = cdata;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        for (int grp = 0; grp < 2; grp++) {
            uint32_t cnt = (grp == 0) ? dm : vm;
            for (uint32_t k = 0; k < cnt; k++) {
                read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t coff = read_uleb128(dex, dlen, &p);
                if (!coff || (size_t)coff + 16 > dlen) continue;
                uint16_t regs  = rd16(dex + coff + 0);
                uint16_t tries = rd16(dex + coff + 6);
                size_t clen = (size_t)rd32(dex + coff + 12) * 2;
                if ((size_t)coff + 16 + clen > dlen) continue;
                uint8_t *code = dex + coff + 16;

                /* A. H.264 bitrate passthrough: use CamcorderProfile.videoBitRate set by ZoomManager */
                size_t hpos = 0;
                if (tries == 0 && sid_h264 != 0xFFFFFFFFu && clen >= 1024 &&
                    dex_code_has_str(code, clen, sid_h264, &hpos) && hpos >= 80 &&
                    code[hpos - 4] == 0x02 && code[hpos - 3] == 0x02 && code[hpos - 1] == 0x00) {
                    uint8_t vsrc = code[hpos - 2];
                    size_t lo = (hpos > 240) ? (hpos - 240) : 0, start = 0;
                    for (size_t j = hpos - 64; j >= lo; j -= 2) {
                        if (code[j] == 0x02 && code[j + 1] == vsrc && code[j + 2] == 0x02 && code[j + 3] == 0x00 &&
                            code[j + 4] == 0x62 && code[j + 5] == 0x02) {
                            start = j + 4; break;
                        }
                        if (j < lo + 2) break;
                    }
                    if (start && hpos > start && (hpos - start) >= 4 && (hpos - start) <= 240) {
                        size_t span = hpos - start;
                        code[start] = 0x02; code[start + 1] = 0x02; code[start + 2] = vsrc; code[start + 3] = 0x00;
                        memset(code + start + 4, 0, span - 4);
                        edits++;
                    }
                }

                /* B. HEVC bitrate passthrough: return profile.videoBitRate set by ZoomManager */
                if (tries == 0 && regs >= 2 && sid_hevc != 0xFFFFFFFFu && clen >= 96 && clen <= 600 &&
                    dex_code_has_str(code, clen, sid_hevc, 0)) {
                    uint8_t ret_op = code[clen - 2], r = code[clen - 1];
                    uint8_t rr = (uint8_t)((r << 4) | r);
                    if (ret_op == 0x0f && r < 16) {
                        for (size_t pos = 0; pos + 6 < clen - 2; ) {
                            size_t st = dex_insn_step(code, clen, pos);
                            if (st == 0 || pos + st > clen) break;
                            if (code[pos] == 0x52 && code[pos + 1] == rr &&
                                code[pos + 4] == 0x28 &&
                                ((int32_t)pos + 4 + (int32_t)(int8_t)code[pos + 5] * 2) == (int32_t)(clen - 2)) {
                                uint8_t fid0 = code[pos + 2], fid1 = code[pos + 3];
                                code[0] = 0x52; code[1] = rr; code[2] = fid0; code[3] = fid1;
                                code[4] = 0x0f; code[5] = r;
                                memset(code + 6, 0, clen - 6);
                                edits++;
                                break;
                            }
                            pos += st;
                        }
                    }
                }

                /* C. Optional 4K 24fps unlock in CameraCapabilities (support4K24Fps -> true; 30fps stays default) */
                if (tries == 0 && sid_4k24 != 0xFFFFFFFFu && clen >= 300 && clen <= 1024 &&
                    code[clen - 2] == 0x0f && code[clen - 1] == 0x09 &&
                    dex_code_has_str(code, clen, sid_4k24, 0)) {
                    static const uint8_t sig_4k24[4] = {0x13, 0x02, 0x00, 0x08};
                    for (size_t pos = 0; pos + 20 < clen; ) {
                        size_t q = find_bytes(code, clen, sig_4k24, 4, pos);
                        if (q == (size_t)-1 || q + 20 > clen) break;
                        pos = q + 2;
                        if (code[q + 4] == 0x33 && code[q + 5] == 0x29 &&
                            code[q + 8] == 0x33 && code[q + 9] == 0x5a &&
                            code[q + 12] == 0x54 && code[q + 13] == 0xb9 &&
                            code[q + 16] == 0x39 && code[q + 17] == 0x09) {
                            size_t b4 = q + 12;
                            int32_t rel = ((int32_t)(clen - 2) - (int32_t)(b4 + 2)) / 2;
                            if (rel > 0 && rel < 32767) {
                                code[b4] = 0x12; code[b4 + 1] = 0x19;       /* const/4 v9, 1 */
                                code[b4 + 2] = 0x29; code[b4 + 3] = 0x00;   /* goto/16 return v9 */
                                wr16(code + b4 + 4, (uint16_t)(int16_t)rel);
                                code[b4 + 6] = 0x00; code[b4 + 7] = 0x00;   /* nop */
                                edits++;
                                break;
                            }
                        }
                    }
                }

                /* D. Optional 1080p 24fps (0x618) unlock in ComponentConfigVideoQuality (30fps stays default) */
                if (tries == 0 && sid_ccvq != 0xFFFFFFFFu && clen >= 500 && clen <= 2000) {
                    static const uint8_t sig_618[8] = {0x13, 0x04, 0x18, 0x06, 0x33, 0x43, 0xee, 0xff};
                    size_t q = find_bytes(code, clen, sig_618, 8, 0);
                    if (q != (size_t)-1 && q >= 46 && q + 32 <= clen) {
                        size_t b = q - 46;
                        if (code[b] == 0x39 && code[b + 1] == 0x0a && rd16(code + b + 2) == 0x0003 &&
                            code[b + 4] == 0x28 && code[b + 5] == 0x20 &&
                            code[b + 68] == 0x13 && code[b + 69] == 0x00 && rd16(code + b + 70) == 0x061e &&
                            code[b + 72] == 0x71 && code[b + 73] == 0x30 &&
                            code[b + 76] == 0x90 && code[b + 77] == 0x0a) {
                            uint16_t mid_j = rd16(code + b + 74);
                            uint16_t mid_p0a = dex_find_p0a_a(dex, dlen, cdata, mid_j);
                            /* Prefer P0$a.a(0x618) so VideoSAT HAL v10 omission cannot hide 1080p24 */
                            code[b + 0] = 0x13; code[b + 1] = 0x04; wr16(code + b + 2, 0x0618u);
                            if (mid_p0a != 0xFFFFu) {
                                code[b + 4]  = 0x12; code[b + 5]  = 0x13;
                                code[b + 6]  = 0x38; code[b + 7]  = 0x09; wr16(code + b + 8, 0x0006u); /* if-eqz v9 -> skip null deref */
                                code[b + 10] = 0x6e; code[b + 11] = 0x20; wr16(code + b + 12, mid_p0a);
                                code[b + 14] = 0x49; code[b + 15] = 0x00;
                                code[b + 16] = 0x0a; code[b + 17] = 0x03;
                                code[b + 18] = 0x38; code[b + 19] = 0x03; wr16(code + b + 20, 0x0019u);
                                memset(code + b + 22, 0, 32);
                            } else {
                                code[b + 4]  = 0x71; code[b + 5]  = 0x30; wr16(code + b + 6, mid_j);
                                code[b + 8]  = 0x94; code[b + 9]  = 0x0a;
                                code[b + 10] = 0x0a; code[b + 11] = 0x03;
                                code[b + 12] = 0x38; code[b + 13] = 0x03; wr16(code + b + 14, 0x001cu);
                                memset(code + b + 16, 0, 38);
                            }
                            edits++;
                        }
                    }
                }

                /* E. Enable VideoSAT (0.6x-10x lens switch + smooth zoom) in FHD24 ("6,24" -> "6") */
                if (tries == 0 && sid_vssq != 0xFFFFFFFFu && sid_624 < 0x10000u &&
                    clen >= 900 && clen <= 1600 && code[2] == 0x1a && code[3] == 0x01) {
                    size_t vp = 0;
                    if (dex_code_has_str(code, clen, sid_vssq, &vp) && vp >= 16 && vp + 122 <= clen &&
                        code[vp + 0]  == 0x1a && code[vp + 1]  == 0x09 &&
                        code[vp + 4]  == 0x71 && code[vp + 5]  == 0x20 &&
                        code[vp + 10] == 0x0c && code[vp + 11] == 0x09 &&
                        code[vp + 12] == 0x23 && code[vp + 13] == 0x7a &&
                        code[vp + 16] == 0x1a && code[vp + 17] == 0x0b &&
                        code[vp + 20] == 0x71 && code[vp + 21] == 0x30 &&
                        code[vp + 88] == 0x6e && code[vp + 89] == 0x10 &&
                        code[vp + 92] == 0x0d && code[vp + 93] == 0x00 &&
                        code[vp + 94] == 0x6e && code[vp + 95] == 0x10 &&
                        code[vp + 98] == 0x0d && code[vp + 99] == 0x00 &&
                        code[vp + 102] == 0x2c && code[vp + 103] == 0x06 &&
                        code[vp + 116] == 0x6e && code[vp + 117] == 0x20 &&
                        code[vp + 120] == 0x1d && code[vp + 121] == 0x00) {
                        uint16_t mid_eq = rd16(code + vp + 118);
                        code[vp + 0]  = 0x28; code[vp + 1]  = 0x0d; /* skip LogC block */
                        code[vp + 2]  = 0x1a; code[vp + 3]  = 0x09; wr16(code + vp + 4, (uint16_t)sid_624);
                        code[vp + 6]  = 0x6e; code[vp + 7]  = 0x20; wr16(code + vp + 8, mid_eq);
                        code[vp + 10] = 0xd9; code[vp + 11] = 0x00;
                        code[vp + 12] = 0x0a; code[vp + 13] = 0x09;
                        code[vp + 14] = 0x38; code[vp + 15] = 0x09; wr16(code + vp + 16, 0x0003u);
                        code[vp + 18] = 0x07; code[vp + 19] = 0x1d; /* v13 = "6" */
                        code[vp + 20] = 0x28; code[vp + 21] = 0x25; /* goto hashCode */
                        memset(code + vp + 22, 0, 4);
                        code[vp + 88] = 0x28; code[vp + 89] = 0xd5; /* getClass() -> "6,24" check */
                        memset(code + vp + 90, 0, 4);
                        edits++;
                    }
                }
            }
        }
    }
    return edits;
}


static int dex_range_in_try(const uint8_t *dex, size_t dlen, uint32_t coff, uint16_t tries, size_t clen,
                            size_t b_start, size_t b_end) {
    if (tries == 0) return 0;
    size_t toff = (size_t)coff + 16 + clen + ((clen & 2) ? 2 : 0);
    if (toff + (size_t)tries * 8 > dlen) return 1;
    uint32_t bs_u = (uint32_t)(b_start / 2), be_u = (uint32_t)(b_end / 2);
    for (uint16_t t = 0; t < tries; t++) {
        uint32_t s = rd32(dex + toff + (size_t)t * 8);
        uint16_t cnt = rd16(dex + toff + (size_t)t * 8 + 4);
        if (bs_u < s + cnt && be_u > s) return 1;
    }
    return 0;
}

/* 52B 3-scratch-reg reflection call: ZoomManager.<m>(Object v_arg) */
static size_t write_zm_call1_3reg(uint8_t *dst, uint16_t v_arg,
                                  uint8_t r0, uint8_t r1, uint8_t r2,
                                  uint16_t sid_zm, uint16_t sid_m,
                                  uint16_t mid_fn, uint16_t mid_gm, uint16_t mid_in,
                                  uint16_t tid_ob, uint16_t tid_ca, uint16_t tid_oa) {
    const uint8_t tr[52] = {
        0x1a, r0, (uint8_t)sid_zm, (uint8_t)(sid_zm >> 8),
        0x71, 0x10, (uint8_t)mid_fn, (uint8_t)(mid_fn >> 8), r0, 0x00,
        0x0c, r0,
        0x1a, r1, (uint8_t)sid_m, (uint8_t)(sid_m >> 8),
        0x1c, r2, (uint8_t)tid_ob, (uint8_t)(tid_ob >> 8),
        0x24, 0x10, (uint8_t)tid_ca, (uint8_t)(tid_ca >> 8), r2, 0x00,
        0x0c, r2,
        0x6e, 0x30, (uint8_t)mid_gm, (uint8_t)(mid_gm >> 8), (uint8_t)(r0 | (r1 << 4)), r2,
        0x0c, r0,
        0x25, 0x01, (uint8_t)tid_oa, (uint8_t)(tid_oa >> 8), (uint8_t)v_arg, (uint8_t)(v_arg >> 8),
        0x0c, r1,
        0x12, r2,
        0x6e, 0x30, (uint8_t)mid_in, (uint8_t)(mid_in >> 8), (uint8_t)(r0 | (r2 << 4)), r1
    };
    memcpy(dst, tr, sizeof(tr));
    return sizeof(tr);
}

/* Unlock Video (FHD60 / single-lens) 6.0f digital zoom cap -> 10.0f across ZoomManager tree & Range holder. */
static int apply_video_zoom_10x_patch(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t tid_range = dex_find_type_id(dex, dlen, &dv, "Landroid/util/Range;");
    uint32_t tid_f     = dex_find_type_id(dex, dlen, &dv, "F");
    uint32_t sid_zm    = dex_find_str_id(dex, dlen, &dv, "ZoomManager");
    uint32_t mid_rcr   = dex_find_meth_id_shorty(dex, dlen, &dv, "Landroid/util/Range;", "create", "LLL");
    if (tid_range == 0xFFFFFFFFu || sid_zm == 0xFFFFFFFFu || mid_rcr >= 0x10000u) return 0;

    uint32_t z_tids[64];
    int nz = 0;
    uint32_t tid_rng_holder = 0xFFFFFFFFu;

    /* Pass 1: locate ZoomManager base helper class (ZoomManager str + returns F) and Range<1..6> holder */
    for (uint32_t ci = 0; ci < dv.cls_sz; ci++) {
        size_t co = (size_t)dv.cls_off + (size_t)ci * 32;
        if (co + 32 > dlen) break;
        uint32_t cidx = rd32(dex + co), cdata = rd32(dex + co + 24);
        if (!cdata) continue;
        size_t p = cdata;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        for (int pass = 0; pass < 2; pass++) {
            uint32_t cnt = (pass == 0) ? dm : vm, midx = 0;
            for (uint32_t k = 0; k < cnt; k++) {
                midx += read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t coff = read_uleb128(dex, dlen, &p);
                if (!coff || (size_t)coff + 16 > dlen) continue;
                size_t clen = (size_t)rd32(dex + coff + 12) * 2;
                if ((size_t)coff + 16 + clen > dlen || clen < 20) continue;
                const uint8_t *code = dex + coff + 16;

                if (nz < 64 && dex_code_has_str(code, clen, sid_zm, 0)) {
                    size_t mnl = 0;
                    dex_method_name_str(dex, dlen, &dv, midx, &mnl);
                    if (mnl > 0 && (size_t)dv.meth_off + (size_t)midx * 8 + 8 <= dlen) {
                        uint16_t pidx = rd16(dex + dv.meth_off + (size_t)midx * 8 + 2);
                        if ((size_t)dv.proto_off + (size_t)pidx * 12 + 12 <= dlen &&
                            rd32(dex + dv.proto_off + (size_t)pidx * 12 + 4) == tid_f) {
                            int seen = 0;
                            for (int z = 0; z < nz; z++) if (z_tids[z] == cidx) { seen = 1; break; }
                            if (!seen) z_tids[nz++] = cidx;
                        }
                    }
                }
                if (tid_rng_holder == 0xFFFFFFFFu && clen <= 112 &&
                    dex_meth_shorty_eq(dex, dlen, &dv, midx, "V") &&
                    dex_code_has_invoke(code, clen, mid_rcr, 0)) {
                    int has_1 = 0, has_2 = 0, has_6 = 0;
                    for (size_t q = 0; q + 4 <= clen; ) {
                        size_t st = dex_insn_step(code, clen, q);
                        if (!st) break;
                        if (st == 4 && code[q] == 0x15) {
                            if (code[q + 2] == 0x80 && code[q + 3] == 0x3f) has_1 = 1;
                            else if (code[q + 2] == 0x00 && code[q + 3] == 0x40) has_2 = 1;
                            else if (code[q + 2] == 0xc0 && code[q + 3] == 0x40) has_6 = 1;
                        }
                        q += st;
                    }
                    if (has_1 && has_2 && has_6) tid_rng_holder = cidx;
                }
            }
        }
    }

    /* Expand ZoomManager subclasses up to 3 inheritance hops */
    for (int hop = 0; hop < 3 && nz > 0 && nz < 64; hop++) {
        int added = 0;
        for (uint32_t ci = 0; ci < dv.cls_sz && nz < 64; ci++) {
            size_t co = (size_t)dv.cls_off + (size_t)ci * 32;
            if (co + 32 > dlen) break;
            uint32_t cidx = rd32(dex + co), sup = rd32(dex + co + 8);
            int sup_in = 0, already = 0;
            for (int z = 0; z < nz; z++) {
                if (z_tids[z] == sup) sup_in = 1;
                if (z_tids[z] == cidx) already = 1;
            }
            if (sup_in && !already) { z_tids[nz++] = cidx; added = 1; }
        }
        if (!added) break;
    }

    int edits = 0;
    for (uint32_t ci = 0; ci < dv.cls_sz; ci++) {
        size_t co = (size_t)dv.cls_off + (size_t)ci * 32;
        if (co + 32 > dlen) break;
        uint32_t cidx = rd32(dex + co), cdata = rd32(dex + co + 24);
        if (!cdata) continue;
        int is_zcls = 0;
        for (int z = 0; z < nz; z++) if (z_tids[z] == cidx) { is_zcls = 1; break; }
        if (!is_zcls && cidx != tid_rng_holder) continue;

        size_t p = cdata;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        for (int pass = 0; pass < 2; pass++) {
            uint32_t cnt = (pass == 0) ? dm : vm, midx = 0;
            for (uint32_t k = 0; k < cnt; k++) {
                midx += read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t coff = read_uleb128(dex, dlen, &p);
                if (!coff || (size_t)coff + 16 > dlen) continue;
                size_t clen = (size_t)rd32(dex + coff + 12) * 2;
                if ((size_t)coff + 16 + clen > dlen) continue;
                uint8_t *code = dex + coff + 16;

                if (cidx == tid_rng_holder) {
                    if (clen <= 112 && dex_meth_shorty_eq(dex, dlen, &dv, midx, "V") &&
                        dex_code_has_invoke(code, clen, mid_rcr, 0)) {
                        for (size_t q = 0; q + 4 <= clen; ) {
                            size_t st = dex_insn_step(code, clen, q);
                            if (!st) break;
                            if (st == 4 && code[q] == 0x15 && code[q + 2] == 0xc0 && code[q + 3] == 0x40) {
                                code[q + 2] = 0x20; code[q + 3] = 0x41; /* 6.0f -> 10.0f */
                                edits++;
                            }
                            q += st;
                        }
                    }
                    continue;
                }
                if ((size_t)dv.meth_off + (size_t)midx * 8 + 8 > dlen) continue;
                uint16_t pidx = rd16(dex + dv.meth_off + (size_t)midx * 8 + 2);
                if ((size_t)dv.proto_off + (size_t)pidx * 12 + 12 > dlen) continue;
                uint32_t rtid = rd32(dex + dv.proto_off + (size_t)pidx * 12 + 4);
                if (rtid != tid_range && rtid != tid_f) continue;

                for (size_t q = 0; q + 4 <= clen; ) {
                    size_t st = dex_insn_step(code, clen, q);
                    if (!st) break;
                    if (st == 4 && code[q] == 0x15 && code[q + 2] == 0xc0 && code[q + 3] == 0x40) {
                        code[q + 2] = 0x20; code[q + 3] = 0x41; /* 6.0f -> 10.0f */
                        edits++;
                    }
                    q += st;
                }
            }
        }
    }
    return edits;
}


/* Keep multi-stop SAT zoom buttons (1x/3x/5x/10x, 0.6x hidden while rec) visible in FHD60 (162, "6,60"). */
static int apply_fhd60_zoom_buttons_patch(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t sid_vsat   = dex_find_str_id(dex, dlen, &dv, "getVideoSatSupportedQualities  = ");
    uint32_t sid_sat_en = dex_find_str_id(dex, dlen, &dv, "pref_camera_video_sat_enable_key");
    uint32_t sid_660    = dex_find_str_id(dex, dlen, &dv, "6,60");
    if (sid_660 == 0xFFFFFFFFu || (sid_vsat == 0xFFFFFFFFu && sid_sat_en == 0xFFFFFFFFu)) return 0;

    int edits = 0;
    for (uint32_t ci = 0; ci < dv.cls_sz; ci++) {
        size_t co = (size_t)dv.cls_off + (size_t)ci * 32;
        if (co + 32 > dlen) break;
        uint32_t cdata = rd32(dex + co + 24);
        if (!cdata) continue;
        size_t p = cdata;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        for (int pass = 0; pass < 2; pass++) {
            uint32_t cnt = (pass == 0) ? dm : vm, midx = 0;
            for (uint32_t k = 0; k < cnt; k++) {
                midx += read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t coff = read_uleb128(dex, dlen, &p);
                if (!coff || (size_t)coff + 16 > dlen) continue;
                size_t clen = (size_t)rd32(dex + coff + 12) * 2;
                if ((size_t)coff + 16 + clen > dlen || clen < 24) continue;
                uint8_t *code = dex + coff + 16;
                if (!dex_meth_shorty_eq(dex, dlen, &dv, midx, "ZIL")) continue;
                if (!dex_code_has_str(code, clen, sid_vsat, 0) &&
                    !dex_code_has_str(code, clen, sid_sat_en, 0)) continue;

                for (size_t q = 0; q + 4 <= clen; ) {
                    size_t st = dex_insn_step(code, clen, q);
                    if (!st) break;
                    int is_660 = ((st == 4 && code[q] == 0x1a && rd16(code + q + 2) == sid_660) ||
                                  (st == 6 && code[q] == 0x1b && rd32(code + q + 2) == sid_660));
                    if (is_660) {
                        size_t end = (q + 24 <= clen) ? (q + 24) : clen;
                        for (size_t r = q + st; r + 2 <= end; ) {
                            size_t rst = dex_insn_step(code, clen, r);
                            if (!rst) break;
                            if (rst == 2 && code[r] == 0x12 && (code[r + 1] >> 4) == 5) {
                                code[r + 1] = (uint8_t)((code[r + 1] & 0x0Fu) | 0x20u); /* #5 -> #2 ("6" bit) */
                                edits++;
                                break;
                            }
                            r += rst;
                        }
                    }
                    q += st;
                }
            }
        }
    }
    return edits;
}


/* Step 2: Disable 0.6x UltraWide in FHD60 ("6,60") while keeping 1.0x/3.0x/5.0x/10.0x buttons in preview+rec. */
static int apply_fhd60_disable_uw_patch(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t sid_ratios = dex_find_str_id(dex, dlen, &dv,
                            "getSupportedBackZoomOuterValues(): supportedZoomRatios = ");
    uint32_t sid_660    = dex_find_str_id(dex, dlen, &dv, "6,60");
    uint32_t sid_uw     = dex_find_str_id(dex, dlen, &dv, "Use ultra wide camera id");
    if (sid_ratios == 0xFFFFFFFFu || sid_660 == 0xFFFFFFFFu) return 0;

    uint32_t mid_str_eq = dex_find_meth_id_shorty(dex, dlen, &dv,
                            "Ljava/lang/String;", "equals", "ZL");
    if (mid_str_eq == 0xFFFFFFFFu) return 0;

    int edits = 0;
    uint32_t mid_c = 0xFFFFFFFFu;
    uint32_t mid_b0 = 0xFFFFFFFFu;
    uint32_t uw_cdef_idx = 0xFFFFFFFFu;

    uint32_t n_cdefs = dv.cls_sz;
    for (uint32_t cidx = 0; cidx < n_cdefs; cidx++) {
        const uint8_t *cd = dex + dv.cls_off + (size_t)cidx * 32;
        uint32_t cdoff = rd32(cd + 24);
        if (!cdoff || (size_t)cdoff >= dlen) continue;
        size_t p = cdoff;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        uint32_t midx_cur = 0;
        for (uint32_t m = 0; m < dm + vm; m++) {
            if (m == dm) midx_cur = 0;
            midx_cur += read_uleb128(dex, dlen, &p);
            read_uleb128(dex, dlen, &p);
            uint32_t coff = read_uleb128(dex, dlen, &p);
            if (!coff || (size_t)coff + 16 > dlen) continue;
            size_t clen = (size_t)rd32(dex + coff + 12) * 2;
            if ((size_t)coff + 16 + clen > dlen) continue;
            uint8_t *code = dex + coff + 16;

            size_t pos_r = 0;
            if (mid_c == 0xFFFFFFFFu &&
                dex_meth_shorty_eq(dex, dlen, &dv, midx_cur, "LIZ") &&
                dex_code_has_str(code, clen, sid_ratios, &pos_r)) {
                for (size_t q = 0; q + 16 <= clen; ) {
                    size_t st = dex_insn_step(code, clen, q);
                    if (!st) break;
                    if (st == 6 && code[q] == 0x71 && (code[q + 1] & 0xF0u) == 0x20u) {
                        uint16_t cand = rd16(code + q + 2);
                        if (dex_meth_shorty_eq(dex, dlen, &dv, cand, "ZIZ")) {
                            size_t win = (q + 40 <= clen) ? (q + 40) : clen;
                            for (size_t r = q + st; r + 6 <= win; ) {
                                size_t rst = dex_insn_step(code, clen, r);
                                if (!rst) break;
                                if (rst == 4 && code[r] == 0x38 && code[r + 4] == 0x21) {
                                    mid_c = cand;
                                    memset(code + r, 0, 4); /* NOP isRecording gate -> strip 0.6f in preview+rec */
                                    edits++;
                                    break;
                                }
                                r += rst;
                            }
                            if (mid_c != 0xFFFFFFFFu) break;
                        }
                    }
                    q += st;
                }
            }
            if (uw_cdef_idx == 0xFFFFFFFFu && sid_uw != 0xFFFFFFFFu &&
                dex_meth_shorty_eq(dex, dlen, &dv, midx_cur, "IIIZ") &&
                dex_code_has_str(code, clen, sid_uw, &pos_r)) {
                uw_cdef_idx = cidx;
            }
        }
    }
    if (mid_c == 0xFFFFFFFFu) return edits;

    uint8_t *c_code = (uint8_t *)0;
    size_t c_clen = 0;
    for (uint32_t cidx = 0; cidx < n_cdefs && !c_code; cidx++) {
        const uint8_t *cd = dex + dv.cls_off + (size_t)cidx * 32;
        uint32_t cdoff = rd32(cd + 24);
        if (!cdoff || (size_t)cdoff >= dlen) continue;
        size_t p = cdoff;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        uint32_t cur = 0;
        for (uint32_t m = 0; m < dm + vm; m++) {
            if (m == dm) cur = 0;
            cur += read_uleb128(dex, dlen, &p);
            read_uleb128(dex, dlen, &p);
            uint32_t coff = read_uleb128(dex, dlen, &p);
            if (cur == mid_c && coff && (size_t)coff + 16 <= dlen) {
                c_clen = (size_t)rd32(dex + coff + 12) * 2;
                if ((size_t)coff + 16 + c_clen <= dlen) c_code = dex + coff + 16;
                break;
            }
        }
    }
    if (!c_code || c_clen < 152) return edits;

    size_t sget_off = 0;
    for (size_t q = 0; q + 12 <= c_clen; ) {
        size_t st = dex_insn_step(c_code, c_clen, q);
        if (!st) break;
        if (q >= 0x5c && st == 4 && c_code[q] == 0x62 && sget_off == 0) sget_off = q;
        if (sget_off && st == 6 && c_code[q] == 0x71 && c_code[q + 1] == 0x10 &&
            dex_meth_shorty_eq(dex, dlen, &dv, rd16(c_code + q + 2), "ZI")) {
            mid_b0 = rd16(c_code + q + 2);
            break;
        }
        q += st;
    }
    if (!sget_off || mid_b0 == 0xFFFFFFFFu || c_clen - sget_off < 48) return edits;

    uint8_t *b0_code = (uint8_t *)0;
    size_t b0_clen = 0;
    for (uint32_t cidx = 0; cidx < n_cdefs && !b0_code; cidx++) {
        const uint8_t *cd = dex + dv.cls_off + (size_t)cidx * 32;
        uint32_t cdoff = rd32(cd + 24);
        if (!cdoff || (size_t)cdoff >= dlen) continue;
        size_t p = cdoff;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        uint32_t cur = 0;
        for (uint32_t m = 0; m < dm + vm; m++) {
            if (m == dm) cur = 0;
            cur += read_uleb128(dex, dlen, &p);
            read_uleb128(dex, dlen, &p);
            uint32_t coff = read_uleb128(dex, dlen, &p);
            if (cur == mid_b0 && coff && (size_t)coff + 16 <= dlen) {
                b0_clen = (size_t)rd32(dex + coff + 12) * 2;
                if ((size_t)coff + 16 + b0_clen <= dlen) b0_code = dex + coff + 16;
                break;
            }
        }
    }
    if (!b0_code || b0_clen < 32 || b0_code[0] != 0x71 || b0_code[8] != 0x1c ||
        b0_code[12] != 0x6e || b0_code[20] != 0x1f || b0_code[24] != 0x6e || b0_code[30] != 0x0c) {
        return edits;
    }

    size_t v2sat_ret = 0;
    int ne_cnt = 0;
    for (size_t q = 0; q + 6 <= sget_off; ) {
        size_t st = dex_insn_step(c_code, sget_off, q);
        if (!st) break;
        if (st == 4 && c_code[q] == 0x33 && c_code[q + 1] == 0x20 &&
            c_code[q + 2] == 0x03 && c_code[q + 3] == 0x00 &&
            c_code[q + 4] == 0x0f && c_code[q + 5] == 0x01) {
            ne_cnt++;
            if (ne_cnt == 2) v2sat_ret = q;
        }
        q += st;
    }
    if (v2sat_ret) {
        memset(c_code + v2sat_ret, 0, 6); /* Bypass getVideo2SATCameraId() == -1 on garnet */
        edits++;
    }

    if (rd16(c_code - 16 + 4) < 2) wr16(c_code - 16 + 4, 2); /* outs_size >= 2 for v()/getComponentValue/equals */
    memset(c_code + sget_off, 0, c_clen - sget_off);
    memcpy(c_code + sget_off, b0_code, 32);
    c_code[sget_off + 9]  = 0x02; /* const-class v2, U */
    c_code[sget_off + 16] = 0x20; /* invoke-virtual {v0, v2}, .v */
    c_code[sget_off + 28] = 0x30; /* invoke-virtual {v0, v3}, .getComponentValue */
    c_code[sget_off + 31] = 0x00; /* move-result-object v0 */
    size_t w = sget_off + 32;
    if (sid_660 < 0x10000u) {
        c_code[w] = 0x1a; c_code[w + 1] = 0x02;
        c_code[w + 2] = (uint8_t)(sid_660 & 0xFFu);
        c_code[w + 3] = (uint8_t)((sid_660 >> 8) & 0xFFu);
        w += 4;
    } else {
        c_code[w] = 0x1b; c_code[w + 1] = 0x02;
        c_code[w + 2] = (uint8_t)(sid_660 & 0xFFu);
        c_code[w + 3] = (uint8_t)((sid_660 >> 8) & 0xFFu);
        c_code[w + 4] = (uint8_t)((sid_660 >> 16) & 0xFFu);
        c_code[w + 5] = (uint8_t)((sid_660 >> 24) & 0xFFu);
        w += 6;
    }
    c_code[w] = 0x6e; c_code[w + 1] = 0x20;
    c_code[w + 2] = (uint8_t)(mid_str_eq & 0xFFu);
    c_code[w + 3] = (uint8_t)((mid_str_eq >> 8) & 0xFFu);
    c_code[w + 4] = 0x02; c_code[w + 5] = 0x00; /* invoke-virtual {v2, v0}, String.equals */
    c_code[w + 6] = 0x0a; c_code[w + 7] = 0x00; /* move-result v0 */
    c_code[w + 8] = 0x0f; c_code[w + 9] = 0x00; /* return v0 */
    edits++;

    if (uw_cdef_idx != 0xFFFFFFFFu && mid_c < 0x10000u) {
        const uint8_t *cd = dex + dv.cls_off + (size_t)uw_cdef_idx * 32;
        size_t p = rd32(cd + 24);
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        uint32_t cur = 0;
        for (uint32_t m = 0; m < dm + vm; m++) {
            if (m == dm) cur = 0;
            cur += read_uleb128(dex, dlen, &p);
            read_uleb128(dex, dlen, &p);
            uint32_t coff = read_uleb128(dex, dlen, &p);
            if (!coff || (size_t)coff + 16 > dlen) continue;
            size_t clen = (size_t)rd32(dex + coff + 12) * 2;
            if ((size_t)coff + 16 + clen > dlen) continue;
            uint8_t *code = dex + coff + 16;
            size_t pos_uw = 0;
            if (!dex_meth_shorty_eq(dex, dlen, &dv, cur, "IIIZ") ||
                !dex_code_has_str(code, clen, sid_uw, &pos_uw)) continue;
            for (size_t q = 0; q + 36 <= clen; ) {
                size_t st = dex_insn_step(code, clen, q);
                if (!st) break;
                if (st == 4 && code[q] == 0x33 && code[q + 4] == 0x39 &&
                    code[q + 8] == 0x71 && code[q + 9] == 0x10 && code[q + 14] == 0x0a &&
                    code[q + 16] == 0x38) {
                    int16_t skip_rel = (int16_t)rd16(code + q + 6);
                    size_t skip_target = q + 4 + (size_t)skip_rel * 2;
                    size_t nop_end = 0;
                    for (size_t r = q + 18; r + 4 <= clen && r <= q + 56; ) {
                        size_t rst = dex_insn_step(code, clen, r);
                        if (!rst) break;
                        if (rst == 4 && code[r] == 0x38 &&
                            r + (size_t)(int16_t)rd16(code + r + 2) * 2 == skip_target) {
                            nop_end = r;
                            break;
                        }
                        r += rst;
                    }
                    int32_t new_rel = (int32_t)skip_rel - 6; /* skip_target - (q + 16) in units */
                    if (nop_end >= q + 20 && new_rel > 0 && new_rel < 0x4000) {
                        if (rd16(code - 16 + 4) < 2) wr16(code - 16 + 4, 2);
                        uint8_t mode_reg = (uint8_t)(code[q + 12] & 0x0Fu);
                        memset(code + q + 8, 0, nop_end - (q + 8));
                        code[q + 8]  = 0x71; code[q + 9]  = 0x20;
                        code[q + 10] = (uint8_t)(mid_c & 0xFFu);
                        code[q + 11] = (uint8_t)((mid_c >> 8) & 0xFFu);
                        code[q + 12] = (uint8_t)(mode_reg | 0x20u); /* {vMode, v2(=0)} */
                        code[q + 13] = 0x00;
                        code[q + 14] = 0x0a; code[q + 15] = 0x05; /* move-result v5 */
                        code[q + 16] = 0x39; code[q + 17] = 0x05; /* if-nez v5, skipTarget */
                        code[q + 18] = (uint8_t)(new_rel & 0xFF);
                        code[q + 19] = (uint8_t)((new_rel >> 8) & 0xFF);
                        edits++;
                        break;
                    }
                }
                q += st;
            }
        }
    }
    return edits;
}

/* Step 3: Unlock 1080p60 (1596 / 0x63c) on Front camera (hardware CustomHFRFpsTable check t/y/u stays enforced). */
static int apply_front_60fps_patch(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t n_cdefs = dv.cls_sz;
    int edits = 0;
    for (uint32_t cidx = 0; cidx < n_cdefs; cidx++) {
        const uint8_t *cd = dex + dv.cls_off + (size_t)cidx * 32;
        uint32_t cdoff = rd32(cd + 24);
        if (!cdoff || (size_t)cdoff >= dlen) continue;
        size_t p = cdoff;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        uint32_t midx = 0;
        for (uint32_t m = 0; m < dm + vm; m++) {
            if (m == dm) midx = 0;
            midx += read_uleb128(dex, dlen, &p);
            read_uleb128(dex, dlen, &p);
            uint32_t coff = read_uleb128(dex, dlen, &p);
            if (!coff || (size_t)coff + 16 > dlen) continue;
            if (!dex_meth_shorty_eq(dex, dlen, &dv, midx, "VLLLLLIL") &&
                !dex_meth_shorty_eq(dex, dlen, &dv, midx, "VLLLLIL")) continue;
            size_t clen = (size_t)rd32(dex + coff + 12) * 2;
            if ((size_t)coff + 16 + clen > dlen) continue;
            uint8_t *code = dex + coff + 16;
            for (size_t q = 0; q + 28 <= clen; ) {
                size_t st = dex_insn_step(code, clen, q);
                if (!st) break;
                if (st == 4 && code[q] == 0x13 && code[q + 2] == 0x3c && code[q + 3] == 0x06 &&
                    code[q + 4] == 0x71 && code[q + 5] == 0x30 &&
                    code[q + 10] == 0x0a && code[q + 12] == 0x38 && code[q + 13] == code[q + 11] &&
                    code[q + 14] == 0x0f && code[q + 15] == 0x00) {
                    if (code[q + 16] == 0x71 && code[q + 17] == 0x30 &&
                        code[q + 22] == 0x0a && code[q + 24] == 0x38 && code[q + 25] == code[q + 23] &&
                        code[q + 26] == 0x09 && code[q + 27] == 0x00) {
                        memset(code + q + 12, 0, 4);
                        edits++;
                    } else if (code[q + 16] == 0x52 && code[q + 20] == 0xdd &&
                               code[q + 23] == 0x03 && code[q + 24] == 0x39 &&
                               code[q + 25] == code[q + 21] && code[q + 26] == 0x09 && code[q + 27] == 0x00) {
                        memset(code + q + 12, 0, 4);
                        code[q + 23] = 0xfa; /* (camId & 3)==0 -> (camId & -6)==0: allow cam 0/1/4, block aux 21/22 */
                        edits++;
                    }
                }
                q += st;
            }
        }
    }
    return edits;
}

/* Unlock Rear <-> Front camera flip during Video (162) recording & hook VideoModule lifecycle. */
static int apply_video_flip_patches(uint8_t *dex, size_t dlen, int *out_zm_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t tid_fba = dex_find_type_id(dex, dlen, &dv,
                         "Lcom/android/camera/fragment/bottom/action/FragmentBottomAction;");
    uint32_t tid_vm  = dex_find_type_id(dex, dlen, &dv,
                         "Lcom/android/camera/module/VideoModule;");
    if (tid_fba == 0xFFFFFFFFu && tid_vm == 0xFFFFFFFFu) return 0;

    uint32_t sid_cpk = (tid_fba != 0xFFFFFFFFu) ? dex_find_str_id(dex, dlen, &dv, "onClick: v9_camera_picker") : 0xFFFFFFFFu;

    uint32_t sid_zm = 0xFFFFFFFFu, sid_b = 0xFFFFFFFFu, sid_c = 0xFFFFFFFFu, sid_d = 0xFFFFFFFFu;
    uint32_t mid_fn = 0xFFFFFFFFu, mid_gm = 0xFFFFFFFFu, mid_in = 0xFFFFFFFFu;
    uint32_t tid_ob = 0xFFFFFFFFu, tid_ca = 0xFFFFFFFFu, tid_oa = 0xFFFFFFFFu;
    uint32_t mid_stop_vid = 0xFFFFFFFFu, sid_on_inact = 0xFFFFFFFFu, sid_rel_rec = 0xFFFFFFFFu, sid_rel_surf = 0xFFFFFFFFu;
    uint32_t tid_rc = 0xFFFFFFFFu, tid_rt = 0xFFFFFFFFu, fid_rc_f = 0xFFFFFFFFu, fid_rt_f = 0xFFFFFFFFu;
    int can_vm = 0;
    if (tid_vm != 0xFFFFFFFFu) {
        sid_zm = dex_find_str_id(dex, dlen, &dv, "ZoomManager");
        sid_b  = dex_find_str_id(dex, dlen, &dv, "b");
        sid_c  = dex_find_str_id(dex, dlen, &dv, "c");
        sid_d  = dex_find_str_id(dex, dlen, &dv, "d");
        mid_fn = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Class;", "forName", "LL");
        mid_gm = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Class;", "getMethod", "LLL");
        mid_in = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/reflect/Method;", "invoke", "LLL");
        tid_ob = dex_find_type_id(dex, dlen, &dv, "Ljava/lang/Object;");
        tid_ca = dex_find_type_id(dex, dlen, &dv, "[Ljava/lang/Class;");
        tid_oa = dex_find_type_id(dex, dlen, &dv, "[Ljava/lang/Object;");
        can_vm = (sid_zm < 0x10000u && sid_b < 0x10000u && sid_c < 0x10000u && sid_d < 0x10000u &&
                  mid_fn < 0x10000u && mid_gm < 0x10000u && mid_in < 0x10000u &&
                  tid_ob < 0x10000u && tid_ca < 0x10000u && tid_oa < 0x10000u);
        mid_stop_vid = dex_find_meth_id_shorty(dex, dlen, &dv,
                           "Lcom/android/camera/module/VideoModule;", "stopVideoRecording", "ZZ");
        sid_on_inact = dex_find_str_id(dex, dlen, &dv, "onInactive: ");
        sid_rel_rec  = dex_find_str_id(dex, dlen, &dv, "releaseRecorder");
        sid_rel_surf = dex_find_str_id(dex, dlen, &dv, "releaseRecordSurface: ");
        uint32_t tid_z = dex_find_type_id(dex, dlen, &dv, "Z");
        if (dex_find_field_id(dex, dlen, &dv, tid_vm, "mRecorderController", &tid_rc) < 0x10000u &&
            tid_rc < 0x10000u) {
            fid_rc_f = dex_find_field_id(dex, dlen, &dv, tid_rc, "f", &tid_rt);
            if (fid_rc_f < 0x10000u && tid_rt < 0x10000u && tid_z != 0xFFFFFFFFu) {
                uint32_t rt_t = 0xFFFFFFFFu;
                uint32_t f = dex_find_field_id(dex, dlen, &dv, tid_rt, "f", &rt_t);
                if (f < 0x10000u && rt_t == tid_z) fid_rt_f = f;
            }
        }
    }

    int edits = 0;
    for (uint32_t ci = 0; ci < dv.cls_sz; ci++) {
        size_t co = (size_t)dv.cls_off + (size_t)ci * 32;
        if (co + 32 > dlen) break;
        uint32_t cidx = rd32(dex + co), cdata = rd32(dex + co + 24);
        if (!cdata || (cidx != tid_fba && cidx != tid_vm && cidx != tid_rc)) continue;
        size_t p = cdata;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        for (int pass = 0; pass < 2; pass++) {
            uint32_t cnt = (pass == 0) ? dm : vm, midx = 0;
            for (uint32_t k = 0; k < cnt; k++) {
                midx += read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t coff = read_uleb128(dex, dlen, &p);
                if (!coff || (size_t)coff + 16 > dlen) continue;
                uint16_t regs = rd16(dex + coff), ins = rd16(dex + coff + 2);
                uint16_t outs = rd16(dex + coff + 4), tries = rd16(dex + coff + 6);
                size_t clen = (size_t)rd32(dex + coff + 12) * 2;
                if ((size_t)coff + 16 + clen > dlen) continue;
                uint8_t *code = dex + coff + 16;

                if (cidx == tid_fba) {
                    /* 1a. Recording/resume picker setup: swap 198 (v9_recording_snap) -> 193 (camera switch) */
                    if ((dex_meth_shorty_eq(dex, dlen, &dv, midx, "VZZ") ||
                         dex_meth_shorty_eq(dex, dlen, &dv, midx, "V")) && clen >= 200) {
                        for (size_t q = 0; q + 4 <= clen; ) {
                            size_t st = dex_insn_step(code, clen, q);
                            if (!st) break;
                            if (st == 4 && code[q] == 0x13 && (code[q + 1] & 0xF0u) == 0 &&
                                code[q + 2] == 0xc6 && code[q + 3] == 0x00) {
                                size_t lim = (q + 24 <= clen) ? (q + 24) : clen;
                                for (size_t t = q + st; t + 6 <= lim; ) {
                                    size_t tst = dex_insn_step(code, clen, t);
                                    if (!tst) break;
                                    if (tst == 6 && code[t] == 0x74 && code[t + 1] == 0x06) {
                                        uint16_t tm = rd16(code + t + 2);
                                        if (dex_meth_shorty_eq(dex, dlen, &dv, tm, "VLZIZL")) {
                                            code[q + 2] = 0xc1; /* PICKER_CAMERA_SWITCH */
                                            edits++;
                                            break;
                                        }
                                    }
                                    t += tst;
                                }
                            }
                            q += st;
                        }
                    }
                    /* 1b. Mode 162 (VZZ): bypass e0.L() skip & force picker flag .o = true across FHD60/EIS/substates */
                    if (dex_meth_shorty_eq(dex, dlen, &dv, midx, "VZZ") && clen >= 200) {
                        for (size_t q = 0; q + 12 <= clen; ) {
                            size_t st = dex_insn_step(code, clen, q);
                            if (!st) break;
                            if (st == 6 && code[q] == 0x6e && code[q + 1] == 0x10 &&
                                code[q + 6] == 0x0a && code[q + 8] == 0x39 && code[q + 9] == code[q + 7]) {
                                uint16_t m0 = rd16(code + q + 2);
                                if ((size_t)dv.meth_off + (size_t)m0 * 8 + 8 <= dlen) {
                                    size_t tlen = 0;
                                    const uint8_t *tstr = dex_class_type_str(dex, dlen, &dv, rd16(dex + dv.meth_off + (size_t)m0 * 8), &tlen);
                                    if (tstr && tlen >= 4 && memcmp(tstr, "Le0/", 4) == 0) {
                                        memset(code + q + 8, 0, 4); /* NOP if-nez -> keep setting .o on Front cam */
                                        edits++;
                                        size_t win_end = (q + 0xC8 <= clen) ? (q + 0xC8) : clen;
                                        for (size_t r = q + 12; r + 8 <= win_end; ) {
                                            size_t rst = dex_insn_step(code, clen, r);
                                            if (!rst) break;
                                            if (r + 8 <= win_end && code[r] == 0x0a && code[r + 1] < 16 &&
                                                code[r + 2] == 0x5c && (code[r + 3] & 0x0Fu) == code[r + 1] &&
                                                code[r + 6] == 0x28) {
                                                uint16_t fid = rd16(code + r + 4);
                                                if ((size_t)dv.fld_off + (size_t)fid * 8 + 8 <= dlen &&
                                                    rd16(dex + dv.fld_off + (size_t)fid * 8) == tid_fba) {
                                                    code[r] = 0x12;
                                                    code[r + 1] = (uint8_t)(0x10u | code[r + 1]); /* const/4 vX, 1 */
                                                    edits++;
                                                }
                                            } else if (r + 10 <= win_end && code[r] == 0x01 &&
                                                       code[r + 2] == 0x28 && code[r + 3] == 0x02 &&
                                                       code[r + 4] == 0x01 && code[r + 6] == 0x5c &&
                                                       (code[r + 1] & 0x0Fu) == (code[r + 5] & 0x0Fu) &&
                                                       (code[r + 7] & 0x0Fu) == (code[r + 5] & 0x0Fu)) {
                                                uint16_t fid = rd16(code + r + 8);
                                                if ((size_t)dv.fld_off + (size_t)fid * 8 + 8 <= dlen &&
                                                    rd16(dex + dv.fld_off + (size_t)fid * 8) == tid_fba) {
                                                    code[r + 4] = 0x12;
                                                    code[r + 5] = (uint8_t)(0x10u | (code[r + 5] & 0x0Fu));
                                                    edits++;
                                                }
                                            }
                                            r += rst;
                                        }
                                    }
                                }
                            }
                            q += st;
                        }
                    }
                    /* 2. onClick: v9_camera_picker: bypass X3/a.b() (isDoingAction) & X3/a.h() (isRecording) */
                    size_t pos_cpk = 0;
                    if (sid_cpk != 0xFFFFFFFFu && dex_code_has_str(code, clen, sid_cpk, &pos_cpk)) {
                        size_t q = pos_cpk;
                        int did_b = 0, did_h = 0;
                        size_t end = (pos_cpk + 80 <= clen) ? (pos_cpk + 80) : clen;
                        while (q + 12 <= end) {
                            size_t st = dex_insn_step(code, clen, q);
                            if (!st || q + st > end) break;
                            if (st == 6 && code[q] == 0x71 && code[q + 1] == 0x00 && code[q + 6] == 0x0a) {
                                uint8_t v_res = code[q + 7];
                                if (!did_b && code[q + 8] == 0x39 && code[q + 9] == v_res) {
                                    memset(code + q + 8, 0, 4); /* NOP if-nez isDoingAction */
                                    did_b = 1; edits++;
                                } else if (did_b && !did_h && code[q + 8] == 0x38 && code[q + 9] == v_res) {
                                    code[q + 8] = 0x29; code[q + 9] = 0x00; /* goto/16 past isRecording block */
                                    did_h = 1; edits++;
                                    break;
                                }
                            }
                            q += st;
                        }
                    }
                } else if (cidx == tid_vm) {
                    size_t mnl = 0;
                    const uint8_t *mn = dex_method_name_str(dex, dlen, &dv, midx, &mnl);
                    if (can_vm && outs >= 3 && clen >= 76 && mn) {
                    /* 3. VideoModule.stopVideoRecording:(Z)Z -> if (fromRelease) ZoomManager.b(this) */
                    if (mnl == 18 && memcmp(mn, "stopVideoRecording", 18) == 0 &&
                        dex_meth_shorty_eq(dex, dlen, &dv, midx, "ZZ") && ins == 2 && regs >= 8) {
                        uint16_t v_this = regs - 2, v_rel = regs - 1;
                        size_t bs = 0, be = 0;
                        if (code[0] == 0x12 && code[2] == 0x13 && code[6] == 0x54) bs = 6; /* HOS4 v0=1, v1=9 */
                        else if (code[0] == 0x54) bs = 0;
                        if (bs == 0 || bs == 6) {
                            size_t scan = bs;
                            while (scan < clen && scan < 120) {
                                size_t st = dex_insn_step(code, clen, scan);
                                if (!st) break;
                                /* Ends at static Boost.b() / Trace after LogK.i(...) */
                                if (scan >= bs + 56 && st == 6 && code[scan] == 0x71 && code[scan + 1] == 0x00) {
                                    be = scan; break;
                                }
                                scan += st;
                            }
                        }
                        if (be >= bs + 56 && v_rel < 16 &&
                            !dex_branch_inside(code, clen, bs, be) &&
                            !dex_range_in_try(dex, dlen, coff, tries, clen, bs, be)) {
                            uint8_t r0 = (bs == 6) ? 2 : 0;
                            code[bs]     = 0x38;
                            code[bs + 1] = (uint8_t)v_rel;
                            code[bs + 2] = 0x1c; /* +28 code units = 2 + 26 (skips 52B refl call) */
                            code[bs + 3] = 0x00;
                            size_t w = write_zm_call1_3reg(code + bs + 4, v_this, r0, (uint8_t)(r0 + 1), (uint8_t)(r0 + 2),
                                                           (uint16_t)sid_zm, (uint16_t)sid_b,
                                                           (uint16_t)mid_fn, (uint16_t)mid_gm, (uint16_t)mid_in,
                                                           (uint16_t)tid_ob, (uint16_t)tid_ca, (uint16_t)tid_oa);
                            memset(code + bs + 4 + w, 0, be - (bs + 4 + w));
                            edits++;
                            if (out_zm_hooked) *out_zm_hooked = 1;
                        }
                    }
                    /* 4. VideoModule.startRecordSession:()V -> ZoomManager.c(this) after mModuleStateMgr.n(J) */
                    else if (mnl == 18 && memcmp(mn, "startRecordSession", 18) == 0 &&
                             dex_meth_shorty_eq(dex, dlen, &dv, midx, "V") && ins == 1 && regs >= 6) {
                        uint16_t v_this = regs - 1;
                        /* Match invoke-interface at 0x1e (000f) returning to invoke-virtual {v0}, ... at be */
                        size_t bs = 0, be = 0;
                        if (code[30] == 0x72 && code[36] == 0x54) bs = 36;
                        if (bs == 36) {
                            for (size_t scan = bs; scan + 6 <= clen && scan < 140; ) {
                                size_t st = dex_insn_step(code, clen, scan);
                                if (!st) break;
                                if (scan >= bs + 52 && st == 6 && code[scan] == 0x6e && code[scan + 1] == 0x10 &&
                                    code[scan + 4] == 0x00 && code[scan + 5] == 0x00) {
                                    be = scan; break;
                                }
                                scan += st;
                            }
                        }
                        if (be >= bs + 52 && !dex_branch_inside(code, clen, bs, be) &&
                            !dex_range_in_try(dex, dlen, coff, tries, clen, bs, be)) {
                            size_t w = write_zm_call1_3reg(code + bs, v_this, 1, 2, 3,
                                                           (uint16_t)sid_zm, (uint16_t)sid_c,
                                                           (uint16_t)mid_fn, (uint16_t)mid_gm, (uint16_t)mid_in,
                                                           (uint16_t)tid_ob, (uint16_t)tid_ca, (uint16_t)tid_oa);
                            memset(code + bs + w, 0, be - (bs + w));
                            edits++;
                            if (out_zm_hooked) *out_zm_hooked = 1;
                        }
                    }
                    /* 5. VideoModule.trySaveVidoeFile:(Z)V -> ZoomManager.d(this) + reload v1 + v4=0 */
                    else if (mnl == 16 && memcmp(mn, "trySaveVidoeFile", 16) == 0 &&
                             dex_meth_shorty_eq(dex, dlen, &dv, midx, "VZ") && ins == 2 && regs >= 8) {
                        uint16_t v_this = regs - 2;
                        /* 0000:54 60 .. (4B), 0002:54 00 .. (4B), 0004:54 01 .. (4B), 0006:54 62 .. */
                        if (code[0] == 0x54 && code[4] == 0x54 && code[8] == 0x54 && code[9] == 0x01) {
                            size_t bs = 12, be = 0;
                            for (size_t scan = bs; scan + 4 <= clen && scan < 120; ) {
                                size_t st = dex_insn_step(code, clen, scan);
                                if (!st) break;
                                if (st == 4 && code[scan] == 0x38 && code[scan + 1] == 0x01) {
                                    be = scan; break;
                                }
                                scan += st;
                            }
                            if (be >= bs + 58 && !dex_branch_inside(code, clen, bs, be) &&
                                !dex_range_in_try(dex, dlen, coff, tries, clen, bs, be)) {
                                uint8_t reload_v1[4];
                                memcpy(reload_v1, code + 8, 4);
                                size_t w = write_zm_call1_3reg(code + bs, v_this, 2, 3, 4,
                                                               (uint16_t)sid_zm, (uint16_t)sid_d,
                                                               (uint16_t)mid_fn, (uint16_t)mid_gm, (uint16_t)mid_in,
                                                               (uint16_t)tid_ob, (uint16_t)tid_ca, (uint16_t)tid_oa);
                                memcpy(code + bs + w, reload_v1, 4); w += 4;
                                code[bs + w++] = 0x12; code[bs + w++] = 0x04; /* const/4 v4, #0 for saveVideo */
                                memset(code + bs + w, 0, be - (bs + w));
                                edits++;
                                if (out_zm_hooked) *out_zm_hooked = 1;
                            }
                        }
                    }
                    /* 6. VideoModule.onInactive:()V -> stopVideoRecording(true) so in-app flip finalizes segment */
                    else if (mnl == 10 && memcmp(mn, "onInactive", 10) == 0 &&
                             dex_meth_shorty_eq(dex, dlen, &dv, midx, "V") && ins == 1 && regs >= 2 &&
                             mid_stop_vid < 0x10000u && sid_on_inact != 0xFFFFFFFFu) {
                        size_t pos_oi = 0;
                        if (dex_code_has_str(code, clen, sid_on_inact, &pos_oi)) {
                            uint16_t v_this = regs - 1;
                            size_t bs = 0xFFFFu, be = 0;
                            uint8_t v_scr = 0, v_zero = 0xFFu;
                            for (size_t q = 0; q + 6 <= clen && q <= pos_oi; ) {
                                size_t st = dex_insn_step(code, clen, q);
                                if (!st) break;
                                if (st == 4 && code[q] == 0x54 && (code[q + 1] & 0xF0u) == ((v_this & 0xFu) << 4) &&
                                    pos_oi - q <= 16) {
                                    bs = q;
                                    v_scr = code[q + 1] & 0x0Fu;
                                }
                                q += st;
                            }
                            if (bs < pos_oi && v_this < 16 && v_scr != v_this) {
                                for (size_t q = bs; q + 6 <= clen && q <= bs + 24; ) {
                                    size_t st = dex_insn_step(code, clen, q);
                                    if (!st) break;
                                    if (q > bs && q < pos_oi + 12 && st == 2 && code[q] == 0x12 &&
                                        (code[q + 1] & 0xF0u) == 0) {
                                        v_zero = code[q + 1] & 0x0Fu;
                                    }
                                    if (q >= pos_oi && st == 6 && code[q] == 0x71 && code[q + 1] == 0x30) {
                                        be = q + st; break;
                                    }
                                    q += st;
                                }
                            }
                            if (be >= bs + 16 && !dex_branch_inside(code, clen, bs, be) &&
                                !dex_range_in_try(dex, dlen, coff, tries, clen, bs, be)) {
                                size_t w = 0;
                                if (v_zero != 0xFFu && v_zero != v_scr) {
                                    code[bs + w++] = 0x12; code[bs + w++] = v_zero;
                                }
                                code[bs + w++] = 0x12; code[bs + w++] = (uint8_t)(0x10u | v_scr);
                                code[bs + w++] = 0x6e; code[bs + w++] = 0x20;
                                wr16(code + bs + w, (uint16_t)mid_stop_vid); w += 2;
                                code[bs + w++] = (uint8_t)(v_this | (v_scr << 4)); code[bs + w++] = 0x00;
                                memset(code + bs + w, 0, be - (bs + w));
                                edits++;
                            }
                        }
                    }
                    }
                    /* 7. Guard releaseRecordSurface while mRuntime.f (isRecording) is still true */
                    if (sid_rel_surf != 0xFFFFFFFFu && fid_rc_f < 0x10000u && fid_rt_f < 0x10000u) {
                        size_t pos_rs = 0;
                        if (dex_code_has_str(code, clen, sid_rel_surf, &pos_rs)) {
                            size_t st_rs = dex_insn_step(code, clen, pos_rs);
                            uint8_t v_tmp = code[pos_rs + 1];
                            size_t q_d = pos_rs + st_rs;
                            if (v_tmp < 16 && q_d + 12 <= clen &&
                                code[q_d] == 0x54 && code[q_d + 4] == 0x1d &&
                                code[q_d + 6] == 0x54 && code[q_d + 10] == 0x38) {
                                uint8_t v_rc = (code[q_d + 1] >> 4) & 0x0Fu;
                                size_t q_if = q_d + 10, bs = q_if + 4, be = 0;
                                size_t tgt = (size_t)((int32_t)q_if + (int32_t)(int16_t)rd16(code + q_if + 2) * 2);
                                for (size_t q = bs; q + 6 <= clen && q < tgt; ) {
                                    size_t st = dex_insn_step(code, clen, q);
                                    if (!st) break;
                                    if (st == 6 && code[q] == 0x71 && code[q + 1] == 0x30) {
                                        be = q + 6; break;
                                    }
                                    q += st;
                                }
                                if (be >= bs + 12 && tgt > be && tgt < clen && code[tgt] == 0x1e &&
                                    code[be] == 0x54 && (code[be + 1] & 0x0Fu) == v_tmp &&
                                    !dex_branch_inside(code, clen, bs, be)) {
                                    uint16_t rel_u = (uint16_t)((tgt - (bs + 8)) / 2);
                                    code[bs + 0] = 0x54; code[bs + 1] = (uint8_t)(v_tmp | (v_rc << 4));
                                    wr16(code + bs + 2, (uint16_t)fid_rc_f);
                                    code[bs + 4] = 0x55; code[bs + 5] = (uint8_t)(v_tmp | (v_tmp << 4));
                                    wr16(code + bs + 6, (uint16_t)fid_rt_f);
                                    code[bs + 8] = 0x39; code[bs + 9] = v_tmp;
                                    wr16(code + bs + 10, rel_u);
                                    memset(code + bs + 12, 0, be - (bs + 12));
                                    edits++;
                                }
                            }
                        }
                    }
                } else if (cidx == tid_rc && sid_rel_rec != 0xFFFFFFFFu &&
                           fid_rc_f < 0x10000u && fid_rt_f < 0x10000u) {
                    /* 8. Guard RecorderController.releaseRecorder while mRuntime.f (isRecording) is true */
                    size_t pos_rr = 0;
                    if (ins == 1 && regs >= 4 && clen >= 20 &&
                        dex_meth_shorty_eq(dex, dlen, &dv, midx, "V") &&
                        dex_code_has_str(code, clen, sid_rel_rec, &pos_rr) && pos_rr == 4 &&
                        code[0] == 0x1a && code[1] == 0x00) {
                        size_t q_log = 4 + dex_insn_step(code, clen, 4);
                        size_t be = q_log + 6;
                        uint16_t v_this = regs - 1;
                        if (v_this < 16 && q_log + 6 <= clen &&
                            code[q_log] == 0x71 && code[q_log + 1] == 0x20 &&
                            be + 4 <= clen && code[be] == 0x54 && (code[be + 1] & 0x0Fu) == 0 &&
                            !dex_branch_inside(code, clen, 0, be) &&
                            !dex_range_in_try(dex, dlen, coff, tries, clen, 0, be)) {
                            uint16_t rel_u = (uint16_t)((be - 8) / 2);
                            code[0] = 0x54; code[1] = (uint8_t)(v_this << 4);
                            wr16(code + 2, (uint16_t)fid_rc_f);
                            code[4] = 0x55; code[5] = 0x00;
                            wr16(code + 6, (uint16_t)fid_rt_f);
                            code[8] = 0x38; code[9] = 0x00;
                            wr16(code + 10, rel_u);
                            code[12] = 0x0e; code[13] = 0x00;
                            if (be > 14) memset(code + 14, 0, be - 14);
                            edits++;
                        }
                    }
                }
            }
        }
    }
    return edits;
}


/* Unlock Pro Photo RAW (item 237) & 8-bit Video Log UI/gate + TonemapCurve ZoomManager hook. */
static int apply_raw_log_patches(uint8_t *dex, size_t dlen, int *out_zlog_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;
    uint32_t sid_raw = dex_find_str_id(dex, dlen, &dv, "onImageAvailable: raw shot:");
    uint32_t sid_p0 = dex_find_str_id(dex, dlen, &dv, "applyZoomRatio(): AnyCrop cameraId = ");
    uint32_t sid_p1 = dex_find_str_id(dex, dlen, &dv, "applyZoomRatio-R: cameraId: ");
    uint32_t sid_p2 = dex_find_str_id(dex, dlen, &dv, "applyZoomRatio(): cameraId = ");
    uint32_t sid_zm = (sid_p0 != 0xFFFFFFFFu && sid_p1 != 0xFFFFFFFFu && sid_p2 != 0xFFFFFFFFu) ? dex_find_str_id(dex, dlen, &dv, "ZoomManager") : 0xFFFFFFFFu;
    uint32_t sid_ap = (sid_zm < 0x10000u) ? dex_find_str_id(dex, dlen, &dv, "apply") : 0xFFFFFFFFu;
    uint32_t tid_ob = (sid_ap < 0x10000u) ? dex_find_type_id(dex, dlen, &dv, "Ljava/lang/Object;") : 0xFFFFFFFFu;
    uint32_t tid_ca = (sid_ap < 0x10000u) ? dex_find_type_id(dex, dlen, &dv, "[Ljava/lang/Class;") : 0xFFFFFFFFu;
    uint32_t tid_oa = (sid_ap < 0x10000u) ? dex_find_type_id(dex, dlen, &dv, "[Ljava/lang/Object;") : 0xFFFFFFFFu;
    uint32_t mid_fn = (sid_ap < 0x10000u) ? dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Class;", "forName", "LL") : 0xFFFFFFFFu;
    uint32_t mid_gm = (sid_ap < 0x10000u) ? dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Class;", "getMethod", "LLL") : 0xFFFFFFFFu;
    uint32_t mid_in = (sid_ap < 0x10000u) ? dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/reflect/Method;", "invoke", "LLL") : 0xFFFFFFFFu;
    int can_zlog = (sid_zm < 0x10000u && sid_ap < 0x10000u && tid_ob < 0x10000u &&
                    tid_ca < 0x10000u && tid_oa < 0x10000u && mid_fn < 0x10000u &&
                    mid_gm < 0x10000u && mid_in < 0x10000u);

    int edits = 0;
    for (uint32_t i = 0; i < dv.cls_sz; i++) {
        size_t co = (size_t)dv.cls_off + (size_t)i * 32;
        if (co + 32 > dlen) break;
        uint32_t cdata = rd32(dex + co + 24);
        if (!cdata) continue;
        size_t p = cdata;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        for (int grp = 0; grp < 2; grp++) {
            uint32_t cnt = (grp == 0) ? dm : vm;
            for (uint32_t k = 0; k < cnt; k++) {
                read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t coff = read_uleb128(dex, dlen, &p);
                if (!coff || (size_t)coff + 16 > dlen) continue;
                uint16_t regs  = rd16(dex + coff + 0);
                uint16_t outs  = rd16(dex + coff + 4);
                uint16_t tries = rd16(dex + coff + 6);
                size_t clen = (size_t)rd32(dex + coff + 12) * 2;
                if ((size_t)coff + 16 + clen > dlen) continue;
                uint8_t *code = dex + coff + 16;

                if (tries == 0 && clen == 102 && code[0] == 0x63 &&
                    memcmp(code + 20, "\x38\x00\x27\x00\x38\x02\x25\x00", 8) == 0 &&
                    code[56] == 0x12 && code[57] == 0x31) {
                    memset(code + 20, 0, 4);
                    edits++;
                } else if (tries == 0 && clen == 138 && code[0] == 0x54 && code[1] == 0x50 &&
                           memcmp(code + 4, "\x39\x00\x3c\x00", 4) == 0 &&
                           memcmp(code + 28, "\x12\x02\x12\x13\x38\x01\x1e\x00\x14\x01\xad\xde", 12) == 0) {
                    memcpy(code, "\x12\x10\x0f\x00\x00\x00\x00\x00", 8);
                    edits++;
                } else if (tries == 0 && clen == 238 &&
                           memcmp(code, "\x12\x00\x38\x06\x75\x00", 6) == 0 &&
                           memcmp(code + 10, "\x12\x12\x39\x01\x67\x00", 6) == 0) {
                    memcpy(code + 12, "\x0f\x02\x00\x00", 4);
                    edits++;
                } else if (sid_raw != 0xFFFFFFFFu && clen == 354 && tries <= 2 &&
                           code[266] == 0x07 && code[267] == 0x01 && code[268] == 0x1f && code[269] == 0x01 &&
                           code[306] == 0x0a && code[307] == 0x01 && code[328] == 0x07 && code[329] == 0x10 &&
                           dex_code_has_str(code, clen, sid_raw, 0)) {
                    uint16_t tid_t = rd16(code + 270), mid_c = rd16(code + 274), mid_ts = rd16(code + 282);
                    uint16_t fid_a = rd16(code + 298), mid_t1 = rd16(code + 318);
                    uint8_t rep[64] = {
                        0x20, 0x01, (uint8_t)tid_t, (uint8_t)(tid_t >> 8),
                        0x38, 0x01, 0x1e, 0x00,
                        0x07, 0x01,
                        0x1f, 0x01, (uint8_t)tid_t, (uint8_t)(tid_t >> 8),
                        0x6e, 0x10, (uint8_t)mid_c, (uint8_t)(mid_c >> 8), 0x01, 0x00,
                        0x0b, 0x01,
                        0x6e, 0x10, (uint8_t)mid_ts, (uint8_t)(mid_ts >> 8), 0x07, 0x00,
                        0x0b, 0x04,
                        0x31, 0x01, 0x01, 0x04,
                        0x38, 0x01, 0x0f, 0x00,
                        0x54, 0x61, (uint8_t)fid_a, (uint8_t)(fid_a >> 8),
                        0x71, 0x20, (uint8_t)mid_t1, (uint8_t)(mid_t1 >> 8), 0x71, 0x00,
                        0x0c, 0x01,
                        0x38, 0x01, 0x07, 0x00,
                        0x07, 0x10,
                        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
                    };
                    memcpy(code + 266, rep, sizeof(rep));
                    edits++;
                } else if (can_zlog && tries == 0 && regs == 16 && outs >= 3 && clen >= 900 && clen <= 1050) {
                    size_t p0 = 0, p1 = 0, p2 = 0;
                    if (dex_code_has_str(code, clen, sid_p0, &p0) &&
                        dex_code_has_str(code, clen, sid_p1, &p1) &&
                        dex_code_has_str(code, clen, sid_p2, &p2) &&
                        p0 >= 4 && p1 > p0 + 80 && p2 > p1 + 80) {
                        size_t b0s = p0 - 4, b0e = b0s;
                        while (b0e < clen && code[b0e] != 0x29) {
                            size_t st = dex_insn_step(code, clen, b0e);
                            if (!st) { b0e = clen; break; }
                            b0e += st;
                        }
                        size_t b1s = p1 - 4, b1e = b1s;
                        while (b1e < clen && code[b1e] != 0x28) {
                            size_t st = dex_insn_step(code, clen, b1e);
                            if (!st) { b1e = clen; break; }
                            b1e += st;
                        }
                        size_t b2s = p2 - 4, b2e = b2s;
                        uint8_t prev_op = 0;
                        while (b2e < clen) {
                            if (prev_op == 0x71 && code[b2e] == 0x54 && b2e >= b2s + 52) break;
                            size_t st = dex_insn_step(code, clen, b2e);
                            if (!st) { b2e = clen; break; }
                            prev_op = code[b2e];
                            b2e += st;
                        }
                        if (code[b0s] == 0x22 && code[b1s] == 0x22 && code[b2s] == 0x22 &&
                            b0e < clen && code[b0e] == 0x29 &&
                            b1e < clen && code[b1e] == 0x28 &&
                            b2e < clen && code[b2e] == 0x54 &&
                            b0e >= b0s + 52 && b1e >= b1s + 52 && b2e >= b2s + 52 &&
                            b1s > b0e && b2s > b1e &&
                            !dex_branch_inside(code, clen, b0s, b0e) &&
                            !dex_branch_inside(code, clen, b1s, b1e) &&
                            !dex_branch_inside(code, clen, b2s, b2e)) {
                            const uint8_t tr[52] = {
                                0x1a, 0x06, (uint8_t)sid_zm, (uint8_t)(sid_zm >> 8),
                                0x71, 0x10, (uint8_t)mid_fn, (uint8_t)(mid_fn >> 8), 0x06, 0x00,
                                0x0c, 0x06,
                                0x1a, 0x07, (uint8_t)sid_ap, (uint8_t)(sid_ap >> 8),
                                0x1c, 0x08, (uint8_t)tid_ob, (uint8_t)(tid_ob >> 8),
                                0x24, 0x30, (uint8_t)tid_ca, (uint8_t)(tid_ca >> 8), 0x88, 0x08,
                                0x0c, 0x08,
                                0x6e, 0x30, (uint8_t)mid_gm, (uint8_t)(mid_gm >> 8), 0x76, 0x08,
                                0x0c, 0x06,
                                0x24, 0x30, (uint8_t)tid_oa, (uint8_t)(tid_oa >> 8), 0xed, 0x0f,
                                0x0c, 0x07,
                                0x12, 0x08,
                                0x6e, 0x30, (uint8_t)mid_in, (uint8_t)(mid_in >> 8), 0x86, 0x07
                            };
                            memcpy(code + b0s, tr, 52);
                            memset(code + b0s + 52, 0, b0e - b0s - 52);
                            memcpy(code + b1s, tr, 52);
                            memset(code + b1s + 52, 0, b1e - b1s - 52);
                            memcpy(code + b2s, tr, 52);
                            memset(code + b2s + 52, 0, b2e - b2s - 52);
                            edits++;
                            if (out_zlog_hooked) *out_zlog_hooked = 1;
                        }
                    }
                } else if (clen >= 80 && clen <= 300) {
                    /* Unlock Video Log across all resolutions/fps: prevent resolution change from turning LOG off */
                    static const uint8_t sig_b[12] = {
                        0x13, 0x03, 0x1e, 0x08, 0x33, 0x32, 0x03, 0x00, 0x28, 0x05, 0x12, 0x02
                    };
                    size_t sb = find_bytes(code, clen, sig_b, 12, 0);
                    if (sb != (size_t)-1 && sb + 20 <= clen &&
                        code[sb + 12] == 0x71 && code[sb + 13] == 0x20 &&
                        code[sb + 16] == 0x20 && code[sb + 17] == 0x00 &&
                        code[sb + 18] == 0x0e && code[sb + 19] == 0x00) {
                        memset(code + sb + 12, 0, 6);
                        edits++;
                    }
                } else if (clen >= 1000) {
                    /* Unlock Video Log across 720p/1080p/60fps/4K: bypass ComponentConfigVideoQuality 4K30 lock */
                    static const uint8_t k800[2] = {0x00, 0x08};
                    for (size_t pos = 0; pos + 2 <= clen; ) {
                        size_t q = find_bytes(code, clen, k800, 2, pos);
                        if (q == (size_t)-1) break;
                        pos = q + 2;
                        if (q >= 18 && q + 32 <= clen) {
                            size_t b = q - 18;
                            uint16_t off = rd16(code + b + 2);
                            if (code[b] == 0x38 && (off == 0x1c || off == 0x1d) &&
                                code[b + 4] == 0x77 && code[b + 10] == 0x0a &&
                                code[b + 12] == 0x39 && rd16(code + b + 14) == 0x000e &&
                                code[b + 16] == 0x13 &&
                                code[b + 28] == 0x13 && rd16(code + b + 30) == 0x001e &&
                                code[b + 46] == 0x13 && rd16(code + b + 48) == 0x081e) {
                                code[b] = 0x28;
                                code[b + 1] = (uint8_t)off;
                                code[b + 2] = 0;
                                code[b + 3] = 0;
                                edits++;
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
    return edits;
}


/* Emit `Class.forName("ZoomManager").getMethod("apply", Object.class).invoke(null, v_arg)`.
 * Uses 5 scratch regs (r_cls, r_one, r_zero, r_arr, r_tmp), all < 16; v_arg < 16.
 * When use_sub != 0, loads sid_name ("mZoomManager") and calls String.substring(1) (+8 bytes -> 62B),
 * otherwise loads sid_name ("ZoomManager") directly (54B). */
static size_t write_zm_apply_refl(uint8_t *dst, uint8_t v_arg,
                                  uint8_t r_cls, uint8_t r_one, uint8_t r_zero, uint8_t r_arr, uint8_t r_tmp,
                                  uint16_t sid_name, int use_sub, uint16_t mid_sub,
                                  uint16_t mid_fn, uint16_t mid_gm, uint16_t mid_in,
                                  uint16_t sid_ap, uint16_t tid_ob, uint16_t tid_ca, uint16_t tid_oa) {
    size_t w = 0;
    /* const-string r_cls, sid_name */
    dst[w++] = 0x1a; dst[w++] = r_cls; wr16(dst + w, sid_name); w += 2;
    /* const/4 r_one, 1 */
    dst[w++] = 0x12; dst[w++] = (uint8_t)(0x10u | r_one);
    if (use_sub) {
        /* invoke-virtual {r_cls, r_one}, String.substring(I)String */
        dst[w++] = 0x6e; dst[w++] = 0x20; wr16(dst + w, mid_sub); w += 2;
        dst[w++] = (uint8_t)(r_cls | (r_one << 4)); dst[w++] = 0x00;
        /* move-result-object r_cls */
        dst[w++] = 0x0c; dst[w++] = r_cls;
    }
    /* invoke-static {r_cls}, Class.forName(String)Class */
    dst[w++] = 0x71; dst[w++] = 0x10; wr16(dst + w, mid_fn); w += 2;
    dst[w++] = r_cls; dst[w++] = 0x00;
    /* move-result-object r_cls */
    dst[w++] = 0x0c; dst[w++] = r_cls;
    /* const/4 r_zero, 0 */
    dst[w++] = 0x12; dst[w++] = r_zero;
    /* new-array r_arr, r_one, [Ljava/lang/Class; */
    dst[w++] = 0x23; dst[w++] = (uint8_t)(r_arr | (r_one << 4)); wr16(dst + w, tid_ca); w += 2;
    /* const-class r_tmp, Ljava/lang/Object; */
    dst[w++] = 0x1c; dst[w++] = r_tmp; wr16(dst + w, tid_ob); w += 2;
    /* aput-object r_tmp, r_arr[r_zero] */
    dst[w++] = 0x4d; dst[w++] = r_tmp; dst[w++] = r_arr; dst[w++] = r_zero;
    /* const-string r_tmp, "apply" */
    dst[w++] = 0x1a; dst[w++] = r_tmp; wr16(dst + w, sid_ap); w += 2;
    /* invoke-virtual {r_cls, r_tmp, r_arr}, Class.getMethod(String, Class[])Method */
    dst[w++] = 0x6e; dst[w++] = 0x30; wr16(dst + w, mid_gm); w += 2;
    dst[w++] = (uint8_t)(r_cls | (r_tmp << 4)); dst[w++] = r_arr;
    /* move-result-object r_cls */
    dst[w++] = 0x0c; dst[w++] = r_cls;
    /* new-array r_arr, r_one, [Ljava/lang/Object; */
    dst[w++] = 0x23; dst[w++] = (uint8_t)(r_arr | (r_one << 4)); wr16(dst + w, tid_oa); w += 2;
    /* aput-object v_arg, r_arr[r_zero] */
    dst[w++] = 0x4d; dst[w++] = v_arg; dst[w++] = r_arr; dst[w++] = r_zero;
    /* invoke-virtual {r_cls, r_zero, r_arr}, Method.invoke(Object, Object[])Object */
    dst[w++] = 0x6e; dst[w++] = 0x30; wr16(dst + w, mid_in); w += 2;
    dst[w++] = (uint8_t)(r_cls | (r_zero << 4)); dst[w++] = r_arr;
    return w;
}

/* Universal ProGuard-independent Open Gate 4:3 DEX patches:
 *   A. ExtraAdapter.<init>       -> ZoomManager.apply(this) (Open Gate top-menu button in Video & Pro Video)
 *   B. UserRecordSetting         -> ZoomManager.apply(this) (Open Gate 4:3 profile in Video & Pro Video LOG)
 *   C. PaintConditionUtil        -> 30B WYSIWYG 4:3 viewfinder when System.getProperty("4x3") != null
 *   D. CameraCapabilities.<init> -> 12B NOP bypassing MIUI-only gate before getAllVendorKeys (OOS16) */
static int apply_opengate_patches(uint8_t *dex, size_t dlen, int *out_zm_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t tid_ea    = dex_find_type_id(dex, dlen, &dv, "Lcom/android/camera/fragment/top/ExtraAdapter;");
    uint32_t sid_ivs   = dex_find_str_id(dex, dlen, &dv, "initVideoSize: cameraCapabilities is null");
    uint32_t sid_pcu   = dex_find_str_id(dex, dlen, &dv, "PaintConditionUtil");
    uint32_t sid_4x3   = dex_find_str_id(dex, dlen, &dv, "4x3");
    uint32_t mid_gp    = (sid_pcu != 0xFFFFFFFFu && sid_4x3 != 0xFFFFFFFFu)
                         ? dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/System;", "getProperty", "LL")
                         : 0xFFFFFFFFu;
    uint32_t mid_gavk  = dex_find_meth_id_shorty(dex, dlen, &dv,
                             "Landroid/hardware/camera2/impl/CameraMetadataNative;", "getAllVendorKeys", "LL");

    if (tid_ea == 0xFFFFFFFFu && sid_ivs == 0xFFFFFFFFu && mid_gp == 0xFFFFFFFFu &&
        mid_gavk == 0xFFFFFFFFu) {
        return 0;
    }

    /* Reflection IDs for patches A & B */
    uint32_t sid_zm = 0xFFFFFFFFu, sid_mzm = 0xFFFFFFFFu, sid_ap = 0xFFFFFFFFu;
    uint32_t mid_fn = 0xFFFFFFFFu, mid_gm = 0xFFFFFFFFu, mid_in = 0xFFFFFFFFu, mid_sub = 0xFFFFFFFFu;
    uint32_t tid_ob = 0xFFFFFFFFu, tid_ca = 0xFFFFFFFFu, tid_oa = 0xFFFFFFFFu;
    int can_refl = 0;
    if (tid_ea != 0xFFFFFFFFu || sid_ivs != 0xFFFFFFFFu) {
        sid_zm  = dex_find_str_id(dex, dlen, &dv, "ZoomManager");
        sid_mzm = dex_find_str_id(dex, dlen, &dv, "mZoomManager");
        sid_ap  = dex_find_str_id(dex, dlen, &dv, "apply");
        mid_fn  = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Class;", "forName", "LL");
        mid_gm  = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Class;", "getMethod", "LLL");
        mid_in  = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/reflect/Method;", "invoke", "LLL");
        mid_sub = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/String;", "substring", "LI");
        tid_ob  = dex_find_type_id(dex, dlen, &dv, "Ljava/lang/Object;");
        tid_ca  = dex_find_type_id(dex, dlen, &dv, "[Ljava/lang/Class;");
        tid_oa  = dex_find_type_id(dex, dlen, &dv, "[Ljava/lang/Object;");
        can_refl = (sid_ap < 0x10000u && mid_fn < 0x10000u && mid_gm < 0x10000u && mid_in < 0x10000u &&
                    tid_ob < 0x10000u && tid_ca < 0x10000u && tid_oa < 0x10000u &&
                    (sid_zm < 0x10000u || (sid_mzm < 0x10000u && mid_sub < 0x10000u)));
    }

    int edits = 0;

    for (uint32_t ci = 0; ci < dv.cls_sz; ci++) {
        size_t cd_off_pos = (size_t)dv.cls_off + (size_t)ci * 32;
        if (cd_off_pos + 32 > dlen) break;
        uint32_t cidx = rd32(dex + cd_off_pos);
        uint32_t cd_off = rd32(dex + cd_off_pos + 24);
        if (cd_off == 0 || cd_off >= dlen) continue;
        size_t p = cd_off;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        for (int pass = 0; pass < 2; pass++) {
            uint32_t cnt = (pass == 0) ? dm : vm, midx = 0;
            for (uint32_t k = 0; k < cnt; k++) {
                midx += read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t coff = read_uleb128(dex, dlen, &p);
                if (!coff || (size_t)coff + 16 > dlen) continue;
                uint16_t regs = rd16(dex + coff), ins = rd16(dex + coff + 2);
                uint16_t outs = rd16(dex + coff + 4), tries = rd16(dex + coff + 6);
                size_t clen = (size_t)rd32(dex + coff + 12) * 2;
                if ((size_t)coff + 16 + clen > dlen) continue;
                uint8_t *code = dex + coff + 16;

                /* Patch A: ExtraAdapter.<init> -> ZoomManager.apply(this) */
                if (can_refl && cidx == tid_ea && tries == 0 && regs >= 6 && ins >= 1 && (regs - ins) == 1 &&
                    outs >= 3 && clen >= 80 && code[clen - 2] == 0x0e && code[clen - 1] == 0x00) {
                    size_t mnl = 0;
                    const uint8_t *mn = dex_method_name_str(dex, dlen, &dv, midx, &mnl);
                    if (mn && mnl == 6 && memcmp(mn, "<init>", 6) == 0) {
                        size_t i = 0;
                        while (i + 12 <= clen - 2) {
                            size_t st = dex_insn_step(code, clen, i);
                            if (!st) break;
                            if (i + 160 >= clen && st == 6 && code[i] == 0x71 && code[i + 1] == 0x00 &&
                                code[i + 4] == 0x00 && code[i + 5] == 0x00 &&
                                code[i + 6] == 0x0a && code[i + 7] == 0x05 &&
                                (code[i + 8] == 0x38 || code[i + 8] == 0x39) && code[i + 9] == 0x05) {
                                size_t avail = (clen - 2) - i;
                                int use_sub = (sid_zm >= 0x10000u);
                                size_t need = use_sub ? 62u : 54u;
                                if (avail >= need && !dex_branch_inside(code, clen, i, clen - 2)) {
                                    size_t w = write_zm_apply_refl(
                                        code + i, 1, 0, 2, 3, 4, 5,
                                        (uint16_t)(use_sub ? sid_mzm : sid_zm), use_sub, (uint16_t)mid_sub,
                                        (uint16_t)mid_fn, (uint16_t)mid_gm, (uint16_t)mid_in,
                                        (uint16_t)sid_ap, (uint16_t)tid_ob, (uint16_t)tid_ca, (uint16_t)tid_oa);
                                    memset(code + i + w, 0, avail - w);
                                    edits++;
                                    if (out_zm_hooked) *out_zm_hooked = 1;
                                }
                                break;
                            }
                            i += st;
                        }
                    }
                }

                /* Patch B: UserRecordSetting initVideoSize -> ZoomManager.apply(this) */
                if (can_refl && sid_ivs != 0xFFFFFFFFu && sid_zm < 0x10000u && tries == 0 && regs >= 10 && outs >= 3) {
                    size_t p_ivs = 0;
                    if (dex_code_has_str(code, clen, sid_ivs, &p_ivs) && p_ivs >= 32 && p_ivs + 26 <= clen) {
                        size_t p_start = p_ivs - 32;
                        if (code[p_start] == 0x54 && code[p_start + 4] == 0x52 && code[p_start + 8] == 0x52 &&
                            code[p_start + 12] == 0x71 && code[p_start + 13] == 0x00 &&
                            code[p_ivs - 4] == 0x39 && rd16(code + p_ivs - 2) == 0x000d) {
                            /* Locate `move/from16 vX, v20; goto +0x20` right after Log.d */
                            size_t q = p_ivs;
                            while (q + 6 <= clen && q < p_ivs + 32) {
                                size_t st = dex_insn_step(code, clen, q);
                                if (!st) break;
                                if (st == 4 && code[q] == 0x02 && code[q + 4] == 0x28 && code[q + 5] == 0x20) {
                                    size_t p_end = (q + 4) + 0x20u * 2u;
                                    if (p_end <= clen && p_end >= p_start + 58 &&
                                        !dex_branch_inside(code, clen, p_start, p_end)) {
                                        uint8_t mv[4];
                                        memcpy(mv, code + q, 4);
                                        size_t w = write_zm_apply_refl(
                                            code + p_start, 0, 4, 5, 6, 7, 8,
                                            (uint16_t)sid_zm, 0, 0,
                                            (uint16_t)mid_fn, (uint16_t)mid_gm, (uint16_t)mid_in,
                                            (uint16_t)sid_ap, (uint16_t)tid_ob, (uint16_t)tid_ca, (uint16_t)tid_oa);
                                        memcpy(code + p_start + w, mv, 4);
                                        w += 4;
                                        memset(code + p_start + w, 0, (p_end - p_start) - w);
                                        edits++;
                                        if (out_zm_hooked) *out_zm_hooked = 1;
                                    }
                                    break;
                                }
                                q += st;
                            }
                        }
                    }
                }

                /* Patch C: PaintConditionUtil 30B WYSIWYG 4:3 viewfinder */
                if (mid_gp < 0x10000u && regs == 16 && dex_meth_shorty_eq(dex, dlen, &dv, midx, "III")) {
                    size_t p_pcu = 0;
                    if (dex_code_has_str(code, clen, sid_4x3, 0) &&
                        dex_code_has_str(code, clen, sid_pcu, &p_pcu) &&
                        p_pcu >= 20 && p_pcu + 12 <= clen &&
                        code[p_pcu] == 0x1a && code[p_pcu + 1] == 0x00 &&
                        code[p_pcu + 4] == 0x71 && code[p_pcu + 5] == 0x30 &&
                        code[p_pcu + 10] == 0x0f && code[p_pcu + 11] == 0x06 &&
                        code[p_pcu - 20] == 0x1a && code[p_pcu - 19] == 0x0f &&
                        !dex_branch_inside(code, clen, p_pcu - 20, p_pcu + 10)) {
                        const uint8_t pcu_rep[30] = {
                            0x13, 0x00, 0xa2, 0x00, /* const/16 v0, 162 */
                            0x32, 0x0e, 0x06, 0x00, /* if-eq v14, v0, +6 */
                            0x13, 0x00, 0xb4, 0x00, /* const/16 v0, 180 */
                            0x33, 0x0e, 0x09, 0x00, /* if-ne v14, v0, +9 -> return v6 */
                            0x71, 0x10, (uint8_t)mid_gp, (uint8_t)(mid_gp >> 8), 0x02, 0x00, /* System.getProperty(v2) */
                            0x0c, 0x00,             /* move-result-object v0 */
                            0x38, 0x00, 0x03, 0x00, /* if-eqz v0, +3 -> return v6 */
                            0x12, 0x06              /* const/4 v6, 0 */
                        };
                        memcpy(code + p_pcu - 20, pcu_rep, 30);
                        edits++;
                    }
                }

                /* Patch D: CameraCapabilities.<init> 12B NOP before getAllVendorKeys (OOS16 MIUI gate) */
                if (mid_gavk != 0xFFFFFFFFu) {
                    size_t p_gv = 0;
                    if (dex_code_has_invoke(code, clen, mid_gavk, &p_gv) && p_gv >= 24) {
                        size_t i = 0;
                        while (i + 14 <= p_gv) {
                            size_t st = dex_insn_step(code, clen, i);
                            if (!st) break;
                            if (i + 36 >= p_gv && st == 6 && code[i] == 0x71 && code[i + 1] == 0x00 &&
                                code[i + 4] == 0x00 && code[i + 5] == 0x00 &&
                                code[i + 6] == 0x0a && code[i + 8] == 0x38 &&
                                code[i + 9] == code[i + 7] && rd16(code + i + 10) == 0x002a &&
                                code[i + 12] == 0x62 && code[i + 13] == code[i + 7]) {
                                memset(code + i, 0, 12);
                                edits++;
                                break;
                            }
                            i += st;
                        }
                    }
                }
            }
        }
    }

    return edits;
}


/* ProGuard-independent dynamic DEX patcher (HyperOS 4, Universal Leica & native MiuiCam).
 * Preserves native AlgoUp / LocalParallel while fixing SAT roleId, VideoSAT/PhotoSAT,
 * ZoomManager smoother trampoline, ZoomRatioToggleView AnimatorSet, Garnet quick-zoom buttons,
 * anti-oversharpening, 0.6x UW LDC, and thermally balanced video bitrates. */
static int apply_dex_dynamic(uint8_t *dex, size_t dlen, int *out_sat_anchors, int *out_smoother_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;
    int edits = 0;

    uint32_t sid_getsat  = dex_find_str_id(dex, dlen, &dv, "Warning: getSATCameraId(): #init() failed.");
    uint32_t sid_hassat  = dex_find_str_id(dex, dlen, &dv, "Warning: hasSATCamera(): #init() failed.");
    uint32_t sid_vsatdbg = dex_find_str_id(dex, dlen, &dv, "supportVideoSAT: debug prop force true");
    uint32_t sid_satldc  = dex_find_str_id(dex, dlen, &dv, "setSATUltraWideLDC: ");
    uint32_t sid_zm_upd  = dex_find_str_id(dex, dlen, &dv, "onZoomingActionUpdate(): changed from ");
    uint32_t sid_zm_cls  = (sid_zm_upd != 0xFFFFFFFFu) ? dex_find_str_id(dex, dlen, &dv, "ZoomManager") : 0xFFFFFFFFu;
    uint32_t sid_apply   = (sid_zm_upd != 0xFFFFFFFFu) ? dex_find_str_id(dex, dlen, &dv, "apply") : 0xFFFFFFFFu;
    uint32_t tid_obj     = (sid_zm_upd != 0xFFFFFFFFu) ? dex_find_type_id(dex, dlen, &dv, "Ljava/lang/Object;") : 0xFFFFFFFFu;
    uint32_t tid_cls_arr = (sid_zm_upd != 0xFFFFFFFFu) ? dex_find_type_id(dex, dlen, &dv, "[Ljava/lang/Class;") : 0xFFFFFFFFu;
    uint32_t tid_obj_arr = (sid_zm_upd != 0xFFFFFFFFu) ? dex_find_type_id(dex, dlen, &dv, "[Ljava/lang/Object;") : 0xFFFFFFFFu;
    uint32_t mid_forName = (sid_zm_upd != 0xFFFFFFFFu) ? dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Class;", "forName", "LL") : 0xFFFFFFFFu;
    uint32_t mid_getMeth = (sid_zm_upd != 0xFFFFFFFFu) ? dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Class;", "getMethod", "LLL") : 0xFFFFFFFFu;
    uint32_t mid_invoke  = (sid_zm_upd != 0xFFFFFFFFu) ? dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/reflect/Method;", "invoke", "LLL") : 0xFFFFFFFFu;
    uint32_t mid_fValOf  = (sid_zm_upd != 0xFFFFFFFFu) ? dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Float;", "valueOf", "LF") : 0xFFFFFFFFu;
    uint32_t mid_iValOf  = (sid_zm_upd != 0xFFFFFFFFu) ? dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Integer;", "valueOf", "LI") : 0xFFFFFFFFu;
    int can_hook_zm = (sid_zm_upd != 0xFFFFFFFFu && sid_zm_cls < 0x10000u && sid_apply < 0x10000u &&
                       tid_obj < 0x10000u && tid_cls_arr < 0x10000u && tid_obj_arr < 0x10000u &&
                       mid_forName < 0x10000u && mid_getMeth < 0x10000u && mid_invoke < 0x10000u &&
                       mid_fValOf < 0x10000u && mid_iValOf < 0x10000u);

    uint32_t mid_uwldc   = dex_find_meth_id(dex, dlen, &dv, "Lcom/android/camera2/compat/MiCameraCompatBaseImpl;", "applyUltraWideLDC");

    uint32_t sharp_def_mid = 0xFFFFFFFFu, sat_cls_idx = 0xFFFFFFFFu;
    uint16_t sat_dbg_fld = 0;
    uint8_t  have_sat_dbg = 0;
    uint32_t h0_coff = 0;
    int h0_cnt = 0;

    /* Pass 1: single-method string/API patches & capture cross-method anchors */
    for (uint32_t i = 0; i < dv.cls_sz; i++) {
        size_t co = (size_t)dv.cls_off + (size_t)i * 32;
        if (co + 32 > dlen) break;
        uint32_t cidx = rd32(dex + co), cdata = rd32(dex + co + 24);
        if (!cdata || (size_t)dv.type_off + (size_t)cidx * 4 + 4 > dlen) continue;
        uint32_t csidx = rd32(dex + dv.type_off + (size_t)cidx * 4);
        int is_cam2mod = dex_str_eq(dex, dlen, &dv, csidx, "Lcom/android/camera/module/Camera2Module;");
        int is_basemod = dex_str_eq(dex, dlen, &dv, csidx, "Lcom/android/camera/module/BaseModule;");
        int is_zrtview = dex_str_eq(dex, dlen, &dv, csidx, "Lcom/android/camera/ui/zoom/ZoomRatioToggleView;");
        int is_dualadj = dex_str_eq(dex, dlen, &dv, csidx, "Lcom/android/camera/fragment/dual/FragmentDualCameraAdjust;");
        int is_garnet  = dex_is_xor_device_cls(dex, dlen, &dv, csidx, "com.mi.device.Garnet");

        size_t p = cdata;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        for (int grp = 0; grp < 2; grp++) {
            uint32_t cnt = (grp == 0) ? dm : vm, midx = 0;
            for (uint32_t k = 0; k < cnt; k++) {
                midx += read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t coff = read_uleb128(dex, dlen, &p);
                if (!coff || (size_t)coff + 16 > dlen) continue;
                uint16_t regs  = rd16(dex + coff + 0);
                uint16_t ins   = rd16(dex + coff + 2);
                uint16_t outs  = rd16(dex + coff + 4);
                uint16_t tries = rd16(dex + coff + 6);
                size_t clen = (size_t)rd32(dex + coff + 12) * 2;
                if ((size_t)coff + 16 + clen > dlen) continue;
                uint8_t *code = dex + coff + 16;

                /* 1. getSATCameraId(): roleId 60 (0x3c) -> 62 (0x3e) */
                if (sid_getsat != 0xFFFFFFFFu && clen <= 256 && dex_code_has_str(code, clen, sid_getsat, 0)) {
                    for (size_t j = 0; j + 10 <= clen; j += 2) {
                        if (code[j] == 0x13 && code[j + 2] == 0x3c && code[j + 3] == 0x00 &&
                            code[j + 4] == 0x6e && code[j + 5] == 0x30) {
                            code[j + 2] = 0x3e;
                            edits++; (*out_sat_anchors)++; break;
                        }
                    }
                }
                /* 2. hasSATCamera(): roleId 60 (0x3c) -> 62 (0x3e) */
                if (sid_hassat != 0xFFFFFFFFu && clen <= 256 && dex_code_has_str(code, clen, sid_hassat, 0)) {
                    for (size_t j = 0; j + 10 <= clen; j += 2) {
                        if (code[j] == 0x13 && code[j + 2] == 0x3c && code[j + 3] == 0x00 &&
                            code[j + 4] == 0x6e && code[j + 5] == 0x20) {
                            code[j + 2] = 0x3e;
                            edits++; (*out_sat_anchors)++; break;
                        }
                    }
                }
                /* 3. DataItemFeature.isSupportVideoSAT() -> true */
                if (sid_vsatdbg != 0xFFFFFFFFu && clen >= 24 && clen <= 120 &&
                    code[0] == 0x60 && code[1] == 0x00 && dex_code_has_str(code, clen, sid_vsatdbg, 0)) {
                    sat_cls_idx = i;
                    sat_dbg_fld = rd16(code + 2);
                    have_sat_dbg = 1;
                    code[0] = 0x12; code[1] = 0x10; code[2] = 0x0f; code[3] = 0x00;
                    edits++; (*out_sat_anchors)++;
                }
                /* 7a. Camera2Module.updateSharpness -> capture default sharpness static callee */
                if (is_cam2mod && clen >= 24 && clen <= 80 && (size_t)dv.meth_off + (size_t)midx * 8 + 8 <= dlen) {
                    uint32_t mnidx = rd32(dex + dv.meth_off + (size_t)midx * 8 + 4);
                    if (dex_str_eq(dex, dlen, &dv, mnidx, "updateSharpness")) {
                        size_t j = 0;
                        while (j < clen) {
                            size_t st = dex_insn_step(code, clen, j);
                            if (st == 0 || j + st > clen) break;
                            if (code[j] == 0x71 && code[j + 1] == 0x10 && st == 6) {
                                sharp_def_mid = rd16(code + j + 2); break;
                            }
                            j += st;
                        }
                    }
                }
                /* 9a. Candidate applyUltraWideLDC wrapper (len == 54) */
                if (mid_uwldc != 0xFFFFFFFFu && clen == 54 &&
                    code[28] == 0x0a && code[30] == 0x38 && code[29] == code[31] &&
                    code[32] == 0x0b && code[33] == 0x00 && dex_code_has_invoke(code, clen, mid_uwldc, 0)) {
                    h0_coff = coff; h0_cnt++;
                }
                /* 10. BaseModule.updateUltraWideLDC: bypass B0 check before setSATUltraWideLDC */
                if (is_basemod && sid_satldc != 0xFFFFFFFFu && (size_t)dv.meth_off + (size_t)midx * 8 + 8 <= dlen) {
                    uint32_t mnidx = rd32(dex + dv.meth_off + (size_t)midx * 8 + 4);
                    size_t spos = 0;
                    if (dex_str_eq(dex, dlen, &dv, mnidx, "updateUltraWideLDC") &&
                        dex_code_has_str(code, clen, sid_satldc, &spos) && spos >= 24) {
                        size_t lo = (spos > 64) ? (spos - 64) : 0;
                        for (size_t j = spos - 6; j >= lo; j -= 2) {
                            if (code[j] == 0x0a && code[j + 1] == 0x00 &&
                                code[j + 2] == 0x38 && code[j + 3] == 0x00 && code[j + 5] == 0x00) {
                                memset(code + j + 2, 0, 4);
                                edits++; break;
                            }
                            if (j < lo + 2) break;
                        }
                    }
                }
                /* 13. Universal ZoomManager (FI)Z smoother trampoline (replaces 90B Log.d block) */
                if (can_hook_zm && tries == 0 && ins == 3 && outs >= 3 && regs >= 6 && regs <= 255 &&
                    clen >= 200 && dex_meth_shorty_eq(dex, dlen, &dv, midx, "ZFI") &&
                    dex_code_has_str(code, clen, sid_zm_upd, 0) &&
                    code[0] == 0x08 && code[1] == 0x00 && code[2] == (uint8_t)(regs - 3) && code[3] == 0x00 &&
                    code[4] == 0x02 && code[5] == 0x01 && code[6] == (uint8_t)(regs - 1) && code[7] == 0x00) {
                    uint8_t p1_reg = (uint8_t)(regs - 2);
                    for (size_t j = 20; j + 90 <= clen && j <= 140; j += 2) {
                        if (code[j] == 0x22 && code[j + 4] == 0x1a && code[j + 8] == 0x70 && code[j + 9] == 0x20 &&
                            code[j + 14] == 0x02 && code[j + 16] == p1_reg && code[j + 17] == 0x00 &&
                            code[j + 24] == 0x1a && code[j + 80] == 0x1a &&
                            rd16(code + j + 82) == (uint16_t)sid_zm_cls &&
                            code[j + 84] == 0x71 && code[j + 85] == 0x30) {
                            uint8_t vA = code[j + 1], vB = code[j + 5], vC = code[j + 25], vD = code[j + 81];
                            if (code[j + 15] == vB &&
                                vA >= 2 && vA < 16 && vB >= 2 && vB < 16 && vC >= 2 && vC < 16 && vD >= 2 && vD < 16 &&
                                vA != vB && vA != vC && vA != vD && vB != vC && vB != vD && vC != vD) {
                                uint8_t tr[82] = {
                                    0x1a, vD, (uint8_t)sid_zm_cls, (uint8_t)(sid_zm_cls >> 8),
                                    0x71, 0x10, (uint8_t)mid_forName, (uint8_t)(mid_forName >> 8), vD, 0x00,
                                    0x0c, vA,
                                    0x1a, vB, (uint8_t)sid_apply, (uint8_t)(sid_apply >> 8),
                                    0x1c, vC, (uint8_t)tid_obj, (uint8_t)(tid_obj >> 8),
                                    0x24, 0x30, (uint8_t)tid_cls_arr, (uint8_t)(tid_cls_arr >> 8),
                                    (uint8_t)(vC | (vC << 4)), vC,
                                    0x0c, vC,
                                    0x6e, 0x30, (uint8_t)mid_getMeth, (uint8_t)(mid_getMeth >> 8),
                                    (uint8_t)(vA | (vB << 4)), vC,
                                    0x0c, vA,
                                    0x77, 0x01, (uint8_t)mid_fValOf, (uint8_t)(mid_fValOf >> 8), p1_reg, 0x00,
                                    0x0c, vB,
                                    0x71, 0x10, (uint8_t)mid_iValOf, (uint8_t)(mid_iValOf >> 8), 0x01, 0x00,
                                    0x0c, vC,
                                    0x24, 0x30, (uint8_t)tid_obj_arr, (uint8_t)(tid_obj_arr >> 8),
                                    (uint8_t)(0x00u | (vB << 4)), vC,
                                    0x0c, vB,
                                    0x12, vC,
                                    0x6e, 0x30, (uint8_t)mid_invoke, (uint8_t)(mid_invoke >> 8),
                                    (uint8_t)(vA | (vC << 4)), vB,
                                    0x0c, vA,
                                    0x38, vA, 0x04, 0x00,             /* if-eqz vA, +4 (to byte 78) */
                                    0x12, (uint8_t)(0x10u | vA),      /* const/4 vA, #1 */
                                    0x0f, vA,                         /* return vA */
                                    0x02, vB, p1_reg, 0x00            /* restore float p1 into vB for fallthrough */
                                };
                                memcpy(code + j, tr, sizeof(tr));
                                memset(code + j + sizeof(tr), 0, 90 - sizeof(tr));
                                edits++;
                                if (out_smoother_hooked) *out_smoother_hooked = 1;
                                break;
                            }
                        }
                    }
                }
                /* 14. Universal ZoomRatioToggleView AnimatorSet.setDuration 400L -> 0L */
                if (is_zrtview && clen >= 16) {
                    for (size_t j = 0; j + 12 <= clen; j += 2) {
                        if (code[j] == 0x16 && code[j + 2] == 0x90 && code[j + 3] == 0x01 &&
                            code[j + 4] == 0x6e && code[j + 5] == 0x30 &&
                            code[j + 10] == 0x0e && code[j + 11] == 0x00) {
                            code[j + 2] = 0x00; code[j + 3] = 0x00;
                            edits++; break;
                        }
                    }
                }
                /* 15. Universal com.mi.device.Garnet 5 zoom buttons [0.6x, 1x, 2x, 5x, 10x] */
                if (is_garnet && tries == 0 && regs >= 6 && clen == 116 &&
                    code[0] == 0x22 && code[1] == 0x05 && code[4] == 0x70 && code[5] == 0x10 &&
                    code[10] == 0x14 && code[11] == 0x00 &&
                    code[12] == 0x9a && code[13] == 0x99 && code[14] == 0x19 && code[15] == 0x3f &&
                    code[16] == 0x71 && code[17] == 0x10 &&
                    code[60] == 0x24 && code[61] == 0x40 &&
                    code[68] == 0x13 && code[69] == 0x04 && code[70] == 0xa3 && code[71] == 0x00 &&
                    code[72] == 0x6e && code[73] == 0x30) {
                    uint16_t tid_sp = rd16(code + 2), mid_spi = rd16(code + 6);
                    uint16_t mid_fv = rd16(code + 18), tid_fa = rd16(code + 62), mid_spp = rd16(code + 74);
                    uint8_t btns[104] = {
                        0x22, 0x05, (uint8_t)tid_sp,  (uint8_t)(tid_sp >> 8),
                        0x70, 0x10, (uint8_t)mid_spi, (uint8_t)(mid_spi >> 8), 0x05, 0x00,
                        0x14, 0x00, 0x9a, 0x99, 0x19, 0x3f,
                        0x71, 0x10, (uint8_t)mid_fv,  (uint8_t)(mid_fv >> 8), 0x00, 0x00, 0x0c, 0x00,
                        0x15, 0x01, 0x80, 0x3f,
                        0x71, 0x10, (uint8_t)mid_fv,  (uint8_t)(mid_fv >> 8), 0x01, 0x00, 0x0c, 0x01,
                        0x15, 0x02, 0x00, 0x40,
                        0x71, 0x10, (uint8_t)mid_fv,  (uint8_t)(mid_fv >> 8), 0x02, 0x00, 0x0c, 0x02,
                        0x15, 0x03, 0xa0, 0x40,
                        0x71, 0x10, (uint8_t)mid_fv,  (uint8_t)(mid_fv >> 8), 0x03, 0x00, 0x0c, 0x03,
                        0x15, 0x04, 0x20, 0x41,
                        0x71, 0x10, (uint8_t)mid_fv,  (uint8_t)(mid_fv >> 8), 0x04, 0x00, 0x0c, 0x04,
                        0x24, 0x54, (uint8_t)tid_fa,  (uint8_t)(tid_fa >> 8), 0x10, 0x32, 0x0c, 0x00,
                        0x13, 0x01, 0xa3, 0x00,
                        0x6e, 0x30, (uint8_t)mid_spp, (uint8_t)(mid_spp >> 8), 0x15, 0x00,
                        0x13, 0x01, 0xa2, 0x00,
                        0x6e, 0x30, (uint8_t)mid_spp, (uint8_t)(mid_spp >> 8), 0x15, 0x00,
                        0x11, 0x05, 0x00, 0x00
                    };
                    memcpy(code, btns, sizeof(btns));
                    memset(code + sizeof(btns), 0, clen - sizeof(btns));
                    edits++;
                }
                /* 16. Universal FragmentDualCameraAdjust.provideAnimateElement (100ms/150ms -> 500ms) */
                if (is_dualadj && (size_t)dv.meth_off + (size_t)midx * 8 + 8 <= dlen) {
                    uint32_t mnidx = rd32(dex + dv.meth_off + (size_t)midx * 8 + 4);
                    if (dex_str_eq(dex, dlen, &dv, mnidx, "provideAnimateElement")) {
                        size_t j = 0;
                        while (j < clen) {
                            size_t st = dex_insn_step(code, clen, j);
                            if (st == 0 || j + st > clen) break;
                            if (code[j] == 0x16 && st == 4 &&
                                ((code[j + 2] == 0x64 && code[j + 3] == 0x00) ||
                                 (code[j + 2] == 0x96 && code[j + 3] == 0x00))) {
                                code[j + 2] = 0xf4; code[j + 3] = 0x01;
                                edits++;
                            }
                            j += st;
                        }
                    }
                }
            }
        }
    }

    /* Commit unique single-candidate wrapper (9: applyUltraWideLDC) */
    if (h0_cnt == 1) {
        memset(dex + h0_coff + 16 + 30, 0, 4);
        edits++;
    }

    /* Pass 2: cross-method patches (4. isSupportSAT & 7b. default sharpness callee) */
    if (have_sat_dbg && sat_cls_idx < dv.cls_sz) {
        size_t co = (size_t)dv.cls_off + (size_t)sat_cls_idx * 32;
        size_t p = rd32(dex + co + 24);
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        uint32_t sat_coff = 0;
        int sat_cnt = 0;
        for (int grp = 0; grp < 2; grp++) {
            uint32_t cnt = (grp == 0) ? dm : vm;
            for (uint32_t k = 0; k < cnt; k++) {
                read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t coff = read_uleb128(dex, dlen, &p);
                if (!coff || (size_t)coff + 16 > dlen) continue;
                size_t clen = (size_t)rd32(dex + coff + 12) * 2;
                if (clen == 34 && (size_t)coff + 16 + clen <= dlen) {
                    const uint8_t *code = dex + coff + 16;
                    if (code[0] == 0x54 && code[4] == 0x6e && code[16] == 0x60 && code[17] == 0x01 &&
                        rd16(code + 18) == sat_dbg_fld) {
                        sat_coff = coff; sat_cnt++;
                    }
                }
            }
        }
        if (sat_cnt == 1) {
            uint8_t *code = dex + sat_coff + 16;
            code[0] = 0x12; code[1] = 0x10; code[2] = 0x0f; code[3] = 0x00;
            edits++; (*out_sat_anchors)++;
        }
    }

    if (sharp_def_mid != 0xFFFFFFFFu) {
        for (uint32_t i = 0; i < dv.cls_sz; i++) {
            size_t co = (size_t)dv.cls_off + (size_t)i * 32;
            if (co + 32 > dlen) break;
            uint32_t cdata = rd32(dex + co + 24);
            if (!cdata) continue;
            size_t p = cdata;
            uint32_t dm = 0, vm = 0;
            dex_skip_fields(dex, dlen, &p, &dm, &vm);
            for (int grp = 0; grp < 2; grp++) {
                uint32_t cnt = (grp == 0) ? dm : vm, midx = 0;
                for (uint32_t k = 0; k < cnt; k++) {
                    midx += read_uleb128(dex, dlen, &p);
                    read_uleb128(dex, dlen, &p);
                    uint32_t coff = read_uleb128(dex, dlen, &p);
                    if (midx == sharp_def_mid && coff && (size_t)coff + 32 <= dlen) {
                        uint8_t *code = dex + coff + 16;
                        if (code[0] == 0x12 && code[1] == 0x10 && code[2] == 0x71 && code[3] == 0x10 &&
                            code[8] == 0x0c && code[9] == 0x01 && code[10] == 0x39 && code[11] == 0x04 &&
                            code[14] == 0x0f && code[15] == 0x00) {
                            static const uint8_t zret[8] = {0x12, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00};
                            memcpy(code, zret, sizeof(zret));
                            edits++;
                        }
                    }
                }
            }
        }
    }

    /* 5 & 6. Universal VideoSAT maxZoom 12.0f->10.0f & ~500ms spline timing (Common) */
    edits += apply_pat_rules(dex, dlen, &DEX_PAT_RULES[DEX_DYNAMIC_COMMON_IDX], DEX_DYNAMIC_COMMON_CNT);
    /* 7. Unlock SAT UltraWide LDC (applySATUltraWideLDC B0 gate bypass) */
    edits += apply_sat_uw_ldc_bypass(dex, dlen);
    /* 8. Keep Photo SAT OIS enabled above 1.0x zoom */
    edits += apply_sat_ois_zoom_fix(dex, dlen);
    /* 16. Unlock Pro RAW Photo & 8-bit Rec.709 Video Log */
    edits += apply_raw_log_patches(dex, dlen, out_smoother_hooked);
    /* 17. Open Gate 4:3 (Video & Pro Video LOG) */
    edits += apply_opengate_patches(dex, dlen, out_smoother_hooked);
    /* 18. Smart Bitrate passthrough (SDR vs LOG) + Optional 24fps Cinema Cadence */
    edits += apply_bitrate_and_24fps_patches(dex, dlen);
    /* 19. Rear <-> Front Camera Switch during Active Video Recording */
    edits += apply_video_flip_patches(dex, dlen, out_smoother_hooked);
    /* 20. Unlock Video (FHD60 / single-lens) 6.0x digital zoom cap -> 10.0x */
    edits += apply_video_zoom_10x_patch(dex, dlen);
    /* 21. Keep multi-stop SAT zoom buttons visible in FHD60 during recording */
    edits += apply_fhd60_zoom_buttons_patch(dex, dlen);
    /* 22. Disable 0.6x UltraWide in FHD60 ("6,60") while keeping 1x/3x/5x/10x */
    edits += apply_fhd60_disable_uw_patch(dex, dlen);
    /* 23. Unlock 1080p60 on Front camera */
    edits += apply_front_60fps_patch(dex, dlen);
    return edits;
}

/* AOSP Universal Leica runtime UV-swap hook (keeps native MIVI AlgoUp + LocalParallel intact):
 * Replaces the pre-queue Log.i + mReprocessImageWriter.queueInputImage(image) block in
 * VirtualCameraReprocessor.reprocessImage() with VirtualCameraReprocessor.apply(this) in classesN.dex. */
static int apply_aosp_uv_swap_hook(uint8_t *dex, size_t dlen, int *hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t tid_vcr = dex_find_type_id(dex, dlen, &dv, "Lcom/xiaomi/camera/imagecodec/impl/VirtualCameraReprocessor;");
    if (tid_vcr == 0xFFFFFFFFu) return 0;
    uint32_t sid_vcr = dex_find_str_id(dex, dlen, &dv, "VirtualCameraReprocessor");
    uint32_t sid_ap  = dex_find_str_id(dex, dlen, &dv, "apply");
    uint32_t tid_ob  = dex_find_type_id(dex, dlen, &dv, "Ljava/lang/Object;");
    uint32_t tid_ca  = dex_find_type_id(dex, dlen, &dv, "[Ljava/lang/Class;");
    uint32_t tid_oa  = dex_find_type_id(dex, dlen, &dv, "[Ljava/lang/Object;");
    uint32_t mid_fn  = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Class;", "forName", "LL");
    uint32_t mid_gm  = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Class;", "getMethod", "LLL");
    uint32_t mid_in  = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/reflect/Method;", "invoke", "LLL");
    uint32_t mid_qi  = dex_find_meth_id_shorty(dex, dlen, &dv, "Landroid/media/ImageWriter;", "queueInputImage", "VL");
    uint32_t fid_tag = dex_find_field_id(dex, dlen, &dv, tid_vcr, "TAG", (uint32_t *)0);
    uint32_t fid_wr  = dex_find_field_id(dex, dlen, &dv, tid_vcr, "mReprocessImageWriter", (uint32_t *)0);
    if (sid_vcr >= 0x10000u || sid_ap >= 0x10000u || tid_ob >= 0x10000u ||
        tid_ca >= 0x10000u || tid_oa >= 0x10000u || mid_fn >= 0x10000u ||
        mid_gm >= 0x10000u || mid_in >= 0x10000u || mid_qi >= 0x10000u ||
        fid_tag >= 0x10000u || fid_wr >= 0x10000u) {
        return 0;
    }

    for (uint32_t ci = 0; ci < dv.cls_sz; ci++) {
        size_t co = (size_t)dv.cls_off + (size_t)ci * 32;
        if (co + 32 > dlen) break;
        if (rd32(dex + co) != tid_vcr) continue;
        uint32_t cdata = rd32(dex + co + 24);
        if (!cdata) return 0;
        size_t p = cdata;
        uint32_t dm = 0, vm = 0;
        dex_skip_fields(dex, dlen, &p, &dm, &vm);
        for (int grp = 0; grp < 2; grp++) {
            uint32_t cnt = (grp == 0) ? dm : vm, midx = 0;
            for (uint32_t k = 0; k < cnt; k++) {
                midx += read_uleb128(dex, dlen, &p);
                read_uleb128(dex, dlen, &p);
                uint32_t coff = read_uleb128(dex, dlen, &p);
                if (!coff || (size_t)coff + 16 > dlen) continue;
                size_t nlen = 0;
                const uint8_t *mn = dex_method_name_str(dex, dlen, &dv, midx, &nlen);
                if (!mn || nlen != 14 || memcmp(mn, "reprocessImage", 14) != 0) continue;
                if (!dex_meth_shorty_eq(dex, dlen, &dv, midx, "V")) continue;
                uint16_t regs = rd16(dex + coff);
                uint16_t outs = rd16(dex + coff + 4);
                size_t clen = (size_t)rd32(dex + coff + 12) * 2;
                if (regs < 6 || outs < 3 || clen < 64 || (size_t)coff + 16 + clen > dlen) continue;
                uint8_t *code = dex + coff + 16;

                for (size_t q = 0; q < clen; ) {
                    size_t st = dex_insn_step(code, clen, q);
                    if (st == 0 || q + st > clen) break;
                    if (code[q] == 0x6e && st == 6 && rd16(code + q + 2) == mid_qi &&
                        q >= 58 && code[q - 4] == 0x54 && rd16(code + q - 2) == fid_wr) {
                        uint8_t v_this = (uint8_t)((code[q - 3] >> 4) & 0x0Fu);
                        /* Walk back to the preceding `sget-object v0, TAG` that begins the Log.i block */
                        size_t log_start = (size_t)-1;
                        size_t scan_lo = (q > 80) ? (q - 80) : 0;
                        for (size_t j = 0; j < q; ) {
                            size_t js = dex_insn_step(code, clen, j);
                            if (js == 0 || j + js > q) break;
                            if (j >= scan_lo && code[j] == 0x62 && js == 4 && rd16(code + j + 2) == fid_tag) {
                                log_start = j;
                            }
                            j += js;
                        }
                        if (log_start != (size_t)-1 && q + 6 - log_start >= 54 && v_this == 1) {
                            /* Confirm straight-line block with no branches/returns inside */
                            int linear = 1;
                            for (size_t j = log_start; j < q; ) {
                                size_t js = dex_insn_step(code, clen, j);
                                if (js == 0 || j + js > q) { linear = 0; break; }
                                uint8_t op = code[j];
                                if ((op >= 0x0e && op <= 0x11) || (op >= 0x27 && op <= 0x3d)) {
                                    linear = 0; break;
                                }
                                j += js;
                            }
                            if (linear) {
                                size_t span = (q + 6) - log_start;
                                size_t w = write_zm_apply_refl(code + log_start, v_this,
                                                               2, 3, 0, 4, 5,
                                                               (uint16_t)sid_vcr, 0, 0,
                                                               (uint16_t)mid_fn, (uint16_t)mid_gm, (uint16_t)mid_in,
                                                               (uint16_t)sid_ap, (uint16_t)tid_ob,
                                                               (uint16_t)tid_ca, (uint16_t)tid_oa);
                                if (w <= span) {
                                    memset(code + log_start + w, 0, span - w);
                                    *hooked = 1;
                                    return 1;
                                }
                            }
                        }
                    }
                    q += st;
                }
            }
        }
    }
    return 0;
}


/* =========================================================================
 * 7. ZIP / APK Patcher & 4-Byte Aligned STORED classesN.dex Injector
 * ========================================================================= */
typedef struct {
    const uint8_t *nm;
    uint16_t nlen;
    uint32_t lh_off, csz;
    size_t   cd_pos, next_pos, doff;
    int      is_stored_dex;
} ZipCdEntry;

static int is_classes_dex(const uint8_t *nm, uint16_t nlen) {
    if (nlen < 11 || nlen > 14) return 0;
    return (memcmp(nm, "classes", 7) == 0 && memcmp(nm + nlen - 4, ".dex", 4) == 0);
}

static int parse_classes_dex_num(const uint8_t *nm, uint16_t nlen) {
    if (!is_classes_dex(nm, nlen)) return 0;
    if (nlen == 11) return 1;
    int v = 0;
    for (uint16_t i = 7; i < nlen - 4; i++) {
        if (nm[i] < '0' || nm[i] > '9') return 0;
        v = v * 10 + (nm[i] - '0');
    }
    return v;
}

static size_t zip_find_eocd(const uint8_t *buf, size_t sz) {
    if (sz < 22) return (size_t)-1;
    size_t search_start = (sz > 65557) ? (sz - 65557) : 0;
    for (size_t i = sz - 22; i >= search_start; i--) {
        if (buf[i] == 0x50 && buf[i + 1] == 0x4b && buf[i + 2] == 0x05 && buf[i + 3] == 0x06) {
            uint16_t clen = rd16(buf + i + 20);
            if (i + 22 + clen == sz) return i;
        }
        if (i == search_start) break;
    }
    return (size_t)-1;
}

static int zip_next_cd_entry(const uint8_t *buf, size_t sz, size_t cd_end, size_t pos, ZipCdEntry *e) {
    if (pos + 46 > cd_end || rd32(buf + pos) != 0x02014b50u) return 0;
    uint16_t comp = rd16(buf + pos + 10);
    uint32_t csz  = rd32(buf + pos + 20);
    uint16_t nlen = rd16(buf + pos + 28);
    uint16_t elen = rd16(buf + pos + 30);
    uint16_t clen = rd16(buf + pos + 32);
    uint32_t lh_off = rd32(buf + pos + 42);
    const uint8_t *nm = buf + pos + 46;

    e->nm = nm;
    e->nlen = nlen;
    e->lh_off = lh_off;
    e->csz = csz;
    e->cd_pos = pos;
    e->next_pos = pos + 46 + nlen + elen + clen;
    e->doff = 0;
    e->is_stored_dex = 0;

    if (comp == 0 && is_classes_dex(nm, nlen) && (size_t)lh_off + 30 <= sz) {
        uint16_t lnlen = rd16(buf + lh_off + 26);
        uint16_t lelen = rd16(buf + lh_off + 28);
        size_t doff = (size_t)lh_off + 30 + lnlen + lelen;
        if (doff + csz <= sz) {
            e->doff = doff;
            e->is_stored_dex = 1;
        }
    }
    return 1;
}

static void dex_finalize_crc(uint8_t *buf, const ZipCdEntry *e) {
    uint8_t *dex = buf + e->doff;
    sha1_calc(dex + 32, e->csz - 32, dex + 12);
    wr32(dex + 8, adler32_calc(dex + 12, e->csz - 12));
    uint32_t ncrc = crc32_calc(dex, e->csz);
    wr32(buf + e->lh_off + 14, ncrc);
    wr32(buf + e->cd_pos + 16, ncrc);
}

static int zip_write_with_stored_dex(const char *dst, const uint8_t *buf, size_t sz,
                                     size_t eocd, uint32_t cd_off, uint32_t cd_sz,
                                     int dex_num, const uint8_t *dex_data, uint32_t dex_sz,
                                     char out_name[16]) {
    size_t nlen = 7;
    memcpy(out_name, "classes", 7);
    if (dex_num >= 10) out_name[nlen++] = (char)('0' + (dex_num / 10));
    out_name[nlen++] = (char)('0' + (dex_num % 10));
    memcpy(out_name + nlen, ".dex", 4);
    nlen += 4;
    out_name[nlen] = '\0';

    uint32_t dex_crc     = crc32_calc(dex_data, dex_sz);
    uint32_t pad         = (4u - (((uint32_t)cd_off + 30u + (uint32_t)nlen) & 3u)) & 3u;
    uint32_t new_lfh_off = cd_off + pad;
    uint32_t new_dex_off = new_lfh_off + 30u + (uint32_t)nlen;
    uint32_t new_cd_off  = new_dex_off + dex_sz;
    uint32_t new_cd_sz   = cd_sz + 46u + (uint32_t)nlen;
    size_t   eocd_sz     = sz - eocd;
    size_t   new_sz      = (size_t)new_cd_off + (size_t)new_cd_sz + eocd_sz;

    uint8_t *out = alloc_buf(new_sz + 4096);
    if (!out) return -2;
    memcpy(out, buf, cd_off);
    if (pad) memset(out + cd_off, 0, pad);

    /* Local File Header (STORED, 4-byte aligned DEX payload) */
    uint8_t *lh = out + new_lfh_off;
    memset(lh, 0, 30);
    wr32(lh + 0,  0x04034b50u);
    wr16(lh + 4,  20u);
    wr16(lh + 12, 0x0021u);
    wr32(lh + 14, dex_crc);
    wr32(lh + 18, dex_sz);
    wr32(lh + 22, dex_sz);
    wr16(lh + 26, (uint16_t)nlen);
    memcpy(lh + 30, out_name, nlen);
    memcpy(out + new_dex_off, dex_data, dex_sz);

    /* Central Directory + appended entry */
    memcpy(out + new_cd_off, buf + cd_off, cd_sz);
    uint8_t *ce = out + new_cd_off + cd_sz;
    memset(ce, 0, 46);
    wr32(ce + 0,  0x02014b50u);
    wr16(ce + 4,  20u);
    wr16(ce + 6,  20u);
    wr16(ce + 14, 0x0021u);
    wr32(ce + 16, dex_crc);
    wr32(ce + 20, dex_sz);
    wr32(ce + 24, dex_sz);
    wr16(ce + 28, (uint16_t)nlen);
    wr32(ce + 42, new_lfh_off);
    memcpy(ce + 46, out_name, nlen);

    /* Updated EOCD */
    uint8_t *ne = out + new_cd_off + new_cd_sz;
    memcpy(ne, buf + eocd, eocd_sz);
    wr16(ne + 8,  (uint16_t)(rd16(ne + 8) + 1u));
    wr16(ne + 10, (uint16_t)(rd16(ne + 10) + 1u));
    wr32(ne + 12, new_cd_sz);
    wr32(ne + 16, new_cd_off);

    int rc = write_file_all(dst, out, new_sz);
    free_buf(out, new_sz + 4096);
    return rc;
}

static int cmd_patch_apk(const char *src, const char *dst, int aosp_uv) {
    size_t sz = 0;
    uint8_t *buf = read_file_all(src, &sz);
    if (!buf) { xputs(2, "ERR: cannot read APK\n"); return 1; }

    size_t eocd = zip_find_eocd(buf, sz);
    if (eocd == (size_t)-1) { free_buf(buf, sz + 4096); xputs(2, "ERR: invalid APK (no EOCD)\n"); return 1; }
    uint32_t cd_sz  = rd32(buf + eocd + 12);
    uint32_t cd_off = rd32(buf + eocd + 16);
    if ((size_t)cd_off + cd_sz > sz) { free_buf(buf, sz + 4096); return 1; }
    size_t cd_end = (size_t)cd_off + cd_sz;

    /* Tier 1: Exact OOS16/OS3 ported MiuiCamera full patch (>=20 edits & >=2 method anchors) */
    int total_edits = 0, meth_edits = 0, dex_patched = 0;
    int max_dex_num = 1, has_smoother_dex = 0, smoother_hooked = 0;
    ZipCdEntry ze;
    for (size_t pos = cd_off; zip_next_cd_entry(buf, sz, cd_end, pos, &ze); pos = ze.next_pos) {
        if (!ze.is_stored_dex) continue;
        int dnum = parse_classes_dex_num(ze.nm, ze.nlen);
        if (dnum > max_dex_num) max_dex_num = dnum;
        uint8_t *dex = buf + ze.doff;
        if (ze.csz == sizeof(ZOOM_SMOOTHER_DEX) && memcmp(dex, ZOOM_SMOOTHER_DEX, 32) == 0) {
            has_smoother_dex = 1;
        }
        int pe = apply_pat_rules(dex, ze.csz, DEX_PAT_RULES, ARRAY_LEN(DEX_PAT_RULES));
        int me = apply_dex_meth_rules(dex, ze.csz);
        int se = apply_sat_uw_ldc_bypass(dex, ze.csz);
        int oe = apply_sat_ois_zoom_fix(dex, ze.csz);
        int re = apply_raw_log_patches(dex, ze.csz, &smoother_hooked);
        int og = apply_opengate_patches(dex, ze.csz, &smoother_hooked);
        int br = apply_bitrate_and_24fps_patches(dex, ze.csz);
        int vf = apply_video_flip_patches(dex, ze.csz, &smoother_hooked);
        int zx = apply_video_zoom_10x_patch(dex, ze.csz);
        int fz = apply_fhd60_zoom_buttons_patch(dex, ze.csz);
        fz += apply_fhd60_disable_uw_patch(dex, ze.csz);
        fz += apply_front_60fps_patch(dex, ze.csz);
        int e = pe + me + se + oe + re + og + br + vf + zx + fz;
        if (find_bytes(dex, ze.csz, RULE_BLOB + DEX_A0_TRAMPOLINE_OFF, 20, 0) != (size_t)-1) {
            smoother_hooked = 1;
        }
        if (e > 0) {
            dex_finalize_crc(buf, &ze);
            total_edits += e;
            meth_edits += me;
            dex_patched++;
        }
    }

    /* Tier 2 fallback: ProGuard-independent dynamic string/API-anchored patch (HyperOS 4 & Universal Leica) */
    if (total_edits < 20 || meth_edits < 2) {
        free_buf(buf, sz + 4096);
        buf = read_file_all(src, &sz);
        if (!buf) { xputs(2, "ERR: cannot re-read APK\n"); return 1; }
        int dyn_edits = 0, sat_anchors = 0, dyn_dex = 0, dyn_smoother = 0, uv_edits = 0, uv_hooked = 0;
        for (size_t pos = cd_off; zip_next_cd_entry(buf, sz, cd_end, pos, &ze); pos = ze.next_pos) {
            if (!ze.is_stored_dex) continue;
            int e = apply_dex_dynamic(buf + ze.doff, ze.csz, &sat_anchors, &dyn_smoother);
            int ue = aosp_uv ? apply_aosp_uv_swap_hook(buf + ze.doff, ze.csz, &uv_hooked) : 0;
            if (e + ue > 0) {
                dex_finalize_crc(buf, &ze);
                dyn_edits += e + ue;
                uv_edits += ue;
                dyn_dex++;
            }
        }
        if (dyn_edits < 6 || sat_anchors < 2) {
            free_buf(buf, sz + 4096);
            xputs(1, "[SKIP] APK incompatible ("); xput_u32(1, (uint32_t)dyn_edits);
            xputs(1, " dynamic edits, "); xput_u32(1, (uint32_t)sat_anchors);
            xputs(1, " SAT anchors; keeping stock APK)\n");
            return 3;
        }
        if ((dyn_smoother || uv_hooked) && !has_smoother_dex && max_dex_num < 99) {
            char dname[16];
            int rc = zip_write_with_stored_dex(dst, buf, sz, eocd, cd_off, cd_sz, max_dex_num + 1,
                                               ZOOM_SMOOTHER_DEX, (uint32_t)sizeof(ZOOM_SMOOTHER_DEX), dname);
            free_buf(buf, sz + 4096);
            if (rc == -2) { xputs(2, "ERR: OOM injecting smoother DEX\n"); return 1; }
            if (rc != 0)  { xputs(2, "ERR: failed to write patched APK\n"); return 1; }
            xputs(1, "[OK] patched APK (universal dynamic");
            if (uv_edits > 0) { xputs(1, " + AOSP MIVI UV-fix:"); xput_u32(1, (uint32_t)uv_edits); }
            xputs(1, "): "); xput_u32(1, (uint32_t)dyn_edits);
            xputs(1, " edits across "); xput_u32(1, (uint32_t)dyn_dex);
            xputs(1, " dex files + injected "); xputs(1, dname); xputs(1, " (ZoomManager+UVFix)\n");
            return 0;
        }
        int rc = write_file_all(dst, buf, sz);
        free_buf(buf, sz + 4096);
        if (rc != 0) { xputs(2, "ERR: failed to write patched APK\n"); return 1; }
        xputs(1, "[OK] patched APK (universal dynamic");
        if (uv_edits > 0) { xputs(1, " + AOSP MIVI UV-fix:"); xput_u32(1, (uint32_t)uv_edits); }
        xputs(1, "): "); xput_u32(1, (uint32_t)dyn_edits);
        xputs(1, " edits across "); xput_u32(1, (uint32_t)dyn_dex); xputs(1, " dex files\n");
        return 0;
    }

    /* Inject 4-byte aligned STORED classesN.dex (ZoomManager smoother) when Lt5/f;.a0 hook matched */
    if (smoother_hooked && !has_smoother_dex && max_dex_num < 99) {
        char dname[16];
        int rc = zip_write_with_stored_dex(dst, buf, sz, eocd, cd_off, cd_sz, max_dex_num + 1,
                                           ZOOM_SMOOTHER_DEX, (uint32_t)sizeof(ZOOM_SMOOTHER_DEX), dname);
        free_buf(buf, sz + 4096);
        if (rc == -2) { xputs(2, "ERR: OOM injecting smoother DEX\n"); return 1; }
        if (rc != 0)  { xputs(2, "ERR: failed to write patched APK\n"); return 1; }
        xputs(1, "[OK] patched APK: "); xput_u32(1, (uint32_t)total_edits);
        xputs(1, " edits across "); xput_u32(1, (uint32_t)dex_patched);
        xputs(1, " dex files + injected "); xputs(1, dname); xputs(1, " (ZoomManager smoother)\n");
        return 0;
    }

    int rc = write_file_all(dst, buf, sz);
    free_buf(buf, sz + 4096);
    if (rc != 0) { xputs(2, "ERR: failed to write patched APK\n"); return 1; }
    xputs(1, "[OK] patched APK: "); xput_u32(1, (uint32_t)total_edits);
    xputs(1, " edits across "); xput_u32(1, (uint32_t)dex_patched); xputs(1, " dex files\n");
    return 0;
}

/* =========================================================================
 * 8. CLI Dispatcher & Freestanding Entrypoint
 * ========================================================================= */
static int main_c(int argc, char **argv) {
    if (argc < 4) {
        xputs(2, "Usage: garnet_patcher <patch-camx|patch-hal|patch-tuned|patch-apk> ...\n");
        return 2;
    }
    if (xstrcmp(argv[1], "patch-camx") == 0 && argc == 4)  return cmd_patch_camx(argv[2], argv[3]);
    if (xstrcmp(argv[1], "patch-hal") == 0 && argc == 5)   return cmd_patch_hal(argv[2], argv[3], argv[4]);
    if (xstrcmp(argv[1], "patch-tuned") == 0 && argc == 5) return cmd_patch_tuned(argv[2], argv[3], argv[4]);
    if (xstrcmp(argv[1], "patch-sensormod") == 0 && argc == 5) return cmd_patch_sensormod(argv[2], argv[3], argv[4]);
    if (xstrcmp(argv[1], "patch-apk") == 0 && argc == 4)        return cmd_patch_apk(argv[2], argv[3], 0);
    if ((xstrcmp(argv[1], "patch-apk-aosp") == 0 ||
         xstrcmp(argv[1], "patch-apk-direct") == 0) && argc == 4) return cmd_patch_apk(argv[2], argv[3], 1);
    xputs(2, "ERR: invalid arguments\n");
    return 2;
}

void _start_c(long *sp) {
    int argc = (int)sp[0];
    char **argv = (char **)(sp + 1);
    sc1(SYS_exit_group, main_c(argc, argv));
}

#if defined(__aarch64__)
__asm__(
    ".global _start\n"
    "_start:\n"
    "  mov x0, sp\n"
    "  and sp, x0, #-16\n"
    "  bl _start_c\n"
);
#elif defined(__x86_64__)
__asm__(
    ".global _start\n"
    "_start:\n"
    "  mov %rsp, %rdi\n"
    "  and $-16, %rsp\n"
    "  call _start_c\n"
);
#endif
