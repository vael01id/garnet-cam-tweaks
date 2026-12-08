/*
 * patcher.h — Shared freestanding types, syscalls, rule externs & prototypes.
 */
#ifndef GARNET_PATCHER_H
#define GARNET_PATCHER_H

#include <stdint.h>
#include <stddef.h>

/* ---- Linux freestanding syscalls (AArch64 + x86_64) ---- */
#if defined(__aarch64__)
#define SYS_openat      56
#define SYS_close       57
#define SYS_read        63
#define SYS_write       64
#define SYS_lseek       62
#define SYS_mmap        222
#define SYS_munmap      215
#define SYS_exit_group  94

static inline long sc1(long n, long a) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8) : "memory");
    return x0;
}
static inline long sc2(long n, long a, long b) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1) : "memory");
    return x0;
}
static inline long sc3(long n, long a, long b, long c) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
    return x0;
}
static inline long sc4(long n, long a, long b, long c, long d) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}
static inline long sc6(long n, long a, long b, long c, long d, long e, long f) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    register long x4 __asm__("x4") = e;
    register long x5 __asm__("x5") = f;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
    return x0;
}
#elif defined(__x86_64__)
#define SYS_read        0
#define SYS_write       1
#define SYS_close       3
#define SYS_lseek       8
#define SYS_mmap        9
#define SYS_munmap      11
#define SYS_exit_group  231
#define SYS_openat      257

static inline long sc1(long n, long a) {
    long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a) : "rcx", "r11", "memory");
    return r;
}
static inline long sc2(long n, long a, long b) {
    long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b) : "rcx", "r11", "memory");
    return r;
}
static inline long sc3(long n, long a, long b, long c) {
    long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory");
    return r;
}
static inline long sc4(long n, long a, long b, long c, long d) {
    long r;
    register long r10 __asm__("r10") = d;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
    return r;
}
static inline long sc6(long n, long a, long b, long c, long d, long e, long f) {
    long r;
    register long r10 __asm__("r10") = d;
    register long r8  __asm__("r8")  = e;
    register long r9  __asm__("r9")  = f;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return r;
}
#else
#error "Unsupported architecture"
#endif

#define AT_FDCWD        (-100)
#define O_RDONLY        0
#define O_WRONLY_CT     0x241
#define SEEK_END        2
#define PROT_RW         3
#define MAP_PRIV_ANON   0x22
#define ARRAY_LEN(a)    (sizeof(a) / sizeof((a)[0]))

/* ---- Core memory, I/O, endianness & checksums (core.c) ---- */
void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
int   memcmp(const void *a, const void *b, size_t n);

size_t xstrlen(const char *s);
int    xstrcmp(const char *a, const char *b);
void   xputs(int fd, const char *s);
void   xput_u32(int fd, uint32_t v);

static inline uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static inline uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32); }
static inline void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static inline void wr64(uint8_t *p, uint64_t v) { wr32(p, (uint32_t)v); wr32(p + 4, (uint32_t)(v >> 32)); }
static inline float rdf32(const uint8_t *p) { uint32_t u = rd32(p); float f; memcpy(&f, &u, 4); return f; }
static inline void  wrf32(uint8_t *p, float f) { uint32_t u; memcpy(&u, &f, 4); wr32(p, u); }

uint8_t *alloc_buf(size_t sz);
void     free_buf(uint8_t *p, size_t sz);
uint8_t *read_file_all(const char *path, size_t *out_sz);
int      write_file_all(const char *path, const uint8_t *buf, size_t sz);

typedef struct {
    uint16_t ctx_off, ctx_len, rel, rep_off, rep_len;
} PatRule;

typedef struct {
    uint16_t cls_off, cls_len, mth_off, mth_len, rel, exp_off, rep_off, len;
} DexMethRule;

size_t   find_bytes(const uint8_t *hay, size_t hlen, const uint8_t *ned, size_t nlen, size_t start);
int      find_unique(const uint8_t *hay, size_t hlen, const uint8_t *ned, size_t nlen, size_t *out_pos);
int      apply_pat_rules(uint8_t *buf, size_t sz, const PatRule *rules, size_t nrules);
uint32_t crc32_calc(const uint8_t *buf, size_t len);
uint32_t adler32_calc(const uint8_t *buf, size_t len);
void     sha1_calc(const uint8_t *data, size_t len, uint8_t out[20]);

/* ---- Rule tables (rules.c — zero pointers, 0 relocations) ---- */
#define DEX_DYNAMIC_COMMON_IDX 26u
#define DEX_DYNAMIC_COMMON_CNT 2u
#define DEX_A0_TRAMPOLINE_OFF  1435u
#define NCAMX_KEYS             27

