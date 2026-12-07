/*
 * dex_vpu_v3.c — Garnet Cam Tweaks v3.0 (Round 2) VPU / Native 2.7K / Front Slow-Mo / Audio DEX patchers.
 * Fully ProGuard-independent (verified across OOS16, HyperOS 4, and Universal Leica APKs).
 */
#include "patcher.h"

/* Find a DEX string (<65536) ending with `suf`, returning its sid and start offset of `suf`. */
static uint32_t dex_find_str_suffix(const uint8_t *dex, size_t dlen, const DexView *dv,
                                    const char *suf, uint16_t *out_off) {
    size_t slen = xstrlen(suf);
    uint32_t lim = (dv->str_cnt < 0x10000u) ? dv->str_cnt : 0x10000u;
    for (uint32_t i = 0; i < lim; i++) {
        size_t l = 0;
        const uint8_t *s = dex_get_str(dex, dlen, dv, i, &l);
        if (s && l >= slen && (l - slen) <= 0x7FFFu && memcmp(s + (l - slen), suf, slen) == 0) {
            *out_off = (uint16_t)(l - slen);
            return i;
        }
    }
    return 0xFFFFFFFFu;
}

/* Emit Class.forName(v0).getMethod("apply", Object.class).invoke(null, v_arg) tail (50B; v0 holds class name). */
static size_t write_zm_apply_tail(uint8_t *dst, uint8_t v_arg, uint16_t sid_ap, const DexReflIds *rf) {
    size_t w = 0;
    dst[w++] = 0x71; dst[w++] = 0x10; wr16(dst + w, rf->mid_fn); w += 2;
    dst[w++] = 0x00; dst[w++] = 0x00;
    dst[w++] = 0x0c; dst[w++] = 0x00;
    dst[w++] = 0x12; dst[w++] = 0x11;
    dst[w++] = 0x12; dst[w++] = 0x02;
    dst[w++] = 0x23; dst[w++] = 0x13; wr16(dst + w, rf->tid_ca); w += 2;
    dst[w++] = 0x1c; dst[w++] = 0x04; wr16(dst + w, rf->tid_ob); w += 2;
    dst[w++] = 0x4d; dst[w++] = 0x04; dst[w++] = 0x03; dst[w++] = 0x02;
    dst[w++] = 0x1a; dst[w++] = 0x04; wr16(dst + w, sid_ap); w += 2;
    dst[w++] = 0x6e; dst[w++] = 0x30; wr16(dst + w, rf->mid_gm); w += 2;
    dst[w++] = 0x40; dst[w++] = 0x03;
    dst[w++] = 0x0c; dst[w++] = 0x00;
    dst[w++] = 0x23; dst[w++] = 0x13; wr16(dst + w, rf->tid_oa); w += 2;
    dst[w++] = 0x4d; dst[w++] = v_arg; dst[w++] = 0x03; dst[w++] = 0x02;
    dst[w++] = 0x6e; dst[w++] = 0x30; wr16(dst + w, rf->mid_in); w += 2;
    dst[w++] = 0x20; dst[w++] = 0x03;
    return w;
}

/* Target 3:
 * Hook LGa/h;->o(Landroid/media/MediaFormat;)V right before MediaCodec.configure (LGa/c;->f)
 * by replacing the dead MediaTek-only vendor.mtk.venc block with ZoomManager.apply(mediaFormat). */
