#define _GNU_SOURCE
#include <android/looper.h>
#include <android/sensor.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/system_properties.h>
#include <sys/types.h>
#include <sys/xattr.h>
#include <time.h>
#include <unistd.h>

#ifndef ASENSOR_TYPE_GYROSCOPE_UNCALIBRATED
#define ASENSOR_TYPE_GYROSCOPE_UNCALIBRATED 16
#endif
#ifndef ASENSOR_TYPE_ACCELEROMETER_UNCALIBRATED
#define ASENSOR_TYPE_ACCELEROMETER_UNCALIBRATED 35
#endif

#define WATCH_DIR_LOWER "/data/media/0/DCIM/Camera"
#define OUT_DIR_FUSE    "/sdcard/DCIM/Camera"
#define LOCK_PATH       "/data/local/tmp/.garnet_gyrolog.lock"
#define TOGGLE_FILE     "/data/adb/modules/garnet_oos16_uw_fix/gyrolog_enable"
#define DISABLE_FILE    "/data/adb/modules/garnet_oos16_uw_fix/disable"
#define TOGGLE_PROP     "persist.garnet.gyrolog"
#define GCSV_PROP       "persist.garnet.gyrolog.gcsv"

#define SAMPLE_PERIOD_US 5000 /* 200Hz */
#define INV_G            0.10197162129779283f /* 1 / 9.80665 */
#define MAX_MOOV_BYTES   (64ULL * 1024ULL * 1024ULL)

#define LOOPER_ID_INOTIFY 1
#define LOOPER_ID_SENSOR  2

enum state {
    ST_IDLE = 0,
    ST_RECORDING = 1,
    ST_WAIT_RENAME = 2,
};

struct imu_rec {
    uint64_t t_us;
    float    gx, gy, gz; /* Android raw rad/s */
    float    ax, ay, az; /* Android raw m/s^2 */
    uint32_t flags;      /* bit 0 = has_acc */
};

struct stts_run {
    uint32_t count;
    uint32_t delta;
};

static volatile sig_atomic_t g_stop = 0;
static bool g_verbose = false;

static void on_sig(int sig) {
    (void)sig;
    g_stop = 1;
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static void dlog(const char *fmt, ...) {
    if (!g_verbose) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fflush(stderr);
}

static bool prop_is_true(const char *name) {
    char prop[PROP_VALUE_MAX] = {0};
    if (__system_property_get(name, prop) <= 0) return false;
    return prop[0] == '1' || !strcasecmp(prop, "true") || !strcasecmp(prop, "on");
}

static bool is_enabled(void) {
    char prop[PROP_VALUE_MAX] = {0};
    int len = __system_property_get(TOGGLE_PROP, prop);
    if (len > 0) {
        if (prop[0] == '0' || !strcasecmp(prop, "false") || !strcasecmp(prop, "off"))
            return false;
        if (prop[0] == '1' || !strcasecmp(prop, "true") || !strcasecmp(prop, "on"))
            return true;
    }
    struct stat st;
    if (stat(DISABLE_FILE, &st) == 0)
        return false;
    int fd = open(TOGGLE_FILE, O_RDONLY);
    if (fd >= 0) {
        char buf[16] = {0};
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n > 0) {
            char *p = buf;
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
            if (*p == '0' || !strncasecmp(p, "false", 5) || !strncasecmp(p, "off", 3))
                return false;
        }
    }
    return true;
}

static bool ends_with_ci(const char *s, const char *suf) {
    size_t sl = strlen(s), fl = strlen(suf);
    return sl >= fl && strcasecmp(s + sl - fl, suf) == 0;
}

static bool is_temp_name(const char *name) {
    return name[0] == '.' || ends_with_ci(name, ".tmp");
}

static bool is_final_mp4_name(const char *name) {
    if (!name[0] || name[0] == '.') return false;
    if (strstr(name, ".gcsv") || strstr(name, ".garnet_gyrolog")) return false;
    return ends_with_ci(name, ".mp4");
}

static void derive_final_mp4_name(const char *in, char *out, size_t out_sz) {
    const char *p = in;
    if (strncmp(p, ".pending-", 9) == 0) {
        const char *q = p + 9;
        while (*q && isdigit((unsigned char)*q)) q++;
        if (*q == '-') p = q + 1;
    }
    while (*p == '.') p++;
    snprintf(out, out_sz, "%s", p);
    size_t len = strlen(out);
    if (len > 4 && strcasecmp(out + len - 4, ".tmp") == 0) {
        out[len - 4] = '\0';
        len -= 4;
    }
    if (!ends_with_ci(out, ".mp4") && len + 4 < out_sz)
        strcat(out, ".mp4");
}

static bool is_video_start_name(const char *name) {
    if (!name || !name[0]) return false;
    if (strstr(name, ".gcsv") || strstr(name, ".garnet_gyrolog")) return false;
    if (ends_with_ci(name, ".jpg") || ends_with_ci(name, ".jpeg") ||
        ends_with_ci(name, ".dng") || ends_with_ci(name, ".png") ||
        ends_with_ci(name, ".heic") || ends_with_ci(name, ".webp"))
        return false;

    char clean[256];
    derive_final_mp4_name(name, clean, sizeof(clean));

    bool video_ext = ends_with_ci(name, ".mp4") || ends_with_ci(name, ".mp4.tmp") ||
                     (ends_with_ci(name, ".tmp") &&
                      (strncmp(clean, "VID_", 4) == 0 || strncmp(clean, "MOV_", 4) == 0 ||
                       strncmp(clean, "PXL_", 4) == 0));
    if (!video_ext) return false;

    return strncmp(clean, "VID_", 4) == 0 || strncmp(clean, "MOV_", 4) == 0 ||
           strncmp(clean, "PXL_", 4) == 0 || strncmp(clean, "VIDEO_", 6) == 0 ||
           ends_with_ci(name, ".mp4.tmp") || strncmp(name, ".pending-", 9) == 0;
}

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int32_t sbe32(const uint8_t *p) { return (int32_t)be32(p); }

static uint64_t be64(const uint8_t *p) {
    return ((uint64_t)be32(p) << 32) | (uint64_t)be32(p + 4);
}

static void put_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void put_be64(uint8_t *p, uint64_t v) {
    put_be32(p, (uint32_t)(v >> 32));
    put_be32(p + 4, (uint32_t)v);
}

static void put_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put_le_f32(uint8_t *p, float v) {
    uint32_t u;
    memcpy(&u, &v, 4);
    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
    p[2] = (uint8_t)(u >> 16);
    p[3] = (uint8_t)(u >> 24);
}

static bool pread_all(int fd, void *buf, size_t len, uint64_t off) {
    uint8_t *p = (uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = pread(fd, p + done, len - done, (off_t)(off + done));
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        done += (size_t)n;
    }
    return true;
}

static bool pwrite_all(int fd, const void *buf, size_t len, uint64_t off) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = pwrite(fd, p + done, len - done, (off_t)(off + done));
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        done += (size_t)n;
    }
    return true;
}

static bool read_box_hdr(int fd, uint64_t off, uint64_t limit,
                         uint32_t *type, uint64_t *box_sz, uint64_t *hdr_sz) {
    if (off + 8 > limit) return false;
    uint8_t b[16];
    if (!pread_all(fd, b, 8, off)) return false;
    uint64_t sz = be32(b);
    *type = be32(b + 4);
    if (sz == 1) {
        if (off + 16 > limit || !pread_all(fd, b + 8, 8, off + 8))
            return false;
        sz = be64(b + 8);
        *hdr_sz = 16;
    } else if (sz == 0) {
        sz = limit - off;
        *hdr_sz = 8;
    } else {
        *hdr_sz = 8;
    }
    if (sz < *hdr_sz || off + sz > limit) return false;
    *box_sz = sz;
    return true;
}

static bool mem_box_hdr(const uint8_t *buf, size_t off, size_t limit,
                        uint32_t *type, size_t *box_sz, size_t *hdr_sz) {
    if (off + 8 > limit) return false;
    uint64_t sz = be32(buf + off);
    *type = be32(buf + off + 4);
    if (sz == 1) {
        if (off + 16 > limit) return false;
        sz = be64(buf + off + 8);
        *hdr_sz = 16;
    } else if (sz == 0) {
        sz = limit - off;
        *hdr_sz = 8;
    } else {
        *hdr_sz = 8;
    }
    if (sz < *hdr_sz || sz > limit - off) return false;
    *box_sz = (size_t)sz;
    return true;
}

static bool moov_has_camm(const uint8_t *moov, size_t len) {
    for (size_t i = 16; i + 4 <= len; i++) {
        if (memcmp(moov + i, "camm", 4) == 0 &&
            memcmp(moov + i - 16, "stsd", 4) == 0)
            return true;
    }
    return false;
}

/* Scan moov children for mvhd duration/next_track_ID, max track_id, rotation, and Xiaomi firstFrameTimestamp. */
struct moov_info {
    uint64_t mvhd_dur;
    uint32_t next_tid;
    uint32_t max_tid;
    size_t   mvhd_ntid_off;
    int64_t  first_frame_us;
    int      video_rot;
    bool     has_mvhd;
    bool     has_camm;
    bool     has_first_frame;
};