extern const uint8_t     RULE_BLOB[1831];
extern const PatRule     CAMQCOM_RULES[1];
extern const PatRule     MCREPROCRT_RULES[1];
extern const PatRule     CHI_FIXED_RULES[4];
extern const PatRule     DEX_PAT_RULES[36];
extern const DexMethRule DEX_METH_RULES[4];

extern const uint8_t OIS_MGR_ZOOM_CTX[20];
extern const uint8_t APOIS_ZOOM_CTX[20];
extern const uint8_t OIS_MODE0_REP[4];
extern const uint8_t CAMQCOM_EDGE_CTX[36];
extern const uint8_t CAMQCOM_EDGE_REP[20];
extern const uint8_t ASF331_BYPASS_CTX[40];
extern const uint8_t ASF331_BYPASS_REP[4];
extern const uint8_t ASF331_L1_CTX[36];
extern const uint8_t ASF331_L1_REP[4];
extern const uint8_t ASF331_L2_CTX[36];
extern const uint8_t ASF331_L2_REP[4];
extern const uint8_t TF201_LUMA_CTX[52];
extern const uint8_t TF201_LUMA_REP[28];
extern const uint8_t ANR101_HOOK_CTX[28];
extern const uint8_t ANR121_HOOK_CTX[40];
extern const uint8_t LTM151_HOOK_CTX[40];
extern const uint8_t CHI_ZOOM65_CTX[20];
extern const uint8_t CHI_ZOOM65_REP[3];
extern const uint8_t GEN_HOOK_CTX[28];
extern const char    CAMX_KEYS_FLAT[];
extern const uint8_t CHI_IPA_25FPS_CTX[32];
extern const uint8_t CHI_IPA_30FPS_REP[8];
extern const uint8_t CHI_IPA2_25FPS_CTX[32];
extern const uint8_t CHI_IPA2_60FPS_REP[16];
extern const uint8_t CHI_IPA_45C_20FPS_CTX[24];
extern const uint8_t CHI_IPA_45C_30FPS_REP[16];
extern const uint8_t CHI_MODE0_CTX[32];
extern const uint8_t CAMQCOM_T6_ISO_CTX[28];
extern const uint8_t CAMQCOM_T6_EXP_CTX[28];
extern const uint8_t CAMQCOM_T6_DUR_CTX[28];
extern const uint8_t CAMQCOM_T9_CAP920_CTX[28];
extern const uint8_t CHI_ISZ_VIDEO_OFF_CTX[28];
extern const uint8_t IMX355_LSHIFT_CTX[32];
extern const uint8_t CAMQCOM_LTM151_CLOG_CTX[36];
extern const uint8_t CAMQCOM_GTM121_CLOG_CTX[40];
extern const uint8_t CAMQCOM_CV121_CLOG_CTX[40];

/* ---- ELF64 / AArch64 helpers (elf_arm64.c) ---- */
int      validate_elf64_aarch64(const uint8_t *buf, size_t sz);
int      elf_has_str(const uint8_t *buf, size_t sz, const char *s);
int      is_in_rx_seg(const uint8_t *buf, size_t sz, uint64_t off, uint64_t len);
int      alloc_rx_cave_for(uint8_t *buf, size_t sz, uint64_t hook_off, uint64_t align, uint64_t need, uint64_t *out_cave_off);
uint64_t elf_file_to_vaddr(const uint8_t *buf, size_t sz, uint64_t foff);
uint64_t elf_vaddr_to_file(const uint8_t *buf, size_t sz, uint64_t vaddr);
int      elf_cstr_eq(const uint8_t *buf, size_t sz, uint64_t vaddr, const char *s);
int      elf_is_bss_vaddr(const uint8_t *buf, size_t sz, uint64_t vaddr);
uint32_t arm64_b(uint64_t pc, uint64_t target, int is_bl);
int      arm64_dec_adrp(uint64_t pc_va, uint32_t insn, uint64_t *out_page, uint32_t *out_rd);
int      arm64_enc_adrp(uint64_t pc_va, uint64_t target_va, uint32_t rd, uint32_t *out_insn);
uint32_t arm64_enc_add12(uint32_t rd, uint32_t rn, uint32_t imm12);
int      arm64_match_adrp_add_cstr(const uint8_t *buf, size_t sz, uint64_t f, uint64_t va,
                                   uint64_t max_add_steps, const char *cstr);
int      is_cam_entry(const uint8_t *buf, size_t sz, uint64_t foff,
                      const char *name, uint32_t c1, uint32_t c2, uint32_t c3);