int apply_video_format_hook(uint8_t *dex, size_t dlen, int *out_zm_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t sid_mtk = dex_find_str_id(dex, dlen, &dv,
                           "vendor.mtk.venc.output.stream.info.is-single-nal");
    if (sid_mtk == 0xFFFFFFFFu) return 0;

    uint32_t sid_zm  = dex_find_str_id(dex, dlen, &dv, "ZoomManager");
    uint32_t sid_mzm = dex_find_str_id(dex, dlen, &dv, "mZoomManager");
    uint32_t sid_ap  = dex_find_str_id(dex, dlen, &dv, "apply");
    uint32_t mid_sub = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/String;", "substring", "LI");
    uint32_t mid_cat = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/String;", "concat", "LL");
    DexReflIds rf;
    if (sid_ap >= 0x10000u || !dex_find_refl_ids(dex, dlen, &dv, &rf)) return 0;

    /* Name construction mode: 0="ZoomManager", 1="mZoomManager".sub(1), 2="*Zoom".sub+"*Manager".sub */
    int mode = 0;
    uint32_t sid_z = 0xFFFFFFFFu, sid_m = 0xFFFFFFFFu;
    uint16_t off_z = 0, off_m = 0;
    if (sid_zm < 0x10000u) {
        mode = 0;
    } else if (sid_mzm < 0x10000u && mid_sub < 0x10000u) {
        mode = 1;
    } else if (mid_sub < 0x10000u && mid_cat < 0x10000u) {
        sid_z = dex_find_str_suffix(dex, dlen, &dv, "Zoom", &off_z);
        sid_m = dex_find_str_suffix(dex, dlen, &dv, "Manager", &off_m);
        if (sid_z >= 0x10000u || sid_m >= 0x10000u) return 0;
        mode = 2;
    } else {
        return 0;
    }

    int edits = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.tries != 0 || m.ins != 2 || m.regs != 4 || m.clen < 100) continue;
        if (!dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "VL")) continue;
        if (!dex_code_has_str(m.code, m.clen, sid_mtk, 0)) continue;

        uint8_t *code = m.code;
        size_t clen = m.clen;
        /* Verify canonical prologue: const/4 v0, 1; invoke-virtual {v2, v3, v0}, LGa/c;->f */
        if (code[0] != 0x12 || code[1] != 0x10 || code[2] != 0x6e || code[3] != 0x30 ||
            code[6] != 0x32 || code[7] != 0x00) continue;
        /* Verify canonical epilogue: iget-object v2, v2, c; invoke-virtual {v2}, start(); return-void */
        if (code[clen - 12] != 0x54 || code[clen - 11] != 0x22 ||
            code[clen - 8]  != 0x6e || code[clen - 7]  != 0x10 ||
            code[clen - 4]  != 0x02 || code[clen - 3]  != 0x00 ||
            code[clen - 2]  != 0x0e || code[clen - 1]  != 0x00) continue;

        uint16_t mid_f     = rd16(code + 4);
        uint16_t fid_c     = rd16(code + clen - 10);
        uint16_t mid_start = rd16(code + clen - 6);

        size_t need = (mode == 0 ? 54u : (mode == 1 ? 62u : 90u)) + 20u;
        if (clen < need) continue;

        /* Bump regs 4 -> 7 so params shift to v5=this, v6=MediaFormat, scratch v0..v4 */
        wr16(dex + m.coff, 7);
        if (m.outs < 3) wr16(dex + m.coff + 4, 3);

        size_t w = 0;
        if (mode == 2) {
            /* v0 = (*Zoom).substring(off_z).concat((*Manager).substring(off_m)) = "ZoomManager" (40B) */
            code[w++] = 0x1a; code[w++] = 0x00; wr16(code + w, (uint16_t)sid_z); w += 2;
            code[w++] = 0x13; code[w++] = 0x01; wr16(code + w, off_z); w += 2;
            code[w++] = 0x6e; code[w++] = 0x20; wr16(code + w, (uint16_t)mid_sub); w += 2;
            code[w++] = 0x10; code[w++] = 0x00;
            code[w++] = 0x0c; code[w++] = 0x00;
            code[w++] = 0x1a; code[w++] = 0x01; wr16(code + w, (uint16_t)sid_m); w += 2;
            code[w++] = 0x13; code[w++] = 0x02; wr16(code + w, off_m); w += 2;
            code[w++] = 0x6e; code[w++] = 0x20; wr16(code + w, (uint16_t)mid_sub); w += 2;
            code[w++] = 0x21; code[w++] = 0x00;
            code[w++] = 0x0c; code[w++] = 0x01;
            code[w++] = 0x6e; code[w++] = 0x20; wr16(code + w, (uint16_t)mid_cat); w += 2;
            code[w++] = 0x10; code[w++] = 0x00;
            code[w++] = 0x0c; code[w++] = 0x00;
            w += write_zm_apply_tail(code + w, 6, (uint16_t)sid_ap, &rf);
        } else {
            w = write_zm_apply_refl(code, 6, 0, 1, 2, 3, 4,
                                    (uint16_t)(mode == 1 ? sid_mzm : sid_zm), mode,
                                    (uint16_t)mid_sub, (uint16_t)sid_ap, &rf);
        }
        /* const/4 v0, 1 */
        code[w++] = 0x12; code[w++] = 0x10;
        /* invoke-virtual {v5, v6, v0}, LGa/c;->f(MediaFormat, I)V */
        code[w++] = 0x6e; code[w++] = 0x30; wr16(code + w, mid_f); w += 2;
        code[w++] = 0x65; code[w++] = 0x00;
        /* iget-object v5, v5, LGa/c;->c:MediaCodec */
        code[w++] = 0x54; code[w++] = 0x55; wr16(code + w, fid_c); w += 2;
        /* invoke-virtual {v5}, MediaCodec;->start()V */
        code[w++] = 0x6e; code[w++] = 0x10; wr16(code + w, mid_start); w += 2;
        code[w++] = 0x05; code[w++] = 0x00;
        /* return-void */
        code[w++] = 0x0e; code[w++] = 0x00;
        memset(code + w, 0, clen - w);

        edits++;
        if (out_zm_hooked) *out_zm_hooked = 1;
        break;
    }
    return edits;
}

