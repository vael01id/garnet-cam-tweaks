import android.animation.ValueAnimator;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.TonemapCurve;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.animation.LinearInterpolator;
import java.lang.ref.WeakReference;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.util.WeakHashMap;

/**
 * Klee-style per-frame exponential log-zoom smoother injected directly into
 * com.android.camera (no LSPosed/Vector required).
 *
 * Hooked from ZoomManager's (FI)Z setter (e.g. Lt5/f;.a0, LW5/j;.l0, LM5/g;.c0)
 * via a zero-resize trampoline using existing DEX string/method IDs
 * ("ZoomManager" / "apply"). Fully ProGuard-independent.
 */
public final class ZoomManager implements ValueAnimator.AnimatorUpdateListener {
    private static final ZoomManager TICK_LISTENER = new ZoomManager();
    private static final String TAG = "GarnetZoomSmoother";
    private static final float TAU_MS = 115.0f;                  // responsive ease-out time constant
    private static final float ZOOM_OUT_ALPHA_SCALE = 0.36f;     // ultra-smooth log-zoom deceleration on zoom out
    private static final float PREWARM_HOLD_MS = 110.0f;         // IMX355 wakeup & AE/AWB convergence window
    private static final float PREWARM_END_RATIO = 0.990f;       // subtle 1.000 -> 0.990 creep during pre-warm
    private static final float ZOOM_OUT_RAMP_MS = 240.0f;        // smoothstep soft-start after pre-warm
    private static final float ZOOM_OUT_MIN_RAMP = 0.12f;
    private static final float SWITCH_ZONE_LOW = 0.96f;          // physical UW -> Wide handoff zone
    private static final float SWITCH_ZONE_HIGH = 1.03f;
    private static final float SWITCH_ZONE_IN_DAMP = 0.55f;      // gentler crossing on 0.6x -> 1.0x
    private static final float SNAP_EPSILON = 0.0018f;
    private static final long MIN_VSYNC_DT_MS = 4L;
    private static final long MAX_ANIM_MS = 2000L;

    private static boolean inCallback = false;
    private static boolean isAnimating = false;
    private static float currentRatio = 0.0f;
    private static float targetRatio = 0.0f;
    private static float animStartRatio = 0.0f;
    private static int lastMode = 0;
    private static long lastFrameTimeMs = 0L;
    private static long animStartTimeMs = 0L;
    private static long lastRetargetTimeMs = 0L;
    private static int frameCount = 0;

    private static WeakReference<Object> activeZm = null;
    private static ValueAnimator ticker = null;

    private static Class<?> cachedClass = null;
    private static Method cachedSetZoom = null;
    private static Method cachedGetZoom = null;
    private static Field cachedZoomField = null;

    // Cached state for 8-bit Rec.709 Canon Log curve injection
    private static TonemapCurve cachedLogCurve = null;
    private static final WeakHashMap<CaptureRequest.Builder, Boolean> logAppliedBuilders =
            new WeakHashMap<CaptureRequest.Builder, Boolean>();
    private static Object cachedDataGlobal = null;
    private static Method cachedGlobalGetBool = null;
    private static Method cachedGlobalGetInt = null;
    private static Boolean lastLoggedVideoLog = null;
    private static boolean compatSatLookupDone = false;
    private static Object cachedCompatImpl = null;
    private static Method cachedApplySaturation = null;

    private ZoomManager() {}

    @Override
    public void onAnimationUpdate(ValueAnimator animation) {
        onTick();
    }

