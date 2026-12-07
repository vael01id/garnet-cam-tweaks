/*
 * dex_flagship.c — ProGuard-independent Flagship Features DEX patcher (Target 11, R3).
 *
 * Unlocks ONLY live-verified working features on Garnet (SM7435 netrani):
 *   1. Dual Video (Mode 204, Concurrent Dual-ISP Rear+Front) — DualCamModuleEntry
 *   2. Movie Effects safe working sub-modes:
 *        - Slow Shutter (Mode 207)            — SlowShutterModuleEntry
 *        - Night Time-Lapse (Mode 208)        — LongExpModuleEntry
 *        - Magic Zoom / Dolly Zoom (Mode 189) — DollyZoomModuleEntry (Qigsaw libDollyZoom.so)
 *        - Parallel World (Mode 212)          — DreamModuleEntry (Qigsaw libinception_video.so)
 *
 * Round 3 fix: Universal Leica (UNIV) R8-inlines Common->support() directly into the 4
 * Movie Effects *ModuleEntry.support() stubs as `const/4 v0, 0; return v0`. When a slot
 * has no Common virtual callee (fa->len[slot] == 0), apply_flagship_patches() directly
 * flips that allowlisted *ModuleEntry.support() tail `12 00 0f 00` -> `12 10 0f 00`.
 *
 * Explicitly NOT patched:
 *   - Clone (185) & Time Freeze (213): libfenshen_snpe.so fails CDSP SELinux under untrusted_app.
 *   - Common->motionCaptureType (h1): kept 0 so native Camera Settings pref_camera_ai_shutter_key
 *     drives Garnet's real HAL tag xiaomi.ai.misd.motionCaptureEnabled (0x81320010).
 *
 * Freestanding, zero relocations, zero globals; integrates cleanly with dex_core.c & apk.c.
 */
#include "patcher.h"

#ifndef FLAGSHIP_MAX_SLOTS
#define FLAGSHIP_MAX_SLOTS 5
#define FLAGSHIP_MAX_NAME  24

typedef struct {
    char    name[FLAGSHIP_MAX_SLOTS][FLAGSHIP_MAX_NAME];
    uint8_t len[FLAGSHIP_MAX_SLOTS];
} FlagshipAnchors;

void collect_flagship_anchors(const uint8_t *dex, size_t dlen, FlagshipAnchors *fa);
int  apply_flagship_patches(uint8_t *dex, size_t dlen, const FlagshipAnchors *fa);
#endif

/* NUL-delimited allowlist of the 5 verified safe flagship ModuleEntry descriptors (0 relocs). */
static const char FLAGSHIP_ENTRY_DESCS[] =
    "Lcom/xiaomi/microfilm/dualcam/mode/DualCamModuleEntry;\0"
    "Lcom/android/camera/features/mode/film/slowshutter/SlowShutterModuleEntry;\0"
    "Lcom/android/camera/features/mode/film/delay/LongExpModuleEntry;\0"
    "Lcom/android/camera/features/mode/film/dollyzoom/DollyZoomModuleEntry;\0"
    "Lcom/android/camera/features/mode/film/dream/DreamModuleEntry;\0";