/* Emit Class.forName(str.substring(3)).getMethod("apply", Object.class).invoke(null, v_arg) (64B) */
static size_t write_zm_apply_sub3(uint8_t *dst, uint8_t v_arg,
                                  uint16_t sid_gzm, uint16_t mid_sub, uint16_t sid_ap,
                                  const DexReflIds *rf) {
    size_t w = 0;
    /* const-string v0, "getZoomManager"; const/4 v4, 3; v0 = v0.substring(3) */
    dst[w++] = 0x1a; dst[w++] = 0x00; wr16(dst + w, sid_gzm); w += 2;
    dst[w++] = 0x12; dst[w++] = 0x34;
    dst[w++] = 0x6e; dst[w++] = 0x20; wr16(dst + w, mid_sub); w += 2;
    dst[w++] = 0x40; dst[w++] = 0x00;
    dst[w++] = 0x0c; dst[w++] = 0x00;
    w += write_zm_apply_tail(dst + w, v_arg, sid_ap, rf);
    return w;
}

/* Round 3 Item #2 — Native 2.7K (2560x1440 @ 24/30/60fps) in MiuiCam native Resolution/FPS selector
 * + Preview squeeze fix (1920px preview cap & PaintConditionUtil QVGA 4:3 trap bypass) + VideoSAT
 * + Crisp programmatic "2.7K" icon badge on Top Bar (F) & Expand Menu (G) eliminating "2.8K" vector mismatch:
 *   A. ComponentConfigVideoQuality::reInit dead-log tail -> ZoomManager.apply(this)
 *   B. data/j;->d: CamcorderProfile quality 7 -> 1010 remapped to 7 -> 6 (valid 1080p base profile)
 *   C. Lu3/m;->c(Size): cap video preview long-edge at 1920 instead of screen 2712 (fixes 2.7K squeeze)
 *   D. PaintConditionUtil.h: skip CamcorderProfile.get(0, 7) QVGA 320x240 4:3 aspect trap
 *   E. data/j;->o1 VideoSAT switch default -> route "7"/"7,24"/"7,60" to FHD ("6") bitmask case
 *   F. VideoQualityImageViewHolder.updateView -> ZoomManager.apply(videoQualityImageView) (Top Bar 2.7K badge)
 *   G. TopExpandAdapterMM/MenuExpandAdapterMM.onBindViewHolder -> ZoomManager.apply(labelItemView) (Dropdown 2.7K badge) */