static void parse_xiaomi_meta(const uint8_t *meta, size_t mlen, struct moov_info *out) {
    static const char KNAME[] = "com.xiaomi.camera.videoDebugInfo.firstFrameTimestamp";
    const size_t klen = sizeof(KNAME) - 1;

    /* 'meta' may be a FullBox (4-byte ver/flags) or bare container (QuickTime/Android) */
    size_t pos = 0;
    if (mlen >= 12) {
        uint32_t t0 = be32(meta + 4);
        if (t0 != 0x68646C72u && t0 != 0x6B657973u && t0 != 0x696C7374u)
            pos = 4;
    }

    uint32_t target_idx = 0;
    size_t ilst_off = 0, ilst_end = 0;
    while (pos + 8 <= mlen) {
        uint32_t typ;
        size_t bsz, hsz;
        if (!mem_box_hdr(meta, pos, mlen, &typ, &bsz, &hsz)) break;
        if (typ == 0x6B657973u && bsz >= hsz + 8) { /* 'keys' */
            uint32_t kcnt = be32(meta + pos + hsz + 4);
            size_t q = pos + hsz + 8, kend = pos + bsz;
            for (uint32_t i = 1; i <= kcnt && q + 8 <= kend; i++) {
                uint32_t esz = be32(meta + q);
                if (esz < 8 || esz > kend - q) break;
                if (esz - 8 == klen && memcmp(meta + q + 8, KNAME, klen) == 0)
                    target_idx = i;
                q += esz;
            }
        } else if (typ == 0x696C7374u) { /* 'ilst' */
            ilst_off = pos + hsz;
            ilst_end = pos + bsz;
        }
        pos += bsz;
    }
    if (!target_idx || ilst_off >= ilst_end) return;

    size_t q = ilst_off;
    while (q + 8 <= ilst_end) {
        uint32_t esz = be32(meta + q);
        uint32_t idx = be32(meta + q + 4);
        if (esz < 8 || esz > ilst_end - q) break;
        if (idx == target_idx && esz >= 32) {
            uint32_t dsz = be32(meta + q + 8);
            if (dsz >= 24 && dsz <= esz - 8 &&
                memcmp(meta + q + 12, "data", 4) == 0 &&
                be32(meta + q + 16) == 65u) { /* BE signed 64-bit integer */
                int64_t val = (int64_t)be64(meta + q + 24);
                if (val > 0) {
                    out->first_frame_us = val;
                    out->has_first_frame = true;
                }
                return;
            }
        }
        q += esz;
    }
}

static void parse_moov_info(const uint8_t *moov, size_t len, struct moov_info *out) {
    memset(out, 0, sizeof(*out));
    out->video_rot = -1;
    out->has_camm = moov_has_camm(moov, len);

    size_t pos = 0;
    while (pos + 8 <= len) {
        uint32_t ctyp;
        size_t csz, chsz;
        if (!mem_box_hdr(moov, pos, len, &ctyp, &csz, &chsz)) break;
        if (ctyp == 0x6D657461u && csz > chsz) { /* 'meta' */
            parse_xiaomi_meta(moov + pos + chsz, csz - chsz, out);
        } else if (ctyp == 0x6D766864u) { /* 'mvhd' */
            const uint8_t *p = moov + pos + chsz;
            size_t plen = csz - chsz;
            if (plen >= 100 && p[0] == 0) {
                out->mvhd_dur = be32(p + 16);
                out->next_tid = be32(p + 96);
                out->mvhd_ntid_off = pos + chsz + 96;
                out->has_mvhd = true;
            } else if (plen >= 112 && p[0] == 1) {
                out->mvhd_dur = be64(p + 24);
                out->next_tid = be32(p + 108);
                out->mvhd_ntid_off = pos + chsz + 108;
                out->has_mvhd = true;
            }
        } else if (ctyp == 0x7472616Bu) { /* 'trak' */
            size_t tpos = pos + chsz, tend = pos + csz;
            while (tpos + 8 <= tend) {
                uint32_t ttyp;
                size_t tsz, thsz;
                if (!mem_box_hdr(moov, tpos, tend, &ttyp, &tsz, &thsz)) break;
                if (ttyp == 0x746B6864u) { /* 'tkhd' */
                    const uint8_t *tk = moov + tpos + thsz;
                    size_t tklen = tsz - thsz;
                    if (tklen >= 80 && (tk[0] == 0 || tk[0] == 1)) {
                        uint8_t ver = tk[0];
                        uint32_t tid = (ver == 0) ? be32(tk + 12) : be32(tk + 20);
                        if (tid > out->max_tid) out->max_tid = tid;
                        size_t moff = (ver == 0) ? 40 : 52;
                        if (out->video_rot < 0 && moff + 44 <= tklen) {
                            uint32_t w = be32(tk + moff + 36) >> 16;
                            uint32_t h = be32(tk + moff + 40) >> 16;
                            if (w > 0 && h > 0) {
                                int32_t a = sbe32(tk + moff + 0) >> 16;
                                int32_t b = sbe32(tk + moff + 4) >> 16;
                                int32_t c = sbe32(tk + moff + 12) >> 16;
                                int32_t d = sbe32(tk + moff + 16) >> 16;
                                if (a == 1 && b == 0 && c == 0 && d == 1) out->video_rot = 0;
                                else if (a == 0 && b == 1 && c == -1 && d == 0) out->video_rot = 90;
                                else if (a == -1 && b == 0 && c == 0 && d == -1) out->video_rot = 180;
                                else if (a == 0 && b == -1 && c == 1 && d == 0) out->video_rot = 270;
                            }
                        }
                    }
                    break;
                }
                tpos += tsz;
            }
        }
        pos += csz;
    }
}

static bool stts_push(struct stts_run **runs, size_t *cnt, size_t *cap, uint32_t delta) {
    if (*cnt > 0 && (*runs)[*cnt - 1].delta == delta) {
        (*runs)[*cnt - 1].count++;
        return true;
    }
    if (*cnt == *cap) {
        size_t ncap = (*cap == 0) ? 4096 : (*cap * 2);
        struct stts_run *nr = (struct stts_run *)realloc(*runs, ncap * sizeof(*nr));
        if (!nr) return false;
        *runs = nr;
        *cap = ncap;
    }
    (*runs)[*cnt].count = 1;
    (*runs)[*cnt].delta = delta;
    (*cnt)++;
    return true;
}

static uint8_t *build_camm_trak(uint32_t tid, uint64_t mvhd_dur, uint64_t mdhd_dur,
                                uint64_t n_samples, uint64_t camm_payload_off,
                                const struct stts_run *runs, size_t run_cnt,
                                size_t *out_sz) {
    bool tk_v1 = (mvhd_dur > 0xFFFFFFFFULL);
    bool md_v1 = (mdhd_dur > 0xFFFFFFFFULL);

    size_t tkhd_sz = tk_v1 ? 104 : 92;
    size_t mdhd_sz = md_v1 ? 44 : 32;
    size_t hdlr_sz = 37; /* 12 fullbox + 20 fields + "camm\0" */
    size_t nmhd_sz = 12;
    size_t dinf_sz = 36; /* 8 dinf + 16 dref + 12 url */
    size_t stsd_sz = 32; /* 16 stsd + 16 camm entry */
    size_t stts_sz = 16 + run_cnt * 8;
    size_t stsc_sz = 28;
    size_t stsz_sz = 20;
    size_t co64_sz = 24;

    size_t stbl_sz = 8 + stsd_sz + stts_sz + stsc_sz + stsz_sz + co64_sz;
    size_t minf_sz = 8 + nmhd_sz + dinf_sz + stbl_sz;
    size_t mdia_sz = 8 + mdhd_sz + hdlr_sz + minf_sz;
    size_t trak_sz = 8 + tkhd_sz + mdia_sz;

    uint8_t *buf = (uint8_t *)calloc(1, trak_sz);
    if (!buf) return NULL;
    uint8_t *p = buf;

    /* trak */
    put_be32(p, (uint32_t)trak_sz); memcpy(p + 4, "trak", 4); p += 8;

    /* tkhd */
    put_be32(p, (uint32_t)tkhd_sz); memcpy(p + 4, "tkhd", 4);
    put_be32(p + 8, ((tk_v1 ? 1u : 0u) << 24) | 3u);
    if (!tk_v1) {
        put_be32(p + 20, tid);
        put_be32(p + 28, (uint32_t)mvhd_dur);
        put_be32(p + 48, 0x00010000u);
        put_be32(p + 64, 0x00010000u);
        put_be32(p + 80, 0x40000000u);
    } else {
        put_be32(p + 28, tid);
        put_be64(p + 36, mvhd_dur);
        put_be32(p + 60, 0x00010000u);
        put_be32(p + 76, 0x00010000u);
        put_be32(p + 92, 0x40000000u);
    }
    p += tkhd_sz;

    /* mdia */
    put_be32(p, (uint32_t)mdia_sz); memcpy(p + 4, "mdia", 4); p += 8;

    /* mdhd (timescale = 1,000,000 Hz = 1 us ticks) */
    put_be32(p, (uint32_t)mdhd_sz); memcpy(p + 4, "mdhd", 4);
    put_be32(p + 8, (md_v1 ? 1u : 0u) << 24);
    if (!md_v1) {
        put_be32(p + 20, 1000000u);
        put_be32(p + 24, (uint32_t)mdhd_dur);
        put_be16(p + 28, 0x55C4u);
    } else {
        put_be32(p + 28, 1000000u);
        put_be64(p + 32, mdhd_dur);
        put_be16(p + 40, 0x55C4u);
    }
    p += mdhd_sz;

    /* hdlr ('meta', "camm\0") */
    put_be32(p, (uint32_t)hdlr_sz); memcpy(p + 4, "hdlr", 4);
    memcpy(p + 16, "meta", 4);
    memcpy(p + 32, "camm", 5);
    p += hdlr_sz;

    /* minf */
    put_be32(p, (uint32_t)minf_sz); memcpy(p + 4, "minf", 4); p += 8;

    /* nmhd */
    put_be32(p, (uint32_t)nmhd_sz); memcpy(p + 4, "nmhd", 4); p += nmhd_sz;

    /* dinf -> dref -> url (flags=1 self-contained) */
    put_be32(p, (uint32_t)dinf_sz); memcpy(p + 4, "dinf", 4);
    put_be32(p + 8, 28u); memcpy(p + 12, "dref", 4); put_be32(p + 20, 1u);
    put_be32(p + 24, 12u); memcpy(p + 28, "url ", 4); put_be32(p + 32, 1u);
    p += dinf_sz;

    /* stbl */
    put_be32(p, (uint32_t)stbl_sz); memcpy(p + 4, "stbl", 4); p += 8;

    /* stsd -> 1x 'camm' entry (camm_pos - 16 == "stsd" for telemetry-parser detect()) */
    put_be32(p, (uint32_t)stsd_sz); memcpy(p + 4, "stsd", 4);
    put_be32(p + 12, 1u);
    put_be32(p + 16, 16u); memcpy(p + 20, "camm", 4); put_be16(p + 30, 1u);
    p += stsd_sz;

    /* stts */
    put_be32(p, (uint32_t)stts_sz); memcpy(p + 4, "stts", 4);
    put_be32(p + 12, (uint32_t)run_cnt);
    p += 16;
    for (size_t i = 0; i < run_cnt; i++) {
        put_be32(p, runs[i].count);
        put_be32(p + 4, runs[i].delta);
        p += 8;
    }

    /* stsc: 1 chunk holding all n_samples */
    put_be32(p, (uint32_t)stsc_sz); memcpy(p + 4, "stsc", 4);
    put_be32(p + 12, 1u);
    put_be32(p + 16, 1u);
    put_be32(p + 20, (uint32_t)n_samples);
    put_be32(p + 24, 1u);
    p += stsc_sz;

    /* stsz: constant 16-byte CAMM packets */
    put_be32(p, (uint32_t)stsz_sz); memcpy(p + 4, "stsz", 4);
    put_be32(p + 12, 16u);
    put_be32(p + 16, (uint32_t)n_samples);
    p += stsz_sz;

    /* co64: 64-bit safe chunk offset */
    put_be32(p, (uint32_t)co64_sz); memcpy(p + 4, "co64", 4);
    put_be32(p + 12, 1u);
    put_be64(p + 16, camm_payload_off);

    *out_sz = trak_sz;
    return buf;
}