static int resolve_common_bool_callee(const uint8_t *dex, size_t dlen, const DexView *dv,
                                      uint32_t entry_tid, char out_name[FLAGSHIP_MAX_NAME],
                                      uint8_t *out_len) {
    if (entry_tid == 0xFFFFFFFFu) return 0;

    uint32_t target_ci = 0xFFFFFFFFu;
    for (uint32_t ci = 0; ci < dv->cls_sz; ci++) {
        size_t coff = (size_t)dv->cls_off + (size_t)ci * 32u;
        if (coff + 32u > dlen) break;
        if (rd32(dex + coff) == entry_tid) { target_ci = ci; break; }
    }
    if (target_ci == 0xFFFFFFFFu) return 0;

    DexMethodIter it;
    DexMethod m;
    dex_iter_init_cls(&it, (uint8_t *)(uintptr_t)dex, dlen, dv, target_ci);
    while (dex_iter_next(&it, &m)) {
        size_t mnl = 0;
        const uint8_t *mn = dex_method_name_str(dex, dlen, dv, m.midx, &mnl);
        if (!mn || mnl != 7 || memcmp(mn, "support", 7) != 0) continue;
        if (!dex_meth_shorty_eq(dex, dlen, dv, m.midx, "Z")) continue;
        if (m.clen > 64) continue;

        /* Scan invoke-virtual/super/direct/static (0x6e..0x72) for XOR Common-><m>()Z */
        for (size_t q = 0; q + 6 <= m.clen; ) {
            size_t st = dex_insn_step(m.code, m.clen, q);
            if (!st) break;
            if (st == 6 && m.code[q] >= 0x6eu && m.code[q] <= 0x72u) {
                uint32_t cmid = rd16(m.code + q + 2);
                if (cmid < dv->meth_cnt && (size_t)dv->meth_off + (size_t)cmid * 8u + 8u <= dlen &&
                    dex_meth_shorty_eq(dex, dlen, dv, cmid, "Z")) {
                    uint16_t ctid = rd16(dex + dv->meth_off + (size_t)cmid * 8u);
                    if ((size_t)dv->type_off + (size_t)ctid * 4u + 4u <= dlen) {
                        uint32_t csidx = rd32(dex + dv->type_off + (size_t)ctid * 4u);
                        if (dex_is_xor_device_cls(dex, dlen, dv, csidx, "com.mi.device.common.Common")) {
                            size_t cnl = 0;
                            const uint8_t *cn = dex_method_name_str(dex, dlen, dv, cmid, &cnl);
                            if (cn && cnl > 0 && cnl < FLAGSHIP_MAX_NAME) {
                                memcpy(out_name, cn, cnl);
                                out_name[cnl] = '\0';
                                *out_len = (uint8_t)cnl;
                                return 1;
                            }
                        }
                    }
                }
            }
            q += st;
        }
    }
    return 0;
}

/* Direct allowlisted fallback for R8-inlined *ModuleEntry.support() ending in `const/4 v0, 0; return v0`. */
static int patch_inlined_entry_support(uint8_t *dex, size_t dlen, const DexView *dv, uint32_t entry_tid) {
    if (entry_tid == 0xFFFFFFFFu) return 0;
    uint32_t target_ci = 0xFFFFFFFFu;
    for (uint32_t ci = 0; ci < dv->cls_sz; ci++) {
        size_t coff = (size_t)dv->cls_off + (size_t)ci * 32u;
        if (coff + 32u > dlen) break;
        if (rd32(dex + coff) == entry_tid) { target_ci = ci; break; }
    }
    if (target_ci == 0xFFFFFFFFu) return 0;

    DexMethodIter it;
    DexMethod m;
    dex_iter_init_cls(&it, dex, dlen, dv, target_ci);
    while (dex_iter_next(&it, &m)) {
        size_t mnl = 0;
        const uint8_t *mn = dex_method_name_str(dex, dlen, dv, m.midx, &mnl);
        if (!mn || mnl != 7 || memcmp(mn, "support", 7) != 0) continue;
        if (!dex_meth_shorty_eq(dex, dlen, dv, m.midx, "Z")) continue;
        if (m.tries != 0 || m.clen < 4 || m.clen > 32) continue;

        size_t tail = m.clen - 4u;
        if (m.code[tail] == 0x12 && m.code[tail + 1] == 0x00 &&
            m.code[tail + 2] == 0x0f && m.code[tail + 3] == 0x00) {
            m.code[tail + 1] = 0x10; /* const/4 v0, 1 */
            return 1;
        }
    }
    return 0;
}

/* Pass 1: Call across every STORED classesN.dex to resolve obfuscated Common method names. */
void collect_flagship_anchors(const uint8_t *dex, size_t dlen, FlagshipAnchors *fa) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return;

    const char *p = FLAGSHIP_ENTRY_DESCS;
    for (int slot = 0; slot < FLAGSHIP_MAX_SLOTS; slot++) {
        size_t slen = xstrlen(p);
        if (!fa->len[slot]) {
            uint32_t tid = dex_find_type_id(dex, dlen, &dv, p);
            if (tid != 0xFFFFFFFFu) {
                resolve_common_bool_callee(dex, dlen, &dv, tid, fa->name[slot], &fa->len[slot]);
            }
        }
        p += slen + 1;
    }
}