    /**
     * Entrypoint called from Lt5/f;.a0(FI)Z, or from CaptureRequestBuilder zoom applier
     * for 8-bit Rec.709 Video Log injection when a CaptureRequest.Builder is passed.
     *
     * @return Boolean.TRUE if intercepted by the smoother (caller returns true),
     *         or null to fall through to the original Lt5/f;.a0 implementation.
     */
    public static Object apply(Object zm, Object ratioObj, Object modeObj) {
        if (zm instanceof CaptureRequest.Builder) {
            return applyVideoLog((CaptureRequest.Builder) zm);
        }
        if (modeObj instanceof CaptureRequest.Builder) {
            return applyVideoLog((CaptureRequest.Builder) modeObj);
        }
        if (inCallback || zm == null || ratioObj == null || modeObj == null) {
            return null;
        }
        try {
            if (Looper.myLooper() != Looper.getMainLooper()) {
                return null;
            }
            float target = ((Float) ratioObj).floatValue();
            int mode = ((Integer) modeObj).intValue();

            if (Float.isNaN(target) || Float.isInfinite(target) || target <= 0.0f) {
                stopTicker();
                return null;
            }

            // Let pinch-to-zoom (2) and camera reset / mode-init / force-reapply actions (8, 17)
            // pass straight through 1:1 so onScale() reads live mZoomRatio without lag.
            if (mode == 2 || mode == 8 || mode == 17) {
                stopTicker();
                currentRatio = target;
                targetRatio = target;
                return null;
            }

            if (!ensureMethods(zm)) {
                return null;
            }

            Object prevZm = (activeZm != null) ? activeZm.get() : null;
            boolean zmChanged = (prevZm != zm);
            if (zmChanged) {
                stopTicker();
            }

            long now = SystemClock.uptimeMillis();
            if (!isAnimating) {
                float cur = readCurrentZoom(zm);
                if (Float.isNaN(cur) || Float.isInfinite(cur) || cur <= 0.0f) {
                    return null;
                }
                if (Math.abs(target - cur) < SNAP_EPSILON) {
                    return null;
                }
                currentRatio = cur;
                targetRatio = target;
                animStartRatio = cur;
                lastMode = mode;
                activeZm = new WeakReference<Object>(zm);
                animStartTimeMs = now;
                lastRetargetTimeMs = now;
                lastFrameTimeMs = now;
                frameCount = 0;
                Log.i(TAG, "smooth " + cur + " -> " + target + " (mode=" + mode + ", tau=" + TAU_MS + "ms)");
                startTicker();
            } else {
                // Continuous retargeting mid-flight (rapid lens taps, slider drag, pinch)
                if (Math.abs(target - targetRatio) >= 0.0001f) {
                    targetRatio = target;
                    lastRetargetTimeMs = now;
                }
                lastMode = mode;
            }
            return Boolean.TRUE;
        } catch (Throwable t) {
            stopTicker();
            Log.e(TAG, "apply error, falling back", t);
            return null;
        }
    }

    private static boolean ensureMethods(Object zm) {
        Class<?> cls = zm.getClass();
        if (cls == cachedClass && cachedSetZoom != null && (cachedGetZoom != null || cachedZoomField != null)) {
            return true;
        }
        try {
            // 1. Dynamically locate the (float, int) -> boolean zoom setter (ProGuard-independent)
            Method setM = null;
            int setCount = 0;
            for (Method m : cls.getMethods()) {
                if (m.getReturnType() == boolean.class) {
                    Class<?>[] p = m.getParameterTypes();
                    if (p.length == 2 && p[0] == float.class && p[1] == int.class) {
                        setM = m;
                        setCount++;
                    }
                }
            }
            if (setCount != 1) {
                // Disambiguate using caller frame if multiple (float, int) -> boolean methods exist
                String clsName = cls.getName();
                for (StackTraceElement ste : Thread.currentThread().getStackTrace()) {
                    if (clsName.equals(ste.getClassName())) {
                        try {
                            Method cand = cls.getDeclaredMethod(ste.getMethodName(), float.class, int.class);
                            if (cand.getReturnType() == boolean.class) {
                                setM = cand;
                                break;
                            }
                        } catch (Throwable ignored) {
                        }
                    }
                }
            }
            if (setM == null) {
                Log.e(TAG, "zoom setter (float,int)->boolean not found on " + cls.getName());
                return false;
            }
            setM.setAccessible(true);

            // 2. Dynamically locate current zoom ratio getter / float field
            Method getM = null;
            Field zoomF = null;
            try {
                Method h0 = cls.getMethod("h0");
                if (h0.getReturnType() == float.class) {
                    getM = h0;
                }
            } catch (Throwable ignored) {
            }
            if (getM == null) {
                try {
                    Field jf = cls.getDeclaredField("j");
                    if (jf.getType() == float.class) {
                        jf.setAccessible(true);
                        zoomF = jf;
                    }
                } catch (Throwable ignored) {
                }
            }
            if (getM == null && zoomF == null) {
                for (Method m : cls.getMethods()) {
                    if (m.getReturnType() == float.class && m.getParameterTypes().length == 0
                            && Modifier.isFinal(m.getModifiers())) {
                        getM = m;
                        break;
                    }
                }
            }
            if (getM == null && zoomF == null) {
                Log.e(TAG, "zoom getter ()->float not found on " + cls.getName());
                return false;
            }
            if (getM != null) {
                getM.setAccessible(true);
            }
            cachedClass = cls;
            cachedSetZoom = setM;
            cachedGetZoom = getM;
            cachedZoomField = zoomF;
            return true;
        } catch (Throwable t) {
            Log.e(TAG, "method lookup failed for " + cls.getName(), t);
            return false;
        }
    }

