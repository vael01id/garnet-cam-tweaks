/*
 * dex_features.c — Mid-recording Video Flip, Pro RAW / Canon Log & Open Gate 4:3 DEX patchers.
 */
#include "patcher.h"

/* Unlock Rear <-> Front camera flip during Video (162) recording & hook VideoModule lifecycle. */
int apply_video_flip_patches(uint8_t *dex, size_t dlen, int *out_zm_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t tid_fba = dex_find_type_id(dex, dlen, &dv, "Lcom/android/camera/fragment/bottom/action/FragmentBottomAction;");
    uint32_t tid_vm  = dex_find_type_id(dex, dlen, &dv, "Lcom/android/camera/module/VideoModule;");
    if (tid_fba == 0xFFFFFFFFu && tid_vm == 0xFFFFFFFFu) return 0;

    uint32_t sid_cpk = (tid_fba != 0xFFFFFFFFu) ? dex_find_str_id(dex, dlen, &dv, "onClick: v9_camera_picker") : 0xFFFFFFFFu;
    uint32_t sid_zm = 0xFFFFFFFFu, sid_b = 0xFFFFFFFFu, sid_c = 0xFFFFFFFFu, sid_d = 0xFFFFFFFFu;
    uint32_t mid_stop_vid = 0xFFFFFFFFu, sid_on_inact = 0xFFFFFFFFu, sid_rel_rec = 0xFFFFFFFFu, sid_rel_surf = 0xFFFFFFFFu;
    uint32_t tid_rc = 0xFFFFFFFFu, tid_rt = 0xFFFFFFFFu, fid_rc_f = 0xFFFFFFFFu, fid_rt_f = 0xFFFFFFFFu;
    DexReflIds rf;
    int can_vm = 0;

    if (tid_vm != 0xFFFFFFFFu) {
        sid_zm = dex_find_str_id(dex, dlen, &dv, "ZoomManager");
        sid_b  = dex_find_str_id(dex, dlen, &dv, "b");
        sid_c  = dex_find_str_id(dex, dlen, &dv, "c");
        sid_d  = dex_find_str_id(dex, dlen, &dv, "d");
        can_vm = (sid_zm < 0x10000u && sid_b < 0x10000u && sid_c < 0x10000u && sid_d < 0x10000u &&
                  dex_find_refl_ids(dex, dlen, &dv, &rf));
        mid_stop_vid = dex_find_meth_id_shorty(dex, dlen, &dv, "Lcom/android/camera/module/VideoModule;", "stopVideoRecording", "ZZ");
        sid_on_inact = dex_find_str_id(dex, dlen, &dv, "onInactive: ");
        sid_rel_rec  = dex_find_str_id(dex, dlen, &dv, "releaseRecorder");
        sid_rel_surf = dex_find_str_id(dex, dlen, &dv, "releaseRecordSurface: ");
        uint32_t tid_z = dex_find_type_id(dex, dlen, &dv, "Z");
        if (dex_find_field_id(dex, dlen, &dv, tid_vm, "mRecorderController", &tid_rc) < 0x10000u && tid_rc < 0x10000u) {
            fid_rc_f = dex_find_field_id(dex, dlen, &dv, tid_rc, "f", &tid_rt);
            if (fid_rc_f < 0x10000u && tid_rt < 0x10000u && tid_z != 0xFFFFFFFFu) {
                uint32_t rt_t = 0xFFFFFFFFu;
                uint32_t f = dex_find_field_id(dex, dlen, &dv, tid_rt, "f", &rt_t);
                if (f < 0x10000u && rt_t == tid_z) fid_rt_f = f;
            }
        }
    }

    int edits = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.cidx != tid_fba && m.cidx != tid_vm && m.cidx != tid_rc) { dex_iter_skip_cls(&it); continue; }
        uint8_t *code = m.code;
        size_t clen = m.clen;

        if (m.cidx == tid_fba) {
            /* 1a. Swap 198 (v9_recording_snap) -> 193 (camera switch) */
            if ((dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "VZZ") ||
                 dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "V")) && clen >= 200) {
                for (size_t q = 0; q + 4 <= clen; ) {
                    size_t st = dex_insn_step(code, clen, q);
                    if (!st) break;
                    if (st == 4 && code[q] == 0x13 && (code[q + 1] & 0xF0u) == 0 &&
                        code[q + 2] == 0xc6 && code[q + 3] == 0x00) {
                        size_t lim = (q + 24 <= clen) ? (q + 24) : clen;
                        for (size_t t = q + st; t + 6 <= lim; ) {
                            size_t tst = dex_insn_step(code, clen, t);
                            if (!tst) break;
                            if (tst == 6 && code[t] == 0x74 && code[t + 1] == 0x06 &&
                                dex_meth_shorty_eq(dex, dlen, &dv, rd16(code + t + 2), "VLZIZL")) {
                                code[q + 2] = 0xc1;
                                edits++;
                                break;
                            }
                            t += tst;
                        }
                    }
                    q += st;
                }
            }
            /* 1b. Mode 162 (VZZ): bypass e0.L() skip & force picker flag .o = true */
            if (dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "VZZ") && clen >= 200) {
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
                                memset(code + q + 8, 0, 4);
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
                                            code[r + 1] = (uint8_t)(0x10u | code[r + 1]);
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
            /* 2. onClick: v9_camera_picker: bypass isDoingAction & isRecording */
            size_t pos_cpk = 0;
            if (sid_cpk != 0xFFFFFFFFu && dex_code_has_str(code, clen, sid_cpk, &pos_cpk)) {
                size_t q = pos_cpk, end = (pos_cpk + 80 <= clen) ? (pos_cpk + 80) : clen;
                int did_b = 0, did_h = 0;
                while (q + 12 <= end) {
                    size_t st = dex_insn_step(code, clen, q);
                    if (!st || q + st > end) break;
                    if (st == 6 && code[q] == 0x71 && code[q + 1] == 0x00 && code[q + 6] == 0x0a) {
                        uint8_t v_res = code[q + 7];
                        if (!did_b && code[q + 8] == 0x39 && code[q + 9] == v_res) {
                            memset(code + q + 8, 0, 4);
                            did_b = 1; edits++;
                        } else if (did_b && !did_h && code[q + 8] == 0x38 && code[q + 9] == v_res) {
                            code[q + 8] = 0x29; code[q + 9] = 0x00;
                            did_h = 1; edits++;
                            break;
                        }
                    }
                    q += st;
                }
            }
        } else if (m.cidx == tid_vm) {
            size_t mnl = 0;
            const uint8_t *mn = dex_method_name_str(dex, dlen, &dv, m.midx, &mnl);
            if (can_vm && m.outs >= 3 && clen >= 76 && mn) {
                /* 3. VideoModule.stopVideoRecording:(Z)Z -> if (fromRelease) ZoomManager.b(this) */
                if (mnl == 18 && memcmp(mn, "stopVideoRecording", 18) == 0 &&
                    dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "ZZ") && m.ins == 2 && m.regs >= 8) {
                    uint16_t v_this = m.regs - 2, v_rel = m.regs - 1;
                    size_t bs = 0, be = 0;
                    if (code[0] == 0x12 && code[2] == 0x13 && code[6] == 0x54) bs = 6;
                    else if (code[0] == 0x54) bs = 0;
                    if (bs == 0 || bs == 6) {
                        size_t scan = bs;
                        while (scan < clen && scan < 120) {
                            size_t st = dex_insn_step(code, clen, scan);
                            if (!st) break;
                            if (scan >= bs + 56 && st == 6 && code[scan] == 0x71 && code[scan + 1] == 0x00) {
                                be = scan; break;
                            }
                            scan += st;
                        }
                    }
                    if (be >= bs + 56 && v_rel < 16 &&
                        !dex_branch_inside(code, clen, bs, be) &&
                        !dex_range_in_try(dex, dlen, m.coff, m.tries, clen, bs, be)) {
                        uint8_t r0 = (bs == 6) ? 2 : 0;
                        code[bs] = 0x38; code[bs + 1] = (uint8_t)v_rel;
                        code[bs + 2] = 0x1c; code[bs + 3] = 0x00;
                        size_t w = write_zm_call1_3reg(code + bs + 4, v_this, r0, (uint8_t)(r0 + 1), (uint8_t)(r0 + 2),
                                                       (uint16_t)sid_zm, (uint16_t)sid_b, &rf);
                        memset(code + bs + 4 + w, 0, be - (bs + 4 + w));
                        edits++;
                        if (out_zm_hooked) *out_zm_hooked = 1;
                    }
                }
                /* 4. VideoModule.startRecordSession:()V -> ZoomManager.c(this) */
                else if (mnl == 18 && memcmp(mn, "startRecordSession", 18) == 0 &&
                         dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "V") && m.ins == 1 && m.regs >= 6) {
                    uint16_t v_this = m.regs - 1;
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
                        !dex_range_in_try(dex, dlen, m.coff, m.tries, clen, bs, be)) {
                        size_t w = write_zm_call1_3reg(code + bs, v_this, 1, 2, 3,
                                                       (uint16_t)sid_zm, (uint16_t)sid_c, &rf);
                        memset(code + bs + w, 0, be - (bs + w));
                        edits++;
                        if (out_zm_hooked) *out_zm_hooked = 1;
                    }
                }
                /* 5. VideoModule.trySaveVidoeFile:(Z)V -> ZoomManager.d(this) */
                else if (mnl == 16 && memcmp(mn, "trySaveVidoeFile", 16) == 0 &&
                         dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "VZ") && m.ins == 2 && m.regs >= 8) {
                    uint16_t v_this = m.regs - 2;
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
                            !dex_range_in_try(dex, dlen, m.coff, m.tries, clen, bs, be)) {
                            uint8_t reload_v1[4];
                            memcpy(reload_v1, code + 8, 4);
                            size_t w = write_zm_call1_3reg(code + bs, v_this, 2, 3, 4,
                                                           (uint16_t)sid_zm, (uint16_t)sid_d, &rf);
                            memcpy(code + bs + w, reload_v1, 4); w += 4;
                            code[bs + w++] = 0x12; code[bs + w++] = 0x04;
                            memset(code + bs + w, 0, be - (bs + w));
                            edits++;
                            if (out_zm_hooked) *out_zm_hooked = 1;
                        }
                    }
                }
                /* 6. VideoModule.onInactive:()V -> stopVideoRecording(true) */
                else if (mnl == 10 && memcmp(mn, "onInactive", 10) == 0 &&
                         dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "V") && m.ins == 1 && m.regs >= 2 &&
                         mid_stop_vid < 0x10000u && sid_on_inact != 0xFFFFFFFFu) {
                    size_t pos_oi = 0;
                    if (dex_code_has_str(code, clen, sid_on_inact, &pos_oi)) {
                        uint16_t v_this = m.regs - 1;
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
                            !dex_range_in_try(dex, dlen, m.coff, m.tries, clen, bs, be)) {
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
            /* 7. Guard releaseRecordSurface while mRuntime.f (isRecording) is true */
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
                            if (st == 6 && code[q] == 0x71 && code[q + 1] == 0x30) { be = q + 6; break; }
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
        } else if (m.cidx == tid_rc && sid_rel_rec != 0xFFFFFFFFu &&
                   fid_rc_f < 0x10000u && fid_rt_f < 0x10000u) {
            /* 8. Guard RecorderController.releaseRecorder while mRuntime.f is true */
            size_t pos_rr = 0;
            if (m.ins == 1 && m.regs >= 4 && clen >= 20 &&
                dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "V") &&
                dex_code_has_str(code, clen, sid_rel_rec, &pos_rr) && pos_rr == 4 &&
                code[0] == 0x1a && code[1] == 0x00) {
                size_t q_log = 4 + dex_insn_step(code, clen, 4);
                size_t be = q_log + 6;
                uint16_t v_this = m.regs - 1;
                if (v_this < 16 && q_log + 6 <= clen &&
                    code[q_log] == 0x71 && code[q_log + 1] == 0x20 &&
                    be + 4 <= clen && code[be] == 0x54 && (code[be + 1] & 0x0Fu) == 0 &&
                    !dex_branch_inside(code, clen, 0, be) &&
                    !dex_range_in_try(dex, dlen, m.coff, m.tries, clen, 0, be)) {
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
    return edits;
}

/* T7a: ProGuard-independent Pro RAW lens-switch bypass (prevent RAW reset on UW/Macro switch). */
int apply_pro_raw_lens_bypass(uint8_t *dex, size_t dlen) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;
    uint32_t sid_dls = dex_find_str_id(dex, dlen, &dv, "onDualLensSwitch: currValue=");
    if (sid_dls == 0xFFFFFFFFu) return 0;

    int edits = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.clen < 60 || !dex_code_has_str(m.code, m.clen, sid_dls, 0)) continue;
        uint8_t *c = m.code;
        for (size_t q = 0; q + 30 <= m.clen; ) {
            size_t st = dex_insn_step(c, m.clen, q);
            if (!st) break;
            if (st == 4 && c[q] == 0x38 && c[q + 2] == 0x0f && c[q + 3] == 0x00 &&
                c[q + 4] == 0x71 && c[q + 5] == 0x00 && c[q + 10] == 0x0c &&
                c[q + 12] == 0x6e && c[q + 13] == 0x20 && c[q + 18] == 0x0c &&
                c[q + 20] == 0x1f && c[q + 24] == 0x6e && c[q + 25] == 0x30) {
                uint16_t tid_j = rd16(c + q + 22);
                uint16_t mid_k = rd16(c + q + 26);
                if (mid_k < dv.meth_cnt &&
                    (size_t)dv.meth_off + (size_t)mid_k * 8u + 8u <= dlen &&
                    rd16(dex + dv.meth_off + (size_t)mid_k * 8u) == tid_j &&
                    dex_meth_shorty_eq(dex, dlen, &dv, mid_k, "VIZ")) {
                    c[q] = 0x28; c[q + 1] = 0x0f; c[q + 2] = 0x00; c[q + 3] = 0x00;
                    edits++;
                    break;
                }
            }
            q += st;
        }
    }
    return edits;
}

