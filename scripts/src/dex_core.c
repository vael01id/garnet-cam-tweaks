/*
 * dex_core.c — DEX parser, symbol lookup, Dalvik instruction walker,
 *              pointer-free method iterator & reflection bytecode emitters.
 */
#include "patcher.h"

/* Dalvik instruction widths in 16-bit code units */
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

int dex_parse_view(const uint8_t *dex, size_t dlen, DexView *dv) {
    if (dlen < 112 || memcmp(dex, "dex\n", 4) != 0) return 0;
    dv->str_cnt   = rd32(dex + 56); dv->str_off   = rd32(dex + 60);
    dv->type_cnt  = rd32(dex + 64); dv->type_off  = rd32(dex + 68);
    dv->proto_cnt = rd32(dex + 72); dv->proto_off = rd32(dex + 76);
    dv->fld_cnt   = rd32(dex + 80); dv->fld_off   = rd32(dex + 84);
    dv->meth_cnt  = rd32(dex + 88); dv->meth_off  = rd32(dex + 92);
    dv->cls_sz    = rd32(dex + 96); dv->cls_off   = rd32(dex + 100);
    return 1;
}

uint32_t read_uleb128(const uint8_t *b, size_t len, size_t *pos) {
    uint32_t res = 0, shift = 0;
    while (*pos < len) {
        uint8_t v = b[(*pos)++];
        res |= (uint32_t)(v & 0x7Fu) << shift;
        if (!(v & 0x80u)) break;
        shift += 7;
    }
    return res;
}

