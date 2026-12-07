/*
 * tuned.c — Chromatix7 V3.5.1 tuned binary (AWB, CCM, AEC, EIS, ANR12, ASF33, TF12)
 *           and sensormodule maxDigitalGain patchers.
 */
#include "patcher.h"

typedef struct {
    char   kind[8];
    size_t align_step;
    size_t min_cnt;
    double r_max, b_min;
    int    check_cct_tail;
    double r_mul, b_mul;
    double ccm[9];
} TunedWbSpec;

static const TunedWbSpec TUNED_WB_SPECS[] = {
    { "wide",  4, 150, 1.25, 0.75, 0, 0.996, 0.996, {
        +0.9213, +0.0715, +0.0072,
        +0.0213, +0.9715, +0.0072,
        +0.0213, +0.0715, +0.9072
    }},
    { "ultra", 1, 15, 1.15, 0.80, 1, 0.985, 1.015, {
        +0.9050, +0.0700, +0.0250,
        -0.0150, +0.9950, +0.0200,
        +0.0200, +0.0650, +0.9150
    }},
};

static size_t patch_trigl_gav1_tables(uint8_t *buf, size_t sz, const TunedWbSpec *sp) {
    static const uint8_t ONE_F[4] = {0x00, 0x00, 0x80, 0x3f};
    size_t tables = 0, patched = 0, pos = 0x100000;

    while (pos + 20 * sp->min_cnt + 4 <= sz) {
        size_t f1 = find_bytes(buf, sz - 4, ONE_F, 4, pos + 12);
        if (f1 == (size_t)-1) break;
        size_t off = f1 - 12;
        if (sp->align_step == 4 && (off & 3) != 0) {
            pos = off + (4 - (off & 3));
            continue;
        }
        size_t cnt = 0, non_unity = 0, j = off;
        while (j + 20 <= sz - 4) {
            float s = rdf32(buf + j), e = rdf32(buf + j + 4);
            float r = rdf32(buf + j + 8), g = rdf32(buf + j + 12), b = rdf32(buf + j + 16);
            if (s >= 0.0f && s <= e && e <= 1000.0f && !(s == 0.0f && e == 0.0f) &&
                g == 1.0f && r >= 0.95f && (double)r <= sp->r_max &&
                (double)b >= sp->b_min && b <= 1.08f) {
                if (r != 1.0f || b != 1.0f) non_unity++;
                cnt++;
                j += 20;
            } else {
                break;
            }
        }
        if (cnt >= sp->min_cnt && non_unity >= sp->min_cnt) {
            for (size_t k = 0; k < cnt; k++) {
                size_t eoff = off + k * 20;
                wrf32(buf + eoff + 8,  (float)((double)rdf32(buf + eoff + 8)  * sp->r_mul));
                wrf32(buf + eoff + 16, (float)((double)rdf32(buf + eoff + 16) * sp->b_mul));
                patched++;
            }
            if (sp->check_cct_tail && j + 36 <= sz - 4) {
                float s2 = rdf32(buf + j + 16), e2 = rdf32(buf + j + 20), g2 = rdf32(buf + j + 28);
                if (s2 == 1500.0f && e2 == 12000.0f && g2 == 1.0f) {
                    wrf32(buf + j + 24, (float)((double)rdf32(buf + j + 24) * sp->r_mul));
                    wrf32(buf + j + 32, (float)((double)rdf32(buf + j + 32) * sp->b_mul));
                    patched++;
                }
            }
            tables++;
            pos = j + 20;
            continue;
        }
        pos = off + sp->align_step;
    }
    if (tables == 0 || tables > 8) return 0;
    return patched;
}

static size_t patch_cc13_ope_matrices(uint8_t *buf, size_t sz, const double M[9]) {
    if (find_bytes(buf, sz, (const uint8_t *)"cc13_ope", 8, 0) == (size_t)-1) return 0;
    static const uint8_t ZERO12[12] = {0,0,0,0, 0,0,0,0, 0,0,0,0};
    size_t patched = 0, pos = 0x100000;
    while (pos + 12 <= sz - 4) {
        size_t z = find_bytes(buf, sz - 4, ZERO12, 12, pos);
        if (z == (size_t)-1) break;
        if (z >= 36) {
            size_t off = z - 36;
            float c[9];
            for (int i = 0; i < 9; i++) c[i] = rdf32(buf + off + (size_t)i * 4);
            if (c[0] >= 1.02f && c[0] <= 2.8f &&
                c[4] >= 1.02f && c[4] <= 2.8f &&
                c[8] >= 1.02f && c[8] <= 2.8f) {
                float r0 = c[0] + c[1] + c[2];
                float r1 = c[3] + c[4] + c[5];
                float r2 = c[6] + c[7] + c[8];
                if (r0 >= 0.985f && r0 <= 1.015f &&
                    r1 >= 0.985f && r1 <= 1.015f &&
                    r2 >= 0.985f && r2 <= 1.015f) {
                    int ok = 1, nz = 0;
                    static const int oidx[6] = {1, 2, 3, 5, 6, 7};
                    for (int k = 0; k < 6; k++) {
                        float v = c[oidx[k]];
                        if (v < -1.6f || v > 0.8f) { ok = 0; break; }
                        if (v > 0.01f || v < -0.01f) nz++;
                    }
                    if (ok && nz >= 4) {
                        for (int r = 0; r < 3; r++) {
                            for (int col = 0; col < 3; col++) {
                                double sum = M[r * 3 + 0] * (double)c[0 * 3 + col] +
                                             M[r * 3 + 1] * (double)c[1 * 3 + col] +
                                             M[r * 3 + 2] * (double)c[2 * 3 + col];
                                wrf32(buf + off + (size_t)(r * 3 + col) * 4, (float)sum);
                            }
                        }
                        patched++;
                        pos = z + 12;
                        continue;
                    }
                }
            }
        }
        pos = z + 1;
    }
    return patched;
}

