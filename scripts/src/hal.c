/*
 * hal.c — Modular vendor HAL binary patchers (camera_qcom, chi_override,
 *         mcreprocrt, feature2_generic, ov64b_drv, imx355_drv).
 */
#include "patcher.h"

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
        if (rd32(buf + po) != 1 || rd32(buf + po + 4) != 6) continue;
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
        edits += patch_rx_unique(buf, sz, RULE_BLOB + CAMQCOM_RULES[i].ctx_off, CAMQCOM_RULES[i].ctx_len,
                                 CAMQCOM_RULES[i].rel, RULE_BLOB + CAMQCOM_RULES[i].rep_off, CAMQCOM_RULES[i].rep_len);
    }
    edits += patch_rx_unique(buf, sz, CAMQCOM_EDGE_CTX, sizeof(CAMQCOM_EDGE_CTX),
                             16, CAMQCOM_EDGE_REP, sizeof(CAMQCOM_EDGE_REP));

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
    if (find_rx_unique(buf, sz, ANR101_HOOK_CTX, sizeof(ANR101_HOOK_CTX), &hpos)) {
        static const uint32_t anr_cave[15] = {
            0xf9402fe8u, 0xf9401908u, 0xb4000188u, 0xf94037e9u, 0xb4000149u,
            0xb941150au, 0x321f014au, 0xb901150au, 0xb940b90au, 0x3200014au,
            0xb900b90au, 0x91147108u, 0xf1000529u, 0x54ffff01u, 0x2a1f03f3u
        };
        edits += install_rx_cave_u32(buf, sz, hpos + 12, 16, 0x50, anr_cave, ARRAY_LEN(anr_cave));
    }

    /* Keep OIS active mode 0 above ZoomThreshold + IPEASF331 anti-oversharpening */
    edits += patch_rx_unique(buf, sz, OIS_MGR_ZOOM_CTX,  sizeof(OIS_MGR_ZOOM_CTX),  12, OIS_MODE0_REP,     sizeof(OIS_MODE0_REP));
    edits += patch_rx_unique(buf, sz, APOIS_ZOOM_CTX,    sizeof(APOIS_ZOOM_CTX),    12, OIS_MODE0_REP,     sizeof(OIS_MODE0_REP));
    edits += patch_rx_unique(buf, sz, ASF331_BYPASS_CTX, sizeof(ASF331_BYPASS_CTX), 28, ASF331_BYPASS_REP, sizeof(ASF331_BYPASS_REP));
    edits += patch_rx_unique(buf, sz, ASF331_L1_CTX,     sizeof(ASF331_L1_CTX),      8, ASF331_L1_REP,     sizeof(ASF331_L1_REP));
    edits += patch_rx_unique(buf, sz, ASF331_L2_CTX,     sizeof(ASF331_L2_CTX),      8, ASF331_L2_REP,     sizeof(ASF331_L2_REP));

    /* Titan640 IPEANR121Titan640::PackIQRegisterSetting: P0 YLPF bypass + UW chroma NR boost */
    if (find_rx_unique(buf, sz, ANR121_HOOK_CTX, sizeof(ANR121_HOOK_CTX), &hpos)) {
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
        edits += install_rx_cave_u32(buf, sz, hpos + 16, 16, 0x120, anr121_cave, ARRAY_LEN(anr121_cave));
    }

    /* Titan640 IPELTM151CalculateSetting pre-CalcHW dynamic range & LCE tuning */
    if (find_rx_unique(buf, sz, LTM151_HOOK_CTX, sizeof(LTM151_HOOK_CTX), &hpos)) {
        static const uint32_t ltm151_cave[20] = {
            0x1e209002u, 0xbd419ec0u, 0x52866669u, 0x72a7f269u, 0x1e270121u,
            0x1e210800u, 0x1e225800u, 0xbd019ec0u, 0xbd41a2c0u, 0x1e2e9001u,
            0x1e210800u, 0x1e225800u, 0xbd01a2c0u, 0xbd41a6c0u, 0x528a3d89u,
            0x72a7e709u, 0x1e270121u, 0x1e210800u, 0xbd01a6c0u, 0xf9448708u
        };
        edits += install_rx_cave_u32(buf, sz, hpos + 16, 16, 0x60, ltm151_cave, ARRAY_LEN(ltm151_cave));
    }

    /* T6: Camera2 3rd-party cap unlock (Main 32.14s / ISO 6400 + UW 16.1s / ISO 6400) */
    edits += patch_rx_unique(buf, sz, CAMQCOM_T6_ISO_CTX, sizeof(CAMQCOM_T6_ISO_CTX), 12, ASF331_BYPASS_REP, 4);
    edits += patch_rx_unique(buf, sz, CAMQCOM_T6_EXP_CTX, sizeof(CAMQCOM_T6_EXP_CTX), 12, ASF331_BYPASS_REP, 4);
    edits += patch_rx_unique(buf, sz, CAMQCOM_T6_DUR_CTX, sizeof(CAMQCOM_T6_DUR_CTX), 12, ASF331_BYPASS_REP, 4);

    /* T9: DW9800V CalibrateActuatorDriverData hard safety cap <= 920 DAC */
    if (find_rx_unique(buf, sz, CAMQCOM_T9_CAP920_CTX, sizeof(CAMQCOM_T9_CAP920_CTX), &hpos)) {
        static const uint32_t cap920_cave[4] = {
            0x5280730au, 0x6b0a027fu, 0x1a93c153u, 0x6b33a2ffu
        };
        edits += install_rx_cave_u32(buf, sz, hpos + 20, 16, 0x20, cap920_cave, ARRAY_LEN(cap920_cave));
    }

    /* T1A: Advertise 2560x1440 (2.7K) on Main 1x OV64B40 (replace unused 1600x900, exact 2 hits) */
    {
        static const uint8_t pat_1600[24] = {
            0x40,0x06,0x00,0x00, 0xb0,0x04,0x00,0x00,
            0x40,0x06,0x00,0x00, 0x84,0x03,0x00,0x00,
            0x40,0x06,0x00,0x00, 0xd0,0x02,0x00,0x00
        };
        static const uint8_t rep_2560[8] = {
            0x00,0x0a,0x00,0x00, 0xa0,0x05,0x00,0x00
        };
        size_t hits[3], nhits = 0, p = 0;
        while ((p = find_bytes(buf, sz, pat_1600, sizeof(pat_1600), p)) != (size_t)-1) {
            if ((p & 3) == 0 && nhits < 3) hits[nhits++] = p;
            p += 4;
        }
        if (nhits >= 1 && nhits <= 2) {
            for (size_t i = 0; i < nhits; i++) {
                memcpy(buf + hits[i] + 8, rep_2560, sizeof(rep_2560));
                edits++;
            }
        }
    }

    /* Item #3A: Zero-alloc C-Log fast-path in IPELTM151/IPEGTM121::Configure (Photo/SDR bit-identical) */
    if (find_rx_unique(buf, sz, CAMQCOM_LTM151_CLOG_CTX, sizeof(CAMQCOM_LTM151_CLOG_CTX), &hpos)) {
        static const uint32_t ltm151_clog_cave[4] = {
            0x3941d369u, 0x7100013fu, 0xb9401a69u, 0x1a890109u
        };
        edits += install_rx_cave_u32(buf, sz, hpos + 24, 16, 0x20,
                                     ltm151_clog_cave, ARRAY_LEN(ltm151_clog_cave));
    }
    if (find_rx_unique(buf, sz, CAMQCOM_GTM121_CLOG_CTX, sizeof(CAMQCOM_GTM121_CLOG_CTX), &hpos)) {
        static const uint32_t gtm121_clog_cave[7] = {
            0xf9478a89u, 0xb40000a9u, 0x3941d129u, 0x35000069u,
            0x2a0803e9u, 0x14000002u, 0xb9401a69u
        };
        edits += install_rx_cave_u32(buf, sz, hpos + 28, 16, 0x20,
                                     gtm121_clog_cave, ARRAY_LEN(gtm121_clog_cave));
    }
    /* C-Log Color Purity: Neutralize Titan 640 IPECV121 (+22% SDR chroma boost -> 0.82x neutral) on C-Log */
    if (find_rx_unique(buf, sz, CAMQCOM_CV121_CLOG_CTX, sizeof(CAMQCOM_CV121_CLOG_CTX), &hpos)) {
        static const uint32_t cv121_clog_cave[28] = {
            0x2a0003f5u, 0x35000340u, 0xf9478b48u, 0xb4000308u, 0x3941d109u, 0x350002c9u,
            0xb9407909u, 0x34000289u, 0xf9400668u, 0xb4000248u, 0xf9401d08u, 0xb4000208u,
            0x91003108u, 0x5280008cu, 0x52801a4du, 0xb9400109u, 0x13002d2au, 0x1b0d7d4au,
            0x13087d4au, 0x33002d49u, 0x13106d2bu, 0x1b0d7d6bu, 0x13087d6bu, 0x33102d69u,
            0xb8004509u, 0x7100058cu, 0x54fffea1u, 0xd503201fu
        };
        edits += install_rx_cave_u32(buf, sz, hpos + 28, 16, 0x80,
                                     cv121_clog_cave, ARRAY_LEN(cv121_clog_cave));
    }
    return edits;
}

