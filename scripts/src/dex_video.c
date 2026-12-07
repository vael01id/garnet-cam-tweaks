/*
 * dex_video.c — Video bitrate passthrough, 24fps cadence, Video 10x zoom,
 *               FHD60 zoom buttons / UW disable & Front 1080p60 DEX patchers.
 */
#include "patcher.h"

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

int apply_bitrate_and_24fps_patches(uint8_t *dex, size_t dlen) {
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
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        uint8_t *code = m.code;
        size_t clen = m.clen;

        /* A. H.264 bitrate passthrough */
        size_t hpos = 0;
        if (m.tries == 0 && sid_h264 != 0xFFFFFFFFu && clen >= 1024 &&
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

        /* B. HEVC bitrate passthrough */
        if (m.tries == 0 && m.regs >= 2 && sid_hevc != 0xFFFFFFFFu && clen >= 96 && clen <= 600 &&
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

        /* C. Optional 4K 24fps unlock in CameraCapabilities */
        if (m.tries == 0 && sid_4k24 != 0xFFFFFFFFu && clen >= 300 && clen <= 1024 &&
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
                        code[b4] = 0x12; code[b4 + 1] = 0x19;
                        code[b4 + 2] = 0x29; code[b4 + 3] = 0x00;
                        wr16(code + b4 + 4, (uint16_t)(int16_t)rel);
                        code[b4 + 6] = 0x00; code[b4 + 7] = 0x00;
                        edits++;
                        break;
                    }
                }
            }
        }

        /* D. Optional 1080p 24fps (0x618) unlock in ComponentConfigVideoQuality */
        if (m.tries == 0 && sid_ccvq != 0xFFFFFFFFu && clen >= 500 && clen <= 2000) {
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
                    uint16_t mid_p0a = dex_find_p0a_a(dex, dlen, m.cdata, mid_j);
                    code[b + 0] = 0x13; code[b + 1] = 0x04; wr16(code + b + 2, 0x0618u);
                    if (mid_p0a != 0xFFFFu) {
                        code[b + 4]  = 0x12; code[b + 5]  = 0x13;
                        code[b + 6]  = 0x38; code[b + 7]  = 0x09; wr16(code + b + 8, 0x0006u);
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

        /* E. Enable VideoSAT in FHD24 ("6,24" -> "6") */
        if (m.tries == 0 && sid_vssq != 0xFFFFFFFFu && sid_624 < 0x10000u &&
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
                code[vp + 0]  = 0x28; code[vp + 1]  = 0x0d;
                code[vp + 2]  = 0x1a; code[vp + 3]  = 0x09; wr16(code + vp + 4, (uint16_t)sid_624);
                code[vp + 6]  = 0x6e; code[vp + 7]  = 0x20; wr16(code + vp + 8, mid_eq);
                code[vp + 10] = 0xd9; code[vp + 11] = 0x00;
                code[vp + 12] = 0x0a; code[vp + 13] = 0x09;
                code[vp + 14] = 0x38; code[vp + 15] = 0x09; wr16(code + vp + 16, 0x0003u);
                code[vp + 18] = 0x07; code[vp + 19] = 0x1d;
                code[vp + 20] = 0x28; code[vp + 21] = 0x25;
                memset(code + vp + 22, 0, 4);
                code[vp + 88] = 0x28; code[vp + 89] = 0xd5;
                memset(code + vp + 90, 0, 4);
                edits++;
            }
        }
    }
    return edits;
}

static int replace_f6_to_f10(uint8_t *code, size_t clen) {
    int edits = 0;
    for (size_t q = 0; q + 4 <= clen; ) {
        size_t st = dex_insn_step(code, clen, q);
        if (!st) break;
        if (st == 4 && code[q] == 0x15 && code[q + 2] == 0xc0 && code[q + 3] == 0x40) {
            code[q + 2] = 0x20; code[q + 3] = 0x41; /* 6.0f -> 10.0f */
            edits++;
        }
        q += st;
    }
    return edits;
}

