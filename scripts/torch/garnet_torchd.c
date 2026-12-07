#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_PORT      27419
#define LOCK_PATH         "/data/local/tmp/.garnet_torchd.lock"
#define REL_TORCH0        "/sys/class/leds/led:torch_0/brightness"
#define REL_TORCH1        "/sys/class/leds/led:torch_1/brightness"
#define REL_TORCH0_TRIG   "/sys/class/leds/led:torch_0/trigger"
#define REL_TORCH1_TRIG   "/sys/class/leds/led:torch_1/trigger"
#define REL_SWITCH2       "/sys/class/leds/led:switch_2/brightness"
#define REL_SWITCH2_TRIG  "/sys/class/leds/led:switch_2/trigger"
#define REL_SWITCH1       "/sys/class/leds/led:switch_1/brightness"
#define REL_SWITCH0       "/sys/class/leds/led:switch_0/brightness"
#define REL_SWITCH0_TRIG  "/sys/class/leds/led:switch_0/trigger"
#define REL_THERM_FMT     "/sys/class/thermal/thermal_zone%d/%s"

#define QS_MIN_MA         10
#define QS_MAX_MA         250
#define VID_LOW_MA        70
#define VID_MED_MA        130
#define VID_HIGH_MA       200

/* Smooth logarithmic fade/easing parameters (32ms cadence = ~31fps, 0 PMIC faults) */
#define RAMP_STEP_MS      32LL
#define RAMP_MIN_GAP_MS   28LL
#define RAMP_STEPS_ON     7     /* ~224ms fade-in from 10 mA */
#define RAMP_STEPS_OFF    6     /* ~192ms fade-out to 0 */
#define RAMP_STEPS_JUMP   6     /* ~192ms smooth glide on large tap jumps */

/* Thermal guard thresholds (millidegrees C) with 3 C hysteresis */
#define THERM_L1_ENTER    55000 /* >= 55 C -> cap 130 mA */
#define THERM_L1_EXIT     52000
#define THERM_L2_ENTER    62000 /* >= 62 C -> cap 70 mA  */
#define THERM_L2_EXIT     59000
#define THERM_SHUTOFF     70000 /* >= 70 C -> emergency OFF */
#define THERM_LOCK_CLEAR  60000 /* allow restart below 60 C */
#define THERM_COOLDOWN_MS 30000LL

#define POLL_ACTIVE_MS    2000
#define POLL_VID_WAIT_MS  100
#define POLL_VID_SETTLE   400
#define VID_ARM_TIMEOUT   1500LL
#define QS_AUTO_OFF_MS    (15LL * 60LL * 1000LL) /* 15 min max continuous QS */

enum torch_mode {
    MODE_IDLE = 0,
    MODE_QS = 1,
    MODE_VIDEO = 2,
};

struct daemon_ctx {
    char p_torch0[256];
    char p_torch1[256];
    char p_torch0_trig[256];
    char p_torch1_trig[256];
    char p_switch[256];       /* Primary/CamX switch (switch_2 on garnet, fallback switch_0) */
    char p_switch_trig[256];
    const char *switch_trig_val;
    char p_qs_sw0[256];       /* Staggered dual-LED QS switch 0 (switch_0) */
    char p_qs_sw1[256];       /* Staggered dual-LED QS switch 1 (switch_1) */
    bool has_dual_qs_sw;
    char p_therm[256];
    const char *sysfs_root;

    enum torch_mode mode;
    int target_ma;
    int applied_ma;
    int therm_lvl;          /* 0=normal, 1=cap130, 2=cap70, 3=shutoff */
    int last_temp_mc;       /* -1 if unavailable */
    bool vid_latched;
    bool vid_settle_done;
    int64_t mode_start_ms;
    int64_t vid_latch_ms;
    int64_t cooldown_until_ms;
    int64_t last_tick_ms;
    int64_t last_hw_ms;

    /* Non-blocking logarithmic fade/easing ramp state (MODE_QS) */
    bool ramp_active;
    bool ramp_to_off;
    int ramp_start_ma;
    int ramp_goal_ma;
    int ramp_step;
    int ramp_total_steps;
    int64_t ramp_next_ms;

    /* Token-bucket rate limiter (60 cmds/sec, burst 24) */
    int64_t rl_last_ms;
    int rl_tokens;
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

static bool read_sysfs_str(const char *path, char *buf, size_t bufsz) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    ssize_t n;
    do {
        n = read(fd, buf, bufsz - 1);
    } while (n < 0 && errno == EINTR);
    close(fd);
    if (n <= 0) return false;
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' '))
        buf[--n] = '\0';
    return true;
}

static bool read_sysfs_int(const char *path, int *out) {
    char buf[32];
    if (!read_sysfs_str(path, buf, sizeof(buf))) return false;
    char *end = NULL;
    long v = strtol(buf, &end, 10);
    if (end == buf) return false;
    *out = (int)v;
    return true;
}