int      find_masked_unique_rx(const uint8_t *buf, size_t sz, const uint32_t *words,
                               const uint32_t *masks, size_t nwords, uint64_t *out_foff);
int      find_rx_unique(const uint8_t *buf, size_t sz, const uint8_t *ctx, size_t clen, size_t *out_pos);
int      patch_rx_unique(uint8_t *buf, size_t sz, const uint8_t *ctx, size_t clen,
                         size_t rel, const uint8_t *rep, size_t rlen);
int      install_rx_cave_u32(uint8_t *buf, size_t sz, uint64_t hook_pc, uint64_t align,
                             uint64_t need, const uint32_t *words, size_t nwords);

/* ---- DEX core & iteration (dex_core.c) ---- */
typedef struct {
    uint32_t str_cnt, str_off;
    uint32_t type_cnt, type_off;
    uint32_t proto_cnt, proto_off;
    uint32_t fld_cnt, fld_off;
    uint32_t meth_cnt, meth_off;
    uint32_t cls_sz, cls_off;
} DexView;

typedef struct {
    uint32_t ci, cidx, cdata, midx, coff;
    uint16_t regs, ins, outs, tries;
    uint8_t *code;
    size_t   clen;
} DexMethod;

typedef struct {
    uint8_t       *dex;
    size_t         dlen;
    const DexView *dv;
    uint32_t       ci, end_ci;
    size_t         p;
    uint32_t       dm, vm, m, midx, cidx, cdata;
    int            in_cls;
} DexMethodIter;

typedef struct {
    uint16_t mid_fn, mid_gm, mid_in;
    uint16_t tid_ob, tid_ca, tid_oa;
} DexReflIds;

int            dex_parse_view(const uint8_t *dex, size_t dlen, DexView *dv);
uint32_t       read_uleb128(const uint8_t *b, size_t len, size_t *pos);
const uint8_t *dex_get_str(const uint8_t *dex, size_t dlen, const DexView *dv, uint32_t idx, size_t *out_len);
int            dex_str_eq(const uint8_t *dex, size_t dlen, const DexView *dv, uint32_t idx, const char *s);
uint32_t       dex_find_str_id(const uint8_t *dex, size_t dlen, const DexView *dv, const char *s);
uint32_t       dex_find_type_id(const uint8_t *dex, size_t dlen, const DexView *dv, const char *desc);
uint32_t       dex_find_field_id(const uint8_t *dex, size_t dlen, const DexView *dv,
                                 uint32_t cls_tid, const char *name, uint32_t *out_type_tid);
int            dex_meth_shorty_eq(const uint8_t *dex, size_t dlen, const DexView *dv,
                                  uint32_t midx, const char *shorty);
uint32_t       dex_find_meth_id_shorty(const uint8_t *dex, size_t dlen, const DexView *dv,
                                       const char *cls, const char *mth, const char *shorty);
uint32_t       dex_find_meth_id(const uint8_t *dex, size_t dlen, const DexView *dv,
                                const char *cls, const char *mth);
int            dex_is_xor_device_cls(const uint8_t *dex, size_t dlen, const DexView *dv,
                                     uint32_t csidx, const char *expected);
const uint8_t *dex_class_type_str(const uint8_t *dex, size_t dlen, const DexView *dv,
                                  uint32_t cidx, size_t *out_len);
const uint8_t *dex_method_name_str(const uint8_t *dex, size_t dlen, const DexView *dv,
                                   uint32_t midx, size_t *out_len);
void           dex_skip_fields(const uint8_t *dex, size_t dlen, size_t *p, uint32_t *out_dm, uint32_t *out_vm);
size_t         dex_insn_step(const uint8_t *code, size_t clen, size_t i);
int            dex_code_has_str(const uint8_t *code, size_t clen, uint32_t sid, size_t *out_pos);
int            dex_code_has_invoke(const uint8_t *code, size_t clen, uint32_t mid, size_t *out_pos);
int            dex_branch_inside(const uint8_t *code, size_t clen, size_t lo, size_t hi);
int            dex_range_in_try(const uint8_t *dex, size_t dlen, uint32_t coff, uint16_t tries, size_t clen,
                                size_t b_start, size_t b_end);

void     dex_iter_init(DexMethodIter *it, uint8_t *dex, size_t dlen, const DexView *dv);
void     dex_iter_init_cls(DexMethodIter *it, uint8_t *dex, size_t dlen, const DexView *dv, uint32_t ci);
void     dex_iter_skip_cls(DexMethodIter *it);
int      dex_iter_next(DexMethodIter *it, DexMethod *out);
uint8_t *dex_find_method_code(uint8_t *dex, size_t dlen, const DexView *dv, uint32_t target_midx, size_t *out_clen);
int      dex_find_refl_ids(const uint8_t *dex, size_t dlen, const DexView *dv, DexReflIds *rf);