static size_t patch_aec_knees(uint8_t *buf, size_t sz, const char *kind) {
    int is_wide  = (xstrcmp(kind, "wide") == 0);
    int is_ultra = (xstrcmp(kind, "ultra") == 0);
    if (!is_wide && !is_ultra) return 0;

    size_t patched = 0;
    if (is_wide) {
        for (size_t off = 0x500000; off + 80 <= sz - 4; off++) {
            float g0 = rdf32(buf + off +  0), g1 = rdf32(buf + off + 16),
                  g2 = rdf32(buf + off + 32), g3 = rdf32(buf + off + 48),
                  g4 = rdf32(buf + off + 64);
            if (g0 == 1.0f && g1 == 2.0f && g2 == 4.0f && g3 == 8.0f && g4 == 16.0f &&
                rd64(buf + off + 20) == 5000000ull &&
                rd64(buf + off + 36) == 10000000ull &&
                rd64(buf + off + 52) == 20000000ull &&
                rd64(buf + off + 68) == 30000000ull &&
                rd32(buf + off + 28) == 1u && rd32(buf + off + 76) == 1u) {
                wrf32(buf + off + 16, 1.25f); wr64(buf + off + 20,  8333333ull);
                wrf32(buf + off + 32, 2.0f);  wr64(buf + off + 36, 16666666ull);
                wrf32(buf + off + 48, 4.0f);  wr64(buf + off + 52, 25000000ull);
                wrf32(buf + off + 64, 16.0f); wr64(buf + off + 68, 33333333ull);
                patched++;
                off += 79;
            }
        }
    } else {
        for (size_t off = 0x680000; off + 80 <= sz - 4; off++) {
            float g0 = rdf32(buf + off +  0), g1 = rdf32(buf + off + 16), g2 = rdf32(buf + off + 32);
            if (g0 == 1.0f && g1 == 12.0f && g2 == 24.0f &&
                rd64(buf + off + 20) == 20000000ull && rd64(buf + off + 36) == 30000000ull) {
                wrf32(buf + off + 16, 4.0f);
                wrf32(buf + off + 32, 16.0f); wr64(buf + off + 36, 33333333ull);
                patched++; off += 47; continue;
            }
            if (g0 == 1.0f && g1 == 6.0f && g2 == 12.0f &&
                rd64(buf + off + 20) == 20000000ull && rd64(buf + off + 36) == 30000000ull) {
                wrf32(buf + off + 16, 3.0f);
                wrf32(buf + off + 32, 10.0f); wr64(buf + off + 36, 33333333ull);
                patched++; off += 47; continue;
            }
            if (off + 144 <= sz - 4 && g0 == 1.0f && g1 == 12.0f && g2 == 12.0f &&
                rdf32(buf + off + 48) == 24.0f && rdf32(buf + off + 64) == 24.0f &&
                rd64(buf + off + 20) == 10000000ull && rd64(buf + off + 36) == 20000000ull &&
                rd64(buf + off + 52) == 20000000ull && rd64(buf + off + 68) == 30000000ull) {
                wrf32(buf + off + 16, 3.0f);
                wrf32(buf + off + 32, 6.0f);
                wrf32(buf + off + 48, 10.0f);
                wrf32(buf + off + 64, 16.0f); wr64(buf + off + 68, 33333333ull);
                for (size_t k = 5; k <= 8; k++) {
                    if (rd64(buf + off + k * 16 + 4) == 30000000ull)
                        wr64(buf + off + k * 16 + 4, 33333333ull);
                }
                patched++; off += 143; continue;
            }
        }
    }
    return patched;
}