static bool write_sysfs_str(const char *path, const char *val) {
    if (!path || !path[0] || !val) return false;
    size_t len = strlen(val);
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    ssize_t n;
    do {
        n = write(fd, val, len);
    } while (n < 0 && errno == EINTR);
    close(fd);
    return n == (ssize_t)len;
}

static bool write_sysfs_int(const char *path, int val) {
    char buf[24];
    int len = snprintf(buf, sizeof(buf), "%d\n", val);
    if (len <= 0 || (size_t)len >= sizeof(buf)) return false;
    return write_sysfs_str(path, buf);
}

/* Linux led-class.c calls led_trigger_remove() whenever brightness=0 is written from
 * userspace, detaching QTI CAM-FLASH kernel triggers and breaking stock Flashlight &
 * MiuiCam Video Torch until reboot. Re-bind triggers whenever switch is 0. */
static void restore_led_triggers(const struct daemon_ctx *ctx) {
    write_sysfs_str(ctx->p_torch0_trig, "torch0_trigger\n");
    write_sysfs_str(ctx->p_torch1_trig, "torch1_trigger\n");
    write_sysfs_str(ctx->p_switch_trig, ctx->switch_trig_val);
}

static void discover_therm_zone(struct daemon_ctx *ctx) {
    ctx->p_therm[0] = '\0';
    char type_path[256];
    char type_buf[64];
    for (int i = 0; i < 128; i++) {
        snprintf(type_path, sizeof(type_path), "%s" REL_THERM_FMT, ctx->sysfs_root, i, "type");
        if (!read_sysfs_str(type_path, type_buf, sizeof(type_buf))) continue;
        if (strcmp(type_buf, "flash_therm") == 0) {
            snprintf(ctx->p_therm, sizeof(ctx->p_therm), "%s" REL_THERM_FMT, ctx->sysfs_root, i, "temp");
            dlog("[therm] found flash_therm at %s\n", ctx->p_therm);
            return;
        }
    }
    dlog("[therm] flash_therm zone not found under %s\n", ctx->sysfs_root);
}

static int read_flash_temp_mc(struct daemon_ctx *ctx) {
    if (!ctx->p_therm[0]) discover_therm_zone(ctx);
    if (!ctx->p_therm[0]) {
        ctx->last_temp_mc = -1;
        return -1;
    }
    int temp = -1;
    if (!read_sysfs_int(ctx->p_therm, &temp)) {
        ctx->last_temp_mc = -1;
        return -1;
    }
    ctx->last_temp_mc = temp;
    return temp;
}

static int hw_is_cam_switch_on(const struct daemon_ctx *ctx) {
    int sw = 0;
    if (!read_sysfs_int(ctx->p_switch, &sw)) return 0;
    return sw > 0 ? 1 : 0;
}

static int hw_is_qs_switch_on(const struct daemon_ctx *ctx) {
    if (!ctx->has_dual_qs_sw) return hw_is_cam_switch_on(ctx);
    int s0 = 0, s1 = 0;
    read_sysfs_int(ctx->p_qs_sw0, &s0);
    read_sysfs_int(ctx->p_qs_sw1, &s1);
    return (s0 > 0 || s1 > 0) ? 1 : 0;
}

static int hw_is_switch_on(const struct daemon_ctx *ctx) {
    if (ctx->mode == MODE_QS) return hw_is_qs_switch_on(ctx);
    if (ctx->mode == MODE_VIDEO) return hw_is_cam_switch_on(ctx);
    return (hw_is_qs_switch_on(ctx) || hw_is_cam_switch_on(ctx)) ? 1 : 0;
}

static int hw_read_torch_ma(const struct daemon_ctx *ctx) {
    int t0 = 0;
    if (!read_sysfs_int(ctx->p_torch0, &t0)) return 0;
    return t0;
}

/* QTI leds-qpnp-flash-v2 OFF sequence: turn off all switches -> clear torch_{0,1} -> restore kernel triggers. */
static void hw_torch_off(struct daemon_ctx *ctx) {
    if (ctx->has_dual_qs_sw) {
        write_sysfs_int(ctx->p_qs_sw0, 0);
        write_sysfs_int(ctx->p_qs_sw1, 0);
    }
    if (hw_is_cam_switch_on(ctx)) {
        write_sysfs_int(ctx->p_switch, 0);
    }
    write_sysfs_int(ctx->p_torch0, 0);
    write_sysfs_int(ctx->p_torch1, 0);
    restore_led_triggers(ctx);
    ctx->applied_ma = 0;
    dlog("[hw] OFF (triggers restored)\n");
}

/* Zero-blackout staggered dual-switch QS apply:
 * Keeps active_switches >= 1 at every instant (switch_0 = LED0, switch_1 = LED1) so
 * PM6150L FLASH_LED_EN_CTL (0xD346) & boost never shut down -> real-time live dimming
 * and smooth 10..250 mA logarithmic fade/easing with 0 flicker and 0 PMIC IRQ faults. */