#define CLOG_MARKER_FILE "/data/data/com.android.camera/cache/garnet_clog_active"

struct sps_br {
    const uint8_t *b;
    size_t nbits;
    size_t p;
    bool err;
};

static uint32_t sps_u(struct sps_br *br, unsigned n) {
    if (br->err || n > 32 || br->p + n > br->nbits) {
        br->err = true;
        return 0;
    }
    uint32_t v = 0;
    for (unsigned i = 0; i < n; i++) {
        v = (v << 1) | ((br->b[br->p >> 3] >> (7u - (br->p & 7u))) & 1u);
        br->p++;
    }
    return v;
}

static uint32_t sps_ue(struct sps_br *br) {
    unsigned z = 0;
    while (!br->err && z < 32 && sps_u(br, 1) == 0) z++;
    if (z >= 32) {
        br->err = true;
        return 0;
    }
    return ((1u << z) - 1u) + (z ? sps_u(br, z) : 0u);
}

/* Flip HEVC SPS VUI video_full_range_flag (0 -> 1) in-place with emulation-prevention guard. */
static bool patch_hevc_sps_full_range(uint8_t *sps, size_t nlen) {
    if (nlen < 16 || nlen > 512) return false;
    uint8_t rbsp[512];
    uint16_t raw_idx[512];
    size_t rlen = 0;
    for (size_t i = 2; i < nlen && rlen < sizeof(rbsp); i++) {
        if (i >= 4 && sps[i - 2] == 0 && sps[i - 1] == 0 && sps[i] == 3)
            continue;
        rbsp[rlen] = sps[i];
        raw_idx[rlen] = (uint16_t)i;
        rlen++;
    }
    struct sps_br br = { rbsp, rlen * 8u, 0, false };
    (void)sps_u(&br, 4); /* sps_video_parameter_set_id */
    uint32_t max_sub = sps_u(&br, 3);
    (void)sps_u(&br, 1); /* temporal_id_nesting */
    (void)sps_u(&br, 2); (void)sps_u(&br, 1); (void)sps_u(&br, 5);
    (void)sps_u(&br, 32); (void)sps_u(&br, 24); (void)sps_u(&br, 24);
    (void)sps_u(&br, 8); /* general_level_idc */
    if (max_sub > 7) return false;
    uint8_t sub_p[8] = {0}, sub_l[8] = {0};
    for (uint32_t i = 0; i < max_sub; i++) {
        sub_p[i] = (uint8_t)sps_u(&br, 1);
        sub_l[i] = (uint8_t)sps_u(&br, 1);
    }
    if (max_sub > 0) {
        for (uint32_t i = max_sub; i < 8; i++) (void)sps_u(&br, 2);
    }
    for (uint32_t i = 0; i < max_sub; i++) {
        if (sub_p[i]) { (void)sps_u(&br, 32); (void)sps_u(&br, 32); (void)sps_u(&br, 24); }
        if (sub_l[i]) (void)sps_u(&br, 8);
    }
    (void)sps_ue(&br); /* sps_seq_parameter_set_id */
    uint32_t cf = sps_ue(&br);
    if (cf == 3) (void)sps_u(&br, 1);
    (void)sps_ue(&br); (void)sps_ue(&br); /* width, height */
    if (sps_u(&br, 1)) {
        (void)sps_ue(&br); (void)sps_ue(&br); (void)sps_ue(&br); (void)sps_ue(&br);
    }
    (void)sps_ue(&br); (void)sps_ue(&br); /* bit_depth luma/chroma */
    uint32_t log2_poc = sps_ue(&br) + 4u;
    if (log2_poc > 16) return false;
    uint32_t sub_ord = sps_u(&br, 1);
    for (uint32_t i = sub_ord ? 0u : max_sub; i <= max_sub; i++) {
        (void)sps_ue(&br); (void)sps_ue(&br); (void)sps_ue(&br);
    }
    for (int i = 0; i < 6; i++) (void)sps_ue(&br);
    if (sps_u(&br, 1) && sps_u(&br, 1)) {
        for (int sid = 0; sid < 4; sid++) {
            int nmat = (sid < 3) ? 6 : 2;
            for (int mid = 0; mid < nmat; mid++) {
                if (!sps_u(&br, 1)) {
                    (void)sps_ue(&br);
                } else {
                    int cn = 1 << (4 + (sid << 1));
                    if (cn > 64) cn = 64;
                    if (sid > 1) (void)sps_ue(&br);
                    for (int k = 0; k < cn; k++) (void)sps_ue(&br);
                }
            }
        }
    }
    (void)sps_u(&br, 1); (void)sps_u(&br, 1);
    if (sps_u(&br, 1)) {
        (void)sps_u(&br, 4); (void)sps_u(&br, 4);
        (void)sps_ue(&br); (void)sps_ue(&br); (void)sps_u(&br, 1);
    }
    uint32_t nrps = sps_ue(&br);
    if (nrps > 64) return false;
    uint32_t rps_lens[65] = {0};
    for (uint32_t i = 0; i < nrps; i++) {
        if (i != 0 && sps_u(&br, 1)) {
            (void)sps_u(&br, 1);
            (void)sps_ue(&br);
            uint32_t prev = rps_lens[i - 1];
            uint32_t cnt = 0;
            for (uint32_t j = 0; j <= prev; j++) {
                uint32_t a = sps_u(&br, 1);
                uint32_t b = a ? 1u : sps_u(&br, 1);
                if (a || b) cnt++;
            }
            rps_lens[i] = cnt;
        } else {
            uint32_t n0 = sps_ue(&br), n1 = sps_ue(&br);
            if (n0 > 64 || n1 > 64) return false;
            for (uint32_t j = 0; j < n0; j++) { (void)sps_ue(&br); (void)sps_u(&br, 1); }
            for (uint32_t j = 0; j < n1; j++) { (void)sps_ue(&br); (void)sps_u(&br, 1); }
            rps_lens[i] = n0 + n1;
        }
    }
    if (sps_u(&br, 1)) {
        uint32_t nlt = sps_ue(&br);
        if (nlt > 32) return false;
        for (uint32_t i = 0; i < nlt; i++) { (void)sps_u(&br, log2_poc); (void)sps_u(&br, 1); }
    }
    (void)sps_u(&br, 1); (void)sps_u(&br, 1);
    if (!sps_u(&br, 1)) return false; /* vui_parameters_present_flag */
    if (sps_u(&br, 1)) {
        if (sps_u(&br, 8) == 255u) { (void)sps_u(&br, 16); (void)sps_u(&br, 16); }
    }
    if (sps_u(&br, 1)) (void)sps_u(&br, 1);
    if (!sps_u(&br, 1)) return false; /* video_signal_type_present_flag */
    (void)sps_u(&br, 3); /* video_format */
    size_t fr_bit = br.p;
    uint32_t old_fr = sps_u(&br, 1);
    if (br.err || old_fr != 0) return false;
    size_t byte_i = fr_bit >> 3;
    if (byte_i >= rlen) return false;
    size_t raw_off = raw_idx[byte_i];
    uint8_t new_b = (uint8_t)(sps[raw_off] | (1u << (7u - (fr_bit & 7u))));
    if (raw_off >= 2 && sps[raw_off - 2] == 0 && sps[raw_off - 1] == 0 && new_b <= 3u)
        return false;
    sps[raw_off] = new_b;
    return true;
}