const uint8_t *dex_get_str(const uint8_t *dex, size_t dlen, const DexView *dv, uint32_t idx, size_t *out_len) {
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

int dex_str_eq(const uint8_t *dex, size_t dlen, const DexView *dv, uint32_t idx, const char *s) {
    size_t len = 0;
    const uint8_t *p = dex_get_str(dex, dlen, dv, idx, &len);
    size_t slen = xstrlen(s);
    return (p && len == slen && memcmp(p, s, slen) == 0);
}

uint32_t dex_find_str_id(const uint8_t *dex, size_t dlen, const DexView *dv, const char *s) {
    size_t slen = xstrlen(s);
    for (uint32_t i = 0; i < dv->str_cnt; i++) {
        size_t len = 0;
        const uint8_t *p = dex_get_str(dex, dlen, dv, i, &len);
        if (p && len == slen && memcmp(p, s, slen) == 0) return i;
    }
    return 0xFFFFFFFFu;
}

uint32_t dex_find_type_id(const uint8_t *dex, size_t dlen, const DexView *dv, const char *desc) {
    uint32_t sid = dex_find_str_id(dex, dlen, dv, desc);
    if (sid == 0xFFFFFFFFu) return 0xFFFFFFFFu;
    for (uint32_t t = 0; t < dv->type_cnt; t++) {
        if ((size_t)dv->type_off + (size_t)t * 4 + 4 > dlen) break;
        if (rd32(dex + dv->type_off + (size_t)t * 4) == sid) return t;
    }
    return 0xFFFFFFFFu;
}

uint32_t dex_find_field_id(const uint8_t *dex, size_t dlen, const DexView *dv,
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

int dex_meth_shorty_eq(const uint8_t *dex, size_t dlen, const DexView *dv,
                       uint32_t midx, const char *shorty) {
    if (midx >= dv->meth_cnt || (size_t)dv->meth_off + (size_t)midx * 8 + 8 > dlen) return 0;
    uint16_t pidx = rd16(dex + dv->meth_off + (size_t)midx * 8 + 2);
    if (pidx >= dv->proto_cnt || (size_t)dv->proto_off + (size_t)pidx * 12 + 12 > dlen) return 0;
    uint32_t shorty_sid = rd32(dex + dv->proto_off + (size_t)pidx * 12);
    return dex_str_eq(dex, dlen, dv, shorty_sid, shorty);
}

uint32_t dex_find_meth_id_shorty(const uint8_t *dex, size_t dlen, const DexView *dv,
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

uint32_t dex_find_meth_id(const uint8_t *dex, size_t dlen, const DexView *dv,
                          const char *cls, const char *mth) {
    return dex_find_meth_id_shorty(dex, dlen, dv, cls, mth, (const char *)0);
}

int dex_is_xor_device_cls(const uint8_t *dex, size_t dlen, const DexView *dv,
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

const uint8_t *dex_class_type_str(const uint8_t *dex, size_t dlen, const DexView *dv,
                                  uint32_t cidx, size_t *out_len) {
    if ((size_t)dv->type_off + (size_t)cidx * 4 + 4 > dlen) return (const uint8_t *)0;
    return dex_get_str(dex, dlen, dv, rd32(dex + dv->type_off + (size_t)cidx * 4), out_len);
}

const uint8_t *dex_method_name_str(const uint8_t *dex, size_t dlen, const DexView *dv,
                                   uint32_t midx, size_t *out_len) {
    if ((size_t)dv->meth_off + (size_t)midx * 8 + 8 > dlen) return (const uint8_t *)0;
    return dex_get_str(dex, dlen, dv, rd32(dex + dv->meth_off + (size_t)midx * 8 + 4), out_len);
}

void dex_skip_fields(const uint8_t *dex, size_t dlen, size_t *p, uint32_t *out_dm, uint32_t *out_vm) {
    uint32_t sf = read_uleb128(dex, dlen, p);
    uint32_t if_ = read_uleb128(dex, dlen, p);
    *out_dm = read_uleb128(dex, dlen, p);
    *out_vm = read_uleb128(dex, dlen, p);
    for (uint32_t k = 0; k < sf + if_; k++) {
        read_uleb128(dex, dlen, p);
        read_uleb128(dex, dlen, p);
    }
}

size_t dex_insn_step(const uint8_t *code, size_t clen, size_t i) {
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

int dex_code_has_str(const uint8_t *code, size_t clen, uint32_t sid, size_t *out_pos) {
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

int dex_code_has_invoke(const uint8_t *code, size_t clen, uint32_t mid, size_t *out_pos) {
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

int dex_branch_inside(const uint8_t *code, size_t clen, size_t lo, size_t hi) {
    size_t j = 0;
    while (j < clen) {
        size_t st = dex_insn_step(code, clen, j);
        if (st == 0 || j + st > clen) break;
        if (j >= lo && j < hi) { j += st; continue; }
        uint8_t op = code[j];
        int32_t tgt = -1;
        if (op == 0x28 && st == 2)                    tgt = (int32_t)j + (int32_t)(int8_t)code[j + 1] * 2;
        else if (op == 0x29 && st == 4)               tgt = (int32_t)j + (int32_t)(int16_t)rd16(code + j + 2) * 2;
        else if (op == 0x2a && st == 6)               tgt = (int32_t)j + (int32_t)rd32(code + j + 2) * 2;
        else if (op >= 0x32 && op <= 0x3d && st == 4) tgt = (int32_t)j + (int32_t)(int16_t)rd16(code + j + 2) * 2;
        if (tgt > (int32_t)lo && tgt < (int32_t)hi) return 1;
        j += st;
    }
    return 0;
}

int dex_range_in_try(const uint8_t *dex, size_t dlen, uint32_t coff, uint16_t tries, size_t clen,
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

/* ---- Pointer-free class/method iterator ---- */
void dex_iter_init(DexMethodIter *it, uint8_t *dex, size_t dlen, const DexView *dv) {
    memset(it, 0, sizeof(*it));
    it->dex = dex;
    it->dlen = dlen;
    it->dv = dv;
    it->end_ci = dv->cls_sz;
}

void dex_iter_init_cls(DexMethodIter *it, uint8_t *dex, size_t dlen, const DexView *dv, uint32_t ci) {
    dex_iter_init(it, dex, dlen, dv);
    it->ci = ci;
    it->end_ci = (ci < dv->cls_sz) ? (ci + 1u) : ci;
}

void dex_iter_skip_cls(DexMethodIter *it) {
    if (it->in_cls) { it->in_cls = 0; it->ci++; }
}

int dex_iter_next(DexMethodIter *it, DexMethod *out) {
    for (;;) {
        if (!it->in_cls) {
            while (it->ci < it->end_ci) {
                size_t co = (size_t)it->dv->cls_off + (size_t)it->ci * 32;
                if (co + 32 > it->dlen) { it->ci = it->end_ci; return 0; }
                uint32_t cidx = rd32(it->dex + co), cdata = rd32(it->dex + co + 24);
                if (!cdata || cdata >= it->dlen) { it->ci++; continue; }
                it->cidx = cidx;
                it->cdata = cdata;
                it->p = cdata;
                dex_skip_fields(it->dex, it->dlen, &it->p, &it->dm, &it->vm);
                it->m = 0;
                it->midx = 0;
                it->in_cls = 1;
                break;
            }
            if (!it->in_cls) return 0;
        }
        if (it->m >= it->dm + it->vm) {
            it->in_cls = 0;
            it->ci++;
            continue;
        }
        if (it->m == it->dm) it->midx = 0;
        it->midx += read_uleb128(it->dex, it->dlen, &it->p);
        read_uleb128(it->dex, it->dlen, &it->p);
        uint32_t coff = read_uleb128(it->dex, it->dlen, &it->p);
        it->m++;
        if (!coff || (size_t)coff + 16 > it->dlen) continue;
        size_t clen = (size_t)rd32(it->dex + coff + 12) * 2;
        if ((size_t)coff + 16 + clen > it->dlen) continue;
        out->ci    = it->ci;
        out->cidx  = it->cidx;
        out->cdata = it->cdata;
        out->midx  = it->midx;
        out->coff  = coff;
        out->regs  = rd16(it->dex + coff);
        out->ins   = rd16(it->dex + coff + 2);
        out->outs  = rd16(it->dex + coff + 4);
        out->tries = rd16(it->dex + coff + 6);
        out->clen  = clen;
        out->code  = it->dex + coff + 16;
        return 1;
    }
}

uint8_t *dex_find_method_code(uint8_t *dex, size_t dlen, const DexView *dv,
                              uint32_t target_midx, size_t *out_clen) {
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, dv);
    while (dex_iter_next(&it, &m)) {
        if (m.midx == target_midx) {
            *out_clen = m.clen;
            return m.code;
        }
    }
    return (uint8_t *)0;
}

int dex_find_refl_ids(const uint8_t *dex, size_t dlen, const DexView *dv, DexReflIds *rf) {
    uint32_t fn = dex_find_meth_id_shorty(dex, dlen, dv, "Ljava/lang/Class;", "forName", "LL");
    uint32_t gm = dex_find_meth_id_shorty(dex, dlen, dv, "Ljava/lang/Class;", "getMethod", "LLL");
    uint32_t in = dex_find_meth_id_shorty(dex, dlen, dv, "Ljava/lang/reflect/Method;", "invoke", "LLL");
    uint32_t ob = dex_find_type_id(dex, dlen, dv, "Ljava/lang/Object;");
    uint32_t ca = dex_find_type_id(dex, dlen, dv, "[Ljava/lang/Class;");
    uint32_t oa = dex_find_type_id(dex, dlen, dv, "[Ljava/lang/Object;");
    if (fn >= 0x10000u || gm >= 0x10000u || in >= 0x10000u ||
        ob >= 0x10000u || ca >= 0x10000u || oa >= 0x10000u) return 0;
    rf->mid_fn = (uint16_t)fn; rf->mid_gm = (uint16_t)gm; rf->mid_in = (uint16_t)in;
    rf->tid_ob = (uint16_t)ob; rf->tid_ca = (uint16_t)ca; rf->tid_oa = (uint16_t)oa;
    return 1;
}

/* 52B 3-scratch-reg reflection call: ZoomManager.<m>(Object v_arg) */
size_t write_zm_call1_3reg(uint8_t *dst, uint16_t v_arg, uint8_t r0, uint8_t r1, uint8_t r2,
                           uint16_t sid_zm, uint16_t sid_m, const DexReflIds *rf) {
    const uint8_t tr[52] = {
        0x1a, r0, (uint8_t)sid_zm, (uint8_t)(sid_zm >> 8),
        0x71, 0x10, (uint8_t)rf->mid_fn, (uint8_t)(rf->mid_fn >> 8), r0, 0x00,
        0x0c, r0,
        0x1a, r1, (uint8_t)sid_m, (uint8_t)(sid_m >> 8),
        0x1c, r2, (uint8_t)rf->tid_ob, (uint8_t)(rf->tid_ob >> 8),
        0x24, 0x10, (uint8_t)rf->tid_ca, (uint8_t)(rf->tid_ca >> 8), r2, 0x00,
        0x0c, r2,
        0x6e, 0x30, (uint8_t)rf->mid_gm, (uint8_t)(rf->mid_gm >> 8), (uint8_t)(r0 | (r1 << 4)), r2,
        0x0c, r0,
        0x25, 0x01, (uint8_t)rf->tid_oa, (uint8_t)(rf->tid_oa >> 8), (uint8_t)v_arg, (uint8_t)(v_arg >> 8),
        0x0c, r1,
        0x12, r2,
        0x6e, 0x30, (uint8_t)rf->mid_in, (uint8_t)(rf->mid_in >> 8), (uint8_t)(r0 | (r2 << 4)), r1
    };
    memcpy(dst, tr, sizeof(tr));
    return sizeof(tr);
}

/* Emit Class.forName(name).getMethod("apply", Object.class).invoke(null, v_arg) (54B, or 62B with substring(1)) */
size_t write_zm_apply_refl(uint8_t *dst, uint8_t v_arg,
                           uint8_t r_cls, uint8_t r_one, uint8_t r_zero, uint8_t r_arr, uint8_t r_tmp,
                           uint16_t sid_name, int use_sub, uint16_t mid_sub,
                           uint16_t sid_ap, const DexReflIds *rf) {
    size_t w = 0;
    dst[w++] = 0x1a; dst[w++] = r_cls; wr16(dst + w, sid_name); w += 2;
    dst[w++] = 0x12; dst[w++] = (uint8_t)(0x10u | r_one);
    if (use_sub) {
        dst[w++] = 0x6e; dst[w++] = 0x20; wr16(dst + w, mid_sub); w += 2;
        dst[w++] = (uint8_t)(r_cls | (r_one << 4)); dst[w++] = 0x00;
        dst[w++] = 0x0c; dst[w++] = r_cls;
    }
    dst[w++] = 0x71; dst[w++] = 0x10; wr16(dst + w, rf->mid_fn); w += 2;
    dst[w++] = r_cls; dst[w++] = 0x00;
    dst[w++] = 0x0c; dst[w++] = r_cls;
    dst[w++] = 0x12; dst[w++] = r_zero;
    dst[w++] = 0x23; dst[w++] = (uint8_t)(r_arr | (r_one << 4)); wr16(dst + w, rf->tid_ca); w += 2;
    dst[w++] = 0x1c; dst[w++] = r_tmp; wr16(dst + w, rf->tid_ob); w += 2;
    dst[w++] = 0x4d; dst[w++] = r_tmp; dst[w++] = r_arr; dst[w++] = r_zero;
    dst[w++] = 0x1a; dst[w++] = r_tmp; wr16(dst + w, sid_ap); w += 2;
    dst[w++] = 0x6e; dst[w++] = 0x30; wr16(dst + w, rf->mid_gm); w += 2;
    dst[w++] = (uint8_t)(r_cls | (r_tmp << 4)); dst[w++] = r_arr;
    dst[w++] = 0x0c; dst[w++] = r_cls;
    dst[w++] = 0x23; dst[w++] = (uint8_t)(r_arr | (r_one << 4)); wr16(dst + w, rf->tid_oa); w += 2;
    dst[w++] = 0x4d; dst[w++] = v_arg; dst[w++] = r_arr; dst[w++] = r_zero;
    dst[w++] = 0x6e; dst[w++] = 0x30; wr16(dst + w, rf->mid_in); w += 2;
    dst[w++] = (uint8_t)(r_cls | (r_zero << 4)); dst[w++] = r_arr;
    return w;
}