static bool hw_qs_apply(struct daemon_ctx *ctx, int ma) {
    if (ma <= 0) {
        hw_torch_off(ctx);
        ctx->last_hw_ms = now_ms();
        return true;
    }
    if (ma < QS_MIN_MA) ma = QS_MIN_MA;
    if (ma > QS_MAX_MA) ma = QS_MAX_MA;
    bool qs_on = hw_is_qs_switch_on(ctx) != 0;
    if (qs_on && ctx->applied_ma == ma && hw_read_torch_ma(ctx) == ma) {
        return true;
    }
    /* Never overlap switch_2 with switch_0+switch_1 (avoids PMIC open/short IRQ). */
    if (hw_is_cam_switch_on(ctx)) {
        write_sysfs_int(ctx->p_switch, 0);
        write_sysfs_str(ctx->p_switch_trig, ctx->switch_trig_val);
    }
    if (qs_on) {
        /* Staggered ping-pong update: LED1 stays lit while LED0 latches, 2ms settle, then LED1. */
        write_sysfs_int(ctx->p_qs_sw0, 0);
        bool ok0 = write_sysfs_int(ctx->p_torch0, ma);
        bool oks0 = write_sysfs_int(ctx->p_qs_sw0, 1);
        usleep(2000);
        write_sysfs_int(ctx->p_qs_sw1, 0);
        bool ok1 = write_sysfs_int(ctx->p_torch1, ma);
        bool oks1 = write_sysfs_int(ctx->p_qs_sw1, 1);
        if (ok0 && ok1 && oks0 && oks1) {
            ctx->applied_ma = ma;
            ctx->last_hw_ms = now_ms();
            dlog("[hw] QS LIVE %d mA/LED (staggered)\n", ma);
            return true;
        }
        return false;
    }
    restore_led_triggers(ctx);
    bool ok0 = write_sysfs_int(ctx->p_torch0, ma);
    bool ok1 = write_sysfs_int(ctx->p_torch1, ma);
    bool oks0 = write_sysfs_int(ctx->p_qs_sw0, 1);
    usleep(2000);
    bool oks1 = write_sysfs_int(ctx->p_qs_sw1, 1);
    if (ok0 && ok1 && oks0 && oks1) {
        ctx->applied_ma = ma;
        ctx->last_hw_ms = now_ms();
        dlog("[hw] QS ON %d mA/LED (dual-switch)\n", ma);
        return true;
    }
    dlog("[hw] ERR qs write failed ok0=%d ok1=%d s0=%d s1=%d\n", ok0, ok1, oks0, oks1);
    return false;
}

/* QTI leds-qti-flash ON/update sequence (dispatches staggered dual-switch for MODE_QS,
 * single switch_2 for MODE_VIDEO to stay synced with CamX switch2_trigger). */
static bool hw_torch_apply(struct daemon_ctx *ctx, int ma) {
    if (ma <= 0) {
        hw_torch_off(ctx);
        return true;
    }
    if (ctx->mode == MODE_QS && ctx->has_dual_qs_sw) {
        return hw_qs_apply(ctx, ma);
    }
    if (ma > QS_MAX_MA) ma = QS_MAX_MA;
    bool was_on = hw_is_cam_switch_on(ctx) != 0;
    if (was_on && ctx->applied_ma == ma && hw_read_torch_ma(ctx) == ma) {
        return true;
    }
    if (was_on) {
        write_sysfs_int(ctx->p_switch, 0);
        write_sysfs_str(ctx->p_switch_trig, ctx->switch_trig_val);
    } else {
        restore_led_triggers(ctx);
    }
    bool ok0 = write_sysfs_int(ctx->p_torch0, ma);
    bool ok1 = write_sysfs_int(ctx->p_torch1, ma);
    bool oksw = write_sysfs_int(ctx->p_switch, 1);
    if (ok0 && ok1 && oksw) {
        ctx->applied_ma = ma;
        dlog("[hw] SET %d mA/LED (was_on=%d)\n", ma, was_on ? 1 : 0);
        return true;
    }
    dlog("[hw] ERR write failed ok0=%d ok1=%d sw=%d\n", ok0, ok1, oksw);
    return false;
}

static int update_thermal_level(struct daemon_ctx *ctx, int64_t tnow) {
    int temp = read_flash_temp_mc(ctx);
    if (temp < 0) return ctx->therm_lvl;

    if (temp >= THERM_SHUTOFF) {
        ctx->therm_lvl = 3;
        ctx->cooldown_until_ms = tnow + THERM_COOLDOWN_MS;
        return 3;
    }
    if (ctx->therm_lvl == 3) {
        if (tnow >= ctx->cooldown_until_ms && temp <= THERM_LOCK_CLEAR) {
            ctx->therm_lvl = (temp >= THERM_L1_ENTER) ? 1 : 0;
        }
        return ctx->therm_lvl;
    }
    if (temp >= THERM_L2_ENTER) {
        ctx->therm_lvl = 2;
    } else if (ctx->therm_lvl == 2) {
        if (temp <= THERM_L2_EXIT) ctx->therm_lvl = 1;
    } else if (temp >= THERM_L1_ENTER) {
        ctx->therm_lvl = 1;
    } else if (ctx->therm_lvl == 1) {
        if (temp <= THERM_L1_EXIT) ctx->therm_lvl = 0;
    } else {
        ctx->therm_lvl = 0;
    }
    return ctx->therm_lvl;
}