/* Fix MP4 colr(nclx) -> BT.709 Full + HEVC hvcC SPS VUI video_full_range_flag=1 for C-Log clips. */
static int patch_clog_full_range_moov(uint8_t *moov, size_t mlen) {
    int patched = 0;
    size_t o1 = 0;
    while (o1 + 8 <= mlen) {
        uint32_t t1; size_t sz1, h1;
        if (!mem_box_hdr(moov, o1, mlen, &t1, &sz1, &h1)) break;
        if (t1 == 0x7472616Bu) { /* trak */
            size_t o2 = o1 + h1, e1 = o1 + sz1;
            while (o2 + 8 <= e1) {
                uint32_t t2; size_t sz2, h2;
                if (!mem_box_hdr(moov, o2, e1, &t2, &sz2, &h2)) break;
                if (t2 == 0x6D646961u) { /* mdia */
                    size_t o3 = o2 + h2, e2 = o2 + sz2;
                    while (o3 + 8 <= e2) {
                        uint32_t t3; size_t sz3, h3;
                        if (!mem_box_hdr(moov, o3, e2, &t3, &sz3, &h3)) break;
                        if (t3 == 0x6D696E66u) { /* minf */
                            size_t o4 = o3 + h3, e3 = o3 + sz3;
                            while (o4 + 8 <= e3) {
                                uint32_t t4; size_t sz4, h4;
                                if (!mem_box_hdr(moov, o4, e3, &t4, &sz4, &h4)) break;
                                if (t4 == 0x7374626Cu) { /* stbl */
                                    size_t o5 = o4 + h4, e4 = o4 + sz4;
                                    while (o5 + 8 <= e4) {
                                        uint32_t t5; size_t sz5, h5;
                                        if (!mem_box_hdr(moov, o5, e4, &t5, &sz5, &h5)) break;
                                        if (t5 == 0x73747364u && sz5 > h5 + 16) { /* stsd */
                                            size_t o6 = o5 + h5 + 8, e5 = o5 + sz5;
                                            while (o6 + 8 <= e5) {
                                                uint32_t t6; size_t sz6, h6;
                                                if (!mem_box_hdr(moov, o6, e5, &t6, &sz6, &h6)) break;
                                                if ((t6 == 0x68766331u || t6 == 0x68657631u || t6 == 0x61766331u) &&
                                                    sz6 > h6 + 78) {
                                                    size_t o7 = o6 + h6 + 78, e6 = o6 + sz6;
                                                    while (o7 + 8 <= e6) {
                                                        uint32_t t7; size_t sz7, h7;
                                                        if (!mem_box_hdr(moov, o7, e6, &t7, &sz7, &h7)) break;
                                                        size_t p7 = o7 + h7, l7 = sz7 - h7;
                                                        if (t7 == 0x636F6C72u && l7 >= 11 &&
                                                            memcmp(moov + p7, "nclx", 4) == 0) {
                                                            put_be16(moov + p7 + 4, 1u);
                                                            put_be16(moov + p7 + 6, 1u);
                                                            put_be16(moov + p7 + 8, 1u);
                                                            moov[p7 + 10] = 0x80u;
                                                            patched |= 1;
                                                        } else if (t7 == 0x68766343u && l7 >= 23) { /* hvcC */
                                                            uint8_t narr = moov[p7 + 22];
                                                            size_t q = p7 + 23, qend = p7 + l7;
                                                            for (uint8_t a = 0; a < narr && q + 3 <= qend; a++) {
                                                                uint8_t nt = moov[q] & 0x3Fu;
                                                                uint16_t ncnt = (uint16_t)((moov[q + 1] << 8) | moov[q + 2]);
                                                                q += 3;
                                                                for (uint16_t k = 0; k < ncnt && q + 2 <= qend; k++) {
                                                                    uint16_t nl = (uint16_t)((moov[q] << 8) | moov[q + 1]);
                                                                    q += 2;
                                                                    if (q + nl > qend) { q = qend; break; }
                                                                    if (nt == 33u && patch_hevc_sps_full_range(moov + q, nl))
                                                                        patched |= 2;
                                                                    q += nl;
                                                                }
                                                            }
                                                        }
                                                        o7 += sz7;
                                                    }
                                                }
                                                o6 += sz6;
                                            }
                                        }
                                        o5 += sz5;
                                    }
                                }
                                o4 += sz4;
                            }
                        }
                        o3 += sz3;
                    }
                }
                o2 += sz2;
            }
        }
        o1 += sz1;
    }
    return patched;
}

static void pack_camm_pkt(uint8_t dst[16], uint16_t type, float sx, float sy, float sz) {
    /*
     * Garnet rear sensor (sensorOrientation=90) raw pixels have canonical Gyroflow
     * orientation "XYZ". telemetry-parser's CAMM parser hardcodes imu_orientation="yxz"
     * (mapping [cx,cy,cz] -> [-cy,-cx,-cz]), so pre-rotate [sx,sy,sz] -> [-sy,-sx,-sz].
     */
    put_le16(dst + 0, 0);
    put_le16(dst + 2, type);
    put_le_f32(dst + 4, -sy);
    put_le_f32(dst + 8, -sx);
    put_le_f32(dst + 12, -sz);
}

/*
 * Embed Google CAMM track directly into mp4_path without touching video/audio mdat.
 * Returns: 1 = embedded (or already present), 0 = permanent failure, -2 = moov not ready yet.
 */
