/*
 * apk.c — ZIP / APK container patcher & 4-byte aligned STORED classesN.dex injector.
 */
#include "patcher.h"
#include "zoom_smoother_dex.h"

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

int cmd_patch_apk(const char *src, const char *dst, int aosp_uv) {
    size_t sz = 0;
    uint8_t *buf = read_file_all(src, &sz);
    if (!buf) { xputs(2, "ERR: cannot read APK\n"); return 1; }

    size_t eocd = zip_find_eocd(buf, sz);
    if (eocd == (size_t)-1) { free_buf(buf, sz + 4096); xputs(2, "ERR: invalid APK (no EOCD)\n"); return 1; }
    uint32_t cd_sz  = rd32(buf + eocd + 12);
    uint32_t cd_off = rd32(buf + eocd + 16);
    if ((size_t)cd_off + cd_sz > sz) { free_buf(buf, sz + 4096); return 1; }
    size_t cd_end = (size_t)cd_off + cd_sz;

    /* Pass 1: Collect ProGuard-independent T11 flagship & T2 front slow-mo anchors across stored DEX */
    FlagshipAnchors fa;
    FrontSlowTarget fst;
    memset(&fa, 0, sizeof(fa));
    memset(&fst, 0, sizeof(fst));
    ZipCdEntry ze;
    for (size_t pos = cd_off; zip_next_cd_entry(buf, sz, cd_end, pos, &ze); pos = ze.next_pos) {
        if (!ze.is_stored_dex) continue;
        collect_flagship_anchors(buf + ze.doff, ze.csz, &fa);
        if (!fst.found) find_front_slowmo_target(buf + ze.doff, ze.csz, &fst);
    }

    /* Tier 1: Exact OOS16/OS3 ported MiuiCamera full patch */
    int total_edits = 0, meth_edits = 0, dex_patched = 0;
    int max_dex_num = 1, has_smoother_dex = 0, smoother_hooked = 0;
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
        fz += apply_still_sr_disable_fix(dex, ze.csz);
        fz += apply_liveshot_nullpath_fix(dex, ze.csz);
        fz += apply_liveshot_oos_tag_hook(dex, ze.csz, &smoother_hooked);
        fz += apply_pro_raw_lens_bypass(dex, ze.csz);
        fz += apply_flagship_patches(dex, ze.csz, &fa);
        fz += apply_video_format_hook(dex, ze.csz, &smoother_hooked);
        fz += apply_27k_quality_patches(dex, ze.csz, &smoother_hooked);
        fz += apply_front_slowmo_120_patch(dex, ze.csz, &fst);
        fz += apply_audio_source_hook(dex, ze.csz, &smoother_hooked);
        fz += apply_flash_torch_hook(dex, ze.csz, &smoother_hooked);
        fz += apply_lut_import_fix(dex, ze.csz, &smoother_hooked);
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

    /* Tier 2 fallback: ProGuard-independent dynamic string/API-anchored patch */
    if (total_edits < 20 || meth_edits < 2) {
        free_buf(buf, sz + 4096);
        buf = read_file_all(src, &sz);
        if (!buf) { xputs(2, "ERR: cannot re-read APK\n"); return 1; }
        int dyn_edits = 0, sat_anchors = 0, dyn_dex = 0, dyn_smoother = 0, uv_edits = 0, uv_hooked = 0;
        for (size_t pos = cd_off; zip_next_cd_entry(buf, sz, cd_end, pos, &ze); pos = ze.next_pos) {
            if (!ze.is_stored_dex) continue;
            int e = apply_dex_dynamic(buf + ze.doff, ze.csz, &sat_anchors, &dyn_smoother);
            int ue = aosp_uv ? apply_aosp_uv_swap_hook(buf + ze.doff, ze.csz, &uv_hooked) : 0;
            int fe = apply_pro_raw_lens_bypass(buf + ze.doff, ze.csz) +
                     apply_flagship_patches(buf + ze.doff, ze.csz, &fa) +
                     apply_video_format_hook(buf + ze.doff, ze.csz, &dyn_smoother) +
                     apply_27k_quality_patches(buf + ze.doff, ze.csz, &dyn_smoother) +
                     apply_front_slowmo_120_patch(buf + ze.doff, ze.csz, &fst) +
                     apply_audio_source_hook(buf + ze.doff, ze.csz, &dyn_smoother) +
                     apply_flash_torch_hook(buf + ze.doff, ze.csz, &dyn_smoother) +
                     apply_lut_import_fix(buf + ze.doff, ze.csz, &dyn_smoother);
            if (e + ue + fe > 0) {
                dex_finalize_crc(buf, &ze);
                dyn_edits += e + ue + fe;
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