static int patch_hal_mcreprocrt(uint8_t *buf, size_t sz) {
    size_t h = 0;
    if (!elf_has_str(buf, sz, "MultiCameraSATWithQSAT") ||
        !find_rx_unique(buf, sz, RULE_BLOB + MCREPROCRT_RULES[0].ctx_off, MCREPROCRT_RULES[0].ctx_len, &h)) {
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
        !find_rx_unique(buf, sz, GEN_HOOK_CTX, sizeof(GEN_HOOK_CTX), &hpos)) {
        return 0;
    }
    uint64_t hook_pc = hpos + 12, cave = 0;
    if (alloc_rx_cave_for(buf, sz, hook_pc, 16, 0x20, &cave) != 0) return 0;
    static const uint8_t cbody[16] = {
        0xea,0x03,0x08,0xaa, 0x28,0x01,0x40,0xb9,
        0xaa,0x1e,0xc3,0xb4, 0x56,0x21,0x5e,0xf9
    };
    memcpy(buf + cave, cbody, sizeof(cbody));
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
    wr32(buf + mc.pc_mov8,     0x52800201u);
    wr32(buf + mc.pc_b0,       insn_b0_adrp);
    wr32(buf + mc.pc_b1,       arm64_enc_add12(8, 8, (uint32_t)(pair_arr_va & 0xFFFu)));
    wr32(buf + mc.pc_b2,       0x3DC00100u);
    wr32(buf + mc.pc_str8,     0x3C810400u);
    wr32(buf + h1_blk + 12,    0x528007d6u);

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
    edits += patch_rx_unique(buf, sz, CHI_IPA_25FPS_CTX,     sizeof(CHI_IPA_25FPS_CTX),      0, CHI_IPA_30FPS_REP,     sizeof(CHI_IPA_30FPS_REP));
    edits += patch_rx_unique(buf, sz, CHI_IPA2_25FPS_CTX,    sizeof(CHI_IPA2_25FPS_CTX),    12, CHI_IPA2_60FPS_REP,    sizeof(CHI_IPA2_60FPS_REP));
    edits += patch_rx_unique(buf, sz, CHI_IPA_45C_20FPS_CTX, sizeof(CHI_IPA_45C_20FPS_CTX),  4, CHI_IPA_45C_30FPS_REP, sizeof(CHI_IPA_45C_30FPS_REP));

    /* Route <=30fps 16:9 Video Wide(0)/UW(2) to matching-width 4:3 30fps mode */
    size_t m0_pos = 0;
    if (find_rx_unique(buf, sz, CHI_MODE0_CTX, sizeof(CHI_MODE0_CTX), &m0_pos)) {
        static const uint32_t m0_cave[30] = {
            0xaa1803e0u, 0xb40003b8u, 0xb400039cu, 0x121e7a68u, 0x35000348u,
            0xb9403b09u, 0x71007d3fu, 0x540002e8u, 0x2942af0au, 0x0b0b056cu,
            0x6b0a059fu, 0x54000262u, 0xaa1c03e8u, 0xeb18011fu, 0x54000202u,
            0x2942ad09u, 0x6b0a013fu, 0x54000161u, 0x0b0b056cu, 0x6b09059fu,
            0x54000103u, 0xb940390cu, 0x7100719fu, 0x540000a3u, 0x7100819fu,
            0x54000068u, 0xaa0803e0u, 0x14000003u, 0x91070108u, 0x17fffff0u
        };
        edits += install_rx_cave_u32(buf, sz, m0_pos + 12, 16, 0x80, m0_cave, ARRAY_LEN(m0_cave));
    }

    /* T8: Force ISZ OFF on all video sessions (keep Photo 2x bright-light ISZ ON) */
    size_t isz_pos = 0;
    if (find_rx_unique(buf, sz, CHI_ISZ_VIDEO_OFF_CTX, sizeof(CHI_ISZ_VIDEO_OFF_CTX), &isz_pos)) {
        static const uint32_t isz_cave[18] = {
            0x52800029u, 0xf9407beau, 0xb400020au, 0xb940014bu, 0x340001cbu, 0xf940054au,
            0xb400018au, 0xf840854cu, 0xb400010cu, 0x3940498du, 0x360000cdu, 0xb940218du,
            0x5282008eu, 0x6b0e01bfu, 0x54000040u, 0x52800009u, 0x7100056bu, 0x54fffec1u
        };
        edits += install_rx_cave_u32(buf, sz, isz_pos + 16, 16, 0x50, isz_cave, ARRAY_LEN(isz_cave));
    }
    return edits;
}