static int embed_camm_into_mp4(const char *mp4_path, FILE *rec_fp, uint64_t n_recs,
                               int64_t t0_mono_us, uint64_t last_t_us,
                               uint64_t *samples_out, int64_t *trim_us_out) {
    int fd = open(mp4_path, O_RDWR);
    if (fd < 0) {
        dlog("[camm] open(%s): %s\n", mp4_path, strerror(errno));
        return 0;
    }

    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < 64) {
        close(fd);
        return -2;
    }
    uint64_t orig_sz = (uint64_t)st.st_size;

    uint8_t magic[8];
    if (!pread_all(fd, magic, 8, 0) || memcmp(magic + 4, "ftyp", 4) != 0) {
        close(fd);
        return 0;
    }

    /* Locate top-level 'moov' */
    uint64_t off = 0, moov_off = 0, moov_sz = 0, moov_hsz = 0;
    bool found_moov = false;
    while (off + 8 <= orig_sz) {
        uint32_t typ;
        uint64_t bsz, hsz;
        if (!read_box_hdr(fd, off, orig_sz, &typ, &bsz, &hsz)) break;
        if (typ == 0x6D6F6F76u) { /* 'moov' */
            moov_off = off;
            moov_sz = bsz;
            moov_hsz = hsz;
            found_moov = true;
            break;
        }
        off += bsz;
    }
    if (!found_moov) {
        close(fd);
        return -2;
    }
    if (moov_sz < moov_hsz + 16 || moov_sz > MAX_MOOV_BYTES) {
        close(fd);
        return 0;
    }

    size_t moov_body_len = (size_t)(moov_sz - moov_hsz);
    uint8_t *orig_moov = (uint8_t *)malloc(moov_body_len);
    if (!orig_moov) {
        close(fd);
        return 0;
    }
    if (!pread_all(fd, orig_moov, moov_body_len, moov_off + moov_hsz)) {
        free(orig_moov);
        close(fd);
        return 0;
    }

    struct moov_info mi;
    parse_moov_info(orig_moov, moov_body_len, &mi);
    if (mi.has_camm) {
        free(orig_moov);
        close(fd);
        return 1;
    }
    if (!mi.has_mvhd) {
        free(orig_moov);
        close(fd);
        return 0;
    }
    if (access(CLOG_MARKER_FILE, F_OK) == 0) {
        int fr = patch_clog_full_range_moov(orig_moov, moov_body_len);
        if (fr) dlog("[clog] patched Full-Range BT.709 moov (mask=0x%x)\n", fr);
    }

    /* Hardware zero-offset sync: trim pre-roll samples before MiuiCam's Frame #0 CLOCK_MONOTONIC timestamp */
    uint64_t trim_us = 0;
    if (mi.has_first_frame && t0_mono_us > 0) {
        int64_t delta = mi.first_frame_us - t0_mono_us;
        if (delta > 0 && delta < 10000000LL && last_t_us > (uint64_t)delta + 500000ULL) {
            trim_us = (uint64_t)delta;
        }
    }

    /* Pass 1 over binary temp log: build RLE stts & sample count */
    struct stts_run *runs = NULL;
    size_t run_cnt = 0, run_cap = 0;
    uint64_t n_samples = 0;
    uint64_t prev_t_us = 0;
    bool has_prev = false;

    rewind(rec_fp);
    struct imu_rec rbuf[512];
    uint64_t seen = 0;
    while (seen < n_recs) {
        size_t want = (n_recs - seen > 512) ? 512 : (size_t)(n_recs - seen);
        size_t got = fread(rbuf, sizeof(struct imu_rec), want, rec_fp);
        if (got == 0) break;
        for (size_t i = 0; i < got; i++) {
            if (trim_us > 0 && rbuf[i].t_us + 2500ULL < trim_us)
                continue;
            uint64_t t = (rbuf[i].t_us >= trim_us) ? (rbuf[i].t_us - trim_us) : 0ULL;
            if (rbuf[i].flags & 1u) {
                /* Accel at t, Gyro at t + 1 us (strictly monotonic positive stts) */
                if (!has_prev) {
                    prev_t_us = 0;
                    has_prev = true;
                } else {
                    uint64_t d64 = (t > prev_t_us) ? (t - prev_t_us) : 1ULL;
                    uint32_t d = (d64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (uint32_t)d64;
                    if (!stts_push(&runs, &run_cnt, &run_cap, d)) goto fail_mem;
                    prev_t_us += d;
                }
                if (!stts_push(&runs, &run_cnt, &run_cap, 1u)) goto fail_mem;
                prev_t_us += 1ULL;
                n_samples += 2;
            } else {
                if (!has_prev) {
                    prev_t_us = 0;
                    has_prev = true;
                } else {
                    uint64_t d64 = (t > prev_t_us) ? (t - prev_t_us) : 1ULL;
                    uint32_t d = (d64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (uint32_t)d64;
                    if (!stts_push(&runs, &run_cnt, &run_cap, d)) goto fail_mem;
                    prev_t_us += d;
                }
                n_samples += 1;
            }
        }
        seen += got;
    }
    if (n_samples < 60 || n_samples > 0xFFFFFFFFULL) {
    fail_mem:
        free(runs);
        free(orig_moov);
        close(fd);
        return 0;
    }
    if (!stts_push(&runs, &run_cnt, &run_cap, SAMPLE_PERIOD_US)) {
        free(runs);
        free(orig_moov);
        close(fd);
        return 0;
    }
    uint64_t mdhd_dur = prev_t_us + SAMPLE_PERIOD_US;

    bool moov_at_eof = (moov_off + moov_sz == orig_sz);
    uint64_t write_off = moov_at_eof ? moov_off : orig_sz;
    uint64_t camm_payload_sz = n_samples * 16ULL;
    uint64_t mdat_hdr_sz = (8ULL + camm_payload_sz > 0xFFFFFFFFULL) ? 16ULL : 8ULL;
    uint64_t new_mdat_sz = mdat_hdr_sz + camm_payload_sz;
    uint64_t camm_payload_off = write_off + mdat_hdr_sz;

    uint32_t new_tid = (mi.next_tid > mi.max_tid) ? mi.next_tid : (mi.max_tid + 1u);
    size_t trak_sz = 0;
    uint8_t *trak = build_camm_trak(new_tid, mi.mvhd_dur, mdhd_dur,
                                    n_samples, camm_payload_off, runs, run_cnt, &trak_sz);
    free(runs);
    runs = NULL;
    if (!trak) {
        free(orig_moov);
        close(fd);
        return 0;
    }

    uint64_t new_moov_sz = 8ULL + (uint64_t)moov_body_len + (uint64_t)trak_sz;
    if (new_moov_sz > 0xFFFFFFFFULL) {
        free(trak);
        free(orig_moov);
        close(fd);
        return 0;
    }

    /* Check free disk space (+8 MB headroom) before touching file */
    struct statvfs vfs;
    if (fstatvfs(fd, &vfs) == 0) {
        uint64_t avail = (uint64_t)vfs.f_bavail * (uint64_t)vfs.f_frsize;
        uint64_t need = new_mdat_sz + new_moov_sz + (8ULL * 1024ULL * 1024ULL);
        if (avail < need) {
            dlog("[camm] low space avail=%" PRIu64 " need=%" PRIu64 "\n", avail, need);
            free(trak);
            free(orig_moov);
            close(fd);
            return 0;
        }
    }

    uint64_t final_sz = write_off + new_mdat_sz + new_moov_sz;
    if (final_sz > orig_sz) {
        if (fallocate(fd, 0, (off_t)orig_sz, (off_t)(final_sz - orig_sz)) != 0 &&
            errno == ENOSPC) {
            free(trak);
            free(orig_moov);
            close(fd);
            return 0;
        }
    }

    /* Patch mvhd.next_track_ID (remember original for rollback on write error) */
    uint32_t saved_ntid = be32(orig_moov + mi.mvhd_ntid_off);
    put_be32(orig_moov + mi.mvhd_ntid_off, new_tid + 1u);

    /* Write new mdat header */
    uint8_t mdat_hdr[16];
    if (mdat_hdr_sz == 8) {
        put_be32(mdat_hdr, (uint32_t)new_mdat_sz);
        memcpy(mdat_hdr + 4, "mdat", 4);
    } else {
        put_be32(mdat_hdr, 1u);
        memcpy(mdat_hdr + 4, "mdat", 4);
        put_be64(mdat_hdr + 8, new_mdat_sz);
    }

    bool ok = pwrite_all(fd, mdat_hdr, (size_t)mdat_hdr_sz, write_off);
    uint64_t cur_off = write_off + mdat_hdr_sz;

    /* Pass 2: stream packed 16-byte CAMM samples in 64 KB chunks */
    if (ok) {
        uint8_t io[65536];
        size_t io_used = 0;
        rewind(rec_fp);
        uint64_t wrote_recs = 0;
        while (ok && wrote_recs < seen) {
            size_t want = (seen - wrote_recs > 512) ? 512 : (size_t)(seen - wrote_recs);
            size_t got = fread(rbuf, sizeof(struct imu_rec), want, rec_fp);
            if (got == 0) break;
            for (size_t i = 0; i < got; i++) {
                if (trim_us > 0 && rbuf[i].t_us + 2500ULL < trim_us)
                    continue;
                if (io_used + 32 > sizeof(io)) {
                    ok = pwrite_all(fd, io, io_used, cur_off);
                    if (!ok) break;
                    cur_off += io_used;
                    io_used = 0;
                }
                if (rbuf[i].flags & 1u) {
                    pack_camm_pkt(io + io_used, 3u, rbuf[i].ax, rbuf[i].ay, rbuf[i].az);
                    io_used += 16;
                }
                pack_camm_pkt(io + io_used, 2u, rbuf[i].gx, rbuf[i].gy, rbuf[i].gz);
                io_used += 16;
            }
            wrote_recs += got;
        }
        if (ok && io_used > 0) {
            ok = pwrite_all(fd, io, io_used, cur_off);
            cur_off += io_used;
        }
    }

    /* Write new moov (header + patched original children + camm trak) */
    if (ok) {
        uint8_t moov_hdr[8];
        put_be32(moov_hdr, (uint32_t)new_moov_sz);
        memcpy(moov_hdr + 4, "moov", 4);
        ok = pwrite_all(fd, moov_hdr, 8, cur_off) &&
             pwrite_all(fd, orig_moov, moov_body_len, cur_off + 8) &&
             pwrite_all(fd, trak, trak_sz, cur_off + 8 + moov_body_len);
    }

    if (ok) {
        fsync(fd);
        if (!moov_at_eof) {
            /* Faststart MP4: atomically mark old moov as 'free' after new EOF moov is synced */
            (void)pwrite_all(fd, "free", 4, moov_off + 4);
            fsync(fd);
        }
    } else if (moov_at_eof) {
        /* Rollback: restore bit-identical original moov & file size */
        put_be32(orig_moov + mi.mvhd_ntid_off, saved_ntid);
        uint8_t old_hdr[16];
        if (moov_hsz == 8) {
            put_be32(old_hdr, (uint32_t)moov_sz);
            memcpy(old_hdr + 4, "moov", 4);
        } else {
            put_be32(old_hdr, 1u);
            memcpy(old_hdr + 4, "moov", 4);
            put_be64(old_hdr + 8, moov_sz);
        }
        (void)pwrite_all(fd, old_hdr, (size_t)moov_hsz, moov_off);
        (void)pwrite_all(fd, orig_moov, moov_body_len, moov_off + moov_hsz);
        (void)ftruncate(fd, (off_t)orig_sz);
        fsync(fd);
    }

    free(trak);
    free(orig_moov);
    close(fd);
    if (ok && samples_out) *samples_out = n_samples;
    if (ok && trim_us_out) *trim_us_out = (int64_t)trim_us;
    return ok ? 1 : 0;
}

static void match_dir_attrs(const char *path, const char *ref_dir) {
    struct stat st;
    if (stat(ref_dir, &st) == 0) {
        (void)chown(path, st.st_uid, st.st_gid);
        (void)chmod(path, 0660);
    }
    char ctx[256];
    ssize_t clen = getxattr(ref_dir, "security.selinux", ctx, sizeof(ctx));
    if (clen > 0)
        (void)setxattr(path, "security.selinux", ctx, (size_t)clen, 0);
}

/* Optional / fallback .gcsv writer from the binary imu_rec stream */
static bool write_gcsv_from_recs(FILE *rec_fp, uint64_t n_recs, time_t ts,
                                 const char *out_dir, const char *watch_dir,
                                 bool using_fuse, const char *final_mp4) {
    char base[256];
    snprintf(base, sizeof(base), "%s", final_mp4);
    char *dot = strrchr(base, '.');
    if (dot) *dot = '\0';

    char tmp_path[512], final_gcsv[512];
    snprintf(tmp_path, sizeof(tmp_path), "%s/.garnet_gyrolog_gcsv_%d.tmp", out_dir, (int)getpid());
    snprintf(final_gcsv, sizeof(final_gcsv), "%s/%s.gcsv", out_dir, base);

    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC, 0660);
    if (fd < 0) return false;
    FILE *fp = fdopen(fd, "w");
    if (!fp) {
        close(fd);
        unlink(tmp_path);
        return false;
    }
    char buf[16384];
    setvbuf(fp, buf, _IOFBF, sizeof(buf));

    fprintf(fp,
            "GYROFLOW IMU LOG\n"
            "version,1.3\n"
            "id,garnet_lsm6dso\n"
            "orientation,XYZ\n"
            "note,Garnet Cam Tweaks 200Hz\n"
            "fwversion,v3.0\n"
            "timestamp,%lld\n"
            "vendor,Xiaomi_Garnet\n"
            "videofilename,%s\n"
            "lensprofile,Xiaomi/garnet\n"
            "tscale,0.000001\n"
            "gscale,1.0\n"
            "ascale,1.0\n"
            "t,gx,gy,gz,ax,ay,az\n",
            (long long)ts, final_mp4);

    rewind(rec_fp);
    struct imu_rec rbuf[512];
    uint64_t seen = 0;
    while (seen < n_recs) {
        size_t want = (n_recs - seen > 512) ? 512 : (size_t)(n_recs - seen);
        size_t got = fread(rbuf, sizeof(struct imu_rec), want, rec_fp);
        if (got == 0) break;
        for (size_t i = 0; i < got; i++) {
            fprintf(fp, "%" PRIu64 ",%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",
                    rbuf[i].t_us,
                    rbuf[i].gx, rbuf[i].gy, rbuf[i].gz,
                    rbuf[i].ax * INV_G, rbuf[i].ay * INV_G, rbuf[i].az * INV_G);
        }
        seen += got;
    }

    fflush(fp);
    fsync(fileno(fp));
    fclose(fp);

    if (rename(tmp_path, final_gcsv) != 0) {
        unlink(tmp_path);
        return false;
    }
    if (!using_fuse) match_dir_attrs(final_gcsv, watch_dir);
    return true;
}

