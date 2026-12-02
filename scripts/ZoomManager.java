import android.animation.ValueAnimator;
import android.app.Activity;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.SharedPreferences;
import android.content.res.Resources;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.TonemapCurve;
import android.media.CamcorderProfile;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.util.Range;
import android.util.Size;
import android.view.View;
import android.view.animation.LinearInterpolator;
import java.lang.ref.WeakReference;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.lang.reflect.Proxy;
import java.util.List;
import java.util.WeakHashMap;

/**
 * Klee-style per-frame exponential log-zoom smoother injected directly into
 * com.android.camera (no LSPosed/Vector required).
 *
 * Hooked from ZoomManager's (FI)Z setter (e.g. Lt5/f;.a0, LW5/j;.l0, LM5/g;.c0)
 * via a zero-resize trampoline using existing DEX string/method IDs
 * ("ZoomManager" / "apply"). Fully ProGuard-independent.
 */
public final class ZoomManager implements ValueAnimator.AnimatorUpdateListener, InvocationHandler {
    private static final int ROLE_TICK = 0;
    private static final int ROLE_OG_RES = 1;
    private static final int ROLE_OG_CLICK = 2;
    private static final int OG_CONFIG_ITEM_ID = 777;
    private static final String OG_PREFS_NAME = "garnet_cam_tweaks";
    private static final String OG_PREF_KEY = "open_gate_43";
    private static final ZoomManager TICK_LISTENER = new ZoomManager(ROLE_TICK);
    private final int role;
    private static final String TAG = "GarnetZoomSmoother";
    private static final float TAU_MS = 115.0f;                  // base exponential time constant
    private static final float ZOOM_OUT_ALPHA_SCALE = 0.36f;     // ultra-smooth log-zoom deceleration on zoom out
    private static final float ZOOM_IN_ALPHA_SCALE = 0.48f;      // smooth progressive log-zoom on zoom in
    private static final float PREWARM_HOLD_MS = 110.0f;         // IMX355 wakeup & AE/AWB convergence window
    private static final float PREWARM_END_RATIO = 0.990f;       // subtle 1.000 -> 0.990 creep during pre-warm
    private static final float ZOOM_OUT_RAMP_MS = 240.0f;        // smoothstep soft-start after pre-warm
    private static final float ZOOM_OUT_MIN_RAMP = 0.12f;
    private static final float ZOOM_IN_RAMP_MS = 190.0f;         // smoothstep soft-start on zoom in
    private static final float ZOOM_IN_MIN_RAMP = 0.16f;
    private static final float SWITCH_ZONE_LOW = 0.92f;          // physical UW -> Wide handoff zone
    private static final float SWITCH_ZONE_HIGH = 1.04f;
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

    // Open Gate 4:3 toggle & CamcorderProfile override state
    private static boolean openGateLoaded = false;
    private static boolean openGateEnabled = false;
    private static int cachedOgIconRes = 0;
    private static Class<?> cachedExtraResCls = null;
    private static Field cachedResIconFld = null;
    private static Field cachedResBgFld = null;
    private static Field cachedResTextIdFld = null;
    private static Field cachedResDescIdFld = null;
    private static Field[] cachedResStrFlds = null;
    private static Field[] cachedResBoolFlds = null;
    private static Object cachedSampleUpdater = null;
    private static Method cachedSampleResMethod = null;

    private ZoomManager(int role) {
        this.role = role;
    }

    @Override
    public void onAnimationUpdate(ValueAnimator animation) {
        onTick();
    }