int apply_27k_quality_patches(uint8_t *dex, size_t dlen, int *out_zm_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    /* Anchors for A (CCVQ::reInit), D (PaintConditionUtil), E (VideoSAT), F/G (2.7K UI badge) */
    uint32_t sid_ccvq = dex_find_str_id(dex, dlen, &dv, "ComponentConfigVideoQuality::reInit");
    uint32_t sid_rm   = dex_find_str_id(dex, dlen, &dv, "reInit, mode: 0x");
    uint32_t mid_end  = dex_find_meth_id_shorty(dex, dlen, &dv, "Landroid/os/Trace;", "endSection", "V");
    uint32_t sid_zm   = dex_find_str_id(dex, dlen, &dv, "ZoomManager");
    uint32_t sid_mzm  = dex_find_str_id(dex, dlen, &dv, "mZoomManager");
    uint32_t sid_gzm  = dex_find_str_id(dex, dlen, &dv, "getZoomManager");
    uint32_t sid_ap   = dex_find_str_id(dex, dlen, &dv, "apply");
    uint32_t mid_sub  = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/String;", "substring", "LI");
    DexReflIds rf;
    int can_zm_refl = 0, name_mode = 0; /* 0=zm, 1=mzm.sub(1), 3=gzm.sub(3) */
    uint16_t sid_name = 0;
    if (sid_ap < 0x10000u && dex_find_refl_ids(dex, dlen, &dv, &rf)) {
        if (sid_zm < 0x10000u) {
            sid_name = (uint16_t)sid_zm; name_mode = 0; can_zm_refl = 1;
        } else if (sid_mzm < 0x10000u && mid_sub < 0x10000u) {
            sid_name = (uint16_t)sid_mzm; name_mode = 1; can_zm_refl = 1;
        } else if (sid_gzm < 0x10000u && mid_sub < 0x10000u) {
            sid_name = (uint16_t)sid_gzm; name_mode = 3; can_zm_refl = 1;
        }
    }
    int can_hook_ccvq = can_zm_refl && sid_ccvq != 0xFFFFFFFFu && sid_rm != 0xFFFFFFFFu && mid_end < 0x10000u;

    uint32_t tid_vqivh = dex_find_type_id(dex, dlen, &dv,
                             "Lcom/android/camera2/compat/theme/custom/mm/top/topbarview/bus/VideoQualityImageViewHolder;");
    uint32_t sid_uv    = dex_find_str_id(dex, dlen, &dv, "updateView");
    uint32_t mid_linit = dex_find_meth_id_shorty(dex, dlen, &dv,
                             "Lcom/android/camera2/compat/theme/custom/mm/top/LabelItemViewMM;", "initView", "VZL");
    uint32_t sid_obvh  = dex_find_str_id(dex, dlen, &dv, "onBindViewHolder");

    uint32_t sid_4x3 = dex_find_str_id(dex, dlen, &dv, "4x3");
    uint32_t mid_hp  = dex_find_meth_id_shorty(dex, dlen, &dv, "Landroid/media/CamcorderProfile;", "hasProfile", "ZII");
    uint32_t sid_sat = dex_find_str_id(dex, dlen, &dv, "pref_camera_video_sat_enable_key");
    uint32_t sid_660 = dex_find_str_id(dex, dlen, &dv, "6,60");

    static const uint8_t sig_7_1010[10] = {0x12, 0x70, 0x33, 0x03, 0x04, 0x00, 0x13, 0x03, 0xf2, 0x03};
    static const uint8_t sig_720[10]    = {0x13, 0x01, 0xd0, 0x02, 0x35, 0x10, 0x03, 0x00, 0x28, 0x0a};

    int edits = 0;
    int done_a = 0, done_b = 0, done_c = 0, done_d = 0, done_e = 0, done_f = 0, done_g = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        /* A. ComponentConfigVideoQuality::reInit dead-log tail -> ZoomManager.apply(this) */
        if (!done_a && can_hook_ccvq && m.tries == 0 && m.regs >= 16 && m.ins == 5 &&
            m.outs >= 3 && m.clen >= 200 && dex_code_has_str(m.code, m.clen, sid_ccvq, 0)) {
            size_t pos_rm = 0;
            if (dex_code_has_str(m.code, m.clen, sid_rm, &pos_rm) &&
                pos_rm >= 4 && m.code[pos_rm - 4] == 0x22) {
                size_t p_start = pos_rm - 4;
                size_t p_end = 0;
                for (size_t q = pos_rm; q + 6 <= m.clen; ) {
                    size_t st = dex_insn_step(m.code, m.clen, q);
                    if (!st) break;
                    if (st == 6 && m.code[q] == 0x71 && m.code[q + 1] == 0x00 &&
                        rd16(m.code + q + 2) == (uint16_t)mid_end) {
                        p_end = q;
                        break;
                    }
                    q += st;
                }
                size_t need = (name_mode == 0) ? 58u : (name_mode == 1 ? 66u : 68u);
                if (p_end > p_start && (p_end - p_start) >= need &&
                    !dex_branch_inside(m.code, m.clen, p_start, p_end)) {
                    uint8_t *dst = m.code + p_start;
                    uint16_t v_this = (uint16_t)(m.regs - m.ins);
                    /* move-object/from16 v5, v_this */
                    dst[0] = 0x08; dst[1] = 0x05; wr16(dst + 2, v_this);
                    size_t w = 4;
                    if (name_mode == 3) {
                        w += write_zm_apply_sub3(dst + 4, 5, sid_name, (uint16_t)mid_sub,
                                                 (uint16_t)sid_ap, &rf);
                    } else {
                        w += write_zm_apply_refl(dst + 4, 5, 0, 1, 2, 3, 4, sid_name,
                                                 name_mode, (uint16_t)mid_sub, (uint16_t)sid_ap, &rf);
                    }
                    memset(dst + w, 0, (p_end - p_start) - w);
                    edits++;
                    done_a = 1;
                    if (out_zm_hooked) *out_zm_hooked = 1;
                }
            }
        }

        /* B. data/j;->d: CamcorderProfile quality 7 -> 1010 remapped to 7 -> 6 (1080p base) */
        if (!done_b && m.tries == 0 && m.ins == 2 && m.clen >= 24 && m.clen <= 160 &&
            dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "LII")) {
            size_t q = find_bytes(m.code, m.clen, sig_7_1010, sizeof(sig_7_1010), 0);
            if (q != (size_t)-1) {
                m.code[q + 8] = 0x06;
                m.code[q + 9] = 0x00;
                edits++;
                done_b = 1;
            }
        }

        /* C. Lu3/m;->c(Size): cap video preview width threshold at 1920 instead of screen 2712 */
        if (!done_c && m.tries == 0 && m.ins == 1 && m.regs == 6 &&
            m.clen >= 64 && m.clen <= 200 && dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "LL")) {
            if (m.code[0] == 0x6e && m.code[6] == 0x0a &&
                m.code[8] == 0x60 && m.code[9] == 0x01 &&
                m.code[12] == 0x36 && m.code[13] == 0x10 &&
                memcmp(m.code + 24, sig_720, sizeof(sig_720)) == 0) {
                /* sget v1, Ls0/d;->h:I  ->  const/16 v1, 1920 */
                m.code[8]  = 0x13;
                m.code[9]  = 0x01;
                m.code[10] = 0x80;
                m.code[11] = 0x07;
                edits++;
                done_c = 1;
            }
        }

        /* D. PaintConditionUtil.h: bypass CamcorderProfile.get(0, 7) QVGA 320x240 4:3 trap */
        if (!done_d && sid_4x3 != 0xFFFFFFFFu && mid_hp < 0x10000u &&
            m.tries == 0 && m.regs >= 16 && m.clen >= 120 &&
            dex_code_has_str(m.code, m.clen, sid_4x3, 0)) {
            size_t pos_hp = 0;
            if (dex_code_has_invoke(m.code, m.clen, mid_hp, &pos_hp) && pos_hp >= 4 &&
                m.code[pos_hp - 4] == 0x32 && m.code[pos_hp - 3] == 0x5f &&
                m.code[pos_hp - 2] == 0x16 && m.code[pos_hp - 1] == 0x00) {
                /* if-eq v15, v5, +0x16  ->  goto +0x16; nop */
                m.code[pos_hp - 4] = 0x28;
                m.code[pos_hp - 3] = 0x16;
                m.code[pos_hp - 2] = 0x00;
                m.code[pos_hp - 1] = 0x00;
                edits++;
                done_d = 1;
            }
        }

        /* E. data/j;->o1 VideoSAT: route default ("7"/"7,24"/"7,60") into Case 2 ("6" FHD bitmask) */
        if (!done_e && sid_sat != 0xFFFFFFFFu && sid_660 != 0xFFFFFFFFu &&
            m.clen >= 200 && dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "ZIL") &&
            dex_code_has_str(m.code, m.clen, sid_sat, 0) &&
            dex_code_has_str(m.code, m.clen, sid_660, 0)) {
            for (size_t q = 0; q + 52 <= m.clen; ) {
                size_t st = dex_insn_step(m.code, m.clen, q);
                if (!st) break;
                if (st == 6 && m.code[q] == 0x2b && m.code[q + 1] == 0x03 &&
                    m.code[q + 6]  == 0x01 && m.code[q + 7]  == 0x7c &&
                    m.code[q + 8]  == 0x28 && m.code[q + 9]  == 0x3c &&
                    m.code[q + 44] == 0x38 && m.code[q + 45] == 0x0c &&
                    m.code[q + 46] == 0x04 && m.code[q + 47] == 0x00 &&
                    m.code[q + 48] == 0x13 && m.code[q + 49] == 0x00 &&
                    m.code[q + 50] == 0x00 && m.code[q + 51] == 0x04) {
                    /* move v12, v7; goto +0x3c  ->  goto +0x13 (Case 2 "6" FHD); nop */
                    m.code[q + 6] = 0x28;
                    m.code[q + 7] = 0x13;
                    m.code[q + 8] = 0x00;
                    m.code[q + 9] = 0x00;
                    edits++;
                    done_e = 1;
                    break;
                }
                q += st;
            }
        }

        /* F. VideoQualityImageViewHolder.updateView -> ZoomManager.apply(videoQualityImageView) */
        if (!done_f && can_zm_refl && name_mode != 3 &&
            tid_vqivh != 0xFFFFFFFFu && sid_uv != 0xFFFFFFFFu &&
            m.cidx == tid_vqivh && m.tries == 0 && m.regs == 8 && m.ins == 2 &&
            m.outs >= 3 && m.clen == 256 && dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "VL") &&
            (size_t)dv.meth_off + (size_t)m.midx * 8 + 8 <= dlen &&
            rd32(dex + dv.meth_off + (size_t)m.midx * 8 + 4) == sid_uv) {
            if (m.code[0x50] == 0x6e && m.code[0x51] == 0x20 &&
                m.code[0x54] == 0x50 && m.code[0x55] == 0x00 &&
                m.code[0x5a] == 0x6e && m.code[0x5b] == 0x20 &&
                m.code[0x5e] == 0x10 && m.code[0x5f] == 0x00 &&
                m.code[0x60] == 0x38 && m.code[0x61] == 0x07 &&
                rd16(m.code + 0x62) == 0x004fu &&
                m.code[0xfe] == 0x0e && m.code[0xff] == 0x00 &&
                !dex_branch_inside(m.code, m.clen, 0x60, 0xfe)) {
                m.code[0x60] = 0x07; m.code[0x61] = 0x05; /* move-object v5, v0 */
                size_t w = 2u + write_zm_apply_refl(m.code + 0x62, 5, 0, 1, 2, 3, 4,
                                                    sid_name, name_mode, (uint16_t)mid_sub,
                                                    (uint16_t)sid_ap, &rf);
                memset(m.code + 0x60 + w, 0, (0xfe - 0x60) - w);
                edits++;
                done_f = 1;
                if (out_zm_hooked) *out_zm_hooked = 1;
            }
        }

        /* G. TopExpandAdapterMM/MenuExpandAdapterMM.onBindViewHolder -> ZoomManager.apply(labelItemView) */
        if (!done_g && can_zm_refl && name_mode != 3 &&
            mid_linit < 0x10000u && sid_obvh != 0xFFFFFFFFu &&
            m.tries == 0 && m.regs == 8 && m.ins == 3 && m.outs >= 3 && m.clen == 320 &&
            dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "VLI") &&
            (size_t)dv.meth_off + (size_t)m.midx * 8 + 8 <= dlen &&
            rd32(dex + dv.meth_off + (size_t)m.midx * 8 + 4) == sid_obvh &&
            dex_code_has_invoke(m.code, m.clen, mid_linit, 0)) {
            if (m.code[0xae] == 0x62 && m.code[0xaf] == 0x07 &&
                m.code[0xb6] == 0x38 && m.code[0xb7] == 0x07 &&
                rd16(m.code + 0xb8) == 0x003au &&
                m.code[0x12a] == 0x6e && m.code[0x12b] == 0x20 &&
                m.code[0x12e] == 0x21 && m.code[0x12f] == 0x00 &&
                m.code[0x13e] == 0x0e && m.code[0x13f] == 0x00 &&
                !dex_branch_inside(m.code, m.clen, 0xae, 0x130)) {
                /* Hoist 0095: v1.setContentDescription(v2) to 0057 so ZoomManager sees label */
                memcpy(m.code + 0xae, m.code + 0x12a, 6);
                size_t w = 6u + write_zm_apply_refl(m.code + 0xb4, 1, 3, 4, 5, 6, 7,
                                                    sid_name, name_mode, (uint16_t)mid_sub,
                                                    (uint16_t)sid_ap, &rf);
                memset(m.code + 0xae + w, 0, (0x130 - 0xae) - w);
                edits++;
                done_g = 1;
                if (out_zm_hooked) *out_zm_hooked = 1;
            }
        }
    }
    return edits;
}