struct sensor_ctx {
    ASensorManager *mgr;
    ASensorEventQueue *queue;
    const ASensor *gyro;
    const ASensor *accel;
    int gyro_type;
    int accel_type;
    bool active;
};

static const ASensor *pick_sensor(ASensorManager *mgr, int primary_type, int fallback_type, int *out_type) {
    ASensorList list = NULL;
    int count = ASensorManager_getSensorList(mgr, &list);
    const ASensor *best = NULL;
    for (int pass = 0; pass < 2 && !best; pass++) {
        int want = (pass == 0) ? primary_type : fallback_type;
        for (int i = 0; i < count; i++) {
            if (ASensor_getType(list[i]) == want && !ASensor_isWakeUpSensor(list[i])) {
                const char *nm = ASensor_getName(list[i]);
                if (nm && strcasestr(nm, "lsm6dso")) {
                    best = list[i];
                    *out_type = want;
                    break;
                }
                if (!best) {
                    best = list[i];
                    *out_type = want;
                }
            }
        }
        if (!best) {
            best = ASensorManager_getDefaultSensor(mgr, want);
            if (best) *out_type = want;
        }
    }
    return best;
}

static bool sensor_init(struct sensor_ctx *sc, ALooper *looper) {
    if (sc->mgr && sc->queue && sc->gyro) return true;
    if (sc->queue && sc->mgr) {
        ASensorManager_destroyEventQueue(sc->mgr, sc->queue);
        sc->queue = NULL;
    }
    sc->mgr = ASensorManager_getInstanceForPackage("com.android.camera");
    if (!sc->mgr) sc->mgr = ASensorManager_getInstanceForPackage("android");
    if (!sc->mgr) return false;

    sc->gyro = pick_sensor(sc->mgr, ASENSOR_TYPE_GYROSCOPE_UNCALIBRATED,
                           ASENSOR_TYPE_GYROSCOPE, &sc->gyro_type);
    sc->accel = pick_sensor(sc->mgr, ASENSOR_TYPE_ACCELEROMETER_UNCALIBRATED,
                            ASENSOR_TYPE_ACCELEROMETER, &sc->accel_type);
    if (!sc->gyro) return false;

    sc->queue = ASensorManager_createEventQueue(sc->mgr, looper, LOOPER_ID_SENSOR, NULL, NULL);
    if (!sc->queue) return false;

    dlog("[sensor] gyro=%s (type=%d minDelay=%dus) accel=%s (type=%d)\n",
         ASensor_getName(sc->gyro), sc->gyro_type, ASensor_getMinDelay(sc->gyro),
         sc->accel ? ASensor_getName(sc->accel) : "none", sc->accel_type);
    return true;
}

static bool sensor_start(struct sensor_ctx *sc, ALooper *looper) {
    if (!sensor_init(sc, looper)) return false;
    if (sc->active) return true;

    int rc = ASensorEventQueue_registerSensor(sc->queue, sc->gyro, SAMPLE_PERIOD_US, 0);
    if (rc < 0) {
        ASensorManager_destroyEventQueue(sc->mgr, sc->queue);
        sc->queue = NULL;
        sc->mgr = NULL;
        if (!sensor_init(sc, looper)) return false;
        rc = ASensorEventQueue_registerSensor(sc->queue, sc->gyro, SAMPLE_PERIOD_US, 0);
        if (rc < 0) return false;
    }

    if (sc->accel)
        (void)ASensorEventQueue_registerSensor(sc->queue, sc->accel, SAMPLE_PERIOD_US, 0);
    sc->active = true;
    return true;
}

static void sensor_stop(struct sensor_ctx *sc) {
    if (!sc->active || !sc->queue) return;
    if (sc->gyro) ASensorEventQueue_disableSensor(sc->queue, sc->gyro);
    if (sc->accel) ASensorEventQueue_disableSensor(sc->queue, sc->accel);
    ASensorEvent drain[32];
    while (ASensorEventQueue_getEvents(sc->queue, drain, 32) > 0) {}
    sc->active = false;
}

struct session {
    enum state st;
    char active_name[256];
    char pred_mp4[256];
    char tmp_path[512];
    char out_dir[256];
    bool using_fuse;
    FILE *fp;
    char io_buf[16384];
    time_t wall_ts;
    int64_t start_ms;
    int64_t zero_close_ms;
    int64_t wait_rename_ms;
    uint32_t move_cookie;
    int64_t t0_ns;
    int64_t t0_mono_us;
    int64_t last_gyro_ns;
    uint64_t samples;
    float last_ax, last_ay, last_az;
    bool has_acc;
    uint8_t pre_acc_skips;
};

static void sweep_stale_tmps(const char *dir) {
    DIR *dp = opendir(dir);
    if (!dp) return;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (strncmp(de->d_name, ".garnet_gyrolog_", 16) == 0 && ends_with_ci(de->d_name, ".tmp")) {
            char p[512];
            snprintf(p, sizeof(p), "%s/%s", dir, de->d_name);
            unlink(p);
            dlog("[clean] removed stale tmp %s\n", p);
        }
    }
    closedir(dp);
}

static void abort_session(struct session *s, struct sensor_ctx *sc) {
    sensor_stop(sc);
    if (s->fp) {
        fclose(s->fp);
        s->fp = NULL;
    }
    if (s->tmp_path[0]) {
        unlink(s->tmp_path);
        s->tmp_path[0] = '\0';
    }
    s->st = ST_IDLE;
    s->active_name[0] = '\0';
    s->move_cookie = 0;
}

static bool begin_session(struct session *s, struct sensor_ctx *sc, ALooper *looper,
                          const char *watch_dir, const char *name) {
    memset(s, 0, sizeof(*s));
    snprintf(s->active_name, sizeof(s->active_name), "%s", name);
    derive_final_mp4_name(name, s->pred_mp4, sizeof(s->pred_mp4));
    s->wall_ts = time(NULL);

    if (strcmp(watch_dir, WATCH_DIR_LOWER) == 0 && access(OUT_DIR_FUSE, W_OK | X_OK) == 0) {
        snprintf(s->out_dir, sizeof(s->out_dir), "%s", OUT_DIR_FUSE);
        s->using_fuse = true;
    } else {
        snprintf(s->out_dir, sizeof(s->out_dir), "%s", watch_dir);
        s->using_fuse = false;
    }

    /* Keep temp binary stream in /data/local/tmp to avoid MediaStore/DCIM churn */
    snprintf(s->tmp_path, sizeof(s->tmp_path), "/data/local/tmp/.garnet_gyrolog_%d.tmp", (int)getpid());
    int fd = open(s->tmp_path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) {
        snprintf(s->tmp_path, sizeof(s->tmp_path), "%s/.garnet_gyrolog_%d.tmp",
                 s->out_dir, (int)getpid());
        fd = open(s->tmp_path, O_RDWR | O_CREAT | O_TRUNC, 0660);
    }
    if (fd < 0) {
        dlog("[err] open(%s): %s\n", s->tmp_path, strerror(errno));
        s->tmp_path[0] = '\0';
        return false;
    }
    s->fp = fdopen(fd, "w+b");
    if (!s->fp) {
        close(fd);
        unlink(s->tmp_path);
        s->tmp_path[0] = '\0';
        return false;
    }
    setvbuf(s->fp, s->io_buf, _IOFBF, sizeof(s->io_buf));

    if (!sensor_start(sc, looper)) {
        dlog("[err] sensor_start failed\n");
        abort_session(s, sc);
        return false;
    }

    s->st = ST_RECORDING;
    s->start_ms = now_ms();
    dlog("[rec] start trigger=%s pred=%s out=%s\n", s->active_name, s->pred_mp4, s->out_dir);
    return true;
}