    @Override
    public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
        String name = method.getName();
        if ("hashCode".equals(name)) return Integer.valueOf(System.identityHashCode(proxy));
        if ("equals".equals(name)) return Boolean.valueOf(args != null && args.length == 1 && proxy == args[0]);
        if ("toString".equals(name)) return "GarnetOpenGateProxy@" + role;
        if (role == ROLE_OG_RES) {
            return buildOpenGateResource();
        }
        if (role == ROLE_OG_CLICK && args != null && args.length >= 1 && args[0] instanceof View) {
            handleOpenGateClick((View) args[0]);
        }
        return null;
    }

    public static Object apply(Object obj) {
        if (obj == null) return null;
        if (obj instanceof CaptureRequest.Builder) {
            return applyVideoLog((CaptureRequest.Builder) obj);
        }
        try {
            if ("ExtraAdapter".equals(obj.getClass().getSimpleName())) {
                injectOpenGateMenuItem(obj);
            } else {
                applyOpenGateProfile(obj);
            }
        } catch (Throwable t) {
            Log.e(TAG, "apply(1) error", t);
        }
        return null;
    }

    /**
     * Entrypoint called from Lt5/f;.a0(FI)Z, or from CaptureRequestBuilder zoom applier
     * for 8-bit Rec.709 Video Log injection when a CaptureRequest.Builder is passed.
     *
     * @return Boolean.TRUE if intercepted by the smoother (caller returns true),
     *         or null to fall through to the original Lt5/f;.a0 implementation.
     */
    public static Object apply(Object zm, Object ratioObj, Object modeObj) {
        if (!openGateLoaded) {
            ensureOpenGatePref(null);
        }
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
            boolean crossingOut = (cur >= 0.95f && cur <= 1.05f && target < 0.96f);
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
                if (!wideToUw && crossingOut) {
                    alpha *= 0.60f;
                }
                next = (float) (cur * Math.pow(target / cur, alpha));
            }
        } else {
            // Zoom IN: symmetric log-space ease-out with smoothstep soft-start (no sharp initial kick)
            float ramp = 1.0f;
            if (totalElapsed < ZOOM_IN_RAMP_MS) {
                float x = Math.max(0.0f, totalElapsed / ZOOM_IN_RAMP_MS);
                float s = x * x * (3.0f - 2.0f * x);
                ramp = ZOOM_IN_MIN_RAMP + (1.0f - ZOOM_IN_MIN_RAMP) * s;
            }
            alpha *= ZOOM_IN_ALPHA_SCALE * ramp;
            boolean uwToWide = (animStartRatio < 0.96f && target >= 0.99f);
            if (uwToWide && cur >= SWITCH_ZONE_LOW && cur <= SWITCH_ZONE_HIGH) {
                alpha *= SWITCH_ZONE_IN_DAMP;
            }
            next = (float) (cur * Math.pow(target / cur, alpha));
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

    /** Injects 8-bit Rec.709 Video Log tone curve in Pro Video when LOG toggle is ON,
     *  and locks fixed 30fps AE target range when Open Gate 4:3 is active. */
    private static Object applyVideoLog(CaptureRequest.Builder builder) {
        try {
            ensureOpenGatePref(null);
            int curMode = getCurrentMode();
            if (openGateEnabled && (curMode == 162 || curMode == 180)) {
                builder.set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE,
                        Range.create(Integer.valueOf(30), Integer.valueOf(30)));
            }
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

    private static int getCurrentMode() {
        try {
            if (!ensureDataGlobal()) return 0;
            Object m = cachedGlobalGetInt.invoke(
                    cachedDataGlobal, "pref_camera_mode_key_intent_0", Integer.valueOf(0));
            return (m instanceof Integer) ? ((Integer) m).intValue() : 0;
        } catch (Throwable ignored) {
            return 0;
        }
    }

    private static Context resolveAppContext(Context hint) {
        if (hint != null) return hint.getApplicationContext();
        try {
            ClassLoader cl = ZoomManager.class.getClassLoader();
            Class<?> g = Class.forName("com.xiaomi.camera.basic.Global", false, cl);
            Object c = g.getMethod("getContext").invoke(null);
            if (c instanceof Context) return ((Context) c).getApplicationContext();
        } catch (Throwable ignored) {
        }
        return null;
    }

    private static void syncOpenGateProp() {
        try {
            if (openGateEnabled) {
                System.setProperty("4x3", "1");
            } else {
                System.clearProperty("4x3");
            }
        } catch (Throwable ignored) {
        }
    }

    private static void ensureOpenGatePref(Context hint) {
        if (openGateLoaded) return;
        Context ctx = resolveAppContext(hint);
        if (ctx == null) return;
        try {
            SharedPreferences sp = ctx.getSharedPreferences(OG_PREFS_NAME, Context.MODE_PRIVATE);
            openGateEnabled = sp.getBoolean(OG_PREF_KEY, false);
            openGateLoaded = true;
            syncOpenGateProp();
            Log.i(TAG, "OpenGate pref loaded: " + openGateEnabled);
        } catch (Throwable ignored) {
        }
    }

    @SuppressWarnings("unchecked")
    private static void injectOpenGateMenuItem(Object adapter) {
        int mode = getCurrentMode();
        if (mode != 162 && mode != 180) return;

        Context ctx = null;
        List<Object> list = null;
        for (Class<?> c = adapter.getClass(); c != null && c != Object.class; c = c.getSuperclass()) {
            for (Field f : c.getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers())) continue;
                f.setAccessible(true);
                try {
                    Object v = f.get(adapter);
                    if (ctx == null && v instanceof Context) {
                        ctx = (Context) v;
                    } else if (list == null && v instanceof List) {
                        List<?> cand = (List<?>) v;
                        if (!cand.isEmpty()) list = (List<Object>) cand;
                    }
                } catch (Throwable ignored) {
                }
            }
        }
        if (ctx == null || list == null || list.isEmpty()) return;
        ensureOpenGatePref(ctx);

        Class<?> itemCls = list.get(0).getClass();
        Field cfgFld = null;
        Field gravFld = null;
        Field clickFld = null;
        Field extraResFld = null;
        Method extraResMethod = null;
        Object sampleItem = null;
        Object sampleUpdater = null;

        // Discover fields on TopConfigItem (Lq2/e;) by type & runtime values
        for (Field f : itemCls.getDeclaredFields()) {
            if (Modifier.isStatic(f.getModifiers())) continue;
            f.setAccessible(true);
            Class<?> ft = f.getType();
            if (ft == View.OnClickListener.class) {
                clickFld = f;
            } else if (ft.isInterface() && ft.getDeclaredMethods().length == 1) {
                Method m = ft.getDeclaredMethods()[0];
                Class<?>[] pt = m.getParameterTypes();
                Class<?> rt = m.getReturnType();
                if (pt.length == 1 && pt[0] == int.class && rt != void.class && !rt.isPrimitive()) {
                    // Distinguish ExtraResourceUpdater (Lq2/a;: no array fields) from TopResourceUpdater (Lq2/f;: has int[]/String[])
                    boolean hasArr = false;
                    int strCnt = 0;
                    for (Field rf : rt.getDeclaredFields()) {
                        if (Modifier.isStatic(rf.getModifiers())) continue;
                        if (rf.getType().isArray()) hasArr = true;
                        if (rf.getType() == String.class) strCnt++;
                    }
                    if (!hasArr && strCnt >= 2) {
                        extraResFld = f;
                        extraResMethod = m;
                    }
                }
            }
        }
        if (extraResFld == null || clickFld == null) return;

        // Find configItem int field (holds known IDs like 251/225/194/214/260) & check main menu / no duplicate
        boolean isMainMenu = false;
        for (Field f : itemCls.getDeclaredFields()) {
            if (Modifier.isStatic(f.getModifiers()) || f.getType() != int.class) continue;
            f.setAccessible(true);
            int hits = 0;
            for (Object it : list) {
                try {
                    int val = f.getInt(it);
                    if (val == OG_CONFIG_ITEM_ID) return; // already injected
                    if (val == 251 || val == 225 || val == 194 || val == 214 || val == 206
                            || val == 217 || val == 218 || val == 260 || val == 175 || val == 193) {
                        hits++;
                    }
                } catch (Throwable ignored) {
                }
            }
            if (hits > 0 && cfgFld == null) {
                cfgFld = f;
                isMainMenu = true;
            } else if (gravFld == null && f != cfgFld) {
                gravFld = f;
            }
        }
        if (!isMainMenu || cfgFld == null) return;

        // Find a visible sample item (drawable res > 0x7f000000) to probe ExtraResource (Lq2/a;) fields accurately
        Object sampleResObj = null;
        for (Object it : list) {
            try {
                Object up = extraResFld.get(it);
                if (up == null) continue;
                extraResMethod.setAccessible(true);
                Object sr = extraResMethod.invoke(up, Integer.valueOf(mode));
                if (sr == null) continue;
                boolean hasDrawable = false;
                for (Field rf : sr.getClass().getDeclaredFields()) {
                    if (rf.getType() == int.class && !Modifier.isStatic(rf.getModifiers())) {
                        rf.setAccessible(true);
                        int rv = rf.getInt(sr);
                        if (rv > 0x7f000000) {
                            try {
                                if ("drawable".equals(ctx.getResources().getResourceTypeName(rv))) {
                                    hasDrawable = true;
                                    break;
                                }
                            } catch (Throwable ignored2) {
                            }
                        }
                    }
                }
                if (hasDrawable) {
                    sampleItem = it;
                    sampleUpdater = up;
                    sampleResObj = sr;
                    break;
                }
            } catch (Throwable ignored) {
            }
        }
        if (sampleItem == null || sampleResObj == null) return;
        cachedSampleUpdater = sampleUpdater;
        cachedSampleResMethod = extraResMethod;

        // Probe ExtraResource (Lq2/a;) fields live once
        if (cachedExtraResCls == null) {
            try {
                probeExtraResClass(sampleResObj, ctx);
            } catch (Throwable t) {
                Log.e(TAG, "probeExtraResClass error", t);
            }
        }
        if (cachedExtraResCls == null) return;

        // Resolve 4:3 drawable icon once
        if (cachedOgIconRes == 0) {
            Resources r = ctx.getResources();
            String pkg = ctx.getPackageName();
            String[] names = {
                    "ic_top_bar_aspect_ratio_3_4",
                    "ic_config_extra_ratio_3_4",
                    "ic_config_3_4",
                    "ic_cinematic_aspect_ratio_off",
                    "ic_cinematic_aspect_ratio_on",
                    "ic_vector_config_ratio_3_4"
            };
            for (String n : names) {
                int id = r.getIdentifier(n, "drawable", pkg);
                if (id != 0) {
                    cachedOgIconRes = id;
                    Log.i(TAG, "OpenGate icon resolved: " + n + " = 0x" + Integer.toHexString(id));
                    break;
                }
            }
            if (cachedOgIconRes == 0 && cachedResIconFld != null) {
                try {
                    cachedOgIconRes = cachedResIconFld.getInt(sampleResObj);
                    Log.i(TAG, "OpenGate icon fallback sample = 0x" + Integer.toHexString(cachedOgIconRes));
                } catch (Throwable ignored) {
                }
            }
        }

        // Construct new TopConfigItem (Lq2/e;)
        Object ogItem = null;
        try {
            Constructor<?> ctor = itemCls.getDeclaredConstructor();
            ctor.setAccessible(true);
            ogItem = ctor.newInstance();
        } catch (Throwable ignored) {
            try {
                for (Class<?> inner : itemCls.getDeclaredClasses()) {
                    try {
                        Constructor<?> bc = inner.getDeclaredConstructor();
                        bc.setAccessible(true);
                        Object b = bc.newInstance();
                        for (Method bm : inner.getDeclaredMethods()) {
                            if (bm.getParameterTypes().length == 0 && bm.getReturnType() == itemCls) {
                                bm.setAccessible(true);
                                ogItem = bm.invoke(b);
                                break;
                            }
                        }
                        if (ogItem != null) break;
                    } catch (Throwable ignored2) {
                    }
                }
            } catch (Throwable ignored3) {
            }
        }
        if (ogItem == null) return;

        try {
            ClassLoader cl = itemCls.getClassLoader();
            Object resProxy = Proxy.newProxyInstance(
                    cl, new Class<?>[]{extraResFld.getType()}, new ZoomManager(ROLE_OG_RES));
            Object clickProxy = Proxy.newProxyInstance(
                    cl, new Class<?>[]{View.OnClickListener.class}, new ZoomManager(ROLE_OG_CLICK));

            for (Field f : itemCls.getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers())) continue;
                f.setAccessible(true);
                if (f.equals(cfgFld)) {
                    f.setInt(ogItem, OG_CONFIG_ITEM_ID);
                } else if (f.equals(gravFld)) {
                    f.setInt(ogItem, f.getInt(sampleItem));
                } else if (f.equals(extraResFld)) {
                    f.set(ogItem, resProxy);
                } else if (f.equals(clickFld)) {
                    f.set(ogItem, clickProxy);
                } else if (f.getType() == boolean.class) {
                    f.setBoolean(ogItem, true);
                } else if (f.getType() == int.class) {
                    f.setInt(ogItem, 0);
                } else {
                    f.set(ogItem, null);
                }
            }
            list.add(0, ogItem);
            Log.i(TAG, "OpenGate menu button injected (mode=" + mode + ", on=" + openGateEnabled + ")");
        } catch (Throwable t) {
            Log.e(TAG, "injectOpenGateMenuItem build error", t);
        }
    }

    private static void probeExtraResClass(Object sampleRes, Context ctx) {
        Class<?> cls = sampleRes.getClass();
        Resources r = ctx.getResources();
        Field iconF = null, textIdF = null, descIdF = null, bgF = null;
        java.util.ArrayList<Field> strs = new java.util.ArrayList<Field>();
        java.util.ArrayList<Field> bools = new java.util.ArrayList<Field>();
        java.util.ArrayList<Field> ints = new java.util.ArrayList<Field>();

        for (Field f : cls.getDeclaredFields()) {
            if (Modifier.isStatic(f.getModifiers())) continue;
            f.setAccessible(true);
            Class<?> ft = f.getType();
            if (ft == int.class) {
                ints.add(f);
                try {
                    int v = f.getInt(sampleRes);
                    if (v > 0x7f000000) {
                        String tn = r.getResourceTypeName(v);
                        if ("drawable".equals(tn) && iconF == null) iconF = f;
                        else if ("string".equals(tn) && textIdF == null) textIdF = f;
                    } else if (v == -1 && descIdF == null) {
                        descIdF = f;
                    } else if (v == 0 && bgF == null) {
                        bgF = f;
                    }
                } catch (Throwable ignored) {
                }
            } else if (ft == String.class) {
                strs.add(f);
            } else if (ft == boolean.class) {
                bools.add(f);
            }
        }
        // Sort fields by name without Comparator inner class (keep class_defs_size == 1)
        sortFieldsByName(ints);
        sortFieldsByName(bools);
        // Fallback by canonical field order (a=icon, b=bg, c=textId, d=descId)
        if (iconF == null && ints.size() > 0) iconF = ints.get(0);
        if (bgF == null && ints.size() > 1) bgF = ints.get(1);
        if (textIdF == null && ints.size() > 2) textIdF = ints.get(2);
        if (descIdF == null && ints.size() > 3) descIdF = ints.get(3);

        cachedResIconFld = iconF;
        cachedResBgFld = bgF;
        cachedResTextIdFld = textIdF;
        cachedResDescIdFld = descIdF;
        cachedResStrFlds = strs.toArray(new Field[0]);
        cachedResBoolFlds = bools.toArray(new Field[0]);
        cachedExtraResCls = cls;
        Log.i(TAG, "probeExtraRes: icon=" + (iconF != null ? iconF.getName() : "?")
                + " bg=" + (bgF != null ? bgF.getName() : "?")
                + " textId=" + (textIdF != null ? textIdF.getName() : "?")
                + " descId=" + (descIdF != null ? descIdF.getName() : "?")
                + " bools=" + bools.size());
    }

    private static void sortFieldsByName(java.util.ArrayList<Field> list) {
        for (int i = 1; i < list.size(); i++) {
            Field key = list.get(i);
            int j = i - 1;
            while (j >= 0 && list.get(j).getName().compareTo(key.getName()) > 0) {
                list.set(j + 1, list.get(j));
                j--;
            }
            list.set(j + 1, key);
        }
    }

    private static Object newBlankInstance(Class<?> cls) {
        try {
            Constructor<?>[] ctors = cls.getDeclaredConstructors();
            Constructor<?> best = null;
            for (Constructor<?> c : ctors) {
                if (best == null || c.getParameterTypes().length < best.getParameterTypes().length) {
                    best = c;
                }
            }
            if (best == null) return null;
            best.setAccessible(true);
            Class<?>[] pt = best.getParameterTypes();
            Object[] args = new Object[pt.length];
            for (int i = 0; i < pt.length; i++) {
                Class<?> t = pt[i];
                if (t == boolean.class) args[i] = Boolean.FALSE;
                else if (t == int.class) args[i] = Integer.valueOf(0);
                else if (t == long.class) args[i] = Long.valueOf(0L);
                else if (t == float.class) args[i] = Float.valueOf(0.0f);
                else if (t == double.class) args[i] = Double.valueOf(0.0);
                else if (t == byte.class) args[i] = Byte.valueOf((byte) 0);
                else if (t == short.class) args[i] = Short.valueOf((short) 0);
                else if (t == char.class) args[i] = Character.valueOf('\0');
                else args[i] = null;
            }
            return best.newInstance(args);
        } catch (Throwable t) {
            try {
                Class<?> uc = Class.forName("sun.misc.Unsafe");
                Field f = uc.getDeclaredField("theUnsafe");
                f.setAccessible(true);
                Object u = f.get(null);
                return uc.getMethod("allocateInstance", Class.class).invoke(u, cls);
            } catch (Throwable t2) {
                Log.e(TAG, "newBlankInstance failed for " + cls.getName(), t2);
                return null;
            }
        }
    }

    private static Object buildOpenGateResource() {
        try {
            Class<?> cls = cachedExtraResCls;
            if (cls == null) return null;
            Object res = null;
            if (cachedSampleUpdater != null && cachedSampleResMethod != null) {
                try {
                    res = cachedSampleResMethod.invoke(cachedSampleUpdater, Integer.valueOf(getCurrentMode()));
                } catch (Throwable ignored) {
                }
            }
            if (res == null) res = newBlankInstance(cls);
            if (res == null) return null;
            // Clear any non-primitive/non-String field (e.g. ComponentData i)
            for (Field f : cls.getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers())) continue;
                Class<?> ft = f.getType();
                if (!ft.isPrimitive() && ft != String.class) {
                    f.setAccessible(true);
                    f.set(res, null);
                }
            }
            if (cachedResIconFld != null) cachedResIconFld.setInt(res, cachedOgIconRes);
            if (cachedResBgFld != null) cachedResBgFld.setInt(res, 0);
            if (cachedResTextIdFld != null) cachedResTextIdFld.setInt(res, -1);
            if (cachedResDescIdFld != null) cachedResDescIdFld.setInt(res, -1);
            if (cachedResStrFlds != null) {
                for (Field sf : cachedResStrFlds) {
                    sf.set(res, "Open Gate");
                }
            }
            if (cachedResBoolFlds != null) {
                // Canonical Lq2/a; booleans: [0]=g(isActivated), [1]=h(isEnable/showText), [2]=j(isDisable)
                if (cachedResBoolFlds.length > 0) cachedResBoolFlds[0].setBoolean(res, openGateEnabled);
                if (cachedResBoolFlds.length > 1) cachedResBoolFlds[1].setBoolean(res, true);
                if (cachedResBoolFlds.length > 2) cachedResBoolFlds[2].setBoolean(res, false);
            }
            return res;
        } catch (Throwable t) {
            Log.e(TAG, "buildOpenGateResource error", t);
            return null;
        }
    }

    private static void handleOpenGateClick(View v) {
        try {
            Context ctx = v.getContext();
            openGateEnabled = !openGateEnabled;
            openGateLoaded = true;
            syncOpenGateProp();
            Context app = resolveAppContext(ctx);
            if (app != null) {
                app.getSharedPreferences(OG_PREFS_NAME, Context.MODE_PRIVATE)
                        .edit().putBoolean(OG_PREF_KEY, openGateEnabled).apply();
            }
            int mode = getCurrentMode();
            if (mode != 162 && mode != 180) mode = 162;
            Log.i(TAG, "OpenGate clicked -> " + openGateEnabled + " (mode=" + mode + ")");

            // Unwrap Activity (com.android.camera.Camera) and reload module via StartControl
            Activity act = null;
            Context cur = ctx;
            while (cur instanceof ContextWrapper) {
                if (cur instanceof Activity) {
                    act = (Activity) cur;
                    break;
                }
                cur = ((ContextWrapper) cur).getBaseContext();
            }
            if (act == null) return;

            ClassLoader cl = act.getClass().getClassLoader();
            Class<?> scCls = Class.forName(
                    "com.android.camera.module.loader.base.StartControl", false, cl);
            Object sc = scCls.getMethod("create", int.class).invoke(null, Integer.valueOf(mode));
            sc = scCls.getMethod("setViewConfigType", int.class).invoke(sc, Integer.valueOf(2));
            sc = scCls.getMethod("setResetType", int.class).invoke(sc, Integer.valueOf(64));
            sc = scCls.getMethod("setNeedBlurAnimation", boolean.class).invoke(sc, Boolean.TRUE);

            for (Method m : act.getClass().getMethods()) {
                Class<?>[] pt = m.getParameterTypes();
                if (pt.length == 1 && pt[0] == scCls && m.getReturnType() == void.class) {
                    m.setAccessible(true);
                    m.invoke(act, sc);
                    Log.i(TAG, "OpenGate triggered reload via " + act.getClass().getSimpleName() + "." + m.getName());
                    return;
                }
            }
        } catch (Throwable t) {
            Log.e(TAG, "handleOpenGateClick error", t);
        }
    }

    private static void applyOpenGateProfile(Object userRecordSetting) {
        ensureOpenGatePref(null);
        Field profFld = null;
        Field sizeFld = null;
        Field rangeFld = null;
        for (Field f : userRecordSetting.getClass().getDeclaredFields()) {
            if (Modifier.isStatic(f.getModifiers())) continue;
            if (f.getType() == CamcorderProfile.class && profFld == null) {
                f.setAccessible(true);
                profFld = f;
            } else if (f.getType() == Size.class && sizeFld == null) {
                f.setAccessible(true);
                sizeFld = f;
            } else if (f.getType() == Range.class && rangeFld == null) {
                f.setAccessible(true);
                rangeFld = f;
            }
        }
        if (profFld == null) return;
        try {
            CamcorderProfile p = (CamcorderProfile) profFld.get(userRecordSetting);
            if (p == null) return;
            int mode = getCurrentMode();
            boolean logOn = isProVideoLogEnabled();
            boolean hevc = (p.videoCodec == 5); // MediaRecorder.VideoEncoder.HEVC
            if (openGateEnabled && (mode == 162 || mode == 180)) {
                // Native 8.08MP 4:3 Open Gate (30fps default, respects optional 24fps cinema mode)
                int ogFps = (p.videoFrameRate == 24) ? 24 : 30;
                p.videoFrameWidth = 3280;
                p.videoFrameHeight = 2464;
                p.videoFrameRate = ogFps;
                p.videoBitRate = logOn ? (hevc ? 63000000 : 78000000) : (hevc ? 45000000 : 58000000);
                if (rangeFld != null) {
                    rangeFld.set(userRecordSetting, Range.create(Integer.valueOf(ogFps), Integer.valueOf(ogFps)));
                }
                Log.i(TAG, "OpenGate 4:3 active (mode=" + mode + " log=" + logOn
                        + " 3280x2464@" + ogFps + "fps br=" + p.videoBitRate + ")");
            } else if (mode == 162 || mode == 180) {
                // Smart bitrate split: daily SDR sweet-spot (-35-40% size) vs high-bitrate Canon Log
                long pixels = (long) p.videoFrameWidth * (long) p.videoFrameHeight;
                if (logOn) {
                    if (pixels >= 7000000L) {
                        p.videoBitRate = hevc ? 63000000 : 78000000;
                    } else if (pixels >= 1800000L) {
                        p.videoBitRate = hevc ? 33000000 : 42000000;
                    } else {
                        p.videoBitRate = hevc ? 19000000 : 25000000;
                    }
                } else {
                    if (pixels >= 7000000L) {
                        p.videoBitRate = hevc ? 45000000 : 58000000;
                    } else if (pixels >= 1800000L) {
                        if (p.videoFrameRate >= 50) {
                            p.videoBitRate = hevc ? 28000000 : 36000000;
                        } else {
                            p.videoBitRate = hevc ? 20000000 : 26000000;
                        }
                    } else {
                        p.videoBitRate = hevc ? 12000000 : 16000000;
                    }
                }
                Log.i(TAG, (logOn ? "LOG" : "SDR") + " bitrate (" + p.videoFrameWidth + "x" + p.videoFrameHeight
                        + "@" + p.videoFrameRate + " hevc=" + hevc + " br=" + p.videoBitRate + ")");
            }
            if (sizeFld != null) {
                sizeFld.set(userRecordSetting, new Size(p.videoFrameWidth, p.videoFrameHeight));
            }
        } catch (Throwable t) {
            Log.e(TAG, "applyOpenGateProfile error", t);
        }
    }
}