static int patch_hal_ov64b_drv(uint8_t *buf, size_t sz) {
    /* Unlock OV64B40 pre-MIPI 14-bit sensor digital gain: 1.10f -> 4.0f (long & short paths) */
    static const uint8_t pat[12] = {
        0xa9,0x99,0x99,0x52, 0x89,0xf1,0xa7,0x72, 0x63,0x08,0x24,0x1e
    };
    static const uint8_t pat_short[12] = {
        0xa9,0x99,0x99,0x52, 0x89,0xf1,0xa7,0x72, 0x42,0x08,0x23,0x1e
    };
    int edits = 0;
    size_t pos = find_bytes(buf, sz, pat, sizeof(pat), 0);
    if (pos != (size_t)-1 && find_bytes(buf, sz, pat, sizeof(pat), pos + 4) == (size_t)-1) {
        wr32(buf + pos,     0x52800009u);
        wr32(buf + pos + 4, 0x72a81009u);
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
    /* Unlock IMX355 pre-MIPI 8.8 fractional sensor digital gain: 1.0f -> 2.0f */
    static const uint8_t pat[20] = {
        0x61,0x58,0x21,0x1e, 0x29,0xe0,0x19,0x1e, 0x2a,0x7d,0x08,0x53,
        0x09,0x0c,0x00,0xb9, 0x41,0x01,0x23,0x1e
    };
    int edits = 0;
    size_t pos = find_bytes(buf, sz, pat, sizeof(pat), 0);
    if (pos != (size_t)-1 && find_bytes(buf, sz, pat, sizeof(pat), pos + 4) == (size_t)-1) {
        wr32(buf + pos +  0, 0x1e201001u);
        wr32(buf + pos +  4, 0x1e215861u);
        wr32(buf + pos +  8, 0x1e19e029u);
        wr32(buf + pos + 12, 0xb9000c09u);
        wr32(buf + pos + 16, 0x1e03e121u);
        edits++;
    }
    /* T5: Fix Sony CIT_LSHIFT (0x3060) FLL shift + verticalOffset>=10 boundary guard (ofilm & sunny) */
    size_t hpos = 0;
    if (find_rx_unique(buf, sz, IMX355_LSHIFT_CTX, sizeof(IMX355_LSHIFT_CTX), &hpos)) {
        static const uint32_t lshift_cave[19] = {
            0x529ffea9u, 0x6b09015fu, 0x540000e9u, 0x71001d9fu, 0x54000063u,
            0x2a0903eau, 0x14000003u, 0x53017d4au, 0x1100058cu,
            0xb940142du, 0x1acc25adu, 0x11002949u, 0x6b0901bfu, 0x1a8d312du,
            0x529fffe9u, 0x6b0901bfu, 0x1a8d812du, 0xb900142du, 0xb940082du
        };
        edits += install_rx_cave_u32(buf, sz, hpos + 12, 16, 0x60, lshift_cave, ARRAY_LEN(lshift_cave));
    }
    return edits;
}

int cmd_patch_hal(const char *kind, const char *src, const char *dst) {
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