static void drain_sensors(struct session *s, struct sensor_ctx *sc) {
    ASensorEvent ev[64];
    ssize_t n;
    while ((n = ASensorEventQueue_getEvents(sc->queue, ev, 64)) > 0) {
        for (ssize_t i = 0; i < n; i++) {
            int t = ev[i].type;
            if (t == sc->accel_type) {
                /* Keep raw m/s^2 for CAMM (converted by INV_G only if .gcsv is written) */
                s->last_ax = ev[i].data[0];
                s->last_ay = ev[i].data[1];
                s->last_az = ev[i].data[2];
                s->has_acc = true;
            } else if (t == sc->gyro_type) {
                if (!s->has_acc && sc->accel && s->pre_acc_skips < 4) {
                    s->pre_acc_skips++;
                    continue;
                }
                int64_t ts = ev[i].timestamp;
                if (s->samples > 0 && ts <= s->last_gyro_ns)
                    continue;
                if (s->samples == 0) {
                    s->t0_ns = ts;
                    struct timespec tm, tb;
                    clock_gettime(CLOCK_MONOTONIC, &tm);
                    clock_gettime(CLOCK_BOOTTIME, &tb);
                    int64_t mono_ns = (int64_t)tm.tv_sec * 1000000000LL + tm.tv_nsec;
                    int64_t boot_ns = (int64_t)tb.tv_sec * 1000000000LL + tb.tv_nsec;
                    if (llabs(ts - boot_ns) < llabs(ts - mono_ns))
                        s->t0_mono_us = (ts - (boot_ns - mono_ns)) / 1000LL;
                    else
                        s->t0_mono_us = ts / 1000LL;
                }
                s->last_gyro_ns = ts;

                struct imu_rec rec;
                rec.t_us = (uint64_t)(ts - s->t0_ns) / 1000ULL;
                rec.gx = ev[i].data[0];
                rec.gy = ev[i].data[1];
                rec.gz = ev[i].data[2];
                rec.ax = s->last_ax;
                rec.ay = s->last_ay;
                rec.az = s->last_az;
                rec.flags = s->has_acc ? 1u : 0u;
                fwrite(&rec, sizeof(rec), 1, s->fp);
                s->samples++;
            }
        }
    }
}

static void finalize_session(struct session *s, struct sensor_ctx *sc,
                             const char *watch_dir, const char *final_mp4) {
    if (sc->active) {
        drain_sensors(s, sc);
        sensor_stop(sc);
    }

    if (!s->fp || s->samples < 60) {
        dlog("[skip] discarding short log (samples=%" PRIu64 ")\n", s->samples);
        abort_session(s, sc);
        return;
    }
    fflush(s->fp);

    /* Prefer FUSE path so Android MediaProvider updates cached st_size immediately */
    char mp4_path[512];
    snprintf(mp4_path, sizeof(mp4_path), "%s/%s", s->out_dir, final_mp4);
    struct stat mp4_st;
    if (stat(mp4_path, &mp4_st) != 0 || !S_ISREG(mp4_st.st_mode) || mp4_st.st_size < 4096) {
        snprintf(mp4_path, sizeof(mp4_path), "%s/%s", watch_dir, final_mp4);
        if (stat(mp4_path, &mp4_st) != 0 || !S_ISREG(mp4_st.st_mode) || mp4_st.st_size < 4096) {
            dlog("[skip] missing/empty mp4 (%s)\n", final_mp4);
            abort_session(s, sc);
            return;
        }
    }

    uint64_t camm_samples = 0;
    int64_t trim_us = 0;
    uint64_t last_t_us = (s->last_gyro_ns > s->t0_ns)
                             ? (uint64_t)(s->last_gyro_ns - s->t0_ns) / 1000ULL
                             : 0ULL;
    int rc = 0;
    for (int attempt = 0; attempt < 4; attempt++) {
        rc = embed_camm_into_mp4(mp4_path, s->fp, s->samples, s->t0_mono_us, last_t_us,
                                 &camm_samples, &trim_us);
        if (rc != -2) break;
        usleep(100000); /* 100ms wait if moov is still flushing */
    }

    bool want_gcsv = (rc <= 0) || prop_is_true(GCSV_PROP);
    bool gcsv_ok = false;
    if (want_gcsv) {
        gcsv_ok = write_gcsv_from_recs(s->fp, s->samples, s->wall_ts,
                                       s->out_dir, watch_dir, s->using_fuse, final_mp4);
    }

    double dur_s = (s->samples > 1) ? (double)(s->last_gyro_ns - s->t0_ns) * 1e-9 : 0.0;
    double hz = (dur_s > 0.0) ? (double)(s->samples - 1) / dur_s : 0.0;
    dlog("[done] %s camm=%s(%" PRIu64 " pkts, trim=%.1fms) gcsv=%d ticks=%" PRIu64 " dur=%.2fs %.1fHz\n",
         mp4_path, rc == 1 ? "ok" : "fail", camm_samples, (double)trim_us * 1e-3,
         gcsv_ok ? 1 : 0, s->samples, dur_s, hz);

    fclose(s->fp);
    s->fp = NULL;
    if (s->tmp_path[0]) {
        unlink(s->tmp_path);
        s->tmp_path[0] = '\0';
    }
    s->active_name[0] = '\0';
    s->move_cookie = 0;
    s->st = ST_IDLE;
}

static int check_mp4_cli(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) { perror("open"); return 1; }
    struct stat st;
    if (fstat(fd, &st) != 0) { close(fd); return 1; }
    uint64_t fsz = (uint64_t)st.st_size, off = 0;
    while (off + 8 <= fsz) {
        uint32_t typ;
        uint64_t bsz, hsz;
        if (!read_box_hdr(fd, off, fsz, &typ, &bsz, &hsz)) break;
        if (typ == 0x6D6F6F76u && bsz >= hsz + 16 && bsz <= MAX_MOOV_BYTES) {
            size_t blen = (size_t)(bsz - hsz);
            uint8_t *buf = (uint8_t *)malloc(blen);
            if (buf && pread_all(fd, buf, blen, off + hsz)) {
                struct moov_info mi;
                parse_moov_info(buf, blen, &mi);
                printf("size=%" PRIu64 " moov_eof=%d rot=%d tracks=%u has_camm=%d first_frame_us=%" PRId64 "\n",
                       fsz, (off + bsz == fsz) ? 1 : 0, mi.video_rot, mi.max_tid,
                       mi.has_camm ? 1 : 0, mi.has_first_frame ? mi.first_frame_us : (int64_t)-1);
            }
            free(buf);
            close(fd);
            return 0;
        }
        off += bsz;
    }
    close(fd);
    printf("no moov found\n");
    return 1;
}

