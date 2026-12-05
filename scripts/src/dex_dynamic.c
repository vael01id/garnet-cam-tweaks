/*
 * dex_dynamic.c — Tier-1 method rules, SAT LDC/OIS fixes, Tier-2 ProGuard-independent
 *                 dynamic DEX patcher & AOSP VirtualCameraReprocessor UV-swap hook.
 */
#include "patcher.h"

int apply_dex_meth_rules(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    int edits = 0;
    uint32_t last_ci = 0xFFFFFFFFu;
    const uint8_t *cstr = (const uint8_t *)0;
    size_t clen_str = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.ci != last_ci) {
            last_ci = m.ci;
            cstr = dex_class_type_str(dex, dlen, &dv, m.cidx, &clen_str);
            int match_cls = 0;
            if (cstr) {
                for (size_t r = 0; r < ARRAY_LEN(DEX_METH_RULES); r++) {
                    if (clen_str == DEX_METH_RULES[r].cls_len &&
                        memcmp(cstr, RULE_BLOB + DEX_METH_RULES[r].cls_off, clen_str) == 0) {
                        match_cls = 1; break;
                    }
                }
            }
            if (!match_cls) { dex_iter_skip_cls(&it); continue; }
        }
        size_t mlen = 0;
        const uint8_t *mstr = dex_method_name_str(dex, dlen, &dv, m.midx, &mlen);
        if (!mstr) continue;
        for (size_t r = 0; r < ARRAY_LEN(DEX_METH_RULES); r++) {
            if (clen_str == DEX_METH_RULES[r].cls_len && mlen == DEX_METH_RULES[r].mth_len &&
                memcmp(cstr, RULE_BLOB + DEX_METH_RULES[r].cls_off, clen_str) == 0 &&
                memcmp(mstr, RULE_BLOB + DEX_METH_RULES[r].mth_off, mlen) == 0) {
                size_t off = (size_t)m.coff + 16 + DEX_METH_RULES[r].rel;
                if (off + DEX_METH_RULES[r].len <= dlen &&
                    memcmp(dex + off, RULE_BLOB + DEX_METH_RULES[r].exp_off, DEX_METH_RULES[r].len) == 0) {
                    memcpy(dex + off, RULE_BLOB + DEX_METH_RULES[r].rep_off, DEX_METH_RULES[r].len);
                    edits++;
                }
            }
        }
    }
    return edits;
}

/* Bypass B0 vendor-tag availability gate before applySATUltraWideLDC(). */
int apply_sat_uw_ldc_bypass(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;
    uint32_t sid_m = dex_find_str_id(dex, dlen, &dv, "applySATUltraWideLDC");
    if (sid_m == 0xFFFFFFFFu) return 0;

    int edits = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.clen < 40) continue;
        for (size_t j = 0; j + 40 <= m.clen; ) {
            if (m.code[j] == 0x38 && m.code[j + 2] == 0x15 && m.code[j + 3] == 0x00 &&
                m.code[j + 4] == 0x62 &&
                m.code[j + 8] == 0x6e && m.code[j + 9] == 0x10 && m.code[j + 13] == 0x00 &&
                m.code[j + 14] == 0x0c &&
                m.code[j + 16] == 0x6e && m.code[j + 17] == 0x20 && m.code[j + 21] == 0x00 &&
                m.code[j + 22] == 0x0a &&
                m.code[j + 24] == 0x38 && m.code[j + 26] == 0x09 && m.code[j + 27] == 0x00 &&
                m.code[j + 28] == 0x71 && m.code[j + 29] == 0x00 &&
                m.code[j + 32] == 0x00 && m.code[j + 33] == 0x00 &&
                m.code[j + 34] == 0x0c &&
                m.code[j + 36] == 0x6e && m.code[j + 37] == 0x30) {
                uint32_t mid = rd16(m.code + j + 38);
                if (mid < dv.meth_cnt && (size_t)dv.meth_off + (size_t)mid * 8 + 8 <= dlen &&
                    rd32(dex + dv.meth_off + (size_t)mid * 8 + 4) == sid_m) {
                    memset(m.code + j + 24, 0, 4);
                    edits++;
                    j += 40;
                    continue;
                }
            }
            size_t step = dex_insn_step(m.code, m.clen, j);
            if (!step) break;
            j += step;
        }
    }
    return edits;
}

/* Keep OIS enabled across all SAT zoom ratios > 1.0x. */
int apply_sat_ois_zoom_fix(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;
    uint32_t sid_ois = dex_find_str_id(dex, dlen, &dv, "isOISSupportedAfterZoom: ");
    if (sid_ois == 0xFFFFFFFFu) return 0;

    int edits = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        size_t spos = 0;
        if (m.clen < 48 || !dex_code_has_str(m.code, m.clen, sid_ois, &spos)) continue;
        for (size_t j = spos; j + 12 <= m.clen; ) {
            if (m.code[j] == 0x15 && m.code[j + 2] == 0x80 && m.code[j + 3] == 0x3f &&
                m.code[j + 4] == 0x2d && m.code[j + 8] == 0x3d &&
                m.code[j + 10] == 0x08 && m.code[j + 11] == 0x00 &&
                m.code[j + 1] == m.code[j + 7] && m.code[j + 5] == m.code[j + 9]) {
                m.code[j + 8] = 0x29;
                edits++;
                break;
            }
            size_t step = dex_insn_step(m.code, m.clen, j);
            if (!step) break;
            j += step;
        }
    }
    return edits;
}