static size_t patch_eis14_sw(uint8_t *buf, size_t sz, const char *kind) {
    static const uint8_t HDR[16] = { 1,0,0,0, 4,0,0,0, 0,0,0,0, 2,0,0,0 };
    int is_wide  = (xstrcmp(kind, "wide") == 0);
    int is_ultra = (xstrcmp(kind, "ultra") == 0);
    if (!is_wide && !is_ultra) return 0;

    size_t patched = 0, pos = 0x500000;
    while (pos + 0xe400 <= sz - 4) {
        size_t off = find_bytes(buf, sz - 0xe400, HDR, sizeof(HDR), pos);
        if (off == (size_t)-1) break;
        float m0 = rdf32(buf + off + 0x14);
        uint32_t bm_en = rd32(buf + off + 0x2e4);
        float bm_exp = rdf32(buf + off + 0x2ec);
        if (m0 >= 0.05f && m0 <= 0.35f && (bm_en == 0u || bm_en == 1u) &&
            bm_exp >= 0.004f && bm_exp <= 0.05f) {
            /* Z-Lock roll stabilization */
            wrf32(buf + off + 0x1e0, 1.0f);
            wrf32(buf + off + 0x1e4, 12.0f);
            wrf32(buf + off + 0x1e8, 15.0f);
            wrf32(buf + off + 0x1ec, 0.05f);
            wrf32(buf + off + 0x1f0, 8.0f);

            if (is_wide) {
                wr32(buf + off + 0xe2cc, 1u);
                wr32(buf + off + 0xe2d0, 8000u);
                wr32(buf + off + 0xe2d4, 100u);
                wrf32(buf + off + 0xe3e0, 1.5f);
                float f60x = rdf32(buf + off + 0x1c), f60y = rdf32(buf + off + 0x20);
                if (f60x > 0.09f && f60x < 0.11f && f60y > 0.09f && f60y < 0.11f) {
                    wrf32(buf + off + 0x1c, 0.18f);
                    wrf32(buf + off + 0x20, 0.18f);
                }
                patched++;
            } else if (is_ultra) {
                for (size_t rel = 0x14; rel <= 0x40; rel += 4) {
                    float mv = rdf32(buf + off + rel);
                    if (mv > 0.19f && mv < 0.21f) wrf32(buf + off + rel, 0.28f);
                }
                float mmin = rdf32(buf + off + 0x14c);
                if (mmin > 0.19f && mmin < 0.21f) wrf32(buf + off + 0x14c, 0.28f);
                if (bm_exp < 0.015f) wrf32(buf + off + 0x2ec, 0.019f);
                patched++;
            }
            pos = off + 0xe400;
            continue;
        }
        pos = off + 4;
    }
    return patched;
}

/* ---- Chromatix7 V3.5.1 Tree Traversal ---- */
#define C7_MAX_SLOTS 2048u

typedef struct {
    uint32_t file_off;
    float    min_gain_start;
} C7RgnSlot;

typedef struct {
    uint8_t  *buf;
    size_t    sz;
    uint32_t  s0_off, s0_sz, nrec, max_nid;
    uint32_t  s1_off, s1_sz;
    uint32_t *id2rec;
} C7Tree;

static int c7_tree_init(C7Tree *t, uint8_t *buf, size_t sz) {
    memset(t, 0, sizeof(*t));
    if (sz < 0x100 || memcmp(buf, "QTI Chromatix Header", 20) != 0) return -1;
    uint32_t tbl_off = rd32(buf + 0xa0), nsec = rd32(buf + 0xa4);
    if (nsec == 0 || nsec > 16 || (size_t)tbl_off + (size_t)nsec * 12 > sz - 4) return -1;
    for (uint32_t i = 0; i < nsec; i++) {
        uint32_t sid = rd32(buf + tbl_off + i * 12);
        uint32_t off = rd32(buf + tbl_off + i * 12 + 4);
        uint32_t ssz = rd32(buf + tbl_off + i * 12 + 8);
        if ((size_t)off + (size_t)ssz > sz - 4) return -1;
        if (sid == 0) { t->s0_off = off; t->s0_sz = ssz; }
        else if (sid == 1) { t->s1_off = off; t->s1_sz = ssz; }
    }
    if (t->s0_sz == 0 || (t->s0_sz % 60u) != 0 || t->s1_sz == 0) return -1;
    t->nrec = t->s0_sz / 60u;
    uint32_t max_nid = t->nrec;
    for (uint32_t k = 0; k < t->nrec; k++) {
        uint32_t nid = rd32(buf + t->s0_off + (size_t)k * 60u);
        if (nid > max_nid && nid <= 500000u) max_nid = nid;
    }
    if (max_nid > 500000u) return -1;
    t->max_nid = max_nid;
    t->id2rec = (uint32_t *)alloc_buf((size_t)(t->max_nid + 1u) * 4u);
    if (!t->id2rec) return -1;
    memset(t->id2rec, 0xff, (size_t)(t->max_nid + 1u) * 4u);
    for (uint32_t k = 0; k < t->nrec; k++) {
        uint32_t nid = rd32(buf + t->s0_off + (size_t)k * 60u);
        if (nid >= 1u && nid <= t->max_nid) t->id2rec[nid] = k;
    }
    t->buf = buf;
    t->sz = sz;
    return 0;
}

static void c7_tree_free(C7Tree *t) {
    if (t->id2rec) free_buf((uint8_t *)t->id2rec, (size_t)(t->max_nid + 1u) * 4u);
    t->id2rec = (uint32_t *)0;
}

static int c7_node_payload(const C7Tree *t, uint32_t nid, uint32_t *out_foff, uint32_t *out_sz) {
    if (nid < 1u || nid > t->max_nid) return -1;
    uint32_t k = t->id2rec[nid];
    if (k == 0xffffffffu) return -1;
    const uint8_t *rec = t->buf + t->s0_off + (size_t)k * 60u;
    uint32_t doff = rd32(rec + 48), dsz = rd32(rec + 52);
    if ((size_t)doff + (size_t)dsz > t->s1_sz) return -1;
    *out_foff = t->s1_off + doff;
    *out_sz = dsz;
    return 0;
}