static int compute_effective_ma(int target_ma, int therm_lvl) {
    if (target_ma <= 0 || therm_lvl >= 3) return 0;
    int cap = QS_MAX_MA;
    if (therm_lvl == 2) cap = VID_LOW_MA;       /* 70 mA */
    else if (therm_lvl == 1) cap = VID_MED_MA;  /* 130 mA */
    return (target_ma > cap) ? cap : target_ma;
}

static int clamp_qs_ma(int ma) {
    if (ma < QS_MIN_MA) return QS_MIN_MA;
    if (ma > QS_MAX_MA) return QS_MAX_MA;
    return ma;
}

static int snap_vid_ma(int ma) {
    if (ma < 100) return VID_LOW_MA;   /* 70 mA */
    if (ma < 165) return VID_MED_MA;   /* 130 mA */
    return VID_HIGH_MA;                /* 200 mA */
}

static const char *mode_name(enum torch_mode m) {
    switch (m) {
        case MODE_QS: return "QS";
        case MODE_VIDEO: return "VID";
        default: return "IDLE";
    }
}

static void cancel_ramp(struct daemon_ctx *ctx) {
    ctx->ramp_active = false;
    ctx->ramp_to_off = false;
    ctx->ramp_step = 0;
    ctx->ramp_total_steps = 0;
    ctx->ramp_next_ms = 0;
}

/* Pure-C logarithmic smoothstep interpolation: start * (goal / start)^(smoothstep(t)).
 * Zero -lm dependency; exact to <0.5 mA across 10..250 mA. */
static int log_lerp_ma(int start_ma, int goal_ma, float t) {
    if (t <= 0.0f) return start_ma;
    if (t >= 1.0f) return goal_ma;
    if (start_ma < QS_MIN_MA) start_ma = QS_MIN_MA;
    if (goal_ma < QS_MIN_MA) goal_ma = QS_MIN_MA;
    float e = t * t * (3.0f - 2.0f * t);
    double base = (double)goal_ma / (double)start_ma;
    double acc = 1.0;
    int bits = (int)(e * 1024.0f + 0.5f);
    for (int b = 9; b >= 0; b--) {
        double x = (base > 1.0) ? base : 1.0;
        for (int k = 0; k < 6; k++) x = 0.5 * (x + base / x);
        base = x;
        if (bits & (1 << b)) acc *= base;
    }
    int v = (int)((double)start_ma * acc + 0.5);
    if (v < QS_MIN_MA) return QS_MIN_MA;
    if (v > QS_MAX_MA) return QS_MAX_MA;
    return v;
}

static void start_ramp(struct daemon_ctx *ctx, int start_ma, int goal_ma,
                       int total_steps, bool to_off, int64_t tnow) {
    ctx->ramp_active = true;
    ctx->ramp_to_off = to_off;
    ctx->ramp_start_ma = (start_ma < QS_MIN_MA) ? QS_MIN_MA : start_ma;
    ctx->ramp_goal_ma = (goal_ma < QS_MIN_MA) ? QS_MIN_MA : goal_ma;
    ctx->ramp_step = 1;
    ctx->ramp_total_steps = (total_steps < 1) ? 1 : total_steps;
    int64_t earliest = ctx->last_hw_ms + RAMP_STEP_MS;
    ctx->ramp_next_ms = (earliest > tnow) ? earliest : (tnow + RAMP_STEP_MS);
}

static bool is_large_jump(int from_ma, int to_ma) {
    if (from_ma <= 0 || to_ma <= 0) return false;
    int diff = (to_ma > from_ma) ? (to_ma - from_ma) : (from_ma - to_ma);
    if (diff < 35) return false;
    int hi = (to_ma > from_ma) ? to_ma : from_ma;
    int lo = (to_ma > from_ma) ? from_ma : to_ma;
    return (hi * 10) >= (lo * 15); /* >= 1.5x brightness jump */
}

static void enter_idle(struct daemon_ctx *ctx, bool turn_hw_off) {
    cancel_ramp(ctx);
    if (turn_hw_off) hw_torch_off(ctx);
    ctx->mode = MODE_IDLE;
    ctx->target_ma = 0;
    ctx->applied_ma = 0;
    ctx->vid_latched = false;
    ctx->vid_settle_done = false;
    ctx->mode_start_ms = 0;
    ctx->vid_latch_ms = 0;
}

