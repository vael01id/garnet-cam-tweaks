/*
 * camx.c — CamX override configuration patcher (camxoverridesettings*.txt).
 */
#include "patcher.h"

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

int cmd_patch_camx(const char *src, const char *dst) {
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