/* ProGuard-independent dynamic DEX patcher (HyperOS 4, Universal Leica & native MiuiCam). */
int apply_dex_dynamic(uint8_t *dex, size_t dlen, int *out_sat_anchors, int *out_smoother_hooked) {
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
    uint32_t mid_fValOf  = (sid_zm_upd != 0xFFFFFFFFu) ? dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Float;", "valueOf", "LF") : 0xFFFFFFFFu;
    uint32_t mid_iValOf  = (sid_zm_upd != 0xFFFFFFFFu) ? dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/Integer;", "valueOf", "LI") : 0xFFFFFFFFu;
    DexReflIds rf;
    int can_hook_zm = (sid_zm_upd != 0xFFFFFFFFu && sid_zm_cls < 0x10000u && sid_apply < 0x10000u &&
                       mid_fValOf < 0x10000u && mid_iValOf < 0x10000u &&
                       dex_find_refl_ids(dex, dlen, &dv, &rf));
    uint32_t mid_uwldc = dex_find_meth_id(dex, dlen, &dv, "Lcom/android/camera2/compat/MiCameraCompatBaseImpl;", "applyUltraWideLDC");

    uint32_t sharp_def_mid = 0xFFFFFFFFu, sat_cls_idx = 0xFFFFFFFFu;
    uint16_t sat_dbg_fld = 0;
    uint8_t  have_sat_dbg = 0;
    uint32_t h0_coff = 0;
    int h0_cnt = 0;

    uint32_t last_ci = 0xFFFFFFFFu;
    int is_cam2mod = 0, is_basemod = 0, is_zrtview = 0, is_dualadj = 0, is_garnet = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.ci != last_ci) {
            last_ci = m.ci;
            if ((size_t)dv.type_off + (size_t)m.cidx * 4 + 4 > dlen) { dex_iter_skip_cls(&it); continue; }
            uint32_t csidx = rd32(dex + dv.type_off + (size_t)m.cidx * 4);
            is_cam2mod = dex_str_eq(dex, dlen, &dv, csidx, "Lcom/android/camera/module/Camera2Module;");
            is_basemod = dex_str_eq(dex, dlen, &dv, csidx, "Lcom/android/camera/module/BaseModule;");
            is_zrtview = dex_str_eq(dex, dlen, &dv, csidx, "Lcom/android/camera/ui/zoom/ZoomRatioToggleView;");
            is_dualadj = dex_str_eq(dex, dlen, &dv, csidx, "Lcom/android/camera/fragment/dual/FragmentDualCameraAdjust;");
            is_garnet  = dex_is_xor_device_cls(dex, dlen, &dv, csidx, "com.mi.device.Garnet");
        }
        uint8_t *code = m.code;
        size_t clen = m.clen;

        /* 1. getSATCameraId(): roleId 60 -> 62 */
        if (sid_getsat != 0xFFFFFFFFu && clen <= 256 && dex_code_has_str(code, clen, sid_getsat, 0)) {
            for (size_t j = 0; j + 10 <= clen; j += 2) {
                if (code[j] == 0x13 && code[j + 2] == 0x3c && code[j + 3] == 0x00 &&
                    code[j + 4] == 0x6e && code[j + 5] == 0x30) {
                    code[j + 2] = 0x3e;
                    edits++; (*out_sat_anchors)++; break;
                }
            }
        }
        /* 2. hasSATCamera(): roleId 60 -> 62 */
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
            sat_cls_idx = m.ci;
            sat_dbg_fld = rd16(code + 2);
            have_sat_dbg = 1;
            code[0] = 0x12; code[1] = 0x10; code[2] = 0x0f; code[3] = 0x00;
            edits++; (*out_sat_anchors)++;
        }
        /* 7a. Camera2Module.updateSharpness -> capture default sharpness static callee */
        if (is_cam2mod && clen >= 24 && clen <= 80 && (size_t)dv.meth_off + (size_t)m.midx * 8 + 8 <= dlen) {
            uint32_t mnidx = rd32(dex + dv.meth_off + (size_t)m.midx * 8 + 4);
            if (dex_str_eq(dex, dlen, &dv, mnidx, "updateSharpness")) {
                for (size_t j = 0; j < clen; ) {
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
            h0_coff = m.coff; h0_cnt++;
        }
        /* 10. BaseModule.updateUltraWideLDC: bypass B0 check */
        if (is_basemod && sid_satldc != 0xFFFFFFFFu && (size_t)dv.meth_off + (size_t)m.midx * 8 + 8 <= dlen) {
            uint32_t mnidx = rd32(dex + dv.meth_off + (size_t)m.midx * 8 + 4);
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
        /* 13. Universal ZoomManager (FI)Z smoother trampoline */
        if (can_hook_zm && m.tries == 0 && m.ins == 3 && m.outs >= 3 && m.regs >= 6 && m.regs <= 255 &&
            clen >= 200 && dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "ZFI") &&
            dex_code_has_str(code, clen, sid_zm_upd, 0) &&
            code[0] == 0x08 && code[1] == 0x00 && code[2] == (uint8_t)(m.regs - 3) && code[3] == 0x00 &&
            code[4] == 0x02 && code[5] == 0x01 && code[6] == (uint8_t)(m.regs - 1) && code[7] == 0x00) {
            uint8_t p1_reg = (uint8_t)(m.regs - 2);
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
                            0x71, 0x10, (uint8_t)rf.mid_fn, (uint8_t)(rf.mid_fn >> 8), vD, 0x00,
                            0x0c, vA,
                            0x1a, vB, (uint8_t)sid_apply, (uint8_t)(sid_apply >> 8),
                            0x1c, vC, (uint8_t)rf.tid_ob, (uint8_t)(rf.tid_ob >> 8),
                            0x24, 0x30, (uint8_t)rf.tid_ca, (uint8_t)(rf.tid_ca >> 8), (uint8_t)(vC | (vC << 4)), vC,
                            0x0c, vC,
                            0x6e, 0x30, (uint8_t)rf.mid_gm, (uint8_t)(rf.mid_gm >> 8), (uint8_t)(vA | (vB << 4)), vC,
                            0x0c, vA,
                            0x77, 0x01, (uint8_t)mid_fValOf, (uint8_t)(mid_fValOf >> 8), p1_reg, 0x00,
                            0x0c, vB,
                            0x71, 0x10, (uint8_t)mid_iValOf, (uint8_t)(mid_iValOf >> 8), 0x01, 0x00,
                            0x0c, vC,
                            0x24, 0x30, (uint8_t)rf.tid_oa, (uint8_t)(rf.tid_oa >> 8), (uint8_t)(vB << 4), vC,
                            0x0c, vB,
                            0x12, vC,
                            0x6e, 0x30, (uint8_t)rf.mid_in, (uint8_t)(rf.mid_in >> 8), (uint8_t)(vA | (vC << 4)), vB,
                            0x0c, vA,
                            0x38, vA, 0x04, 0x00,
                            0x12, (uint8_t)(0x10u | vA),
                            0x0f, vA,
                            0x02, vB, p1_reg, 0x00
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
        /* 14. ZoomRatioToggleView AnimatorSet.setDuration 400L -> 0L */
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
        /* 15. com.mi.device.Garnet 5 zoom buttons [0.6x, 1x, 2x, 5x, 10x] */
        if (is_garnet && m.tries == 0 && m.regs >= 6 && clen == 116 &&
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
        /* 16. FragmentDualCameraAdjust.provideAnimateElement (100ms/150ms -> 500ms) */
        if (is_dualadj && (size_t)dv.meth_off + (size_t)m.midx * 8 + 8 <= dlen) {
            uint32_t mnidx = rd32(dex + dv.meth_off + (size_t)m.midx * 8 + 4);
            if (dex_str_eq(dex, dlen, &dv, mnidx, "provideAnimateElement")) {
                for (size_t j = 0; j < clen; ) {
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

    if (h0_cnt == 1) {
        memset(dex + h0_coff + 16 + 30, 0, 4);
        edits++;
    }

    /* Pass 2: cross-method patches (isSupportSAT & default sharpness callee) */
    if (have_sat_dbg && sat_cls_idx < dv.cls_sz) {
        uint32_t sat_coff = 0;
        int sat_cnt = 0;
        dex_iter_init_cls(&it, dex, dlen, &dv, sat_cls_idx);
        while (dex_iter_next(&it, &m)) {
            if (m.clen == 34 && m.code[0] == 0x54 && m.code[4] == 0x6e &&
                m.code[16] == 0x60 && m.code[17] == 0x01 && rd16(m.code + 18) == sat_dbg_fld) {
                sat_coff = m.coff; sat_cnt++;
            }
        }
        if (sat_cnt == 1) {
            uint8_t *code = dex + sat_coff + 16;
            code[0] = 0x12; code[1] = 0x10; code[2] = 0x0f; code[3] = 0x00;
            edits++; (*out_sat_anchors)++;
        }
    }

    if (sharp_def_mid != 0xFFFFFFFFu) {
        size_t sclen = 0;
        uint8_t *code = dex_find_method_code(dex, dlen, &dv, sharp_def_mid, &sclen);
        if (code && sclen >= 16 &&
            code[0] == 0x12 && code[1] == 0x10 && code[2] == 0x71 && code[3] == 0x10 &&
            code[8] == 0x0c && code[9] == 0x01 && code[10] == 0x39 && code[11] == 0x04 &&
            code[14] == 0x0f && code[15] == 0x00) {
            static const uint8_t zret[8] = {0x12, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00};
            memcpy(code, zret, sizeof(zret));
            edits++;
        }
    }

    edits += apply_pat_rules(dex, dlen, &DEX_PAT_RULES[DEX_DYNAMIC_COMMON_IDX], DEX_DYNAMIC_COMMON_CNT);
    edits += apply_sat_uw_ldc_bypass(dex, dlen);
    edits += apply_sat_ois_zoom_fix(dex, dlen);
    edits += apply_raw_log_patches(dex, dlen, out_smoother_hooked);
    edits += apply_opengate_patches(dex, dlen, out_smoother_hooked);
    edits += apply_bitrate_and_24fps_patches(dex, dlen);
    edits += apply_video_flip_patches(dex, dlen, out_smoother_hooked);
    edits += apply_video_zoom_10x_patch(dex, dlen);
    edits += apply_fhd60_zoom_buttons_patch(dex, dlen);
    edits += apply_fhd60_disable_uw_patch(dex, dlen);
    edits += apply_front_60fps_patch(dex, dlen);
    edits += apply_still_sr_disable_fix(dex, dlen);
    edits += apply_liveshot_nullpath_fix(dex, dlen);
    edits += apply_liveshot_oos_tag_hook(dex, dlen, out_smoother_hooked);
    return edits;
}

/* Single-shot MiCamera2ShotStill: force applySuperResolution(builder, false) so HAL
 * does not run ChiFeature2Generic::updateCropRegionForSR (which wipes digital zoom crop). */
int apply_still_sr_disable_fix(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t sid_tag  = dex_find_str_id(dex, dlen, &dv, "isSwMfnrDisabled, tag not define");
    uint32_t sid_nul  = dex_find_str_id(dex, dlen, &dv, "isSwMfnrDisabled, capture result is null");
    uint32_t mid_inst = dex_find_meth_id_shorty(dex, dlen, &dv, "Lcom/android/camera2/compat/MiCameraCompat;", "instance", "L");
    uint32_t mid_sr   = dex_find_meth_id_shorty(dex, dlen, &dv, "Lcom/android/camera2/compat/MiCameraCompatBaseImpl;", "applySuperResolution", "VLZ");
    uint32_t mid_mfnr = dex_find_meth_id_shorty(dex, dlen, &dv, "Lcom/android/camera2/compat/MiCameraCompatBaseImpl;", "applySwMfnrEnable", "VLZ");
    if (sid_tag >= 0x10000u || sid_nul >= 0x10000u ||
        mid_inst >= 0x10000u || mid_sr >= 0x10000u || mid_mfnr >= 0x10000u) return 0;

    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.clen < 256 || m.tries != 0 || m.outs < 3) continue;
        size_t pos_tag = 0, pos_nul = 0, pos_mfnr = 0;
        if (!dex_code_has_str(m.code, m.clen, sid_tag, &pos_tag)) continue;
        if (!dex_code_has_str(m.code, m.clen, sid_nul, &pos_nul)) continue;
        if (!dex_code_has_invoke(m.code, m.clen, mid_mfnr, &pos_mfnr)) continue;
        if (dex_code_has_invoke(m.code, m.clen, mid_sr, (size_t *)0)) continue;
        if (pos_tag >= pos_nul || pos_nul >= pos_mfnr || pos_mfnr < 12 || pos_mfnr - pos_tag > 128) continue;

        size_t p_end = pos_mfnr - 12;
        if (m.code[p_end] != 0x38 ||
            m.code[pos_mfnr - 8] != 0x71 || rd16(m.code + pos_mfnr - 6) != mid_inst ||
            m.code[pos_mfnr - 2] != 0x0c || m.code[pos_mfnr] != 0x6e || m.code[pos_mfnr + 1] != 0x30) continue;

        uint8_t v_res  = m.code[p_end + 1];
        uint8_t v_bld  = (uint8_t)((m.code[pos_mfnr + 4] >> 4) & 0x0Fu);
        uint8_t v_zero = (uint8_t)(m.code[pos_mfnr + 5] & 0x0Fu);
        if (v_res >= 16) continue;

        /* Find if-eqz v_res, pos_nul preceded by iget-object v_res & const-string v_tmp */
        size_t q_ifnul = (size_t)-1;
        for (size_t q = 0; q < pos_tag; ) {
            size_t st = dex_insn_step(m.code, m.clen, q);
            if (st == 0 || q + st > pos_tag) break;
            if (q >= 8 && q + 64 >= pos_tag && st == 4 && m.code[q] == 0x38 && m.code[q + 1] == v_res) {
                int32_t tgt = (int32_t)q + (int32_t)(int16_t)rd16(m.code + q + 2) * 2;
                if (tgt == (int32_t)pos_nul &&
                    m.code[q - 8] == 0x54 && (m.code[q - 7] & 0x0Fu) == v_res &&
                    m.code[q - 4] == 0x1a) {
                    q_ifnul = q;
                }
            }
            q += st;
        }
        if (q_ifnul == (size_t)-1 || q_ifnul + 10 >= pos_tag) continue;

        uint8_t v_tmp = m.code[q_ifnul - 3];
        size_t q_iget = q_ifnul - 8;
        size_t p_start = (q_iget >= 4 && m.code[q_iget - 4] == 0x63 && m.code[q_iget - 3] == v_tmp)
                             ? (q_iget - 4) : q_iget;
        size_t q_ifcap = q_ifnul + 4;
        if (v_tmp >= 16 || v_tmp == v_bld || v_tmp == v_zero || v_tmp == v_res ||
            m.code[q_ifcap] != 0x39 || rd16(m.code + q_ifcap + 2) != 3u ||
            m.code[q_ifcap + 4] != 0x28 ||
            (int32_t)(q_ifcap + 4) + (int32_t)(int8_t)m.code[q_ifcap + 5] * 2 != (int32_t)pos_nul) continue;

        uint8_t v_cap = m.code[q_ifcap + 1];
        size_t q_chk = q_ifcap + 6;
        if (v_cap >= 16 || pos_tag < q_chk + 6) continue;
        size_t q_ifchk = pos_tag - 4;
        if (m.code[q_ifchk] != 0x39 || m.code[q_ifchk + 1] != v_cap) continue;
        int32_t q_get_i = (int32_t)q_ifchk + (int32_t)(int16_t)rd16(m.code + q_ifchk + 2) * 2;
        if (q_get_i <= (int32_t)pos_tag || q_get_i >= (int32_t)pos_nul) continue;
        size_t q_get = (size_t)q_get_i;

        /* Verify block_check has no branches */
        int ok = 1;
        for (size_t j = q_chk; j < q_ifchk; ) {
            size_t st = dex_insn_step(m.code, m.clen, j);
            if (st == 0 || j + st > q_ifchk || (m.code[j] >= 0x28 && m.code[j] <= 0x3d)) { ok = 0; break; }
            j += st;
        }
        if (!ok) continue;

        /* Find if-eqz v_res ending block_get, then linear block_unbox ending with goto p_end */
        size_t q_ifget = (size_t)-1;
        for (size_t j = q_get; j < pos_nul; ) {
            size_t st = dex_insn_step(m.code, m.clen, j);
            if (st == 0 || j + st > pos_nul) break;
            if (st == 4 && m.code[j] == 0x38 && m.code[j + 1] == v_res) { q_ifget = j; break; }
            if (m.code[j] >= 0x28 && m.code[j] <= 0x3d) break;
            j += st;
        }
        if (q_ifget == (size_t)-1 || q_ifget <= q_get || q_ifget + 6 > pos_nul) continue;

        size_t q_unbox = q_ifget + 4;
        size_t q_goto = (size_t)-1;
        for (size_t j = q_unbox; j < pos_nul; ) {
            size_t st = dex_insn_step(m.code, m.clen, j);
            if (st == 0 || j + st > pos_nul) break;
            if (st == 2 && m.code[j] == 0x28 &&
                (int32_t)j + (int32_t)(int8_t)m.code[j + 1] * 2 == (int32_t)p_end) {
                q_goto = j; break;
            }
            if (m.code[j] >= 0x28 && m.code[j] <= 0x3d) break;
            j += st;
        }
        if (q_goto == (size_t)-1 || q_goto <= q_unbox) continue;
        if (dex_branch_inside(m.code, m.clen, p_start, p_end)) continue;

        size_t l_chk = q_ifchk - q_chk, l_get = q_ifget - q_get, l_unb = q_goto - q_unbox;
        size_t span = p_end - p_start;
        size_t need = 14 + 4 + 4 + 4 + l_chk + 4 + l_get + 4 + l_unb + 2 + 2;
        if (need > span || span > 160) continue;

        size_t off_false = need - 2;
        size_t off_goto  = need - 4;
        int32_t d_goto = (int32_t)(span - off_goto) / 2;
        if (d_goto <= 0 || d_goto > 127) continue;

        uint8_t out[160];
        memset(out, 0, span);
        size_t w = 0;
        /* MiCameraCompat.instance().applySuperResolution(v_bld, v_zero) */
        out[w] = 0x71; out[w + 1] = 0x00; wr16(out + w + 2, (uint16_t)mid_inst); wr16(out + w + 4, 0); w += 6;
        out[w] = 0x0c; out[w + 1] = v_tmp; w += 2;
        out[w] = 0x6e; out[w + 1] = 0x30; wr16(out + w + 2, (uint16_t)mid_sr);
        out[w + 4] = (uint8_t)(v_tmp | (v_bld << 4)); out[w + 5] = v_zero; w += 6;
        /* Preserve isSwMfnrDisabled check without Log.w blocks */
        memcpy(out + w, m.code + q_iget, 4); w += 4;
        out[w] = 0x38; out[w + 1] = v_res; wr16(out + w + 2, (uint16_t)((off_false - w) / 2)); w += 4;
        out[w] = 0x38; out[w + 1] = v_cap; wr16(out + w + 2, (uint16_t)((off_false - w) / 2)); w += 4;
        memcpy(out + w, m.code + q_chk, l_chk); w += l_chk;
        out[w] = 0x38; out[w + 1] = v_cap; wr16(out + w + 2, (uint16_t)((off_false - w) / 2)); w += 4;
        memcpy(out + w, m.code + q_get, l_get); w += l_get;
        out[w] = 0x38; out[w + 1] = v_res; wr16(out + w + 2, (uint16_t)((off_false - w) / 2)); w += 4;
        memcpy(out + w, m.code + q_unbox, l_unb); w += l_unb;
        out[w] = 0x28; out[w + 1] = (uint8_t)d_goto; w += 2;
        out[w] = 0x01; out[w + 1] = (uint8_t)(v_res | (v_zero << 4)); w += 2;

        memcpy(m.code + p_start, out, span);
        return 1;
    }
    return 0;
}

/* Live Photo (CircularMediaRecorder$SnapshotRequest.run): guard null ParallelTaskData.mSavePath
 * in single-shot mode by falling back to temp mp4 basename instead of throwing NPE. */
int apply_liveshot_nullpath_fix(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t sid_log  = dex_find_str_id(dex, dlen, &dv, "SnapshotRequest:jpegFile.getName() =  ");
    uint32_t sid_sl   = dex_find_str_id(dex, dlen, &dv, "/");
    uint32_t sid_mp4  = dex_find_str_id(dex, dlen, &dv, "mp4");
    uint32_t sid_emp  = dex_find_str_id(dex, dlen, &dv, "");
    uint32_t mid_li   = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/String;", "lastIndexOf", "IL");
    uint32_t mid_sub  = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/String;", "substring", "LI");
    uint32_t mid_gn   = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/io/File;", "getName", "L");
    uint32_t mid_rep  = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/String;", "replace", "LLL");
    uint32_t tid_log  = dex_find_type_id(dex, dlen, &dv, "Lcom/android/camera/log/Log;");
    uint32_t sid_d    = dex_find_str_id(dex, dlen, &dv, "d");
    if (sid_log >= 0x10000u || sid_sl >= 0x10000u || sid_mp4 >= 0x10000u || sid_emp >= 0x10000u ||
        mid_li >= 0x10000u || mid_sub >= 0x10000u || mid_gn >= 0x10000u ||
        mid_rep >= 0x10000u || tid_log == 0xFFFFFFFFu || sid_d == 0xFFFFFFFFu) return 0;

    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.clen < 256 || m.outs < 3) continue;
        if (!dex_code_has_str(m.code, m.clen, sid_log, (size_t *)0)) continue;

        for (size_t p = 0; p + 32 <= m.clen; ) {
            size_t st = dex_insn_step(m.code, m.clen, p);
            if (st == 0 || p + st > m.clen) break;
            if (st == 4 && m.code[p] == 0x38 && m.code[p + 4] == 0x54 &&
                m.code[p + 8] == 0x1a && rd16(m.code + p + 10) == sid_sl &&
                m.code[p + 12] == 0x6e && m.code[p + 13] == 0x20 && rd16(m.code + p + 14) == mid_li &&
                m.code[p + 18] == 0x0a && m.code[p + 20] == 0xb0 &&
                m.code[p + 22] == 0x6e && m.code[p + 23] == 0x20 && rd16(m.code + p + 24) == mid_sub &&
                m.code[p + 28] == 0x0c && m.code[p + 30] == 0x28) {
                uint8_t v_emp  = m.code[p + 1];
                uint8_t rb_q   = m.code[p + 5];
                uint16_t fid_q = rd16(m.code + p + 6);
                uint8_t v_name = (uint8_t)(rb_q & 0x0Fu);
                uint8_t v_tmp  = m.code[p + 9];
                uint8_t rb_add = m.code[p + 21];
                uint8_t pair   = (uint8_t)(v_name | (v_tmp << 4));
                int32_t b_off_i = (int32_t)p + (int32_t)(int16_t)rd16(m.code + p + 2) * 2;
                int32_t g_tgt_i = (int32_t)(p + 30) + (int32_t)(int8_t)m.code[p + 31] * 2;
                if (v_tmp < 16 && v_name != v_tmp &&
                    m.code[p + 16] == pair && m.code[p + 17] == 0x00 &&
                    m.code[p + 19] == v_tmp && (rb_add & 0x0Fu) == v_tmp &&
                    m.code[p + 26] == pair && m.code[p + 27] == 0x00 &&
                    m.code[p + 29] == v_name &&
                    b_off_i == g_tgt_i && b_off_i > (int32_t)(p + 32) && (size_t)b_off_i + 42 <= m.clen) {
                    size_t b_off = (size_t)b_off_i;
                    size_t b_end = 0;
                    for (size_t j = b_off; j < m.clen && j - b_off <= 50; ) {
                        size_t js = dex_insn_step(m.code, m.clen, j);
                        if (js == 0 || j + js > m.clen) break;
                        uint8_t op = m.code[j];
                        if ((op >= 0x0e && op <= 0x11) || (op >= 0x27 && op <= 0x3d)) break;
                        if (op == 0x71 && js == 6) {
                            uint32_t mid = rd16(m.code + j + 2);
                            if (mid < dv.meth_cnt) {
                                size_t mo = (size_t)dv.meth_off + (size_t)mid * 8;
                                if (mo + 8 <= dlen && rd16(dex + mo) == tid_log && rd32(dex + mo + 4) == sid_d) {
                                    b_end = j + 6;
                                    break;
                                }
                            }
                        }
                        j += js;
                    }
                    if (b_end >= b_off + 38 && b_end + 4 <= m.clen && m.code[b_end] == 0x54 &&
                        !dex_branch_inside(m.code, m.clen, p, p + 32) &&
                        !dex_branch_inside(m.code, m.clen, b_off, b_end)) {
                        uint8_t v_dead = (uint8_t)(m.code[b_end + 1] & 0x0Fu);
                        uint8_t v_this = (uint8_t)((m.code[b_end + 1] >> 4) & 0x0Fu);
                        uint16_t fid_j = rd16(m.code + b_end + 2);
                        size_t b_null = b_off + 10;
                        int32_t d_end1 = (int32_t)(b_end - p) / 2;
                        int32_t d_null = (int32_t)(b_null - (p + 8)) / 2;
                        int32_t d_go1  = (int32_t)(b_off - (p + 26)) / 2;
                        int32_t d_go2  = (int32_t)(b_end - (b_off + 8)) / 2;
                        if (v_dead != v_name && v_dead != v_tmp &&
                            d_end1 > 0 && d_end1 < 0x7FFF &&
                            d_null > 0 && d_null < 0x7FFF &&
                            d_go1 > 0 && d_go1 <= 127 &&
                            d_go2 > 0 && d_go2 <= 127) {
                            /* Region A (32B at p): guard mSavePath == null before lastIndexOf */
                            uint8_t *a = m.code + p;
                            a[0] = 0x38; a[1] = v_emp;  wr16(a + 2, (uint16_t)d_end1);
                            a[4] = 0x54; a[5] = rb_q;   wr16(a + 6, fid_q);
                            a[8] = 0x38; a[9] = v_name; wr16(a + 10, (uint16_t)d_null);
                            a[12] = 0x1a; a[13] = v_tmp; wr16(a + 14, (uint16_t)sid_sl);
                            a[16] = 0x6e; a[17] = 0x20; wr16(a + 18, (uint16_t)mid_li); a[20] = pair; a[21] = 0x00;
                            a[22] = 0x0a; a[23] = v_tmp;
                            a[24] = 0xb0; a[25] = rb_add;
                            a[26] = 0x28; a[27] = (uint8_t)d_go1;
                            memset(a + 28, 0, 4);

                            /* Region B (38B + pad at b_off): substring tail + null fallback */
                            uint8_t *b = m.code + b_off;
                            memset(b, 0, b_end - b_off);
                            b[0] = 0x6e; b[1] = 0x20; wr16(b + 2, (uint16_t)mid_sub); b[4] = pair; b[5] = 0x00;
                            b[6] = 0x0c; b[7] = v_name;
                            b[8] = 0x28; b[9] = (uint8_t)d_go2;
                            b[10] = 0x54; b[11] = (uint8_t)(v_name | (v_this << 4)); wr16(b + 12, fid_j);
                            b[14] = 0x6e; b[15] = 0x10; wr16(b + 16, (uint16_t)mid_gn); b[18] = v_name; b[19] = 0x00;
                            b[20] = 0x0c; b[21] = v_name;
                            b[22] = 0x1a; b[23] = v_tmp;  wr16(b + 24, (uint16_t)sid_mp4);
                            b[26] = 0x1a; b[27] = v_dead; wr16(b + 28, (uint16_t)sid_emp);
                            b[30] = 0x6e; b[31] = 0x30; wr16(b + 32, (uint16_t)mid_rep); b[34] = pair; b[35] = v_dead;
                            b[36] = 0x0c; b[37] = v_name;
                            return 1;
                        }
                    }
                }
            }
            p += st;
        }
    }
    return 0;
}

/* Live Photo OOS16 Gallery compatibility hook (XmpMetaUtil.composeLiveShotPicture):
 * Routes valid-LiveShot ExifInterface tagging through ZoomManager.apply(exif) to set both
 * Xiaomi motionPhoto="1" and OOS16 UserComment="Oplus_8388608" (tagflags 0x800000 OLivePhoto). */
int apply_liveshot_oos_tag_hook(uint8_t *dex, size_t dlen, int *out_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t sid_emp = dex_find_str_id(dex, dlen, &dv, "composeLiveShotPicture(): The corresponding movie of LiveShot is empty");
    uint32_t sid_mp  = dex_find_str_id(dex, dlen, &dv, "motionPhoto");
    uint32_t sid_one = dex_find_str_id(dex, dlen, &dv, "1");
    uint32_t sid_zm  = dex_find_str_id(dex, dlen, &dv, "ZoomManager");
    uint32_t sid_ap  = dex_find_str_id(dex, dlen, &dv, "apply");
    uint32_t mid_ex  = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/io/File;", "exists", "Z");
    uint32_t mid_len = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/io/File;", "length", "J");
    DexReflIds rf;
    if (sid_emp >= 0x10000u || sid_mp >= 0x10000u || sid_one >= 0x10000u ||
        sid_zm >= 0x10000u || sid_ap >= 0x10000u || mid_ex >= 0x10000u ||
        mid_len >= 0x10000u || !dex_find_refl_ids(dex, dlen, &dv, &rf)) return 0;

    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.tries != 0 || m.outs < 3 || m.clen < 280) continue;
        size_t pos_emp = 0, pos_mp = 0, pos_ex = 0, pos_len = 0;
        if (!dex_code_has_str(m.code, m.clen, sid_emp, &pos_emp)) continue;
        if (!dex_code_has_str(m.code, m.clen, sid_mp, &pos_mp)) continue;
        if (!dex_code_has_invoke(m.code, m.clen, mid_ex, &pos_ex)) continue;
        if (!dex_code_has_invoke(m.code, m.clen, mid_len, &pos_len)) continue;
        if (pos_ex >= pos_len || pos_len >= pos_emp || pos_emp >= pos_mp) continue;

        size_t p_3a = pos_ex + 8;
        if (p_3a + 4 > pos_len || m.code[pos_ex + 6] != 0x0a || m.code[p_3a] != 0x39) continue;
        uint8_t v_ex = m.code[pos_ex + 7];
        if (m.code[p_3a + 1] != v_ex) continue;
        if ((int32_t)p_3a + (int32_t)(int16_t)rd16(m.code + p_3a + 2) * 2 != (int32_t)pos_len) continue;

        if (pos_len + 14 > pos_emp || m.code[pos_len + 6] != 0x0b || m.code[pos_len + 8] != 0x84) continue;
        size_t p_4d = pos_len + 10;
        if (m.code[p_4d] != 0x39) continue;
        uint8_t v_len = m.code[p_4d + 1];
        int32_t p_57_i = (int32_t)p_4d + (int32_t)(int16_t)rd16(m.code + p_4d + 2) * 2;
        if (p_57_i <= (int32_t)p_4d || p_57_i >= (int32_t)pos_emp) continue;
        size_t p_57 = (size_t)p_57_i;

        size_t p_go = (size_t)-1;
        for (size_t j = p_57; j < pos_emp; ) {
            size_t st = dex_insn_step(m.code, m.clen, j);
            if (st == 0 || j + st > pos_emp) break;
            if (st == 2 && m.code[j] == 0x28) { p_go = j; break; }
            if (m.code[j] >= 0x28 && m.code[j] <= 0x3d) break;
            j += st;
        }
        if (p_go == (size_t)-1 || p_go <= p_57 || p_go - p_57 > 12) continue;
        size_t l_ok = p_go - p_57;
        int32_t p_62_i = (int32_t)p_go + (int32_t)(int8_t)m.code[p_go + 1] * 2;
        if (p_62_i <= (int32_t)pos_emp || p_62_i >= (int32_t)pos_mp) continue;
        size_t p_62 = (size_t)p_62_i;

        size_t p_tramp = p_3a + 20 + l_ok;
        if (p_62 < p_tramp + 54) continue;

        if (pos_mp < 8 || pos_mp + 12 > m.clen) continue;
        size_t p_91 = pos_mp - 8, p_93 = pos_mp - 4, p_97 = pos_mp + 4, p_9a = pos_mp + 10;
        if (m.code[p_91] != 0x1a || rd16(m.code + p_91 + 2) != sid_one ||
            m.code[p_93] != 0x54 || m.code[p_97] != 0x6e || m.code[p_97 + 1] != 0x30 ||
            m.code[p_9a] != 0x0e) continue;
        if (dex_branch_inside(m.code, m.clen, p_91, p_9a)) continue;

        /* Verify all external branches into (p_3a, p_62) ONLY target pos_emp and can retarget to p_62 */
        int bad = 0;
        for (size_t j = 0; j < m.clen; ) {
            size_t st = dex_insn_step(m.code, m.clen, j);
            if (st == 0 || j + st > m.clen) { bad = 1; break; }
            if (j >= p_3a && j < p_62) { j += st; continue; }
            uint8_t op = m.code[j];
            int32_t tgt = -1;
            if (op == 0x28 && st == 2)                    tgt = (int32_t)j + (int32_t)(int8_t)m.code[j + 1] * 2;
            else if (op == 0x29 && st == 4)               tgt = (int32_t)j + (int32_t)(int16_t)rd16(m.code + j + 2) * 2;
            else if (op == 0x2a && st == 6)               tgt = (int32_t)j + (int32_t)rd32(m.code + j + 2) * 2;
            else if (op >= 0x32 && op <= 0x3d && st == 4) tgt = (int32_t)j + (int32_t)(int16_t)rd16(m.code + j + 2) * 2;
            if (tgt > (int32_t)p_3a && tgt < (int32_t)p_62) {
                if (tgt != (int32_t)pos_emp) { bad = 1; break; }
                int32_t nd = ((int32_t)p_62 - (int32_t)j) / 2;
                if (op == 0x28 && (nd < -128 || nd > 127)) { bad = 1; break; }
                if (op != 0x28 && op != 0x2a && (nd < -32768 || nd > 32767)) { bad = 1; break; }
            }
            j += st;
        }
        if (bad) continue;

        int32_t d_ex   = (int32_t)(p_62 - p_3a) / 2;
        int32_t d_ln   = (int32_t)(p_62 - (p_3a + 14)) / 2;
        int32_t d_ok   = (int32_t)(p_62 - (p_3a + 18 + l_ok)) / 2;
        int32_t d_tail = ((int32_t)p_tramp - (int32_t)(p_91 + 4)) / 2;
        if (d_ex <= 0 || d_ex > 0x7FFF || d_ln <= 0 || d_ln > 0x7FFF ||
            d_ok <= 0 || d_ok > 127 || d_tail < -32768 || d_tail > 32767) continue;

        uint8_t v_exif = (uint8_t)(m.code[p_93 + 1] & 0x0Fu);
        uint8_t scratch[3];
        int sc = 0;
        for (uint8_t r = 0; r < 16 && sc < 3; r++) {
            if (r != v_exif) scratch[sc++] = r;
        }
        if (sc < 3) continue;

        /* Save original position-independent slices before rewriting */
        uint8_t len_blk[10], ok_blk[12], iget_ex[4];
        memcpy(len_blk, m.code + pos_len, 10);
        memcpy(ok_blk,  m.code + p_57, l_ok);
        memcpy(iget_ex, m.code + p_93, 4);

        /* Retarget external branches targeting pos_emp -> p_62 */
        for (size_t j = 0; j < m.clen; ) {
            size_t st = dex_insn_step(m.code, m.clen, j);
            if (st == 0 || j + st > m.clen) break;
            if (j >= p_3a && j < p_62) { j += st; continue; }
            uint8_t op = m.code[j];
            int32_t tgt = -1;
            if (op == 0x28 && st == 2)                    tgt = (int32_t)j + (int32_t)(int8_t)m.code[j + 1] * 2;
            else if (op == 0x29 && st == 4)               tgt = (int32_t)j + (int32_t)(int16_t)rd16(m.code + j + 2) * 2;
            else if (op == 0x2a && st == 6)               tgt = (int32_t)j + (int32_t)rd32(m.code + j + 2) * 2;
            else if (op >= 0x32 && op <= 0x3d && st == 4) tgt = (int32_t)j + (int32_t)(int16_t)rd16(m.code + j + 2) * 2;
            if (tgt == (int32_t)pos_emp) {
                int32_t nd = ((int32_t)p_62 - (int32_t)j) / 2;
                if (op == 0x28)      m.code[j + 1] = (uint8_t)(int8_t)nd;
                else if (op == 0x2a) wr32(m.code + j + 2, (uint32_t)nd);
                else                 wr16(m.code + j + 2, (uint16_t)(int16_t)nd);
            }
            j += st;
        }

        /* Emit compacted [p_3a .. p_62) with 54B ZoomManager.apply(v_exif) + return-void cave */
        uint8_t *dst = m.code + p_3a;
        memset(dst, 0, p_62 - p_3a);
        dst[0] = 0x38; dst[1] = v_ex; wr16(dst + 2, (uint16_t)d_ex);
        memcpy(dst + 4, len_blk, 10);
        dst[14] = 0x38; dst[15] = v_len; wr16(dst + 16, (uint16_t)d_ln);
        memcpy(dst + 18, ok_blk, l_ok);
        dst[18 + l_ok] = 0x28; dst[19 + l_ok] = (uint8_t)d_ok;
        write_zm_call1_3reg(m.code + p_tramp, v_exif, scratch[0], scratch[1], scratch[2],
                            (uint16_t)sid_zm, (uint16_t)sid_ap, &rf);
        m.code[p_tramp + 52] = 0x0e;
        m.code[p_tramp + 53] = 0x00;

        /* Emit tail jump [p_91 .. p_9a): iget-object v_exif, v_this, .c ; goto/16 p_tramp */
        memset(m.code + p_91, 0, p_9a - p_91);
        memcpy(m.code + p_91, iget_ex, 4);
        m.code[p_91 + 4] = 0x29;
        m.code[p_91 + 5] = 0x00;
        wr16(m.code + p_91 + 6, (uint16_t)(int16_t)d_tail);
        if (out_hooked) *out_hooked = 1;
        return 1;
    }
    return 0;
}