static void step_ramp(struct daemon_ctx *ctx, int64_t tnow) {
    if (!ctx->ramp_active || ctx->mode != MODE_QS) {
        cancel_ramp(ctx);
        return;
    }
    if (tnow < ctx->ramp_next_ms) return;

    if (ctx->ramp_to_off) {
        if (ctx->ramp_step >= ctx->ramp_total_steps) {
            enter_idle(ctx, true);
            return;
        }
        float frac = (float)ctx->ramp_step / (float)ctx->ramp_total_steps;
        int ma = log_lerp_ma(ctx->ramp_start_ma, QS_MIN_MA, frac);
        hw_torch_apply(ctx, ma);
        ctx->ramp_step++;
        ctx->ramp_next_ms = tnow + RAMP_STEP_MS;
        return;
    }

    int eff_goal = compute_effective_ma(ctx->ramp_goal_ma, ctx->therm_lvl);
    if (eff_goal <= 0) {
        enter_idle(ctx, true);
        return;
    }
    float frac = (float)ctx->ramp_step / (float)ctx->ramp_total_steps;
    int ma = (ctx->ramp_step >= ctx->ramp_total_steps)
            ? eff_goal
            : log_lerp_ma(ctx->ramp_start_ma, eff_goal, frac);
    hw_torch_apply(ctx, ma);
    if (ctx->ramp_step >= ctx->ramp_total_steps) {
        cancel_ramp(ctx);
    } else {
        ctx->ramp_step++;
        ctx->ramp_next_ms = tnow + RAMP_STEP_MS;
    }
}

static bool check_rate_limit(struct daemon_ctx *ctx, int64_t tnow) {
    if (ctx->rl_last_ms == 0) {
        ctx->rl_last_ms = tnow;
        ctx->rl_tokens = 24;
    } else if (tnow > ctx->rl_last_ms) {
        int64_t add = ((tnow - ctx->rl_last_ms) * 60LL) / 1000LL;
        if (add > 0) {
            ctx->rl_tokens += (int)add;
            if (ctx->rl_tokens > 24) ctx->rl_tokens = 24;
            ctx->rl_last_ms = tnow;
        }
    }
    if (ctx->rl_tokens <= 0) return false;
    ctx->rl_tokens--;
    return true;
}

static void handle_tick(struct daemon_ctx *ctx) {
    if (ctx->mode == MODE_IDLE) return;
    int64_t tnow = now_ms();
    int tlvl = update_thermal_level(ctx, tnow);

    if (tlvl >= 3) {
        dlog("[therm] EMERGENCY SHUTOFF temp=%d mC\n", ctx->last_temp_mc);
        enter_idle(ctx, true);
        return;
    }

    if (ctx->mode == MODE_QS) {
        if (tnow - ctx->mode_start_ms >= QS_AUTO_OFF_MS) {
            dlog("[qs] 15m auto-off safety timer reached\n");
            enter_idle(ctx, true);
            return;
        }
        if (!hw_is_switch_on(ctx)) {
            dlog("[qs] external switch_0=0 detected, returning to IDLE\n");
            enter_idle(ctx, false);
            return;
        }
        int eff = compute_effective_ma(ctx->target_ma, tlvl);
        if (eff != ctx->applied_ma) {
            hw_torch_apply(ctx, eff);
        }
    } else if (ctx->mode == MODE_VIDEO) {
        int sw = hw_is_switch_on(ctx);
        int eff = compute_effective_ma(ctx->target_ma, tlvl);
        if (!ctx->vid_latched) {
            if (sw) {
                ctx->vid_latched = true;
                ctx->vid_latch_ms = tnow;
                ctx->vid_settle_done = false;
                hw_torch_apply(ctx, eff);
            } else if (tnow - ctx->mode_start_ms >= VID_ARM_TIMEOUT) {
                dlog("[vid] arm timeout (switch_0 stayed 0), returning to IDLE\n");
                enter_idle(ctx, false);
            }
        } else {
            if (!sw) {
                dlog("[vid] CamX turned switch_0=0, returning to IDLE\n");
                enter_idle(ctx, false);
                return;
            }
            int hw_ma = hw_read_torch_ma(ctx);
            if (!ctx->vid_settle_done) {
                /* One-shot post-latch settle check (~400ms) in case CamX wrote 160mA after switch_0=1. */
                if (tnow - ctx->vid_latch_ms >= POLL_VID_SETTLE) {
                    if (hw_ma != eff) {
                        hw_torch_apply(ctx, eff);
                    }
                    ctx->vid_settle_done = true;
                }
                return;
            }
            /* Steady-state video: NEVER ping-pong with CamX RunFlashTorchCheckThread!
             * Only apply when our own thermal guard steps down (eff < hw_ma), or steps back up
             * after WE derated (hw_ma == applied_ma < eff). If CamX lowered current on its own
             * thermal thread, track hw_ma cleanly without pulsing switch_0=0 mid-recording. */
            if (hw_ma > 0 && hw_ma != ctx->applied_ma) {
                ctx->applied_ma = hw_ma;
                if (eff < hw_ma) {
                    hw_torch_apply(ctx, eff);
                }
            } else if (eff != ctx->applied_ma) {
                hw_torch_apply(ctx, eff);
            }
        }
    }
}