/* Unlock Pro Photo RAW (item 237) & 8-bit Video Log UI/gate + TonemapCurve ZoomManager hook. */
int apply_raw_log_patches(uint8_t *dex, size_t dlen, int *out_zlog_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;
    uint32_t sid_raw = dex_find_str_id(dex, dlen, &dv, "onImageAvailable: raw shot:");
    uint32_t sid_upraw = dex_find_str_id(dex, dlen, &dv, "isUltraPixelRawPhotographySupported size:");
    uint32_t mid_upraw = 0xFFFFFFFFu;
    int edits = 0;
    if (sid_upraw != 0xFFFFFFFFu) {
        DexMethodIter sit;
        DexMethod sm;
        dex_iter_init(&sit, dex, dlen, &dv);
        while (dex_iter_next(&sit, &sm)) {
            if (sm.tries == 0 && sm.regs >= 1 && sm.clen >= 40 &&
                dex_meth_shorty_eq(dex, dlen, &dv, sm.midx, "ZLL") &&
                dex_code_has_str(sm.code, sm.clen, sid_upraw, 0)) {
                mid_upraw = sm.midx;
                /* OV64B HAL has no maxResolution=false RAW_SENSOR 9248x6944 stream; force false. */
                sm.code[0] = 0x12; sm.code[1] = 0x00; sm.code[2] = 0x0f; sm.code[3] = 0x00;
                memset(sm.code + 4, 0, sm.clen - 4);
                edits++;
                break;
            }
        }
    }
    uint32_t sid_p0      = dex_find_str_id(dex, dlen, &dv, "applyZoomRatio(): AnyCrop cameraId = ");
    uint32_t sid_p1      = dex_find_str_id(dex, dlen, &dv, "applyZoomRatio-R: cameraId: ");
    uint32_t sid_p2      = dex_find_str_id(dex, dlen, &dv, "applyZoomRatio(): cameraId = ");
    uint32_t sid_fps     = dex_find_str_id(dex, dlen, &dv, "camera hal output fps: ");
    uint32_t sid_eis_ois = dex_find_str_id(dex, dlen, &dv, "EIS&OIS are both on");
    uint32_t sid_ois     = (sid_eis_ois != 0xFFFFFFFFu)
                           ? dex_find_str_id(dex, dlen, &dv, "OIS: ") : 0xFFFFFFFFu;
    uint32_t sid_zm      = ((sid_p0 != 0xFFFFFFFFu && sid_p1 != 0xFFFFFFFFu && sid_p2 != 0xFFFFFFFFu) ||
                            sid_fps != 0xFFFFFFFFu ||
                            (sid_eis_ois != 0xFFFFFFFFu && sid_ois < 0x10000u))
                           ? dex_find_str_id(dex, dlen, &dv, "ZoomManager") : 0xFFFFFFFFu;
    uint32_t sid_ap  = (sid_zm < 0x10000u) ? dex_find_str_id(dex, dlen, &dv, "apply") : 0xFFFFFFFFu;
    DexReflIds rf;
    int can_zlog = (sid_zm < 0x10000u && sid_ap < 0x10000u && dex_find_refl_ids(dex, dlen, &dv, &rf));

    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        uint8_t *code = m.code;
        size_t clen = m.clen;

        if (m.tries == 0 && clen == 102 && code[0] == 0x63 &&
            memcmp(code + 20, "\x38\x00\x27\x00\x38\x02\x25\x00", 8) == 0 &&
            code[56] == 0x12 && code[57] == 0x31) {
            memset(code + 20, 0, 4);
            edits++;
        } else if (mid_upraw != 0xFFFFFFFFu && m.tries == 0 && clen >= 48 && clen <= 112 &&
                   code[0] == 0x63 && code[4] == 0x62 && code[8] == 0x54 &&
                   code[12] == 0x6e && code[18] == 0x0a && code[20] == 0x12 &&
                   code[22] == 0x38 && code[23] == code[19] && code[clen - 2] == 0x0f &&
                   (size_t)(11 + (int16_t)rd16(code + 24)) * 2u == clen - 2u &&
                   dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "ZL") &&
                   dex_code_has_invoke(code, clen, mid_upraw, 0)) {
            /* Enable 64MP<->RAW mutex (bypass DeviceCommon.isSupportRaw() false on Garnet). */
            memset(code + 22, 0, 4);
            edits++;
        } else if (m.tries == 0 && clen == 138 && code[0] == 0x54 && code[1] == 0x50 &&
                   memcmp(code + 4, "\x39\x00\x3c\x00", 4) == 0 &&
                   memcmp(code + 28, "\x12\x02\x12\x13\x38\x01\x1e\x00\x14\x01\xad\xde", 12) == 0) {
            memcpy(code, "\x12\x10\x0f\x00\x00\x00\x00\x00", 8);
            edits++;
        } else if (m.tries == 0 && clen == 238 &&
                   memcmp(code, "\x12\x00\x38\x06\x75\x00", 6) == 0 &&
                   memcmp(code + 10, "\x12\x12\x39\x01\x67\x00", 6) == 0) {
            memcpy(code + 12, "\x0f\x02\x00\x00", 4);
            edits++;
        } else if (sid_raw != 0xFFFFFFFFu && clen == 354 && m.tries <= 2 &&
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
        } else if (can_zlog && m.tries == 0 && m.regs == 16 && m.outs >= 3 && clen >= 900 && clen <= 1050) {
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
                        0x71, 0x10, (uint8_t)rf.mid_fn, (uint8_t)(rf.mid_fn >> 8), 0x06, 0x00,
                        0x0c, 0x06,
                        0x1a, 0x07, (uint8_t)sid_ap, (uint8_t)(sid_ap >> 8),
                        0x1c, 0x08, (uint8_t)rf.tid_ob, (uint8_t)(rf.tid_ob >> 8),
                        0x24, 0x30, (uint8_t)rf.tid_ca, (uint8_t)(rf.tid_ca >> 8), 0x88, 0x08,
                        0x0c, 0x08,
                        0x6e, 0x30, (uint8_t)rf.mid_gm, (uint8_t)(rf.mid_gm >> 8), 0x76, 0x08,
                        0x0c, 0x06,
                        0x24, 0x30, (uint8_t)rf.tid_oa, (uint8_t)(rf.tid_oa >> 8), 0xed, 0x0f,
                        0x0c, 0x07,
                        0x12, 0x08,
                        0x6e, 0x30, (uint8_t)rf.mid_in, (uint8_t)(rf.mid_in >> 8), 0x86, 0x07
                    };
                    memcpy(code + b0s, tr, 52); memset(code + b0s + 52, 0, b0e - b0s - 52);
                    size_t b1off = 0;
                    if (b1e >= b1s + 76 && b1s >= 28 && b2s >= 16 &&
                        code[b1s - 28] == 0x6e && code[b1s - 27] == 0x30 &&
                        code[b1s - 24] == 0xfd && code[b1s - 23] == 0x03 &&
                        code[b1s - 16] == 0x0c && code[b1s - 15] == 0x0f &&
                        code[b1s - 10] == 0x1f && code[b1s - 9] == 0x00 &&
                        code[b1s - 8] == 0x0c && code[b1s - 7] == 0x03 &&
                        code[b2s - 16] == 0x62 && code[b2s - 15] == 0x07 &&
                        code[b2s - 12] == 0x6e && code[b2s - 11] == 0x30 &&
                        rd16(code + b2s - 10) == rd16(code + b1s - 26)) {
                        uint16_t fid_crop = rd16(code + b2s - 14);
                        uint16_t mid_set  = rd16(code + b2s - 10);
                        const uint8_t crop_fix[24] = {
                            0x15, 0x06, 0x80, 0x3f,
                            0x2d, 0x06, 0x01, 0x06,
                            0x3c, 0x06, 0x03, 0x00,
                            0x07, 0xf3,
                            0x62, 0x07, (uint8_t)fid_crop, (uint8_t)(fid_crop >> 8),
                            0x6e, 0x30, (uint8_t)mid_set, (uint8_t)(mid_set >> 8), 0x7d, 0x03
                        };
                        memcpy(code + b1s, crop_fix, 24);
                        b1off = 24;
                    }
                    memcpy(code + b1s + b1off, tr, 52); memset(code + b1s + b1off + 52, 0, b1e - b1s - b1off - 52);
                    memcpy(code + b2s, tr, 52); memset(code + b2s + 52, 0, b2e - b2s - 52);
                    edits++;
                    if (out_zlog_hooked) *out_zlog_hooked = 1;
                }
            }
        } else if (can_zlog && sid_fps != 0xFFFFFFFFu && m.regs >= 11 && m.regs <= 16 &&
                   m.ins == 4 && m.outs >= 3 && clen >= 1000 &&
                   dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "VLLL")) {
            /* Preview CaptureCallback.onCaptureCompleted tail: hook TotalCaptureResult -> ZoomManager.apply(res, null, null) */
            size_t pos_fps = 0;
            if (dex_code_has_str(code, clen, sid_fps, &pos_fps) &&
                pos_fps >= 60 && pos_fps + 88 <= clen) {
                size_t bs = pos_fps - 60, be = pos_fps + 86;
                uint8_t v_res = (uint8_t)(m.regs - 1);
                if (v_res < 16 && code[bs] == 0x63 && code[bs + 4] == 0x38 &&
                    code[bs + 5] == code[bs + 1] && code[be] == 0x0e && code[be + 1] == 0x00 &&
                    !dex_branch_inside(code, clen, bs, be) &&
                    !dex_range_in_try(dex, dlen, m.coff, m.tries, clen, bs, be)) {
                    const uint8_t tr[54] = {
                        0x12, 0x03,
                        0x1a, 0x00, (uint8_t)sid_zm, (uint8_t)(sid_zm >> 8),
                        0x71, 0x10, (uint8_t)rf.mid_fn, (uint8_t)(rf.mid_fn >> 8), 0x00, 0x00,
                        0x0c, 0x00,
                        0x1a, 0x01, (uint8_t)sid_ap, (uint8_t)(sid_ap >> 8),
                        0x1c, 0x02, (uint8_t)rf.tid_ob, (uint8_t)(rf.tid_ob >> 8),
                        0x24, 0x30, (uint8_t)rf.tid_ca, (uint8_t)(rf.tid_ca >> 8), 0x22, 0x02,
                        0x0c, 0x02,
                        0x6e, 0x30, (uint8_t)rf.mid_gm, (uint8_t)(rf.mid_gm >> 8), 0x10, 0x02,
                        0x0c, 0x00,
                        0x24, 0x30, (uint8_t)rf.tid_oa, (uint8_t)(rf.tid_oa >> 8),
                        (uint8_t)(0x30u | v_res), 0x03,
                        0x0c, 0x01,
                        0x6e, 0x30, (uint8_t)rf.mid_in, (uint8_t)(rf.mid_in >> 8), 0x30, 0x01
                    };
                    memcpy(code + bs, tr, 54);
                    memset(code + bs + 54, 0, be - bs - 54);
                    edits++;
                    if (out_zlog_hooked) *out_zlog_hooked = 1;
                }
            }
        } else if (can_zlog && sid_eis_ois != 0xFFFFFFFFu && sid_ois < 0x10000u &&
                   m.tries == 0 && m.ins == 3 && m.outs >= 3 && m.regs >= 9 &&
                   clen >= 160 && clen <= 220) {
            /* CaptureRequestBuilder.applyVideoStabilization: gate OIS boolean via ZoomManager.apply("OIS: ") */
            size_t p_ois = 0;
            if (dex_code_has_str(code, clen, sid_eis_ois, 0) &&
                dex_code_has_str(code, clen, sid_ois, &p_ois) &&
                p_ois >= 122 && p_ois + 20 <= clen &&
                code[14] == 0x38 && code[15] == 0x00 && code[18] == 0x38 &&
                code[92] == 0x62 && code[93] == 0x03 &&
                !dex_branch_inside(code, clen, 14, 92)) {
                uint8_t v_ois = code[19];
                if (v_ois >= 5 && v_ois < 16 &&
                    code[p_ois - 10] == 0x39 && code[p_ois - 9] == 0x00 &&
                    code[p_ois - 6] == 0x38 && code[p_ois - 5] == v_ois &&
                    code[p_ois + 18] == 0x62 &&
                    !dex_branch_inside(code, clen, p_ois - 10, p_ois + 18)) {
                    memset(code + p_ois - 10, 0, 28);
                    code[14] = 0x1a; code[15] = 0x01; wr16(code + 16, (uint16_t)sid_ois);
                    write_zm_call1_3reg(code + 18, 1, 2, 3, 4, (uint16_t)sid_zm, (uint16_t)sid_ap, &rf);
                    code[70] = 0x0c; code[71] = 0x01;
                    code[72] = 0x38; code[73] = 0x01; code[74] = 0x03; code[75] = 0x00;
                    code[76] = 0x12; code[77] = (uint8_t)(v_ois & 0x0Fu);
                    memset(code + 78, 0, 14);
                    edits++;
                    if (out_zlog_hooked) *out_zlog_hooked = 1;
                }
            }
        } else if (clen >= 80 && clen <= 300) {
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
                        code[b] = 0x28; code[b + 1] = (uint8_t)off;
                        code[b + 2] = 0; code[b + 3] = 0;
                        edits++;
                        break;
                    }
                }
            }
        }
    }
    return edits;
}