static void c7_walk_triggers(const C7Tree *t, uint32_t tnid, uint32_t depth,
                             const uint32_t *cv, uint32_t cv_cnt,
                             int has_gain, float cur_gain_start,
                             uint32_t exp_rgn_sz, C7RgnSlot *slots, uint32_t *nslots) {
    if (depth >= 12u) return;
    uint32_t foff = 0, dsz = 0;
    if (c7_node_payload(t, tnid, &foff, &dsz) != 0 || dsz < 24u) return;
    uint32_t cnt = dsz / 24u;
    for (uint32_t i = 0; i < cnt; i++) {
        const uint8_t *e = t->buf + foff + (size_t)i * 24u;
        float g_start = cur_gain_start;
        int hg = has_gain;
        if (depth < cv_cnt && cv[depth] == 1u) {
            g_start = rdf32(e + 0);
            hg = 1;
        }
        uint32_t ccnt = rd32(e + 8),  cnid = rd32(e + 12);
        uint32_t rcnt = rd32(e + 16), rnid = rd32(e + 20);
        if (rcnt > 0u && hg) {
            uint32_t rfoff = 0, rsz = 0;
            if (c7_node_payload(t, rnid, &rfoff, &rsz) == 0 && rsz == exp_rgn_sz) {
                uint32_t idx = 0;
                for (; idx < *nslots; idx++) {
                    if (slots[idx].file_off == rfoff) {
                        if (g_start < slots[idx].min_gain_start) slots[idx].min_gain_start = g_start;
                        break;
                    }
                }
                if (idx == *nslots && *nslots < C7_MAX_SLOTS) {
                    slots[*nslots].file_off = rfoff;
                    slots[*nslots].min_gain_start = g_start;
                    (*nslots)++;
                }
            }
        }
        if (ccnt > 0u)
            c7_walk_triggers(t, cnid, depth + 1u, cv, cv_cnt, hg, g_start, exp_rgn_sz, slots, nslots);
    }
}

static uint32_t c7_collect_module_regions(const C7Tree *t, const char *mod_name,
                                          uint32_t mod_sz, uint32_t cv_cnt_off,
                                          uint32_t cv_nid_off, uint32_t tr_nid_off,
                                          uint32_t exp_rgn_sz, C7RgnSlot *slots) {
    uint32_t nslots = 0;
    for (uint32_t k = 0; k < t->nrec; k++) {
        const uint8_t *rec = t->buf + t->s0_off + (size_t)k * 60u;
        if (rec[35] != 0 || xstrcmp((const char *)(rec + 4), mod_name) != 0) continue;
        uint32_t doff = rd32(rec + 48), dsz = rd32(rec + 52);
        if (dsz != mod_sz || (size_t)doff + (size_t)dsz > t->s1_sz) continue;
        const uint8_t *mp = t->buf + t->s1_off + doff;
        uint32_t cv_cnt = rd32(mp + cv_cnt_off);
        uint32_t cv_nid = rd32(mp + cv_nid_off);
        uint32_t tr_nid = rd32(mp + tr_nid_off);
        if (cv_cnt == 0u || cv_cnt > 12u) continue;
        uint32_t cv_foff = 0, cv_sz = 0;
        if (c7_node_payload(t, cv_nid, &cv_foff, &cv_sz) != 0 || cv_sz != cv_cnt * 4u) continue;
        uint32_t cv[12];
        for (uint32_t i = 0; i < cv_cnt; i++) cv[i] = rd32(t->buf + cv_foff + (size_t)i * 4u);
        c7_walk_triggers(t, tr_nid, 0u, cv, cv_cnt, 0, 0.0f, exp_rgn_sz, slots, &nslots);
    }
    return nslots;
}