static void handle_client(struct daemon_ctx *ctx, int cfd) {
    struct timeval tv = { .tv_sec = 0, .tv_usec = 250000 };
    setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    char req[128];
    size_t total = 0;
    while (total + 1 < sizeof(req)) {
        ssize_t n = read(cfd, req + total, sizeof(req) - 1 - total);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        total += (size_t)n;
        if (memchr(req, '\n', total) != NULL) break;
    }
    req[total] = '\0';
    while (total > 0 && (req[total - 1] == '\n' || req[total - 1] == '\r' || req[total - 1] == ' '))
        req[--total] = '\0';

    int64_t tnow = now_ms();
    char resp[160];
    int rlen = 0;

    if (!check_rate_limit(ctx, tnow)) {
        rlen = snprintf(resp, sizeof(resp), "ERR RATELIMIT\n");
        goto send_resp;
    }

    char magic[16] = {0}, cmd[16] = {0};
    int arg = 0;
    int ntok = sscanf(req, "%15s %15s %d", magic, cmd, &arg);
    if (ntok < 2 || strcmp(magic, "GTORCH1") != 0) {
        rlen = snprintf(resp, sizeof(resp), "ERR PROTO\n");
        goto send_resp;
    }

    if (strcmp(cmd, "PING") == 0) {
        rlen = snprintf(resp, sizeof(resp), "OK PONG\n");
    } else if (strcmp(cmd, "STATUS") == 0) {
        int tlvl = update_thermal_level(ctx, tnow);
        if (ctx->ramp_active && ctx->ramp_to_off) {
            rlen = snprintf(resp, sizeof(resp), "OK IDLE 0 0 0 %d %d\n",
                            ctx->last_temp_mc, tlvl);
            goto send_resp;
        }
        int sw = hw_is_switch_on(ctx);
        if (ctx->mode == MODE_QS && !sw) enter_idle(ctx, false);
        else if (ctx->mode == MODE_VIDEO && ctx->vid_latched && !sw) enter_idle(ctx, false);
        int cur_ma = sw ? (ctx->ramp_active ? ctx->ramp_goal_ma : hw_read_torch_ma(ctx)) : 0;
        rlen = snprintf(resp, sizeof(resp), "OK %s %d %d %d %d %d\n",
                        mode_name(ctx->mode), sw, cur_ma, ctx->target_ma,
                        ctx->last_temp_mc, tlvl);
    } else if (strcmp(cmd, "QS_SET") == 0 && ntok >= 3) {
        if (arg <= 0) {
            int tlvl = update_thermal_level(ctx, tnow);
            if (ctx->mode == MODE_QS && ctx->has_dual_qs_sw && hw_is_qs_switch_on(ctx)
                    && ctx->applied_ma > QS_MIN_MA + 5 && !ctx->ramp_to_off) {
                start_ramp(ctx, ctx->applied_ma, QS_MIN_MA, RAMP_STEPS_OFF, true, tnow);
            } else {
                enter_idle(ctx, true);
            }
            rlen = snprintf(resp, sizeof(resp), "OK IDLE 0 0 0 %d %d\n",
                            ctx->last_temp_mc, tlvl);
        } else {
            int tlvl = update_thermal_level(ctx, tnow);
            if (tlvl >= 3) {
                enter_idle(ctx, true);
                rlen = snprintf(resp, sizeof(resp), "ERR THERMAL %d\n", ctx->last_temp_mc);
            } else {
                int clamped = clamp_qs_ma(arg);
                int eff = compute_effective_ma(clamped, tlvl);
                bool was_qs_on = (ctx->mode == MODE_QS) && hw_is_switch_on(ctx);
                if (ctx->mode != MODE_QS) ctx->mode_start_ms = tnow;
                ctx->mode = MODE_QS;
                ctx->target_ma = clamped;
                ctx->vid_latched = false;
                ctx->vid_settle_done = false;
                cancel_ramp(ctx);

                bool ok = true;
                if (!was_qs_on && ctx->has_dual_qs_sw && eff > QS_MIN_MA + 5) {
                    /* Smooth fade-in from 10 mA -> eff (~224ms, 7 log steps) */
                    ok = hw_torch_apply(ctx, QS_MIN_MA);
                    if (ok) start_ramp(ctx, QS_MIN_MA, eff, RAMP_STEPS_ON, false, tnow);
                } else if (was_qs_on && ctx->has_dual_qs_sw && is_large_jump(ctx->applied_ma, eff)) {
                    /* Large tap jump: smooth ~192ms logarithmic glide */
                    start_ramp(ctx, ctx->applied_ma, eff, RAMP_STEPS_JUMP, false, tnow);
                } else if (was_qs_on && ctx->has_dual_qs_sw && (tnow - ctx->last_hw_ms) < RAMP_MIN_GAP_MS) {
                    /* Coalesce rapid live drag events cleanly at >= 30ms PMIC cadence */
                    start_ramp(ctx, ctx->applied_ma, eff, 1, false, tnow);
                } else {
                    ok = hw_torch_apply(ctx, eff);
                }

                if (ok) {
                    rlen = snprintf(resp, sizeof(resp), "OK QS 1 %d %d %d %d\n",
                                    eff, clamped, ctx->last_temp_mc, tlvl);
                } else {
                    enter_idle(ctx, false);
                    rlen = snprintf(resp, sizeof(resp), "ERR SYSFS\n");
                }
            }
        }
    } else if (strcmp(cmd, "QS_OFF") == 0) {
        int tlvl = update_thermal_level(ctx, tnow);
        if (ctx->mode == MODE_QS && ctx->has_dual_qs_sw && hw_is_qs_switch_on(ctx)
                && ctx->applied_ma > QS_MIN_MA + 5 && !ctx->ramp_to_off) {
            start_ramp(ctx, ctx->applied_ma, QS_MIN_MA, RAMP_STEPS_OFF, true, tnow);
        } else {
            enter_idle(ctx, true);
        }
        rlen = snprintf(resp, sizeof(resp), "OK IDLE 0 0 0 %d %d\n",
                        ctx->last_temp_mc, tlvl);
    } else if (strcmp(cmd, "VID_SET") == 0 && ntok >= 3) {
        int tlvl = update_thermal_level(ctx, tnow);
        if (tlvl >= 3) {
            enter_idle(ctx, true);
            rlen = snprintf(resp, sizeof(resp), "ERR THERMAL %d\n", ctx->last_temp_mc);
        } else {
            int snapped = snap_vid_ma(arg);
            int eff = compute_effective_ma(snapped, tlvl);
            ctx->mode = MODE_VIDEO;
            ctx->target_ma = snapped;
            ctx->mode_start_ms = tnow;
            ctx->vid_settle_done = false;
            int sw = hw_is_switch_on(ctx);
            if (sw) {
                ctx->vid_latched = true;
                ctx->vid_latch_ms = tnow;
                hw_torch_apply(ctx, eff);
            } else {
                ctx->vid_latched = false;
                ctx->vid_latch_ms = 0;
            }
            rlen = snprintf(resp, sizeof(resp), "OK VID %d %d %d %d %d\n",
                            sw, eff, snapped, ctx->last_temp_mc, tlvl);
        }
    } else if (strcmp(cmd, "VID_OFF") == 0) {
        if (ctx->mode == MODE_VIDEO) {
            enter_idle(ctx, false);
        }
        int tlvl = update_thermal_level(ctx, tnow);
        int sw = hw_is_switch_on(ctx);
        rlen = snprintf(resp, sizeof(resp), "OK %s %d %d %d %d %d\n",
                        mode_name(ctx->mode), sw, ctx->applied_ma, ctx->target_ma,
                        ctx->last_temp_mc, tlvl);
    } else {
        rlen = snprintf(resp, sizeof(resp), "ERR CMD\n");
    }

send_resp:
    if (rlen > 0) {
        ssize_t w = write(cfd, resp, (size_t)rlen);
        (void)w;
    }
    close(cfd);
}