size_t write_zm_call1_3reg(uint8_t *dst, uint16_t v_arg, uint8_t r0, uint8_t r1, uint8_t r2,
                           uint16_t sid_zm, uint16_t sid_m, const DexReflIds *rf);
size_t write_zm_apply_refl(uint8_t *dst, uint8_t v_arg,
                           uint8_t r_cls, uint8_t r_one, uint8_t r_zero, uint8_t r_arr, uint8_t r_tmp,
                           uint16_t sid_name, int use_sub, uint16_t mid_sub,
                           uint16_t sid_ap, const DexReflIds *rf);

/* ---- DEX patchers (dex_video.c, dex_features.c, dex_dynamic.c) ---- */
int apply_bitrate_and_24fps_patches(uint8_t *dex, size_t dlen);
int apply_video_zoom_10x_patch(uint8_t *dex, size_t dlen);
int apply_fhd60_zoom_buttons_patch(uint8_t *dex, size_t dlen);
int apply_fhd60_disable_uw_patch(uint8_t *dex, size_t dlen);
int apply_front_60fps_patch(uint8_t *dex, size_t dlen);

int apply_video_flip_patches(uint8_t *dex, size_t dlen, int *out_zm_hooked);
int apply_raw_log_patches(uint8_t *dex, size_t dlen, int *out_zlog_hooked);
int apply_flash_torch_hook(uint8_t *dex, size_t dlen, int *out_zm_hooked);
int apply_lut_import_fix(uint8_t *dex, size_t dlen, int *out_zm_hooked);
int apply_opengate_patches(uint8_t *dex, size_t dlen, int *out_zm_hooked);

typedef struct {
    char cls[160];
    char mth[32];
    int  found;
} FrontSlowTarget;

int  apply_video_format_hook(uint8_t *dex, size_t dlen, int *out_zm_hooked);
int  apply_27k_quality_patches(uint8_t *dex, size_t dlen, int *out_zm_hooked);
void find_front_slowmo_target(const uint8_t *dex, size_t dlen, FrontSlowTarget *tgt);
int  apply_front_slowmo_120_patch(uint8_t *dex, size_t dlen, const FrontSlowTarget *tgt);
int  apply_audio_source_hook(uint8_t *dex, size_t dlen, int *out_zm_hooked);

int apply_dex_meth_rules(uint8_t *dex, size_t dlen);
int apply_sat_uw_ldc_bypass(uint8_t *dex, size_t dlen);
int apply_sat_ois_zoom_fix(uint8_t *dex, size_t dlen);
int apply_still_sr_disable_fix(uint8_t *dex, size_t dlen);
int apply_liveshot_nullpath_fix(uint8_t *dex, size_t dlen);
int apply_liveshot_oos_tag_hook(uint8_t *dex, size_t dlen, int *out_hooked);
int apply_dex_dynamic(uint8_t *dex, size_t dlen, int *out_sat_anchors, int *out_smoother_hooked);
int apply_aosp_uv_swap_hook(uint8_t *dex, size_t dlen, int *hooked);
int apply_pro_raw_lens_bypass(uint8_t *dex, size_t dlen);

#define FLAGSHIP_MAX_SLOTS 5
#define FLAGSHIP_MAX_NAME  24
typedef struct {
    char    name[FLAGSHIP_MAX_SLOTS][FLAGSHIP_MAX_NAME];
    uint8_t len[FLAGSHIP_MAX_SLOTS];
} FlagshipAnchors;
void collect_flagship_anchors(const uint8_t *dex, size_t dlen, FlagshipAnchors *fa);
int  apply_flagship_patches(uint8_t *dex, size_t dlen, const FlagshipAnchors *fa);

/* ---- Top-level CLI commands (camx.c, hal.c, tuned.c, apk.c) ---- */
int cmd_patch_camx(const char *src, const char *dst);
int cmd_patch_hal(const char *kind, const char *src, const char *dst);
int cmd_patch_tuned(const char *kind, const char *src, const char *dst);
int cmd_patch_sensormod(const char *kind, const char *src, const char *dst);
int cmd_patch_media_profiles(const char *in_path, const char *out_path);
int cmd_patch_apk(const char *src, const char *dst, int aosp_uv);

#endif /* GARNET_PATCHER_H */