static int run_selftest(int secs) {
    g_verbose = true;
    ALooper *looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    if (!looper) {
        fprintf(stderr, "[selftest] ALooper_prepare failed\n");
        return 1;
    }
    struct sensor_ctx sc = {0};
    if (!sensor_start(&sc, looper)) {
        fprintf(stderr, "[selftest] sensor_start failed\n");
        return 1;
    }

    int64_t end_ms = now_ms() + (int64_t)secs * 1000LL;
    uint64_t g_cnt = 0, a_cnt = 0, non_mono = 0;
    int64_t t0 = 0, t_last = 0, dt_min = INT64_MAX, dt_max = 0;
    double sum_gx = 0, sum_gy = 0, sum_gz = 0;
    double sum_ax = 0, sum_ay = 0, sum_az = 0;

    while (!g_stop && now_ms() < end_ms) {
        int id = ALooper_pollOnce(100, NULL, NULL, NULL);
        if (id == LOOPER_ID_SENSOR) {
            ASensorEvent ev[64];
            ssize_t n;
            while ((n = ASensorEventQueue_getEvents(sc.queue, ev, 64)) > 0) {
                for (ssize_t i = 0; i < n; i++) {
                    if (ev[i].type == sc.gyro_type) {
                        int64_t ts = ev[i].timestamp;
                        if (g_cnt == 0) t0 = ts;
                        else {
                            int64_t dt = ts - t_last;
                            if (dt <= 0) non_mono++;
                            else {
                                if (dt < dt_min) dt_min = dt;
                                if (dt > dt_max) dt_max = dt;
                            }
                        }
                        t_last = ts;
                        sum_gx += ev[i].data[0];
                        sum_gy += ev[i].data[1];
                        sum_gz += ev[i].data[2];
                        g_cnt++;
                    } else if (ev[i].type == sc.accel_type) {
                        sum_ax += ev[i].data[0];
                        sum_ay += ev[i].data[1];
                        sum_az += ev[i].data[2];
                        a_cnt++;
                    }
                }
            }
        }
    }

    sensor_stop(&sc);
    if (sc.queue && sc.mgr)
        ASensorManager_destroyEventQueue(sc.mgr, sc.queue);

    double dur = (g_cnt > 1) ? (double)(t_last - t0) * 1e-9 : 0.0;
    double hz = (dur > 0.0) ? (double)(g_cnt - 1) / dur : 0.0;
    printf("SELFTEST gyro=%s accel=%s\n",
           ASensor_getName(sc.gyro), sc.accel ? ASensor_getName(sc.accel) : "none");
    printf("SAMPLES gyro=%" PRIu64 " accel=%" PRIu64 " dur=%.3fs rate=%.2fHz dt_ms=[%.3f..%.3f] non_mono=%" PRIu64 "\n",
           g_cnt, a_cnt, dur, hz,
           (g_cnt > 1) ? (double)dt_min * 1e-6 : 0.0,
           (g_cnt > 1) ? (double)dt_max * 1e-6 : 0.0,
           non_mono);
    if (g_cnt > 0)
        printf("MEAN_GYRO_RADS=(%.6f, %.6f, %.6f)\n",
               sum_gx / g_cnt, sum_gy / g_cnt, sum_gz / g_cnt);
    if (a_cnt > 0)
        printf("MEAN_ACCEL_MS2=(%.6f, %.6f, %.6f)\n",
               sum_ax / a_cnt, sum_ay / a_cnt, sum_az / a_cnt);
    return (g_cnt >= (uint64_t)secs * 150 && non_mono == 0) ? 0 : 1;
}

static void handle_inotify(int ifd, const char *watch_dir,
                           struct session *s, struct sensor_ctx *sc, ALooper *looper) {
    char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
    for (;;) {
        ssize_t len = read(ifd, buf, sizeof(buf));
        if (len <= 0) break;
        for (char *ptr = buf; ptr < buf + len; ) {
            const struct inotify_event *ev = (const struct inotify_event *)ptr;
            ptr += sizeof(struct inotify_event) + ev->len;
            if (ev->len == 0 || !ev->name[0]) continue;
            const char *name = ev->name;

            dlog("[ino] mask=0x%x cookie=%u name=%s (st=%d)\n", ev->mask, ev->cookie, name, s->st);

            if (s->st == ST_IDLE) {
                if ((ev->mask & IN_CREATE) && is_video_start_name(name)) {
                    if (!is_enabled()) {
                        dlog("[skip] disabled by prop/file\n");
                        continue;
                    }
                    begin_session(s, sc, looper, watch_dir, name);
                }
            } else if (s->st == ST_RECORDING) {
                if ((ev->mask & IN_DELETE) && strcmp(name, s->active_name) == 0) {
                    dlog("[abort] active file deleted: %s\n", name);
                    abort_session(s, sc);
                } else if ((ev->mask & IN_MOVED_FROM) && strcmp(name, s->active_name) == 0) {
                    s->move_cookie = ev->cookie;
                } else if (ev->mask & IN_MOVED_TO) {
                    bool match = (s->move_cookie != 0 && ev->cookie == s->move_cookie) ||
                                 (is_final_mp4_name(name) && strcmp(name, s->pred_mp4) == 0);
                    if (match && is_final_mp4_name(name)) {
                        finalize_session(s, sc, watch_dir, name);
                    }
                } else if ((ev->mask & IN_CLOSE_WRITE) && strcmp(name, s->active_name) == 0) {
                    char full[512];
                    struct stat st;
                    snprintf(full, sizeof(full), "%s/%s", watch_dir, name);
                    if (stat(full, &st) == 0 && st.st_size < 1024) {
                        s->zero_close_ms = now_ms();
                        dlog("[rec] ignoring premature 0B close on %s\n", name);
                    } else {
                        drain_sensors(s, sc);
                        sensor_stop(sc);
                        if (is_temp_name(name)) {
                            s->st = ST_WAIT_RENAME;
                            s->wait_rename_ms = now_ms();
                            dlog("[rec] sensors stopped, awaiting rename for %s\n", name);
                        } else {
                            finalize_session(s, sc, watch_dir, name);
                        }
                    }
                }
            } else if (s->st == ST_WAIT_RENAME) {
                if ((ev->mask & IN_DELETE) && strcmp(name, s->active_name) == 0) {
                    abort_session(s, sc);
                } else if ((ev->mask & IN_MOVED_FROM) && strcmp(name, s->active_name) == 0) {
                    s->move_cookie = ev->cookie;
                } else if (ev->mask & IN_MOVED_TO) {
                    bool match = (s->move_cookie != 0 && ev->cookie == s->move_cookie) ||
                                 (is_final_mp4_name(name) && strcmp(name, s->pred_mp4) == 0);
                    if (match && is_final_mp4_name(name)) {
                        finalize_session(s, sc, watch_dir, name);
                    }
                }
            }
        }
    }
}

int main(int argc, char **argv) {
    const char *watch_dir = WATCH_DIR_LOWER;
    int selftest_secs = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            g_verbose = true;
        } else if (strcmp(argv[i], "--dir") == 0 && i + 1 < argc) {
            watch_dir = argv[++i];
        } else if (strcmp(argv[i], "--selftest") == 0 && i + 1 < argc) {
            selftest_secs = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--check-mp4") == 0 && i + 1 < argc) {
            return check_mp4_cli(argv[++i]);
        }
    }

    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);
    signal(SIGPIPE, SIG_IGN);

    if (selftest_secs > 0)
        return run_selftest(selftest_secs);

    int lock_fd = open(LOCK_PATH, O_CREAT | O_RDWR, 0600);
    if (lock_fd >= 0) {
        if (flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
            dlog("[exit] another garnet_gyrolog instance is running\n");
            close(lock_fd);
            return 0;
        }
    }

    while (!g_stop) {
        struct stat st;
        if (stat(watch_dir, &st) == 0 && S_ISDIR(st.st_mode))
            break;
        sleep(2);
    }
    if (g_stop) return 0;

    sweep_stale_tmps("/data/local/tmp");
    sweep_stale_tmps(watch_dir);
    if (strcmp(watch_dir, WATCH_DIR_LOWER) == 0 && access(OUT_DIR_FUSE, W_OK | X_OK) == 0)
        sweep_stale_tmps(OUT_DIR_FUSE);

    int ifd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (ifd < 0) {
        perror("inotify_init1");
        return 1;
    }
    uint32_t mask = IN_CREATE | IN_CLOSE_WRITE | IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE;
    if (inotify_add_watch(ifd, watch_dir, mask) < 0) {
        perror("inotify_add_watch");
        close(ifd);
        return 1;
    }

    ALooper *looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    if (!looper) {
        fprintf(stderr, "ALooper_prepare failed\n");
        close(ifd);
        return 1;
    }
    ALooper_addFd(looper, ifd, LOOPER_ID_INOTIFY, ALOOPER_EVENT_INPUT, NULL, NULL);

    struct sensor_ctx sc = {0};
    struct session sess = {0};
    dlog("[init] watching %s (enabled=%d)\n", watch_dir, is_enabled());

    while (!g_stop) {
        int timeout = (sess.st == ST_IDLE) ? -1 : 250;
        int id = ALooper_pollOnce(timeout, NULL, NULL, NULL);

        if (id == LOOPER_ID_SENSOR && sess.st == ST_RECORDING) {
            drain_sensors(&sess, &sc);
        } else if (id == LOOPER_ID_INOTIFY) {
            handle_inotify(ifd, watch_dir, &sess, &sc, looper);
        } else if (id == ALOOPER_POLL_TIMEOUT) {
            int64_t tnow = now_ms();
            if (sess.st == ST_RECORDING) {
                if (sess.zero_close_ms != 0 && tnow - sess.zero_close_ms > 5000) {
                    char full[512];
                    struct stat st;
                    snprintf(full, sizeof(full), "%s/%s", watch_dir, sess.active_name);
                    if (stat(full, &st) != 0 || st.st_size < 1024) {
                        dlog("[abort] abandoned 0B file timeout: %s\n", sess.active_name);
                        abort_session(&sess, &sc);
                    } else {
                        sess.zero_close_ms = 0;
                    }
                }
            } else if (sess.st == ST_WAIT_RENAME && tnow - sess.wait_rename_ms > 2500) {
                char pred_path[512];
                struct stat st;
                snprintf(pred_path, sizeof(pred_path), "%s/%s", watch_dir, sess.pred_mp4);
                if (stat(pred_path, &st) == 0 && st.st_size >= 4096) {
                    finalize_session(&sess, &sc, watch_dir, sess.pred_mp4);
                } else {
                    dlog("[abort] rename timeout, no final mp4 for %s\n", sess.active_name);
                    abort_session(&sess, &sc);
                }
            }
        }
    }

    if (sess.st != ST_IDLE)
        abort_session(&sess, &sc);
    if (sc.queue && sc.mgr)
        ASensorManager_destroyEventQueue(sc.mgr, sc.queue);
    close(ifd);
    if (lock_fd >= 0) close(lock_fd);
    return 0;
}