int main(int argc, char **argv) {
    int port = DEFAULT_PORT;
    const char *sysfs_root = "";
    const char *lock_path = LOCK_PATH;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            g_verbose = true;
        } else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--sysfs-root") == 0 && i + 1 < argc) {
            sysfs_root = argv[++i];
        } else if (strcmp(argv[i], "--lock") == 0 && i + 1 < argc) {
            lock_path = argv[++i];
        }
    }
    if (port <= 1024 || port > 65535) port = DEFAULT_PORT;

    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);
    signal(SIGPIPE, SIG_IGN);

    int lock_fd = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lock_fd >= 0) {
        if (flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
            dlog("[exit] another garnet_torchd instance is running\n");
            close(lock_fd);
            return 0;
        }
    }

    struct daemon_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.sysfs_root = sysfs_root;
    ctx.last_temp_mc = -1;
    snprintf(ctx.p_torch0, sizeof(ctx.p_torch0), "%s" REL_TORCH0, sysfs_root);
    snprintf(ctx.p_torch1, sizeof(ctx.p_torch1), "%s" REL_TORCH1, sysfs_root);
    snprintf(ctx.p_torch0_trig, sizeof(ctx.p_torch0_trig), "%s" REL_TORCH0_TRIG, sysfs_root);
    snprintf(ctx.p_torch1_trig, sizeof(ctx.p_torch1_trig), "%s" REL_TORCH1_TRIG, sysfs_root);

    /* Prefer dual-LED switch_2 (CamX switch2_trigger) + switch_0/switch_1 for flicker-free QS;
     * fallback to switch_0 only on single-switch/mock sysfs. */
    char sw2[256], sw0[256], sw1[256];
    snprintf(sw2, sizeof(sw2), "%s" REL_SWITCH2, sysfs_root);
    snprintf(sw0, sizeof(sw0), "%s" REL_SWITCH0, sysfs_root);
    snprintf(sw1, sizeof(sw1), "%s" REL_SWITCH1, sysfs_root);
    if (access(sw2, F_OK) == 0) {
        snprintf(ctx.p_switch, sizeof(ctx.p_switch), "%s", sw2);
        snprintf(ctx.p_switch_trig, sizeof(ctx.p_switch_trig), "%s" REL_SWITCH2_TRIG, sysfs_root);
        ctx.switch_trig_val = "switch2_trigger\n";
        if (access(sw0, F_OK) == 0 && access(sw1, F_OK) == 0) {
            snprintf(ctx.p_qs_sw0, sizeof(ctx.p_qs_sw0), "%s", sw0);
            snprintf(ctx.p_qs_sw1, sizeof(ctx.p_qs_sw1), "%s", sw1);
            ctx.has_dual_qs_sw = true;
        }
    } else {
        snprintf(ctx.p_switch, sizeof(ctx.p_switch), "%s", sw0);
        snprintf(ctx.p_switch_trig, sizeof(ctx.p_switch_trig), "%s" REL_SWITCH0_TRIG, sysfs_root);
        ctx.switch_trig_val = "switch0_trigger\n";
    }
    if (!hw_is_switch_on(&ctx)) {
        restore_led_triggers(&ctx);
    }
    discover_therm_zone(&ctx);

    int sfd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (sfd < 0) {
        perror("socket");
        if (lock_fd >= 0) close(lock_fd);
        return 1;
    }
    int one = 1;
    setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((uint16_t)port);

    bool bound = false;
    for (int attempt = 0; attempt < 5 && !g_stop; attempt++) {
        if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
            bound = true;
            break;
        }
        if (errno != EADDRINUSE && errno != EADDRNOTAVAIL) break;
        sleep(1);
    }
    if (!bound) {
        perror("bind");
        close(sfd);
        if (lock_fd >= 0) close(lock_fd);
        return 1;
    }
    if (listen(sfd, 16) < 0) {
        perror("listen");
        close(sfd);
        if (lock_fd >= 0) close(lock_fd);
        return 1;
    }

    dlog("[init] listening 127.0.0.1:%d (0%% CPU idle)\n", port);

    while (!g_stop) {
        int timeout_ms = -1;
        if (ctx.ramp_active) {
            int64_t rem = ctx.ramp_next_ms - now_ms();
            timeout_ms = (rem <= 1) ? 1 : (int)rem;
        } else if (ctx.mode == MODE_QS) {
            timeout_ms = POLL_ACTIVE_MS;
        } else if (ctx.mode == MODE_VIDEO) {
            if (!ctx.vid_latched) timeout_ms = POLL_VID_WAIT_MS;
            else if (!ctx.vid_settle_done) timeout_ms = POLL_VID_SETTLE;
            else timeout_ms = POLL_ACTIVE_MS;
        }

        struct pollfd pfd = { .fd = sfd, .events = POLLIN, .revents = 0 };
        int rc = poll(&pfd, 1, timeout_ms);
        if (rc < 0) {
            if (errno == EINTR) continue;
            break;
        }
        int64_t tloop = now_ms();
        if (ctx.ramp_active && tloop >= ctx.ramp_next_ms) {
            step_ramp(&ctx, tloop);
        }
        if (rc == 0) {
            if (!ctx.ramp_active && ctx.mode != MODE_IDLE && (tloop - ctx.last_tick_ms >= POLL_ACTIVE_MS || ctx.mode == MODE_VIDEO)) {
                ctx.last_tick_ms = tloop;
                handle_tick(&ctx);
            }
            continue;
        }
        if (pfd.revents & POLLIN) {
            for (;;) {
                int cfd = accept4(sfd, NULL, NULL, SOCK_CLOEXEC);
                if (cfd < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                    if (errno == EINTR) continue;
                    break;
                }
                handle_client(&ctx, cfd);
            }
        }
        if (ctx.ramp_active) {
            int64_t tr = now_ms();
            if (tr >= ctx.ramp_next_ms) step_ramp(&ctx, tr);
        }
        if (!ctx.ramp_active && ctx.mode != MODE_IDLE) {
            int64_t tnow = now_ms();
            int interval = POLL_ACTIVE_MS;
            if (ctx.mode == MODE_VIDEO) {
                if (!ctx.vid_latched) interval = POLL_VID_WAIT_MS;
                else if (!ctx.vid_settle_done) interval = POLL_VID_SETTLE;
            }
            if (tnow - ctx.last_tick_ms >= interval) {
                ctx.last_tick_ms = tnow;
                handle_tick(&ctx);
            }
        }
    }

    if (ctx.mode == MODE_QS) {
        hw_torch_off(&ctx);
    }
    close(sfd);
    if (lock_fd >= 0) close(lock_fd);
    return 0;
}