/* Unlock Video (FHD60 / single-lens) 6.0f digital zoom cap -> 10.0f. */
int apply_video_zoom_10x_patch(uint8_t *dex, size_t dlen) {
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

    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.clen < 20) continue;
        if (nz < 64 && dex_code_has_str(m.code, m.clen, sid_zm, 0)) {
            size_t mnl = 0;
            dex_method_name_str(dex, dlen, &dv, m.midx, &mnl);
            if (mnl > 0 && (size_t)dv.meth_off + (size_t)m.midx * 8 + 8 <= dlen) {
                uint16_t pidx = rd16(dex + dv.meth_off + (size_t)m.midx * 8 + 2);
                if ((size_t)dv.proto_off + (size_t)pidx * 12 + 12 <= dlen &&
                    rd32(dex + dv.proto_off + (size_t)pidx * 12 + 4) == tid_f) {
                    int seen = 0;
                    for (int z = 0; z < nz; z++) if (z_tids[z] == m.cidx) { seen = 1; break; }
                    if (!seen) z_tids[nz++] = m.cidx;
                }
            }
        }
        if (tid_rng_holder == 0xFFFFFFFFu && m.clen <= 112 &&
            dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "V") &&
            dex_code_has_invoke(m.code, m.clen, mid_rcr, 0)) {
            int has_1 = 0, has_2 = 0, has_6 = 0;
            for (size_t q = 0; q + 4 <= m.clen; ) {
                size_t st = dex_insn_step(m.code, m.clen, q);
                if (!st) break;
                if (st == 4 && m.code[q] == 0x15) {
                    if (m.code[q + 2] == 0x80 && m.code[q + 3] == 0x3f) has_1 = 1;
                    else if (m.code[q + 2] == 0x00 && m.code[q + 3] == 0x40) has_2 = 1;
                    else if (m.code[q + 2] == 0xc0 && m.code[q + 3] == 0x40) has_6 = 1;
                }
                q += st;
            }
            if (has_1 && has_2 && has_6) tid_rng_holder = m.cidx;
        }
    }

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
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        int is_zcls = 0;
        for (int z = 0; z < nz; z++) if (z_tids[z] == m.cidx) { is_zcls = 1; break; }
        if (!is_zcls && m.cidx != tid_rng_holder) { dex_iter_skip_cls(&it); continue; }

        if (m.cidx == tid_rng_holder) {
            if (m.clen <= 112 && dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "V") &&
                dex_code_has_invoke(m.code, m.clen, mid_rcr, 0)) {
                edits += replace_f6_to_f10(m.code, m.clen);
            }
            continue;
        }
        if ((size_t)dv.meth_off + (size_t)m.midx * 8 + 8 > dlen) continue;
        uint16_t pidx = rd16(dex + dv.meth_off + (size_t)m.midx * 8 + 2);
        if ((size_t)dv.proto_off + (size_t)pidx * 12 + 12 > dlen) continue;
        uint32_t rtid = rd32(dex + dv.proto_off + (size_t)pidx * 12 + 4);
        if (rtid == tid_range || rtid == tid_f) edits += replace_f6_to_f10(m.code, m.clen);
    }
    return edits;
}

/* Keep multi-stop SAT zoom buttons visible in FHD60 ("6,60"). */
int apply_fhd60_zoom_buttons_patch(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t sid_vsat   = dex_find_str_id(dex, dlen, &dv, "getVideoSatSupportedQualities  = ");
    uint32_t sid_sat_en = dex_find_str_id(dex, dlen, &dv, "pref_camera_video_sat_enable_key");
    uint32_t sid_660    = dex_find_str_id(dex, dlen, &dv, "6,60");
    if (sid_660 == 0xFFFFFFFFu || (sid_vsat == 0xFFFFFFFFu && sid_sat_en == 0xFFFFFFFFu)) return 0;

    int edits = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.clen < 24 || !dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "ZIL")) continue;
        if (!dex_code_has_str(m.code, m.clen, sid_vsat, 0) &&
            !dex_code_has_str(m.code, m.clen, sid_sat_en, 0)) continue;

        for (size_t q = 0; q + 4 <= m.clen; ) {
            size_t st = dex_insn_step(m.code, m.clen, q);
            if (!st) break;
            int is_660 = ((st == 4 && m.code[q] == 0x1a && rd16(m.code + q + 2) == sid_660) ||
                          (st == 6 && m.code[q] == 0x1b && rd32(m.code + q + 2) == sid_660));
            if (is_660) {
                size_t end = (q + 24 <= m.clen) ? (q + 24) : m.clen;
                for (size_t r = q + st; r + 2 <= end; ) {
                    size_t rst = dex_insn_step(m.code, m.clen, r);
                    if (!rst) break;
                    if (rst == 2 && m.code[r] == 0x12 && (m.code[r + 1] >> 4) == 5) {
                        m.code[r + 1] = (uint8_t)((m.code[r + 1] & 0x0Fu) | 0x20u);
                        edits++;
                        break;
                    }
                    r += rst;
                }
            }
            q += st;
        }
    }
    return edits;
}

/* Disable 0.6x UltraWide in 60fps modes ("6,60", "7,60") while keeping 0.6x active
 * in 1080p 24/30fps AND 1440p 24/30fps (IMX355 native 3280x1848@30fps supports 2560x1440). */