    private static float readCurrentZoom(Object zm) {
        try {
            if (cachedGetZoom != null) {
                Object val = cachedGetZoom.invoke(zm);
                return (val instanceof Float) ? ((Float) val).floatValue() : 0.0f;
            }
            if (cachedZoomField != null) {
                return cachedZoomField.getFloat(zm);
            }
            return 0.0f;
        } catch (Throwable t) {
            return 0.0f;
        }
    }

    private static void invokeRealA0(Object zm, float ratio, int mode) {
        inCallback = true;
        try {
            cachedSetZoom.invoke(zm, Float.valueOf(ratio), Integer.valueOf(mode));
        } catch (Throwable t) {
            Log.e(TAG, "invokeRealA0 error", t);
            stopTicker();
        } finally {
            inCallback = false;
        }
    }

    private static void startTicker() {
        stopTicker();
        ValueAnimator anim = ValueAnimator.ofFloat(0.0f, 1.0f);
        anim.setDuration(10000L);
        anim.setRepeatCount(ValueAnimator.INFINITE);
        anim.setInterpolator(new LinearInterpolator());
        anim.addUpdateListener(TICK_LISTENER);
        ticker = anim;
        isAnimating = true;
        lastFrameTimeMs = SystemClock.uptimeMillis();
        anim.start();
    }

    private static void onTick() {
        if (!isAnimating || inCallback) {
            return;
        }
        Object zm = (activeZm != null) ? activeZm.get() : null;
        if (zm == null) {
            stopTicker();
            return;
        }

        long now = SystemClock.uptimeMillis();
        long rawDt = now - lastFrameTimeMs;
        // Enforce strict 1x per VSync (>= 4ms between ticks after frame 0)
        if (frameCount > 0 && rawDt < MIN_VSYNC_DT_MS) {
            return;
        }
        lastFrameTimeMs = now;

        float dt;
        if (frameCount == 0 && rawDt <= 0L) {
            dt = 16.0f;
        } else if (rawDt > 24L) {
            dt = 24.0f;
        } else {
            dt = (float) rawDt;
        }

        float target = targetRatio;
        float cur = currentRatio;

        float alpha = (float) (1.0 - Math.exp(-dt / TAU_MS));
        if (alpha < 0.01f) {
            alpha = 0.01f;
        } else if (alpha > 1.0f) {
            alpha = 1.0f;
        }

        long totalElapsed = now - animStartTimeMs;
        float next;
        if (target <= cur) {
            // Zoom OUT: pre-warm micro-hold for Wide->UW physical switch so IMX355 locks AE/AWB
            // before crossing 0.99x, followed by smoothstep soft-start + log-zoom deceleration.
            boolean wideToUw = (animStartRatio >= 0.99f && animStartRatio <= 1.05f && target < 0.96f);
            if (wideToUw && totalElapsed < PREWARM_HOLD_MS) {
                float p = Math.max(0.0f, totalElapsed / PREWARM_HOLD_MS);
                float holdEnd = Math.min(animStartRatio, PREWARM_END_RATIO);
                next = animStartRatio + (holdEnd - animStartRatio) * p;
                if (next > cur) {
                    next = cur;
                }
            } else {
                float rampElapsed = wideToUw ? (totalElapsed - PREWARM_HOLD_MS) : (float) totalElapsed;
                float ramp = 1.0f;
                if (rampElapsed < ZOOM_OUT_RAMP_MS) {
                    float x = Math.max(0.0f, rampElapsed / ZOOM_OUT_RAMP_MS);
                    float s = x * x * (3.0f - 2.0f * x);
                    ramp = ZOOM_OUT_MIN_RAMP + (1.0f - ZOOM_OUT_MIN_RAMP) * s;
                }
                alpha *= ZOOM_OUT_ALPHA_SCALE * ramp;
                next = (float) (cur * Math.pow(target / cur, alpha));
            }
        } else {
            // Zoom IN: responsive exponential ease-out with gentler damping across UW->Wide handoff
            boolean uwToWide = (animStartRatio < 0.96f && target >= 0.99f);
            if (uwToWide && cur >= SWITCH_ZONE_LOW && cur <= SWITCH_ZONE_HIGH) {
                alpha *= SWITCH_ZONE_IN_DAMP;
            }
            next = cur + (target - cur) * alpha;
        }

        frameCount++;
        long sinceRetarget = now - lastRetargetTimeMs;
        boolean done = Math.abs(target - next) < SNAP_EPSILON || sinceRetarget >= MAX_ANIM_MS;
        if (done) {
            next = target;
        }
        currentRatio = next;

        invokeRealA0(zm, next, lastMode);

        if (done) {
            Log.i(TAG, "done -> " + target + " (" + frameCount + "f, " + totalElapsed + "ms)");
            stopTicker();
        }
    }