/* Target 2 (Front Cam OV16A1Q 1080p 120fps Slow-Mo):
 * Pass 1: Locate Common's front-max-fps ()S method via anchor string in ComponentConfigSlowMotion. */
void find_front_slowmo_target(const uint8_t *dex, size_t dlen, FrontSlowTarget *tgt) {
    if (tgt->found) return;
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return;

    uint32_t sid_anchor = dex_find_str_id(dex, dlen, &dv,
                              "Please check Product Design, font only support 120FPS, current is");
    if (sid_anchor == 0xFFFFFFFFu) return;

    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, (uint8_t *)dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (!dex_code_has_str(m.code, m.clen, sid_anchor, 0)) continue;
        int s_cnt = 0;
        for (size_t q = 0; q + 6 <= m.clen; ) {
            size_t st = dex_insn_step(m.code, m.clen, q);
            if (!st) break;
            if (st == 6 && m.code[q] == 0x6e && m.code[q + 1] == 0x10) {
                uint16_t mid = rd16(m.code + q + 2);
                if (dex_meth_shorty_eq(dex, dlen, &dv, mid, "S")) {
                    if (++s_cnt == 2) {
                        if ((size_t)dv.meth_off + (size_t)mid * 8 + 8 <= dlen) {
                            uint16_t cidx = rd16(dex + dv.meth_off + (size_t)mid * 8);
                            size_t cl = 0, ml = 0;
                            const uint8_t *cs = dex_class_type_str(dex, dlen, &dv, cidx, &cl);
                            const uint8_t *ms = dex_method_name_str(dex, dlen, &dv, mid, &ml);
                            if (cs && ms && cl > 0 && cl < sizeof(tgt->cls) && ml > 0 && ml < sizeof(tgt->mth)) {
                                memcpy(tgt->cls, cs, cl); tgt->cls[cl] = '\0';
                                memcpy(tgt->mth, ms, ml); tgt->mth[ml] = '\0';
                                tgt->found = 1;
                            }
                        }
                        return;
                    }
                }
            }
            q += st;
        }
    }
}