static float clampf_c7(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static size_t patch_anr12_ope_v2(const C7Tree *t, const char *kind) {
    int is_wide  = (xstrcmp(kind, "wide") == 0);
    int is_ultra = (xstrcmp(kind, "ultra") == 0);
    if (!is_wide && !is_ultra) return 0;

    C7RgnSlot *slots = (C7RgnSlot *)alloc_buf(C7_MAX_SLOTS * sizeof(C7RgnSlot));
    if (!slots) return 0;
    uint32_t nslots = c7_collect_module_regions(t, "anr12_ope_v2", 0x3c4u, 0x1cu, 0x20u, 0x3c0u, 0x21c0u, slots);
    size_t patched = 0;

    static const float WIDE_CFG[3][4][11] = {
        {
            {1.35f,  6.0f, 1.45f,  8.0f, 1.15f, 0.0f, 1.20f, 0.0f, 220.0f, 1.20f, 110.0f},
            {1.45f,  6.0f, 1.55f,  8.0f, 1.20f, 2.0f, 1.25f, 2.0f, 180.0f, 1.15f,  70.0f},
            {1.60f,  5.0f, 1.70f,  6.0f, 1.30f, 2.0f, 1.35f, 2.0f, 140.0f, 1.10f,  45.0f},
            {1.50f,  3.0f, 1.50f,  3.0f, 1.50f, 3.0f, 1.50f, 3.0f,  64.0f, 1.00f,   0.0f},
        },
        {
            {1.75f, 14.0f, 1.85f, 18.0f, 1.35f, 4.0f, 1.40f, 4.0f, 220.0f, 1.35f, 130.0f},
            {1.80f, 12.0f, 1.90f, 14.0f, 1.40f, 4.0f, 1.45f, 4.0f, 180.0f, 1.30f,  80.0f},
            {1.90f,  8.0f, 2.00f, 10.0f, 1.50f, 4.0f, 1.55f, 4.0f, 140.0f, 1.25f,  50.0f},
            {2.00f,  5.0f, 2.00f,  5.0f, 2.00f, 5.0f, 2.00f, 5.0f,  64.0f, 1.00f,   0.0f},
        },
        {
            {2.00f, 20.0f, 2.15f, 24.0f, 1.50f, 6.0f, 1.55f, 6.0f, 235.0f, 1.45f, 145.0f},
            {2.00f, 16.0f, 2.15f, 18.0f, 1.55f, 6.0f, 1.60f, 6.0f, 200.0f, 1.35f,  90.0f},
            {2.10f, 12.0f, 2.20f, 14.0f, 1.65f, 6.0f, 1.70f, 6.0f, 160.0f, 1.30f,  60.0f},
            {2.20f,  8.0f, 2.20f,  8.0f, 2.20f, 8.0f, 2.20f, 8.0f,  80.0f, 1.00f,   0.0f},
        },
    };
    static const float ULTRA_CFG[2][4][6] = {
        {
            {1.25f,  6.0f, 1.15f, 2.0f, 160.0f,  90.0f},
            {1.45f,  6.0f, 1.30f, 3.0f, 120.0f,  80.0f},
            {1.75f,  6.0f, 1.50f, 3.0f,  90.0f,  60.0f},
            {2.00f,  6.0f, 2.00f, 6.0f,  64.0f,  64.0f},
        },
        {
            {1.35f, 10.0f, 1.25f, 4.0f, 180.0f, 105.0f},
            {1.65f, 10.0f, 1.45f, 5.0f, 140.0f,  95.0f},
            {2.00f, 10.0f, 1.70f, 5.0f, 110.0f,  75.0f},
            {2.20f,  8.0f, 2.20f, 8.0f,  80.0f,  80.0f},
        },
    };

    for (uint32_t s = 0; s < nslots; s++) {
        float mg = slots[s].min_gain_start;
        int tier = 0;
        if (is_wide) {
            if (mg < 14.0f) continue;
            tier = (mg < 28.0f) ? 1 : ((mg < 56.0f) ? 2 : 3);
        } else {
            if (mg < 28.0f) continue;
            tier = (mg < 56.0f) ? 2 : 3;
        }
        uint8_t *rgn = t->buf + slots[s].file_off;
        for (uint32_t p = 0; p < 4u; p++) {
            uint8_t *pb = rgn + (size_t)p * 0x870u;
            float uv_max = 0.0f;
            for (uint32_t i = 0; i < 17u; i++) {
                float u = rdf32(pb + 0x74cu + i * 4u);
                float v = rdf32(pb + 0x7c8u + i * 4u);
                if (u > uv_max) uv_max = u;
                if (v > uv_max) uv_max = v;
            }
            if (p >= 2u && uv_max <= 0.0f) continue;

            if (is_wide) {
                const float *c = WIDE_CFG[tier - 1][p];
                if (c[9] > 1.0f) {
                    for (uint32_t i = 0; i < 17u; i++) {
                        float yv = rdf32(pb + 0x6d8u + i * 4u);
                        if (yv > 0.0f && yv < c[10]) {
                            float ny = yv * c[9];
                            wrf32(pb + 0x6d8u + i * 4u, ny > c[10] ? c[10] : ny);
                        }
                    }
                }
                for (uint32_t i = 0; i < 17u; i++) {
                    float u = rdf32(pb + 0x74cu + i * 4u);
                    float v = rdf32(pb + 0x7c8u + i * 4u);
                    float nu = (i < 8u) ? (u * c[0] + c[1]) : (u * c[4] + c[5]);
                    float nv = (i < 8u) ? (v * c[2] + c[3]) : (v * c[6] + c[7]);
                    wrf32(pb + 0x74cu + i * 4u, clampf_c7(nu, u, c[8]));
                    wrf32(pb + 0x7c8u + i * 4u, clampf_c7(nv, v, c[8]));
                }
            } else {
                const float *c = ULTRA_CFG[tier - 2][p];
                for (uint32_t i = 0; i < 17u; i++) {
                    float u = rdf32(pb + 0x74cu + i * 4u);
                    float v = rdf32(pb + 0x7c8u + i * 4u);
                    float nu = (i < 8u) ? clampf_c7(u * c[0] + c[1], u, c[4])
                                        : clampf_c7(u * c[2] + c[3], u, c[5]);
                    float nv = (i < 8u) ? clampf_c7(v * c[0] + c[1], v, c[4])
                                        : clampf_c7(v * c[2] + c[3], v, c[5]);
                    wrf32(pb + 0x74cu + i * 4u, nu);
                    wrf32(pb + 0x7c8u + i * 4u, nv);
                }
            }
            if (rdf32(pb + 0x7b0u) < 255.0f) wrf32(pb + 0x7b0u, 255.0f);
            if (rdf32(pb + 0x82cu) < 255.0f) wrf32(pb + 0x82cu, 255.0f);
            if (tier >= 2 && rdf32(pb + 0x86cu) >= 64.0f) {
                float c7 = (tier == 2) ? 32.0f : 48.0f;
                float c9 = (tier == 2) ? 96.0f : 112.0f;
                if (rdf32(pb + 0x864u) < c7) wrf32(pb + 0x864u, c7);
                if (rdf32(pb + 0x868u) < c9) wrf32(pb + 0x868u, c9);
            }
        }
        patched++;
    }
    free_buf((uint8_t *)slots, C7_MAX_SLOTS * sizeof(C7RgnSlot));
    return patched;
}

static size_t patch_asf33_ope_v2(const C7Tree *t) {
    C7RgnSlot *slots = (C7RgnSlot *)alloc_buf(C7_MAX_SLOTS * sizeof(C7RgnSlot));
    if (!slots) return 0;
    uint32_t nslots = c7_collect_module_regions(t, "asf33_ope_v2", 0x70u, 0x18u, 0x1cu, 0x6cu, 0x7c4u, slots);
    size_t patched = 0;

    for (uint32_t s = 0; s < nslots; s++) {
        float mg = slots[s].min_gain_start;
        if (mg <= 16.5f) continue;
        float g_mul, c_mul, c_cap;
        if (mg < 50.0f)       { g_mul = 0.45f; c_mul = 0.60f; c_cap = 20.0f; }
        else if (mg < 100.0f) { g_mul = 0.25f; c_mul = 0.45f; c_cap = 14.0f; }
        else                  { g_mul = 0.15f; c_mul = 0.35f; c_cap = 10.0f; }

        uint8_t *rgn = t->buf + slots[s].file_off;
        for (uint32_t i = 0; i < 64u; i++) {
            wrf32(rgn + 0x350u + i * 4u, rdf32(rgn + 0x350u + i * 4u) * g_mul);
            wrf32(rgn + 0x450u + i * 4u, rdf32(rgn + 0x450u + i * 4u) * g_mul);
        }
        wrf32(rgn + 0x654u, rdf32(rgn + 0x654u) * g_mul);
        float ul = rdf32(rgn + 0x658u), ll = rdf32(rgn + 0x65cu);
        if (ul > 0.0f) { float nul = ul * c_mul; wrf32(rgn + 0x658u, nul > c_cap ? c_cap : nul); }
        if (ll < 0.0f) { float nll = ll * c_mul; wrf32(rgn + 0x65cu, nll < -c_cap ? -c_cap : nll); }
        for (uint32_t i = 0; i < 32u; i++) {
            wrf32(rgn + 0x6b0u + i * 4u, rdf32(rgn + 0x6b0u + i * 4u) * g_mul);
            wrf32(rgn + 0x730u + i * 4u, rdf32(rgn + 0x730u + i * 4u) * g_mul);
        }
        patched++;
    }
    free_buf((uint8_t *)slots, C7_MAX_SLOTS * sizeof(C7RgnSlot));
    return patched;
}

static size_t patch_tf12_ope_v2(const C7Tree *t, const char *kind) {
    int is_wide  = (xstrcmp(kind, "wide") == 0);
    int is_ultra = (xstrcmp(kind, "ultra") == 0);
    if (!is_wide && !is_ultra) return 0;

    C7RgnSlot *slots = (C7RgnSlot *)alloc_buf(C7_MAX_SLOTS * sizeof(C7RgnSlot));
    if (!slots) return 0;
    uint32_t nslots = c7_collect_module_regions(t, "tf12_ope_v2", 0x18cu, 0x18u, 0x1cu, 0x188u, 0x1190u, slots);
    size_t patched = 0;

    for (uint32_t s = 0; s < nslots; s++) {
        float mg = slots[s].min_gain_start;
        uint8_t *rgn = t->buf + slots[s].file_off;
        int changed = 0;

        for (uint32_t p = 0; p < 4u; p++) {
            uint8_t *pb = rgn + (size_t)p * 0x464u;
            if (rdf32(pb + 0x158u) > 255.0f) {
                wrf32(pb + 0x158u, 255.0f);
                changed = 1;
            }
        }

        if (mg >= 28.0f) {
            int tier = (mg < 56.0f) ? 1 : ((mg < 100.0f) ? 2 : 3);
            for (uint32_t p = 0; p < 3u; p++) {
                uint8_t *pb = rgn + (size_t)p * 0x464u;
                if (rdf32(pb + 0x004u) <= 0.5f) continue;
                float mx  = rdf32(pb + 0x158u);
                float mn  = rdf32(pb + 0x15cu);
                float slp = rdf32(pb + 0x160u);
                if (mx < 245.0f || mn < 100.0f) continue;

                float tgt_min, tgt_a1;
                if (tier == 1) {
                    tgt_min = is_wide ? 215.0f : (p == 0u ? 200.0f : 210.0f);
                    tgt_a1  = (p == 0u) ? 210.0f : 212.0f;
                } else if (tier == 2) {
                    tgt_min = is_wide ? 228.0f : (p == 0u ? 220.0f : 224.0f);
                    tgt_a1  = (p == 0u) ? 222.0f : 224.0f;
                } else {
                    tgt_min = is_wide ? 235.0f : (p == 0u ? 228.0f : 230.0f);
                    tgt_a1  = 230.0f;
                }

                if (mn < tgt_min && tgt_min < mx) {
                    float new_slp = slp * ((mx - tgt_min) / (mx - mn));
                    new_slp = clampf_c7((float)(int)(new_slp + 0.5f), 1.0f, 255.0f);
                    wrf32(pb + 0x15cu, tgt_min);
                    wrf32(pb + 0x160u, new_slp);
                    changed = 1;
                }

                for (uint32_t k = 0; k < 2u; k++) {
                    uint32_t off = (k == 0u) ? 0x18cu : 0x1d4u;
                    float v4 = rdf32(pb + off + 4u * 4u);
                    float v8 = rdf32(pb + off + 8u * 4u);
                    if (v8 >= 150.0f && v8 < tgt_a1 && v4 < tgt_a1) {
                        for (uint32_t i = 5u; i <= 8u; i++) {
                            float cur = rdf32(pb + off + i * 4u);
                            float nv  = v4 + (tgt_a1 - v4) * ((float)(i - 4u) * 0.25f);
                            nv = (float)(int)(nv + 0.5f);
                            if (nv > tgt_a1) nv = tgt_a1;
                            if (nv > cur) {
                                wrf32(pb + off + i * 4u, nv);
                                changed = 1;
                            }
                        }
                    }
                }
            }
        }
        if (changed) patched++;
    }
    free_buf((uint8_t *)slots, C7_MAX_SLOTS * sizeof(C7RgnSlot));
    return patched;
}

static size_t patch_aecx_iso100gain(const C7Tree *t, const char *kind) {
    if (xstrcmp(kind, "wide") != 0) return 0;
    float base_iso100 = 0.0f;
    for (uint32_t k = 0; k < t->nrec; k++) {
        const uint8_t *rec = t->buf + t->s0_off + (size_t)k * 60u;
        if (rec[35] != 0 || xstrcmp((const char *)(rec + 4), "aecxarbitration") != 0) continue;
        uint32_t mid = rd32(rec + 44), doff = rd32(rec + 48), dsz = rd32(rec + 52);
        if (mid == 6u && dsz == 0x44u && (size_t)doff + dsz <= t->s1_sz) {
            base_iso100 = rdf32(t->buf + t->s1_off + doff + 0x28u);
            break;
        }
    }
    if (base_iso100 < 1.9f || base_iso100 > 2.1f) return 0;
    size_t patched = 0;
    for (uint32_t k = 0; k < t->nrec; k++) {
        const uint8_t *rec = t->buf + t->s0_off + (size_t)k * 60u;
        if (rec[35] != 0 || xstrcmp((const char *)(rec + 4), "aecxarbitration") != 0) continue;
        uint32_t mid = rd32(rec + 44), doff = rd32(rec + 48), dsz = rd32(rec + 52);
        if (mid != 6u && dsz == 0x44u && (size_t)doff + dsz <= t->s1_sz) {
            size_t foff = (size_t)t->s1_off + (size_t)doff + 0x28u;
            float cur = rdf32(t->buf + foff);
            if (cur > 0.9f && cur < 1.1f) {
                wrf32(t->buf + foff, base_iso100);
                patched++;
            }
        }
    }
    return patched;
}

int cmd_patch_tuned(const char *kind, const char *src, const char *dst) {
    const TunedWbSpec *sp = (const TunedWbSpec *)0;
    for (size_t i = 0; i < ARRAY_LEN(TUNED_WB_SPECS); i++) {
        if (xstrcmp(kind, TUNED_WB_SPECS[i].kind) == 0) { sp = &TUNED_WB_SPECS[i]; break; }
    }
    if (!sp) { xputs(2, "ERR: unknown tuned kind\n"); return 2; }

    size_t sz = 0;
    uint8_t *buf = read_file_all(src, &sz);
    if (!buf) { xputs(2, "[ERR] cannot read tuned file\n"); return 1; }
    if (sz < 0x200000 || memcmp(buf, "QTI Chromatix Header", 20) != 0 ||
        crc32_calc(buf, sz - 4) != rd32(buf + sz - 4)) {
        free_buf(buf, sz + 4096);
        xputs(1, "[SKIP] "); xputs(1, kind); xputs(1, ": invalid Chromatix header/CRC32 (keeping stock)\n");
        return 3;
    }

    size_t patched = patch_trigl_gav1_tables(buf, sz, sp);
    if (!patched) {
        free_buf(buf, sz + 4096);
        xputs(1, "[SKIP] "); xputs(1, kind); xputs(1, ": triglGAV1 WB table not matched (keeping stock)\n");
        return 3;
    }
    size_t ccm_patched = patch_cc13_ope_matrices(buf, sz, sp->ccm);
    size_t aec_patched = patch_aec_knees(buf, sz, kind);
    size_t eis_patched = patch_eis14_sw(buf, sz, kind);
    size_t anr_patched = 0, asf_patched = 0, tf_patched = 0, iso_patched = 0;
    C7Tree c7;
    if (c7_tree_init(&c7, buf, sz) == 0) {
        anr_patched = patch_anr12_ope_v2(&c7, kind);
        asf_patched = patch_asf33_ope_v2(&c7);
        tf_patched  = patch_tf12_ope_v2(&c7, kind);
        iso_patched = patch_aecx_iso100gain(&c7, kind);
        c7_tree_free(&c7);
    }
    wr32(buf + sz - 4, crc32_calc(buf, sz - 4));

    int rc = write_file_all(dst, buf, sz);
    free_buf(buf, sz + 4096);
    if (rc != 0) { xputs(2, "ERR: failed to write tuned output\n"); return 1; }
    xputs(1, "[OK] tuned "); xputs(1, kind); xputs(1, ": patched ");
    xput_u32(1, (uint32_t)patched); xputs(1, " WB + ");
    xput_u32(1, (uint32_t)ccm_patched); xputs(1, " cc13_ope CCM + ");
    xput_u32(1, (uint32_t)aec_patched); xputs(1, " AEC + ");
    xput_u32(1, (uint32_t)eis_patched); xputs(1, " eis14_sw + ");
    xput_u32(1, (uint32_t)anr_patched); xputs(1, " anr12 + ");
    xput_u32(1, (uint32_t)asf_patched); xputs(1, " asf33 + ");
    xput_u32(1, (uint32_t)tf_patched); xputs(1, " tf12 + ");
    xput_u32(1, (uint32_t)iso_patched); xputs(1, " iso100\n");
    return 0;
}

int cmd_patch_sensormod(const char *kind, const char *src, const char *dst) {
    static const uint8_t pat_ov64b[16] = {
        0x00,0x00,0x00,0x00,0x00,0xe0,0x2f,0x40,
        0x9a,0x99,0x99,0x99,0x99,0x99,0xf1,0x3f
    };
    static const uint8_t pat_ov64b_margin[8] = {
        0x9a,0x99,0x99,0x3e, 0xcd,0xcc,0x4c,0xbe /* 0.30f, -0.20f */
    };
    static const uint8_t pat_ov64b_lens[24] = {
        0xd7,0xa3,0x70,0x3d,0x0a,0xd7,0x12,0x40, /* 4.71 */
        0xa4,0x70,0x3d,0x0a,0xd7,0xa3,0xfc,0x3f, /* 1.79 */
        0x9a,0x99,0x99,0x99,0x99,0x99,0xb9,0x3f  /* 0.10 */
    };
    static const uint8_t pat_imx355_ag[8] = {
        0x00,0x00,0x00,0x00,0x00,0x00,0x30,0x40 /* 16.0 */
    };
    int is_ov64b = (xstrcmp(kind, "ov64b") == 0);
    int is_imx355 = (xstrcmp(kind, "imx355") == 0);
    if (!is_ov64b && !is_imx355) {
        xputs(2, "ERR: unknown sensormod kind\n");
        return 2;
    }

    size_t sz = 0;
    uint8_t *buf = read_file_all(src, &sz);
    if (!buf) { xputs(2, "[ERR] cannot read sensormod file\n"); return 1; }
    if (sz < 4096 || memcmp(buf, "QTI Chromatix Header", 20) != 0 ||
        crc32_calc(buf, sz - 4) != rd32(buf + sz - 4)) {
        free_buf(buf, sz + 4096);
        xputs(1, "[SKIP] sensormod "); xputs(1, kind); xputs(1, ": invalid header/CRC32\n");
        return 3;
    }

    int edits = 0;
    if (is_ov64b) {
        size_t pos = 0;
        if (find_unique(buf, sz - 4, pat_ov64b, sizeof(pat_ov64b), &pos) == 1) {
            wr64(buf + pos + 8, 0x4010000000000000ull); /* maxDigitalGain = 4.0 */
            edits++;
        }
        /* T9: macroMargin 0.30f -> 0.38f (hard-capped <= 920 DAC) & MFD 0.10m -> 0.07m */
        size_t pm = 0, pl = 0;
        if (find_unique(buf, sz - 4, pat_ov64b_margin, sizeof(pat_ov64b_margin), &pm) == 1 &&
            find_unique(buf, sz - 4, pat_ov64b_lens, sizeof(pat_ov64b_lens), &pl) == 1) {
            wr32(buf + pm, 0x3ec28f5cu);                /* 0.38f */
            wr64(buf + pl + 16, 0x3fb1eb851eb851ecull); /* 0.07 */
            edits++;
        }
    } else {
        /* T5 + v2.5.4: match maxAnalogGain=16.0, maxDG in {1.0,2.0}, vertOff=10, maxLC=63688, miMaxISO=2000 */
        size_t hit = (size_t)-1, hits = 0, p = 0;
        while ((p = find_bytes(buf, sz - 4, pat_imx355_ag, sizeof(pat_imx355_ag), p)) != (size_t)-1) {
            if (p + 0x7cu <= sz - 4) {
                uint64_t dg = rd64(buf + p + 8);
                if ((dg == 0x3ff0000000000000ull || dg == 0x4000000000000000ull) &&
                    rd32(buf + p + 0x18) == 10u &&
                    rd32(buf + p + 0x24) == 63688u &&
                    rd32(buf + p + 0x78) == 2000u) {
                    hit = p;
                    hits++;
                }
            }
            p += 1;
        }
        if (hits == 1) {
            wr64(buf + hit + 8,    0x4000000000000000ull); /* maxDigitalGain = 2.0 */
            wr32(buf + hit + 0x24, 1262745u);              /* maxLineCount = 16.100s */
            wr32(buf + hit + 0x78, 6400u);                 /* miMaxISOSensitivity = 6400 */
            edits++;
        }
    }

    if (!edits) {
        free_buf(buf, sz + 4096);
        xputs(1, "[SKIP] sensormod "); xputs(1, kind); xputs(1, ": 0 safe matches\n");
        return 3;
    }
    wr32(buf + sz - 4, crc32_calc(buf, sz - 4));

    int rc = write_file_all(dst, buf, sz);
    free_buf(buf, sz + 4096);
    if (rc != 0) { xputs(2, "ERR: failed to write sensormod output\n"); return 1; }
    xputs(1, "[OK] sensormod "); xputs(1, kind); xputs(1, ": applied ");
    xput_u32(1, (uint32_t)edits); xputs(1, " patches\n");
    return 0;
}