int apply_fhd60_disable_uw_patch(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t sid_ratios = dex_find_str_id(dex, dlen, &dv,
                            "getSupportedBackZoomOuterValues(): supportedZoomRatios = ");
    uint32_t sid_660    = dex_find_str_id(dex, dlen, &dv, "6,60");
    uint32_t sid_60     = dex_find_str_id(dex, dlen, &dv, "60");
    uint32_t sid_uw     = dex_find_str_id(dex, dlen, &dv, "Use ultra wide camera id");
    if (sid_ratios == 0xFFFFFFFFu || sid_660 == 0xFFFFFFFFu) return 0;

    uint32_t mid_str_eq = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/String;", "equals", "ZL");
    uint32_t mid_str_ew = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/String;", "endsWith", "ZL");
    if (mid_str_eq == 0xFFFFFFFFu) return 0;

    int edits = 0;
    uint32_t mid_c = 0xFFFFFFFFu, mid_b0 = 0xFFFFFFFFu, uw_cdef_idx = 0xFFFFFFFFu;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        size_t pos_r = 0;
        if (mid_c == 0xFFFFFFFFu &&
            dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "LIZ") &&
            dex_code_has_str(m.code, m.clen, sid_ratios, &pos_r)) {
            for (size_t q = 0; q + 16 <= m.clen; ) {
                size_t st = dex_insn_step(m.code, m.clen, q);
                if (!st) break;
                if (st == 6 && m.code[q] == 0x71 && (m.code[q + 1] & 0xF0u) == 0x20u) {
                    uint16_t cand = rd16(m.code + q + 2);
                    if (dex_meth_shorty_eq(dex, dlen, &dv, cand, "ZIZ")) {
                        size_t win = (q + 40 <= m.clen) ? (q + 40) : m.clen;
                        for (size_t r = q + st; r + 6 <= win; ) {
                            size_t rst = dex_insn_step(m.code, m.clen, r);
                            if (!rst) break;
                            if (rst == 4 && m.code[r] == 0x38 && m.code[r + 4] == 0x21) {
                                mid_c = cand;
                                memset(m.code + r, 0, 4);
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
            dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "IIIZ") &&
            dex_code_has_str(m.code, m.clen, sid_uw, &pos_r)) {
            uw_cdef_idx = m.ci;
        }
    }
    if (mid_c == 0xFFFFFFFFu) return edits;

    size_t c_clen = 0;
    uint8_t *c_code = dex_find_method_code(dex, dlen, &dv, mid_c, &c_clen);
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

    size_t b0_clen = 0;
    uint8_t *b0_code = dex_find_method_code(dex, dlen, &dv, mid_b0, &b0_clen);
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
            if (++ne_cnt == 2) v2sat_ret = q;
        }
        q += st;
    }
    if (rd16(c_code - 16 + 4) < 2) wr16(c_code - 16 + 4, 2);
    if (v2sat_ret) {
        memset(c_code + v2sat_ret, 0, 6);
        edits++;
    }
    size_t write_off = sget_off;
    memset(c_code + write_off, 0, c_clen - write_off);
    memcpy(c_code + write_off, b0_code, 32);
    c_code[write_off + 9]  = 0x02;
    c_code[write_off + 16] = 0x20;
    c_code[write_off + 28] = 0x30;
    c_code[write_off + 31] = 0x00;
    size_t w = write_off + 32;
    if (sid_60 < 0x10000u && mid_str_ew < 0x10000u &&
        c_clen - write_off >= 50 && c_code[10] == 0x0f && c_code[11] == 0x01) {
        /* NPE-safe v0 != null && v0.endsWith("60") (50B total): disables UW only at 60fps */
        int16_t rel_ret0 = (int16_t)(5 - (int32_t)(w / 2));
        c_code[w] = 0x38; c_code[w + 1] = 0x00; wr16(c_code + w + 2, (uint16_t)rel_ret0); w += 4;
        c_code[w] = 0x1a; c_code[w + 1] = 0x02; wr16(c_code + w + 2, (uint16_t)sid_60); w += 4;
        c_code[w] = 0x6e; c_code[w + 1] = 0x20; wr16(c_code + w + 2, (uint16_t)mid_str_ew);
        c_code[w + 4] = 0x20; c_code[w + 5] = 0x00;
        c_code[w + 6] = 0x0a; c_code[w + 7] = 0x00;
        c_code[w + 8] = 0x0f; c_code[w + 9] = 0x00;
    } else {
        if (sid_660 < 0x10000u) {
            c_code[w] = 0x1a; c_code[w + 1] = 0x02; wr16(c_code + w + 2, (uint16_t)sid_660); w += 4;
        } else {
            c_code[w] = 0x1b; c_code[w + 1] = 0x02; wr32(c_code + w + 2, sid_660); w += 6;
        }
        c_code[w] = 0x6e; c_code[w + 1] = 0x20; wr16(c_code + w + 2, (uint16_t)mid_str_eq);
        c_code[w + 4] = 0x02; c_code[w + 5] = 0x00;
        c_code[w + 6] = 0x0a; c_code[w + 7] = 0x00;
        c_code[w + 8] = 0x0f; c_code[w + 9] = 0x00;
    }
    edits++;

    if (uw_cdef_idx != 0xFFFFFFFFu && mid_c < 0x10000u) {
        dex_iter_init_cls(&it, dex, dlen, &dv, uw_cdef_idx);
        while (dex_iter_next(&it, &m)) {
            size_t pos_uw = 0;
            if (!dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "IIIZ") ||
                !dex_code_has_str(m.code, m.clen, sid_uw, &pos_uw)) continue;
            for (size_t q = 0; q + 36 <= m.clen; ) {
                size_t st = dex_insn_step(m.code, m.clen, q);
                if (!st) break;
                if (st == 4 && m.code[q] == 0x33 && m.code[q + 4] == 0x39 &&
                    m.code[q + 8] == 0x71 && m.code[q + 9] == 0x10 && m.code[q + 14] == 0x0a &&
                    m.code[q + 16] == 0x38) {
                    int16_t skip_rel = (int16_t)rd16(m.code + q + 6);
                    size_t skip_target = q + 4 + (size_t)skip_rel * 2;
                    size_t nop_end = 0;
                    for (size_t r = q + 18; r + 4 <= m.clen && r <= q + 56; ) {
                        size_t rst = dex_insn_step(m.code, m.clen, r);
                        if (!rst) break;
                        if (rst == 4 && m.code[r] == 0x38 &&
                            r + (size_t)(int16_t)rd16(m.code + r + 2) * 2 == skip_target) {
                            nop_end = r;
                            break;
                        }
                        r += rst;
                    }
                    int32_t new_rel = (int32_t)skip_rel - 6;
                    if (nop_end >= q + 20 && new_rel > 0 && new_rel < 0x4000) {
                        if (rd16(m.code - 16 + 4) < 2) wr16(m.code - 16 + 4, 2);
                        uint8_t mode_reg = (uint8_t)(m.code[q + 12] & 0x0Fu);
                        memset(m.code + q + 8, 0, nop_end - (q + 8));
                        m.code[q + 8]  = 0x71; m.code[q + 9]  = 0x20;
                        wr16(m.code + q + 10, (uint16_t)mid_c);
                        m.code[q + 12] = (uint8_t)(mode_reg | 0x20u);
                        m.code[q + 13] = 0x00;
                        m.code[q + 14] = 0x0a; m.code[q + 15] = 0x05;
                        m.code[q + 16] = 0x39; m.code[q + 17] = 0x05;
                        wr16(m.code + q + 18, (uint16_t)new_rel);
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

/* Unlock 1080p60 (0x63c) on Front camera. */
int apply_front_60fps_patch(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    int edits = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (!dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "VLLLLLIL") &&
            !dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "VLLLLIL")) continue;
        for (size_t q = 0; q + 28 <= m.clen; ) {
            size_t st = dex_insn_step(m.code, m.clen, q);
            if (!st) break;
            if (st == 4 && m.code[q] == 0x13 && m.code[q + 2] == 0x3c && m.code[q + 3] == 0x06 &&
                m.code[q + 4] == 0x71 && m.code[q + 5] == 0x30 &&
                m.code[q + 10] == 0x0a && m.code[q + 12] == 0x38 && m.code[q + 13] == m.code[q + 11] &&
                m.code[q + 14] == 0x0f && m.code[q + 15] == 0x00) {
                if (m.code[q + 16] == 0x71 && m.code[q + 17] == 0x30 &&
                    m.code[q + 22] == 0x0a && m.code[q + 24] == 0x38 && m.code[q + 25] == m.code[q + 23] &&
                    m.code[q + 26] == 0x09 && m.code[q + 27] == 0x00) {
                    memset(m.code + q + 12, 0, 4);
                    edits++;
                } else if (m.code[q + 16] == 0x52 && m.code[q + 20] == 0xdd &&
                           m.code[q + 23] == 0x03 && m.code[q + 24] == 0x39 &&
                           m.code[q + 25] == m.code[q + 21] && m.code[q + 26] == 0x09 && m.code[q + 27] == 0x00) {
                    memset(m.code + q + 12, 0, 4);
                    m.code[q + 23] = 0xfa;
                    edits++;
                }
            }
            q += st;
        }
    }
    return edits;
}