    private static void stopTicker() {
        isAnimating = false;
        ValueAnimator anim = ticker;
        ticker = null;
        if (anim != null) {
            try {
                anim.removeAllUpdateListeners();
                anim.cancel();
            } catch (Throwable ignored) {
            }
        }
    }

    /** Injects 8-bit Rec.709 Video Log tone curve in Pro Video when LOG toggle is ON. */
    private static Object applyVideoLog(CaptureRequest.Builder builder) {
        try {
            boolean active = isProVideoLogEnabled();
            if (lastLoggedVideoLog == null || lastLoggedVideoLog.booleanValue() != active) {
                lastLoggedVideoLog = Boolean.valueOf(active);
                Log.i(TAG, "videoLog curve " + (active ? "enabled" : "disabled"));
            }
            if (active) {
                builder.set(CaptureRequest.TONEMAP_MODE,
                        Integer.valueOf(CaptureRequest.TONEMAP_MODE_CONTRAST_CURVE));
                builder.set(CaptureRequest.TONEMAP_CURVE, getLogCurve());
                builder.set(CaptureRequest.EDGE_MODE,
                        Integer.valueOf(CaptureRequest.EDGE_MODE_OFF));
                applyCompatSaturation(builder, 2);
                synchronized (logAppliedBuilders) {
                    logAppliedBuilders.put(builder, Boolean.TRUE);
                }
            } else {
                boolean wasSet;
                synchronized (logAppliedBuilders) {
                    wasSet = (logAppliedBuilders.remove(builder) != null);
                }
                if (wasSet) {
                    builder.set(CaptureRequest.TONEMAP_MODE,
                            Integer.valueOf(CaptureRequest.TONEMAP_MODE_HIGH_QUALITY));
                    builder.set(CaptureRequest.EDGE_MODE,
                            Integer.valueOf(CaptureRequest.EDGE_MODE_FAST));
                    applyCompatSaturation(builder, 3);
                }
            }
        } catch (Throwable t) {
            Log.e(TAG, "applyVideoLog error", t);
        }
        return null;
    }

    private static boolean ensureDataGlobal() {
        if (cachedDataGlobal != null && cachedGlobalGetBool != null && cachedGlobalGetInt != null) {
            return true;
        }
        ClassLoader cl = ZoomManager.class.getClassLoader();
        String[] candidates = {"Y.a", "Z.a", "X.a", "a0.a", "W.a", "b0.a"};
        for (int i = 0; i < candidates.length; i++) {
            Class<?> repoCls;
            try {
                repoCls = Class.forName(candidates[i], false, cl);
            } catch (Throwable ignored) {
                continue;
            }
            Method[] methods;
            try {
                methods = repoCls.getDeclaredMethods();
            } catch (Throwable ignored) {
                continue;
            }
            for (int j = 0; j < methods.length; j++) {
                Method m = methods[j];
                if (!Modifier.isStatic(m.getModifiers()) || m.getParameterTypes().length != 0) {
                    continue;
                }
                try {
                    m.setAccessible(true);
                    Object obj = m.invoke(null);
                    if (obj == null) continue;
                    Method ma = obj.getClass().getMethod("a");
                    if (ma.getReturnType() == String.class
                            && "camera_settings_global".equals(ma.invoke(obj))) {
                        Method mg = findTwoArgGetter(obj.getClass(), "g", boolean.class);
                        Method mi = findTwoArgGetter(obj.getClass(), "i", int.class);
                        if (mg != null && mi != null) {
                            cachedDataGlobal = obj;
                            cachedGlobalGetBool = mg;
                            cachedGlobalGetInt = mi;
                            Log.i(TAG, "bound DataItemGlobal " + candidates[i] + "." + m.getName()
                                    + " -> " + obj.getClass().getName());
                            return true;
                        }
                    }
                } catch (Throwable ignored) {
                }
            }
        }
        return false;
    }