/* AOSP Universal Leica runtime UV-swap hook (VirtualCameraReprocessor.reprocessImage). */
int apply_aosp_uv_swap_hook(uint8_t *dex, size_t dlen, int *hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t tid_vcr = dex_find_type_id(dex, dlen, &dv, "Lcom/xiaomi/camera/imagecodec/impl/VirtualCameraReprocessor;");
    if (tid_vcr == 0xFFFFFFFFu) return 0;
    uint32_t sid_vcr = dex_find_str_id(dex, dlen, &dv, "VirtualCameraReprocessor");
    uint32_t sid_ap  = dex_find_str_id(dex, dlen, &dv, "apply");
    uint32_t mid_qi  = dex_find_meth_id_shorty(dex, dlen, &dv, "Landroid/media/ImageWriter;", "queueInputImage", "VL");
    uint32_t fid_tag = dex_find_field_id(dex, dlen, &dv, tid_vcr, "TAG", (uint32_t *)0);
    uint32_t fid_wr  = dex_find_field_id(dex, dlen, &dv, tid_vcr, "mReprocessImageWriter", (uint32_t *)0);
    DexReflIds rf;
    if (sid_vcr >= 0x10000u || sid_ap >= 0x10000u || mid_qi >= 0x10000u ||
        fid_tag >= 0x10000u || fid_wr >= 0x10000u || !dex_find_refl_ids(dex, dlen, &dv, &rf)) {
        return 0;
    }

    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.cidx != tid_vcr) { dex_iter_skip_cls(&it); continue; }
        size_t nlen = 0;
        const uint8_t *mn = dex_method_name_str(dex, dlen, &dv, m.midx, &nlen);
        if (!mn || nlen != 14 || memcmp(mn, "reprocessImage", 14) != 0) continue;
        if (!dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "V")) continue;
        if (m.regs < 6 || m.outs < 3 || m.clen < 64) continue;

        for (size_t q = 0; q < m.clen; ) {
            size_t st = dex_insn_step(m.code, m.clen, q);
            if (st == 0 || q + st > m.clen) break;
            if (m.code[q] == 0x6e && st == 6 && rd16(m.code + q + 2) == mid_qi &&
                q >= 58 && m.code[q - 4] == 0x54 && rd16(m.code + q - 2) == fid_wr) {
                uint8_t v_this = (uint8_t)((m.code[q - 3] >> 4) & 0x0Fu);
                size_t log_start = (size_t)-1;
                size_t scan_lo = (q > 80) ? (q - 80) : 0;
                for (size_t j = 0; j < q; ) {
                    size_t js = dex_insn_step(m.code, m.clen, j);
                    if (js == 0 || j + js > q) break;
                    if (j >= scan_lo && m.code[j] == 0x62 && js == 4 && rd16(m.code + j + 2) == fid_tag)
                        log_start = j;
                    j += js;
                }
                if (log_start != (size_t)-1 && q + 6 - log_start >= 54 && v_this == 1) {
                    int linear = 1;
                    for (size_t j = log_start; j < q; ) {
                        size_t js = dex_insn_step(m.code, m.clen, j);
                        if (js == 0 || j + js > q) { linear = 0; break; }
                        uint8_t op = m.code[j];
                        if ((op >= 0x0e && op <= 0x11) || (op >= 0x27 && op <= 0x3d)) { linear = 0; break; }
                        j += js;
                    }
                    if (linear) {
                        size_t span = (q + 6) - log_start;
                        size_t w = write_zm_apply_refl(m.code + log_start, v_this, 2, 3, 0, 4, 5,
                                                       (uint16_t)sid_vcr, 0, 0, (uint16_t)sid_ap, &rf);
                        if (w <= span) {
                            memset(m.code + log_start + w, 0, span - w);
                            *hooked = 1;
                            return 1;
                        }
                    }
                }
            }
            q += st;
        }
    }
    return 0;
}