/* Pass 2: Call across every STORED classesN.dex to patch resolved Common/Device ()Z gates
 * and any R8-inlined allowlisted *ModuleEntry.support() stubs -> true. */
int apply_flagship_patches(uint8_t *dex, size_t dlen, const FlagshipAnchors *fa) {
    DexView dv;
    if (!dex_parse_view(dex, dlen, &dv)) return 0;

    int edits = 0;

    /* 2a. Patch any R8-inlined allowlisted *ModuleEntry.support() where Common call was folded */
    const char *p = FLAGSHIP_ENTRY_DESCS;
    for (int slot = 0; slot < FLAGSHIP_MAX_SLOTS; slot++) {
        size_t slen = xstrlen(p);
        if (!fa->len[slot]) {
            uint32_t tid = dex_find_type_id(dex, dlen, &dv, p);
            if (tid != 0xFFFFFFFFu) {
                edits += patch_inlined_entry_support(dex, dlen, &dv, tid);
            }
        }
        p += slen + 1;
    }

    int any_common = 0;
    for (int i = 0; i < FLAGSHIP_MAX_SLOTS; i++) {
        if (fa->len[i]) { any_common = 1; break; }
    }
    if (!any_common) return edits;

    /* 2b. Patch resolved Common/Device ()Z gates -> true */
    uint32_t last_ci = 0xFFFFFFFFu;
    int is_target_cls = 0;
    DexMethodIter it;
    DexMethod m;
    dex_iter_init(&it, dex, dlen, &dv);
    while (dex_iter_next(&it, &m)) {
        if (m.ci != last_ci) {
            last_ci = m.ci;
            is_target_cls = 0;
            if ((size_t)dv.type_off + (size_t)m.cidx * 4u + 4u <= dlen) {
                uint32_t csidx = rd32(dex + dv.type_off + (size_t)m.cidx * 4u);
                if (dex_is_xor_device_cls(dex, dlen, &dv, csidx, "com.mi.device.common.Common") ||
                    dex_is_xor_device_cls(dex, dlen, &dv, csidx, "com.mi.device.Garnet") ||
                    dex_is_xor_device_cls(dex, dlen, &dv, csidx, "com.mi.device.Peridot") ||
                    dex_is_xor_device_cls(dex, dlen, &dv, csidx, "com.mi.device.redmi.CommonNote")) {
                    is_target_cls = 1;
                }
            }
            if (!is_target_cls) { dex_iter_skip_cls(&it); continue; }
        }

        if (!dex_meth_shorty_eq(dex, dlen, &dv, m.midx, "Z")) continue;
        size_t mnl = 0;
        const uint8_t *mn = dex_method_name_str(dex, dlen, &dv, m.midx, &mnl);
        if (!mn) continue;

        int match = 0;
        for (int i = 0; i < FLAGSHIP_MAX_SLOTS; i++) {
            if (fa->len[i] && mnl == fa->len[i] && memcmp(mn, fa->name[i], mnl) == 0) {
                match = 1;
                break;
            }
        }
        if (!match) continue;

        /* Skip if already `const/4 v0, 1; return v0` */
        if (m.clen < 4) continue;
        if (m.code[0] == 0x12 && m.code[1] == 0x10 && m.code[2] == 0x0f && m.code[3] == 0x00) continue;

        /* Only patch clean short boolean getter stubs (2..10 code units, no try/catch) */
        if (m.clen > 20 || m.tries != 0) continue;

        m.code[0] = 0x12; /* const/4 v0, 1 */
        m.code[1] = 0x10;
        m.code[2] = 0x0f; /* return v0 */
        m.code[3] = 0x00;
        if (m.clen > 4) memset(m.code + 4, 0, m.clen - 4);
        edits++;
    }
    return edits;
}
