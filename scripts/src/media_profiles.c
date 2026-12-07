/*
 * media_profiles.c — Target 4A: Upgrade AAC audio profiles to 320kbps 48kHz Stereo
 * in /vendor/etc/media_profiles_parrot_v0.xml & /vendor/etc/media_profiles_V1_0.xml.
 * Freestanding, zero-libc, zero-relocation.
 */
#include "patcher.h"

static int tag_has(const uint8_t *tag, size_t tlen, const char *ned) {
    return find_bytes(tag, tlen, (const uint8_t *)ned, xstrlen(ned), 0) != (size_t)-1;
}

static size_t emit_attr_replaced(uint8_t *out, size_t cap, const uint8_t *tag, size_t tlen,
                                 const char *attr, const char *new_val, int *edited) {
    size_t alen = xstrlen(attr);
    size_t vlen = xstrlen(new_val);
    size_t pos = find_bytes(tag, tlen, (const uint8_t *)attr, alen, 0);
    if (pos == (size_t)-1) {
        if (tlen > cap) return (size_t)-1;
        memcpy(out, tag, tlen);
        return tlen;
    }
    size_t vs = pos + alen;
    size_t ve = vs;
    while (ve < tlen && tag[ve] != '"') ve++;
    if (ve >= tlen) {
        if (tlen > cap) return (size_t)-1;
        memcpy(out, tag, tlen);
        return tlen;
    }
    size_t nlen = vs + vlen + (tlen - ve);
    if (nlen > cap) return (size_t)-1;
    if (ve - vs != vlen || memcmp(tag + vs, new_val, vlen) != 0) *edited = 1;
    memcpy(out, tag, vs);
    memcpy(out + vs, new_val, vlen);
    memcpy(out + vs + vlen, tag + ve, tlen - ve);
    return nlen;
}

static size_t patch_aac_tag(uint8_t *dst, size_t cap, const uint8_t *tag, size_t tlen,
                            const char *a1, const char *v1,
                            const char *a2, const char *v2,
                            const char *a3, const char *v3,
                            uint32_t *edits) {
    uint8_t t1[1024], t2[1024];
    int ch = 0;
    if (tlen >= sizeof(t1) - 64) {
        if (tlen > cap) return (size_t)-1;
        memcpy(dst, tag, tlen);
        return tlen;
    }
    size_t l1 = emit_attr_replaced(t1, sizeof(t1), tag, tlen, a1, v1, &ch);
    if (l1 == (size_t)-1) return (size_t)-1;
    size_t l2 = emit_attr_replaced(t2, sizeof(t2), t1, l1, a2, v2, &ch);
    if (l2 == (size_t)-1) return (size_t)-1;
    size_t l3 = emit_attr_replaced(dst, cap, t2, l2, a3, v3, &ch);
    if (l3 == (size_t)-1) return (size_t)-1;
    if (ch) (*edits)++;
    return l3;
}

int cmd_patch_media_profiles(const char *in_path, const char *out_path) {
    size_t sz = 0;
    uint8_t *buf = read_file_all(in_path, &sz);
    if (!buf) {
        xputs(2, "ERR: cannot read media_profiles\n");
        return 1;
    }
    size_t cap = sz + 16384;
    uint8_t *out = alloc_buf(cap);
    if (!out) {
        free_buf(buf, sz + 4096);
        xputs(2, "ERR: OOM\n");
        return 1;
    }

    size_t p = 0, op = 0;
    uint32_t edits = 0;
    while (p < sz) {
        if (buf[p] == '<') {
            size_t e = p + 1;
            while (e < sz && buf[e] != '>') e++;
            if (e < sz) {
                size_t tlen = e - p + 1;
                const uint8_t *tag = buf + p;
                size_t wlen;
                if (tlen > 16 && memcmp(tag, "<AudioEncoderCap", 16) == 0 &&
                    tag_has(tag, tlen, "name=\"aac\"")) {
                    wlen = patch_aac_tag(out + op, cap - op, tag, tlen,
                                         "maxBitRate=\"", "320000",
                                         "maxSampleRate=\"", "48000",
                                         "maxChannels=\"", "2", &edits);
                } else if (tlen > 7 && memcmp(tag, "<Audio", 6) == 0 &&
                           (tag[6] == ' ' || tag[6] == '\t' || tag[6] == '\n' || tag[6] == '\r') &&
                           tag_has(tag, tlen, "codec=\"aac\"")) {
                    wlen = patch_aac_tag(out + op, cap - op, tag, tlen,
                                         "bitRate=\"", "320000",
                                         "sampleRate=\"", "48000",
                                         "channels=\"", "2", &edits);
                } else {
                    if (op + tlen > cap) { wlen = (size_t)-1; }
                    else { memcpy(out + op, tag, tlen); wlen = tlen; }
                }
                if (wlen == (size_t)-1) {
                    free_buf(out, cap);
                    free_buf(buf, sz + 4096);
                    xputs(2, "ERR: media_profiles buffer overflow\n");
                    return 1;
                }
                op += wlen;
                p = e + 1;
                continue;
            }
        }
        if (op >= cap) {
            free_buf(out, cap);
            free_buf(buf, sz + 4096);
            xputs(2, "ERR: media_profiles overflow\n");
            return 1;
        }
        out[op++] = buf[p++];
    }

    int rc = 0;
    if (edits == 0) {
        xputs(2, "WARN: no AAC profiles updated in media_profiles\n");
        rc = 1;
    } else if (write_file_all(out_path, out, op) != 0) {
        xputs(2, "ERR: cannot write media_profiles\n");
        rc = 1;
    } else {
        xputs(1, "[OK] patched media_profiles: ");
        xput_u32(1, edits);
        xputs(1, " AAC tags upgraded (320kbps 48kHz 2ch)\n");
    }
    free_buf(out, cap);
    free_buf(buf, sz + 4096);
    return rc;
}