/* Universal ProGuard-independent Open Gate 4:3 DEX patches. */
int apply_opengate_patches(uint8_t *dex, size_t dlen, int *out_zm_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t tid_ea   = dex_find_type_id(dex, dlen, &dv, "Lcom/android/camera/fragment/top/ExtraAdapter;");
    uint32_t sid_ivs  = dex_find_str_id(dex, dlen, &dv, "initVideoSize: cameraCapabilities is null");
    uint32_t sid_pcu  = dex_find_str_id(dex, dlen, &dv, "PaintConditionUtil");
    uint32_t sid_4x3  = dex_find_str_id(dex, dlen, &dv, "4x3");
    uint32_t mid_gp   = (sid_pcu != 0xFFFFFFFFu && sid_4x3 != 0xFFFFFFFFu)
                        ? dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/System;", "getProperty", "LL")
                        : 0xFFFFFFFFu;
    uint32_t mid_gavk = dex_find_meth_id_shorty(dex, dlen, &dv,
                            "Landroid/hardware/camera2/impl/CameraMetadataNative;", "getAllVendorKeys", "LL");
    if (tid_ea == 0xFFFFFFFFu && sid_ivs == 0xFFFFFFFFu && mid_gp == 0xFFFFFFFFu && mid_gavk == 0xFFFFFFFFu)
        return 0;

    uint32_t sid_zm = 0xFFFFFFFFu, sid_mzm = 0xFFFFFFFFu, sid_ap = 0xFFFFFFFFu, mid_sub = 0xFFFFFFFFu;
    DexReflIds rf;
    int can_refl = 0;
    if (tid_ea != 0xFFFFFFFFu || sid_ivs != 0xFFFFFFFFu) {
        sid_zm  = dex_find_str_id(dex, dlen, &dv, "ZoomManager");
        sid_mzm = dex_find_str_id(dex, dlen, &dv, "mZoomManager");
        sid_ap  = dex_find_str_id(dex, dlen, &dv, "apply");
        mid_sub = dex_find_meth_id_shorty(dex, dlen, &dv, "Ljava/lang/String;", "substring", "LI");
        can_refl = (sid_ap < 0x10000u && dex_find_refl_ids(dex, dlen, &dv, &rf) &&
                    (sid_zm < 0x10000u || (sid_mzm < 0x10000u && mid_sub < 0x10000u)));
    }

    int edits = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        uint8_t *code = m.code;
        size_t clen = m.clen;

        /* Patch A: ExtraAdapter.<init> -> ZoomManager.apply(this) */
        if (can_refl && m.cidx == tid_ea && m.tries == 0 && m.regs >= 6 && m.ins >= 1 && (m.regs - m.ins) == 1 &&
            m.outs >= 3 && clen >= 80 && code[clen - 2] == 0x0e && code[clen - 1] == 0x00) {
            size_t mnl = 0;
            const uint8_t *mn = dex_method_name_str(dex, dlen, &dv, m.midx, &mnl);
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
                            size_t w = write_zm_apply_refl(code + i, 1, 0, 2, 3, 4, 5,
                                                           (uint16_t)(use_sub ? sid_mzm : sid_zm), use_sub,
                                                           (uint16_t)mid_sub, (uint16_t)sid_ap, &rf);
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
        if (can_refl && sid_ivs != 0xFFFFFFFFu && sid_zm < 0x10000u && m.tries == 0 && m.regs >= 10 && m.outs >= 3) {
            size_t p_ivs = 0;
            if (dex_code_has_str(code, clen, sid_ivs, &p_ivs) && p_ivs >= 32 && p_ivs + 26 <= clen) {
                size_t p_start = p_ivs - 32;
                if (code[p_start] == 0x54 && code[p_start + 4] == 0x52 && code[p_start + 8] == 0x52 &&
                    code[p_start + 12] == 0x71 && code[p_start + 13] == 0x00 &&
                    code[p_ivs - 4] == 0x39 && rd16(code + p_ivs - 2) == 0x000d) {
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
                                size_t w = write_zm_apply_refl(code + p_start, 0, 4, 5, 6, 7, 8,
                                                               (uint16_t)sid_zm, 0, 0, (uint16_t)sid_ap, &rf);
                                memcpy(code + p_start + w, mv, 4); w += 4;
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
        if (mid_gp < 0x10000u && m.regs == 16 && dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "III")) {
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
                    0x13, 0x00, 0xa2, 0x00,
                    0x32, 0x0e, 0x06, 0x00,
                    0x13, 0x00, 0xb4, 0x00,
                    0x33, 0x0e, 0x09, 0x00,
                    0x71, 0x10, (uint8_t)mid_gp, (uint8_t)(mid_gp >> 8), 0x02, 0x00,
                    0x0c, 0x00,
                    0x38, 0x00, 0x03, 0x00,
                    0x12, 0x06
                };
                memcpy(code + p_pcu - 20, pcu_rep, 30);
                edits++;
            }
        }

        /* Patch D: CameraCapabilities.<init> 12B NOP before getAllVendorKeys */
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
    return edits;
}

/* Item #5: Hook MiCamera2.applyFlashMode() dead 54B Log.d slot -> ZoomManager.apply(builder). */
int apply_flash_torch_hook(uint8_t *dex, size_t dlen, int *out_zm_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t sid_fm = dex_find_str_id(dex, dlen, &dv, "applyFlashMode: flashMode = ");
    if (sid_fm == 0xFFFFFFFFu || sid_fm >= 0x10000u) return 0;

    uint32_t sid_zm = dex_find_str_id(dex, dlen, &dv, "ZoomManager");
    uint32_t sid_ap = dex_find_str_id(dex, dlen, &dv, "apply");
    DexReflIds rf;
    if (sid_zm >= 0x10000u || sid_ap >= 0x10000u || !dex_find_refl_ids(dex, dlen, &dv, &rf))
        return 0;

    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        uint8_t *code = m.code;
        size_t clen = m.clen;
        size_t pos = 0;
        if (m.regs < 20 || m.ins != 3 || m.outs < 3 || clen < 1200) continue;
        if (!dex_code_has_str(code, clen, sid_fm, &pos)) continue;
        if (pos < 4 || code[pos] != 0x1a || code[pos - 4] != 0x22) continue;
        if (code[4] != 0x08 || code[5] != 0x01 || rd16(code + 6) != (uint16_t)(m.regs - 2))
            continue;

        size_t b_start = pos - 4;
        size_t b_end = b_start;
        uint8_t prev_op = 0;
        while (b_end < clen) {
            if (prev_op == 0x71 && code[b_end] == 0x13 && b_end >= b_start + 52) break;
            size_t st = dex_insn_step(code, clen, b_end);
            if (!st) { b_end = clen; break; }
            prev_op = code[b_end];
            b_end += st;
        }
        if (b_end >= clen || b_end - b_start < 52 || b_end - b_start > 80) continue;
        if (dex_branch_inside(code, clen, b_start, b_end)) continue;

        uint8_t v_a = code[b_start + 1];
        uint8_t v_b = code[pos + 1];
        uint8_t v_c = 3;
        if (v_a >= 16 || v_b >= 16 || v_a == v_b || v_a == v_c || v_b == v_c || v_a == 1 || v_b == 1)
            continue;

        size_t wn = write_zm_call1_3reg(code + b_start, 1, v_a, v_b, v_c,
                                        (uint16_t)sid_zm, (uint16_t)sid_ap, &rf);
        if (b_end > b_start + wn)
            memset(code + b_start + wn, 0, b_end - b_start - wn);
        if (out_zm_hooked) *out_zm_hooked = 1;
        return 1;
    }
    return 0;
}

