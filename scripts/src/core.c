/*
 * core.c — Freestanding memory/I/O primitives, byte search & checksums.
 */
#include "patcher.h"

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

size_t xstrlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }

int xstrcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

void xputs(int fd, const char *s) { sc3(SYS_write, fd, (long)s, (long)xstrlen(s)); }

void xput_u32(int fd, uint32_t v) {
    char b[16], r[16];
    int i = 0;
    if (v == 0) b[i++] = '0';
    else while (v) { b[i++] = (char)('0' + (v % 10)); v /= 10; }
    for (int j = 0; j < i; j++) r[j] = b[i - 1 - j];
    sc3(SYS_write, fd, (long)r, i);
}

uint8_t *alloc_buf(size_t sz) {
    if (sz == 0) sz = 4096;
    long p = sc6(SYS_mmap, 0, (long)sz, PROT_RW, MAP_PRIV_ANON, -1, 0);
    if (p < 0 && p > -4096) return (uint8_t *)0;
    return (uint8_t *)p;
}

void free_buf(uint8_t *p, size_t sz) {
    if (p) sc2(SYS_munmap, (long)p, (long)(sz ? sz : 4096));
}

uint8_t *read_file_all(const char *path, size_t *out_sz) {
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

int write_file_all(const char *path, const uint8_t *buf, size_t sz) {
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

size_t find_bytes(const uint8_t *hay, size_t hlen, const uint8_t *ned, size_t nlen, size_t start) {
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

int find_unique(const uint8_t *hay, size_t hlen, const uint8_t *ned, size_t nlen, size_t *out_pos) {
    size_t p1 = find_bytes(hay, hlen, ned, nlen, 0);
    if (p1 == (size_t)-1) return 0;
    if (find_bytes(hay, hlen, ned, nlen, p1 + 1) != (size_t)-1) return 2;
    *out_pos = p1;
    return 1;
}

int apply_pat_rules(uint8_t *buf, size_t sz, const PatRule *rules, size_t nrules) {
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

uint32_t crc32_calc(const uint8_t *buf, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    return ~crc;
}

uint32_t adler32_calc(const uint8_t *buf, size_t len) {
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

void sha1_calc(const uint8_t *data, size_t len, uint8_t out[20]) {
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