/* Pass 2: Capture Common's 10B FPS_0 getter body (sget-object FPS_0; iget-short; return),
 * then patch Common AND every device subclass (Peridot/CommonNote/Garnet, per-class XOR safe)
 * whose front-max-fps ()S returns that exact FPS_0 body -> const/16 v0, 120; return v0. */
int apply_front_slowmo_120_patch(uint8_t *dex, size_t dlen, const FrontSlowTarget *tgt) {
    if (!tgt->found) return 0;
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t tid_common = dex_find_type_id(dex, dlen, &dv, tgt->cls);
    uint32_t sid_mth    = dex_find_str_id(dex, dlen, &dv, tgt->mth);
    if (tid_common == 0xFFFFFFFFu || sid_mth == 0xFFFFFFFFu) return 0;

    uint8_t fps0_body[10];
    int got_fps0 = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.cidx != tid_common) { dex_iter_skip_cls(&it); continue; }
        if (m.tries != 0 || m.clen != 10 || m.regs < 1) continue;
        if (!dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "S")) continue;
        uint32_t nidx = rd32(dex + dv.meth_off + (size_t)m.midx * 8 + 4);
        if (nidx != sid_mth) continue;
        if (m.code[0] == 0x62 && m.code[4] == 0x58 && m.code[8] == 0x0f) {
            memcpy(fps0_body, m.code, 10);
            got_fps0 = 1;
            break;
        }
    }
    if (!got_fps0) return 0;

    int edits = 0;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.tries != 0 || m.clen != 10 || m.regs < 1) continue;
        uint32_t nidx = rd32(dex + dv.meth_off + (size_t)m.midx * 8 + 4);
        if (nidx != sid_mth) continue;
        if (!dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "S")) continue;
        if (memcmp(m.code, fps0_body, 10) != 0) continue;

        /* const/16 v0, 120; return v0; nop; nop */
        m.code[0] = 0x13; m.code[1] = 0x00; m.code[2] = 0x78; m.code[3] = 0x00;
        m.code[4] = 0x0f; m.code[5] = 0x00;
        m.code[6] = 0x00; m.code[7] = 0x00; m.code[8] = 0x00; m.code[9] = 0x00;
        edits++;
    }
    return edits;
}

