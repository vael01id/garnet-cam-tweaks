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

#define SAMPLE_PERIOD_US 5000 /* 200Hz */
#define INV_G            0.10197162129779283f /* 1 / 9.80665 */

#define LOOPER_ID_INOTIFY 1
#define LOOPER_ID_SENSOR  2

enum state {
    ST_IDLE = 0,
    ST_RECORDING = 1,
    ST_WAIT_RENAME = 2,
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

/* Strip leading ".pending-<digits>-", leading ".", and trailing ".tmp" */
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

    if (strncmp(clean, "VID_", 4) == 0 || strncmp(clean, "MOV_", 4) == 0 ||
        strncmp(clean, "PXL_", 4) == 0 || strncmp(clean, "VIDEO_", 6) == 0 ||
        ends_with_ci(name, ".mp4.tmp") || strncmp(name, ".pending-", 9) == 0)
        return true;

    return false;
}

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int32_t sbe32(const uint8_t *p) {
    return (int32_t)be32(p);
}

static uint64_t be64(const uint8_t *p) {
    return ((uint64_t)be32(p) << 32) | (uint64_t)be32(p + 4);
}

static bool read_box_hdr(int fd, uint64_t off, uint64_t limit,
                         uint32_t *type, uint64_t *box_sz, uint64_t *hdr_sz) {
    if (off + 8 > limit) return false;
    uint8_t b[16];
    if (pread(fd, b, 8, (off_t)off) != 8) return false;
    uint64_t sz = be32(b);
    *type = be32(b + 4);
    if (sz == 1) {
        if (off + 16 > limit || pread(fd, b + 8, 8, (off_t)(off + 8)) != 8)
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

/* O(1) ISO BMFF video track tkhd rotation reader: returns 0, 90, 180, 270, or -1 */
static int read_mp4_rotation(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < 64) {
        close(fd);
        return -1;
    }
    uint64_t fsz = (uint64_t)st.st_size;
    uint64_t off = 0;
    int rot = -1;

    while (off + 8 <= fsz) {
        uint32_t typ;
        uint64_t bsz, hsz;
        if (!read_box_hdr(fd, off, fsz, &typ, &bsz, &hsz)) break;
        if (typ == 0x6D6F6F76u) { /* 'moov' */
            uint64_t moov_end = off + bsz;
            uint64_t coff = off + hsz;
            while (coff + 8 <= moov_end) {
                uint32_t ctyp;
                uint64_t csz, chsz;
                if (!read_box_hdr(fd, coff, moov_end, &ctyp, &csz, &chsz)) break;
                if (ctyp == 0x7472616Bu) { /* 'trak' */
                    uint64_t trak_end = coff + csz;
                    uint64_t toff = coff + chsz;
                    while (toff + 8 <= trak_end) {
                        uint32_t ttyp;
                        uint64_t tsz, thsz;
                        if (!read_box_hdr(fd, toff, trak_end, &ttyp, &tsz, &thsz)) break;
                        if (ttyp == 0x746B6864u && tsz >= thsz + 84) { /* 'tkhd' */
                            uint8_t tk[100];
                            size_t rlen = tsz - thsz;
                            if (rlen > sizeof(tk)) rlen = sizeof(tk);
                            if (pread(fd, tk, rlen, (off_t)(toff + thsz)) == (ssize_t)rlen) {
                                uint8_t ver = tk[0];
                                size_t moff = (ver == 0) ? 40 : 52;
                                if (moff + 44 <= rlen) {
                                    uint32_t w = be32(tk + moff + 36) >> 16;
                                    uint32_t h = be32(tk + moff + 40) >> 16;
                                    if (w > 0 && h > 0) {
                                        int32_t a = sbe32(tk + moff + 0) >> 16;
                                        int32_t b = sbe32(tk + moff + 4) >> 16;
                                        int32_t c = sbe32(tk + moff + 12) >> 16;
                                        int32_t d = sbe32(tk + moff + 16) >> 16;
                                        if (a == 1 && b == 0 && c == 0 && d == 1) rot = 0;
                                        else if (a == 0 && b == 1 && c == -1 && d == 0) rot = 90;
                                        else if (a == -1 && b == 0 && c == 0 && d == -1) rot = 180;
                                        else if (a == 0 && b == -1 && c == 1 && d == 0) rot = 270;
                                        close(fd);
                                        return rot;
                                    }
                                }
                            }
                        }
                        toff += tsz;
                    }
                }
                coff += csz;
            }
            break;
        }
        off += bsz;
    }
    close(fd);
    return rot;
}

/* Map garnet rear camera MP4 tkhd rotation (sensor.orientation=90) to Gyroflow orientation */
static const char *orientation_for_rot(int rot, float ax, float ay, bool has_acc) {
    switch (rot) {
        case 0:   return "XYZ"; /* Natural landscape (top LEFT) */
        case 90:  return "YxZ"; /* Portrait upright (top UP) */
        case 180: return "xyZ"; /* Reverse landscape (top RIGHT) */
        case 270: return "yXZ"; /* Portrait upside-down (top DOWN) */
        default: break;
    }
    if (has_acc) {
        float abx = fabsf(ax), aby = fabsf(ay);
        if (abx >= 0.35f || aby >= 0.35f) {
            if (abx >= aby) return (ax >= 0.0f) ? "XYZ" : "xyZ";
            return (ay >= 0.0f) ? "YxZ" : "yXZ";
        }
    }
    return "XYZ";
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
        /* Self-heal once if SensorService restarted */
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
    long orient_off;
    long rows_off;
    time_t wall_ts;
    int64_t start_ms;
    int64_t zero_close_ms;
    int64_t wait_rename_ms;
    uint32_t move_cookie;
    int64_t t0_ns;
    int64_t last_gyro_ns;
    uint64_t samples;
    float last_ax, last_ay, last_az;
    float init_ax, init_ay;
    bool has_acc;
    bool has_init_acc;
    uint8_t pre_acc_skips;
};

static int write_gcsv_header(FILE *fp, const char *orient, time_t ts,
                             const char *video_name, long *orient_off_out) {
    if (fprintf(fp,
                "GYROFLOW IMU LOG\n"
                "version,1.3\n"
                "id,garnet_lsm6dso\n"
                "orientation,") < 0)
        return -1;
    fflush(fp);
    if (orient_off_out) *orient_off_out = ftell(fp);
    if (fprintf(fp,
                "%.3s\n"
                "note,Garnet Cam Tweaks 200Hz\n"
                "fwversion,v3.0\n"
                "timestamp,%lld\n"
                "vendor,Xiaomi_Garnet\n"
                "videofilename,%s\n"
                "lensprofile,Xiaomi/garnet\n"
                "tscale,0.000000001\n"
                "gscale,1.0\n"
                "ascale,1.0\n"
                "t,gx,gy,gz,ax,ay,az\n",
                orient, (long long)ts, video_name) < 0)
        return -1;
    return 0;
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

    /* Prefer FUSE /sdcard/DCIM/Camera so MediaProvider sets exact UID/SELinux/cache */
    if (strcmp(watch_dir, WATCH_DIR_LOWER) == 0 && access(OUT_DIR_FUSE, W_OK | X_OK) == 0) {
        snprintf(s->out_dir, sizeof(s->out_dir), "%s", OUT_DIR_FUSE);
        s->using_fuse = true;
    } else {
        snprintf(s->out_dir, sizeof(s->out_dir), "%s", watch_dir);
        s->using_fuse = false;
    }

    snprintf(s->tmp_path, sizeof(s->tmp_path), "%s/.garnet_gyrolog_%d.tmp",
             s->out_dir, (int)getpid());
    int fd = open(s->tmp_path, O_RDWR | O_CREAT | O_TRUNC, 0660);
    if (fd < 0 && s->using_fuse) {
        snprintf(s->out_dir, sizeof(s->out_dir), "%s", watch_dir);
        s->using_fuse = false;
        snprintf(s->tmp_path, sizeof(s->tmp_path), "%s/.garnet_gyrolog_%d.tmp",
                 s->out_dir, (int)getpid());
        fd = open(s->tmp_path, O_RDWR | O_CREAT | O_TRUNC, 0660);
    }
    if (fd < 0) {
        dlog("[err] open(%s): %s\n", s->tmp_path, strerror(errno));
        s->tmp_path[0] = '\0';
        return false;
    }
    s->fp = fdopen(fd, "w+");
    if (!s->fp) {
        close(fd);
        unlink(s->tmp_path);
        s->tmp_path[0] = '\0';
        return false;
    }
    setvbuf(s->fp, s->io_buf, _IOFBF, sizeof(s->io_buf));

    if (write_gcsv_header(s->fp, "XYZ", s->wall_ts, s->pred_mp4, &s->orient_off) != 0) {
        abort_session(s, sc);
        return false;
    }
    fflush(s->fp);
    s->rows_off = ftell(s->fp);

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
                s->last_ax = ev[i].data[0] * INV_G;
                s->last_ay = ev[i].data[1] * INV_G;
                s->last_az = ev[i].data[2] * INV_G;
                s->has_acc = true;
                if (!s->has_init_acc) {
                    s->init_ax = s->last_ax;
                    s->init_ay = s->last_ay;
                    s->has_init_acc = true;
                }
            } else if (t == sc->gyro_type) {
                if (!s->has_acc && sc->accel && s->pre_acc_skips < 4) {
                    s->pre_acc_skips++;
                    continue;
                }
                int64_t ts = ev[i].timestamp;
                if (s->samples > 0 && ts <= s->last_gyro_ns)
                    continue;
                if (s->samples == 0)
                    s->t0_ns = ts;
                s->last_gyro_ns = ts;
                int64_t t_rel = ts - s->t0_ns;
                float gx = ev[i].data[0];
                float gy = ev[i].data[1];
                float gz = ev[i].data[2];
                fprintf(s->fp, "%" PRId64 ",%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",
                        t_rel, gx, gy, gz, s->last_ax, s->last_ay, s->last_az);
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

    char mp4_path[512];
    snprintf(mp4_path, sizeof(mp4_path), "%s/%s", watch_dir, final_mp4);
    struct stat mp4_st;
    if (stat(mp4_path, &mp4_st) != 0 || !S_ISREG(mp4_st.st_mode) || mp4_st.st_size < 4096) {
        dlog("[skip] missing/empty mp4 (%s), avoiding orphan .gcsv\n", final_mp4);
        abort_session(s, sc);
        return;
    }
    int rot = read_mp4_rotation(mp4_path);
    const char *orient = orientation_for_rot(rot, s->init_ax, s->init_ay, s->has_init_acc);

    /* Final .gcsv path matching exact basename of final_mp4 */
    char base[256];
    snprintf(base, sizeof(base), "%s", final_mp4);
    char *dot = strrchr(base, '.');
    if (dot) *dot = '\0';
    char final_gcsv[512];
    snprintf(final_gcsv, sizeof(final_gcsv), "%s/%s.gcsv", s->out_dir, base);

    fflush(s->fp);
    int fd = fileno(s->fp);

    if (strcmp(final_mp4, s->pred_mp4) == 0 && s->orient_off > 0) {
        /* Exact fast path: patch 3-byte orientation in-place */
        (void)pwrite(fd, orient, 3, (off_t)s->orient_off);
        fsync(fd);
        fclose(s->fp);
        s->fp = NULL;
    } else {
        /* Final filename differed from predicted name: rewrite clean header + stream rows */
        char rw_path[512];
        snprintf(rw_path, sizeof(rw_path), "%s/.garnet_gyrolog_rw_%d.tmp",
                 s->out_dir, (int)getpid());
        int rfd = open(rw_path, O_WRONLY | O_CREAT | O_TRUNC, 0660);
        if (rfd >= 0) {
            FILE *rfp = fdopen(rfd, "w");
            if (rfp) {
                char rbuf[16384];
                setvbuf(rfp, rbuf, _IOFBF, sizeof(rbuf));
                write_gcsv_header(rfp, orient, s->wall_ts, final_mp4, NULL);
                fseek(s->fp, s->rows_off, SEEK_SET);
                char cp[16384];
                size_t n;
                while ((n = fread(cp, 1, sizeof(cp), s->fp)) > 0)
                    fwrite(cp, 1, n, rfp);
                fflush(rfp);
                fsync(fileno(rfp));
                fclose(rfp);
                fclose(s->fp);
                s->fp = NULL;
                unlink(s->tmp_path);
                snprintf(s->tmp_path, sizeof(s->tmp_path), "%s", rw_path);
            } else {
                close(rfd);
                unlink(rw_path);
                fclose(s->fp);
                s->fp = NULL;
            }
        } else {
            (void)pwrite(fd, orient, 3, (off_t)s->orient_off);
            fsync(fd);
            fclose(s->fp);
            s->fp = NULL;
        }
    }

    if (rename(s->tmp_path, final_gcsv) != 0) {
        dlog("[err] rename(%s -> %s): %s\n", s->tmp_path, final_gcsv, strerror(errno));
        unlink(s->tmp_path);
    } else {
        if (!s->using_fuse)
            match_dir_attrs(final_gcsv, watch_dir);
        double dur_s = (s->samples > 1) ? (double)(s->last_gyro_ns - s->t0_ns) * 1e-9 : 0.0;
        double hz = (dur_s > 0.0) ? (double)(s->samples - 1) / dur_s : 0.0;
        dlog("[done] %s (%" PRIu64 " samples, %.2fs, %.1fHz, rot=%d, orient=%s)\n",
             final_gcsv, s->samples, dur_s, hz, rot, orient);
    }

    s->tmp_path[0] = '\0';
    s->active_name[0] = '\0';
    s->move_cookie = 0;
    s->st = ST_IDLE;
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
                        sum_ax += ev[i].data[0] * INV_G;
                        sum_ay += ev[i].data[1] * INV_G;
                        sum_az += ev[i].data[2] * INV_G;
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
        printf("MEAN_ACCEL_G=(%.6f, %.6f, %.6f)\n",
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
                        /* Empty file created by MediaStore.insert() before MediaRecorder opens it */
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
            int rot = read_mp4_rotation(argv[++i]);
            printf("rot=%d orient=%s\n", rot, orientation_for_rot(rot, 0, 0, false));
            return 0;
        }
    }

    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);
    signal(SIGPIPE, SIG_IGN);

    if (selftest_secs > 0)
        return run_selftest(selftest_secs);

    /* Single-instance lock */
    int lock_fd = open(LOCK_PATH, O_CREAT | O_RDWR, 0600);
    if (lock_fd >= 0) {
        if (flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
            dlog("[exit] another garnet_gyrolog instance is running\n");
            close(lock_fd);
            return 0;
        }
    }

    /* Wait cleanly for FBE unlock / DCIM/Camera directory availability */
    while (!g_stop) {
        struct stat st;
        if (stat(watch_dir, &st) == 0 && S_ISDIR(st.st_mode))
            break;
        sleep(2);
    }
    if (g_stop) return 0;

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
        /* 0% CPU infinite block when IDLE; 250ms watchdog when RECORDING or WAIT_RENAME */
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
                        sess.zero_close_ms = 0; /* File grew! Clear premature-close timer */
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