/* Fix Pro Video LUT import on non-MIUI ROMs (OOS/AOSP):
 * A) FragmentLut.gotoFileExplorer -> ZoomManager.apply(this) (ACTION_OPEN_DOCUMENT instead of Xiaomi File Explorer)
 * B) ProVideoModule.importFile(Uri) -> ZoomManager.apply(uri) returns String[]{displayName, ext} for SAF content:// URIs */
int apply_lut_import_fix(uint8_t *dex, size_t dlen, int *out_zm_hooked) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    uint32_t tid_fl  = dex_find_type_id(dex, dlen, &dv, "Lcom/android/camera/ui/lut/FragmentLut;");
    uint32_t tid_pvm = dex_find_type_id(dex, dlen, &dv, "Lcom/android/camera/module/video/ProVideoModule;");
    if (tid_fl == 0xFFFFFFFFu && tid_pvm == 0xFFFFFFFFu) return 0;

    uint32_t sid_zm = dex_find_str_id(dex, dlen, &dv, "ZoomManager");
    uint32_t sid_ap = dex_find_str_id(dex, dlen, &dv, "apply");
    DexReflIds rf;
    if (sid_zm >= 0x10000u || sid_ap >= 0x10000u || !dex_find_refl_ids(dex, dlen, &dv, &rf))
        return 0;

    uint32_t tid_sa = dex_find_type_id(dex, dlen, &dv, "[Ljava/lang/String;");
    uint32_t mid_gp = dex_find_meth_id_shorty(dex, dlen, &dv, "Landroid/net/Uri;", "getPath", "L");

    int edits = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.cidx != tid_fl && m.cidx != tid_pvm) { dex_iter_skip_cls(&it); continue; }
        uint8_t *code = m.code;
        size_t clen = m.clen;
        size_t mnl = 0;
        const uint8_t *mn = dex_method_name_str(dex, dlen, &dv, m.midx, &mnl);
        if (!mn) continue;

        /* Hook A: FragmentLut.gotoFileExplorer()V (68B) */
        if (m.cidx == tid_fl && mnl == 16 && memcmp(mn, "gotoFileExplorer", 16) == 0 &&
            dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "V") &&
            m.regs == 3 && m.ins == 1 && m.outs == 3 && m.tries == 0 && clen == 68 &&
            code[0] == 0x54 && code[1] == 0x20 && code[4] == 0x12 && code[5] == 0x11 &&
            code[6] == 0x5c && code[7] == 0x01) {
            static const uint8_t req_lut[4] = {0x37, 0x8c, 0x00, 0x00};
            if (find_bytes(code, clen, req_lut, 4, 10) != (size_t)-1) {
                wr16(dex + m.coff, 4);      /* regs 3 -> 4: v_this moves v2 -> v3, freeing v0..v2 */
                wr32(dex + m.coff + 8, 0);  /* clear debug_info_off */
                code[1] = 0x30;             /* iget-object v0, v3, mComponent */
                size_t w = write_zm_call1_3reg(code + 10, 3, 0, 1, 2,
                                               (uint16_t)sid_zm, (uint16_t)sid_ap, &rf);
                code[10 + w]     = 0x0e;
                code[10 + w + 1] = 0x00;
                memset(code + 10 + w + 2, 0, clen - (10 + w + 2));
                edits++;
                if (out_zm_hooked) *out_zm_hooked = 1;
            }
        }

        /* Hook B: ProVideoModule.importFile(Uri)V -> resolve SAF display name & ext into v0, v3 */
        if (m.cidx == tid_pvm && tid_sa < 0x10000u && mid_gp < 0x10000u &&
            mnl == 10 && memcmp(mn, "importFile", 10) == 0 &&
            dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "VL") &&
            m.regs == 10 && m.ins == 2 && m.outs >= 3 && clen >= 220) {
            size_t p_gp = 0;
            if (dex_code_has_invoke(code, clen, mid_gp, &p_gp) &&
                p_gp >= 8 && p_gp + 66 <= clen &&
                code[p_gp] == 0x6e && code[p_gp + 1] == 0x10 &&
                code[p_gp + 4] == 0x09 && code[p_gp + 5] == 0x00) {
                size_t p_start = p_gp - 8;
                size_t p_end   = p_gp + 64;
                if (code[p_start] == 0x22 && code[p_start + 1] == 0x00 &&
                    code[p_start + 4] == 0x22 && code[p_start + 5] == 0x03 &&
                    code[p_end - 2] == 0x0c && code[p_end - 1] == 0x03 &&
                    code[p_end] == 0x22 && code[p_end + 1] == 0x04 &&
                    !dex_branch_inside(code, clen, p_start, p_end) &&
                    !dex_range_in_try(dex, dlen, m.coff, m.tries, clen, p_start, p_end)) {
                    size_t w = write_zm_call1_3reg(code + p_start, 9, 4, 5, 6,
                                                   (uint16_t)sid_zm, (uint16_t)sid_ap, &rf);
                    uint8_t tail[18] = {
                        0x0c, 0x04,                                     /* move-result-object v4 */
                        0x1f, 0x04, (uint8_t)tid_sa, (uint8_t)(tid_sa >> 8), /* check-cast v4, [String */
                        0x12, 0x05,                                     /* const/4 v5, 0 */
                        0x46, 0x00, 0x04, 0x05,                         /* aget-object v0, v4, v5 */
                        0x12, 0x15,                                     /* const/4 v5, 1 */
                        0x46, 0x03, 0x04, 0x05                          /* aget-object v3, v4, v5 */
                    };
                    memcpy(code + p_start + w, tail, sizeof(tail));
                    w += sizeof(tail);
                    if (p_end > p_start + w)
                        memset(code + p_start + w, 0, (p_end - p_start) - w);
                    edits++;
                    if (out_zm_hooked) *out_zm_hooked = 1;
                }
            }
        }
    }
    return edits;
}