/* Target 4 (Audio AGC live A/B test hook):
 * Hook LFa/b;->d(AudioFormat, IIII)V in the dead Log.d window (0x0044..0x0062, outside try[0])
 * to call ZoomManager.apply(this) before AudioRecord$Builder reads audioSource.
 * r_tmp=5 holds String "apply" on exit, preserving ART verifier String type on v5 for catch handler. */
int apply_audio_source_hook(uint8_t *dex, size_t dlen, int *out_zm_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t sid_log = dex_find_str_id(dex, dlen, &dv, "initAudioRecorder bufferSize =  ");
    uint32_t tid_arb = dex_find_type_id(dex, dlen, &dv, "Landroid/media/AudioRecord$Builder;");
    if (sid_log == 0xFFFFFFFFu || tid_arb >= 0x10000u) return 0;

    uint32_t sid_zm  = dex_find_str_id(dex, dlen, &dv, "ZoomManager");
    uint32_t sid_mzm = dex_find_str_id(dex, dlen, &dv, "mZoomManager");
    uint32_t sid_ap  = dex_find_str_id(dex, dlen, &dv, "apply");
    uint32_t mid_sub = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/String;", "substring", "LI");
    DexReflIds rf;
    if (sid_ap >= 0x10000u || !dex_find_refl_ids(dex, dlen, &dv, &rf)) return 0;
    int use_sub = (sid_zm >= 0x10000u);
    if (use_sub && (sid_mzm >= 0x10000u || mid_sub >= 0x10000u)) return 0;

    int edits = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.ins != 6 || m.regs != 8 || m.outs < 3 || m.clen < 200) continue;
        if (!dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "VLIIII")) continue;
        size_t p_log = 0;
        if (!dex_code_has_str(m.code, m.clen, sid_log, &p_log)) continue;

        /* Find new-instance AudioRecord$Builder right after the dead Log.d window */
        size_t p_end = 0;
        for (size_t q = p_log; q + 4 <= m.clen && q <= p_log + 96; ) {
            size_t st = dex_insn_step(m.code, m.clen, q);
            if (!st) break;
            if (st == 4 && m.code[q] == 0x22 && rd16(m.code + q + 2) == (uint16_t)tid_arb) {
                p_end = q;
                break;
            }
            q += st;
        }
        size_t need = use_sub ? 62u : 54u;
        if (p_end <= p_log || (p_end - p_log) < need) continue;
        if (dex_range_in_try(dex, dlen, m.coff, m.tries, m.clen, p_log, p_end)) continue;
        if (dex_branch_inside(m.code, m.clen, p_log, p_end)) continue;

        /* v2 = this, scratch v0, v1, v3, v4, r_tmp=v5 (left holding String "apply" for catch Log.e) */
        size_t w = write_zm_apply_refl(m.code + p_log, 2, 0, 1, 3, 4, 5,
                                       (uint16_t)(use_sub ? sid_mzm : sid_zm), use_sub,
                                       (uint16_t)mid_sub, (uint16_t)sid_ap, &rf);
        memset(m.code + p_log + w, 0, (p_end - p_log) - w);
        edits++;
        if (out_zm_hooked) *out_zm_hooked = 1;
        break;
    }
    return edits;
}