    private static Method findTwoArgGetter(Class<?> cls, String preferredName, Class<?> valType) {
        try {
            Method g = cls.getMethod(preferredName, String.class, valType);
            if (g.getReturnType() == valType) {
                g.setAccessible(true);
                return g;
            }
        } catch (Throwable ignored) {
        }
        for (Class<?> c = cls; c != null && c != Object.class; c = c.getSuperclass()) {
            for (Method m : c.getDeclaredMethods()) {
                Class<?>[] pt = m.getParameterTypes();
                if (pt.length == 2 && pt[0] == String.class && pt[1] == valType
                        && m.getReturnType() == valType) {
                    m.setAccessible(true);
                    return m;
                }
            }
        }
        return null;
    }

    private static boolean isProVideoLogEnabled() {
        try {
            if (!ensureDataGlobal()) {
                return false;
            }
            Object modeObj = cachedGlobalGetInt.invoke(
                    cachedDataGlobal, "pref_camera_mode_key_intent_0", Integer.valueOf(0));
            int mode = (modeObj instanceof Integer) ? ((Integer) modeObj).intValue() : 0;
            if (mode != 180 && mode != 164) {
                return false;
            }
            String key = (mode == 164)
                    ? "pref_camera_pro_video_log_format_cinemaster"
                    : "pref_camera_pro_video_log_format";
            Object gr = cachedGlobalGetBool.invoke(cachedDataGlobal, key, Boolean.FALSE);
            return (gr instanceof Boolean) && ((Boolean) gr).booleanValue();
        } catch (Throwable t) {
            Log.e(TAG, "isProVideoLogEnabled error", t);
            return false;
        }
    }

    private static void applyCompatSaturation(CaptureRequest.Builder builder, int level) {
        try {
            if (!compatSatLookupDone) {
                compatSatLookupDone = true;
                ClassLoader cl = ZoomManager.class.getClassLoader();
                Class<?> compatCls = Class.forName(
                        "com.android.camera2.compat.MiCameraCompat", false, cl);
                Object impl = compatCls.getMethod("instance").invoke(null);
                if (impl != null) {
                    Method m = impl.getClass().getMethod(
                            "applySaturation", CaptureRequest.Builder.class, int.class);
                    m.setAccessible(true);
                    cachedCompatImpl = impl;
                    cachedApplySaturation = m;
                }
            }
            if (cachedCompatImpl != null && cachedApplySaturation != null) {
                cachedApplySaturation.invoke(cachedCompatImpl, builder, Integer.valueOf(level));
            }
        } catch (Throwable ignored) {
        }
    }

    private static TonemapCurve getLogCurve() {
        TonemapCurve c = cachedLogCurve;
        if (c != null) {
            return c;
        }
        // Official Canon Log (C-Log 1) OETF sampled uniformly at x = i / 63.0 (CamX ignores x).
        // Domain x_scene = 5.459625 * x_isp (+2.45 stops) maps [0, 1] -> [0.0731, 1.0000]:
        //   - Lifted 7.3% IRE black floor (18/255), 238/256 8-bit levels used, max bin delta = 10.
        //   - Exact y[63] = 1.0000 -> delta[last] = +1 (zero Qualcomm IPEGamma highlight cliff).
        // DaVinci Resolve CST: Input Color Space = Rec.709, Input Gamma = Canon Log (-2.45 stops).
        final double k = 5.45962524;
        float[] pts = new float[128];
        for (int i = 0; i < 64; i++) {
            double x = (i == 63) ? 1.0 : (i / 63.0);
            double y = (i == 63) ? 1.0 : (0.529136 * Math.log10(10.1596 * (x * k) + 1.0) + 0.0730597);
            if (y > 1.0) y = 1.0;
            pts[i * 2] = (float) x;
            pts[i * 2 + 1] = (float) y;
        }
        c = new TonemapCurve(pts, pts, pts);
        cachedLogCurve = c;
        return c;
    }
}
