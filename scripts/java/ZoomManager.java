import android.animation.ValueAnimator;
import android.app.Activity;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.SharedPreferences;
import android.content.res.Resources;
import android.graphics.SurfaceTexture;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.TonemapCurve;
import android.media.CamcorderProfile;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.media.MediaMetadataRetriever;
import android.media.MediaMuxer;
import android.media.MediaScannerConnection;
import android.net.Uri;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLExt;
import android.opengl.EGLSurface;
import android.opengl.GLES11Ext;
import android.opengl.GLES20;
import android.opengl.Matrix;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.util.Log;
import android.util.Range;
import android.util.Size;
import android.view.Surface;
import android.view.View;
import android.view.animation.LinearInterpolator;
import android.widget.Toast;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.lang.ref.WeakReference;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.lang.reflect.Proxy;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;
import java.util.ArrayList;
import java.util.IdentityHashMap;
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
public final class ZoomManager implements ValueAnimator.AnimatorUpdateListener, InvocationHandler,
        Runnable, SurfaceTexture.OnFrameAvailableListener {
    private static final int ROLE_TICK = 0;
    private static final int ROLE_OG_RES = 1;
    private static final int ROLE_OG_CLICK = 2;
    private static final int ROLE_AUTO_RESUME = 3;
    private static final int ROLE_TIMER_SYNC = 4;
    private static final int ROLE_STITCH = 5;
    private static final int ROLE_THUMB = 6;
    private static final int ROLE_FRAME_CB = 7;
    private static final int ROLE_TOAST = 8;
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
    private static final float UW_TO_1X_MS = 175.0f;             // brisk ease-in 0.6x -> 1x (no slow tail before switch)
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
    private static Method cachedGlobalGetStr = null;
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
    private static boolean oplusChecked = false;
    private static boolean isOplusRom = false;
    private static Class<?> cachedExifCls = null;
    private static Method cachedExifSetAttr = null;

    private static final int SEG_URI = 0;
    private static final int SEG_PATH = 1;
    private static final int SEG_CV = 2;
    private static final int SEG_DONE = 3;

    private Object arg0;
    private Object arg1;
    private Object arg2;
    private int argInt;
    private final Object[] cbState;

    private ZoomManager(int role) {
        this.role = role;
        this.cbState = null;
    }

    private ZoomManager(int role, Object a0, Object a1, Object a2, int ai) {
        this.role = role;
        this.arg0 = a0;
        this.arg1 = a1;
        this.arg2 = a2;
        this.argInt = ai;
        this.cbState = (role == ROLE_FRAME_CB) ? new Object[]{a0, a1} : null;
    }

    @Override
    public void onFrameAvailable(SurfaceTexture surfaceTexture) {
        if (cbState == null) return;
        Object lock = cbState[0];
        boolean[] ready = (boolean[]) cbState[1];
        synchronized (lock) {
            ready[0] = true;
            lock.notifyAll();
        }
    }

    @Override
    public void run() {
        switch (role) {
            case ROLE_AUTO_RESUME:
                runAutoResume((Activity) arg0, arg1, (Class<?>) arg2, argInt);
                break;
            case ROLE_TIMER_SYNC:
                runTimerSync(arg0, argInt);
                break;
            case ROLE_STITCH:
                @SuppressWarnings("unchecked")
                List<Object[]> clips = (List<Object[]>) arg2;
                @SuppressWarnings("unchecked")
                WeakReference<Object> ref = (WeakReference<Object>) arg1;
                mergeAndPublish((Context) arg0, ref, clips);
                break;
            case ROLE_THUMB:
                try {
                    Method m = arg0.getClass().getDeclaredMethod("updateVideoThumbnail");
                    m.setAccessible(true);
                    m.invoke(arg0);
                } catch (Throwable ignored) {
                }
                break;
            case ROLE_TOAST:
                try {
                    if (arg0 instanceof Context && arg1 instanceof String) {
                        Toast.makeText((Context) arg0, (String) arg1, argInt).show();
                    }
                } catch (Throwable ignored) {
                }
                break;
        }
    }

    private static void showToast(Context ctx, String msg, int duration) {
        if (ctx == null || msg == null) return;
        MAIN_HANDLER.post(new ZoomManager(ROLE_TOAST, ctx.getApplicationContext(), msg, null, duration));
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
            if (tryTagLivePhoto(obj)) {
                return null;
            }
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

    private static boolean tryTagLivePhoto(Object obj) {
        Class<?> cls = obj.getClass();
        Method setAttr = null;
        if (cls == cachedExifCls) {
            setAttr = cachedExifSetAttr;
        } else if (cachedExifCls == null) {
            boolean hasByteOrder = false;
            for (Field f : cls.getDeclaredFields()) {
                if (f.getType() == ByteOrder.class) {
                    hasByteOrder = true;
                    break;
                }
            }
            if (hasByteOrder) {
                Method found = null;
                int count = 0;
                for (Method m : cls.getDeclaredMethods()) {
                    Class<?>[] pts = m.getParameterTypes();
                    if (Modifier.isPublic(m.getModifiers()) && !Modifier.isStatic(m.getModifiers()) &&
                            m.getReturnType() == Void.TYPE && pts.length == 2 &&
                            pts[0] == String.class && pts[1] == String.class) {
                        found = m;
                        count++;
                    }
                }
                if (count == 1 && found != null) {
                    cachedExifCls = cls;
                    cachedExifSetAttr = found;
                    setAttr = found;
                }
            }
        }
        if (setAttr == null) return false;
        try {
            setAttr.invoke(obj, "motionPhoto", "1");
            if (!oplusChecked) {
                isOplusRom = new File("/my_product").isDirectory();
                oplusChecked = true;
            }
            if (isOplusRom) {
                setAttr.invoke(obj, "UserComment", "Oplus_8388608");
            }
            Log.d(TAG, "tagLivePhoto: motionPhoto=1 oplus=" + isOplusRom);
        } catch (Throwable t) {
            Log.e(TAG, "tagLivePhoto error", t);
        }
        return true;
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
        boolean uwToOneBtn = (lastMode == 0 && animStartRatio < 0.96f
                && target >= 0.995f && target <= 1.005f);
        float next;
        boolean done = false;
        if (uwToOneBtn) {
            float dur = UW_TO_1X_MS * Math.min(1.0f, (1.0f - animStartRatio) / 0.40f);
            if (dur < 80.0f) dur = 80.0f;
            float t = (totalElapsed + 16.0f) / dur;
            if (t >= 1.0f) {
                next = 1.0f;
                done = true;
            } else {
                float ease = 0.35f * t + 0.65f * t * t;
                next = (float) (animStartRatio * Math.pow(target / animStartRatio, ease));
            }
        } else if (target <= cur) {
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
        if (!done) {
            done = Math.abs(target - next) < SNAP_EPSILON || sinceRetarget >= MAX_ANIM_MS;
        }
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
                        Method ms = findTwoArgGetter(obj.getClass(), "l", String.class);
                        if (mg != null && mi != null) {
                            cachedDataGlobal = obj;
                            cachedGlobalGetBool = mg;
                            cachedGlobalGetInt = mi;
                            cachedGlobalGetStr = ms;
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
            if (openGateEnabled && (mode == 162 || mode == 180) && !"1".equals(getGlobalCamId())) {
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

    // ==================== Rear <-> Front Video Switch & HW Merger ====================
    private static final Object VIDEO_LOCK = new Object();
    private static final Handler MAIN_HANDLER = new Handler(Looper.getMainLooper());
    private static final List<Object[]> sSegments = new ArrayList<Object[]>();
    private static final IdentityHashMap<Object, Object[]> sModToSeg = new IdentityHashMap<Object, Object[]>();
    private static boolean sSwitchPending = false;
    private static String sActiveSessionCamId = "0";
    private static String sSavedRearQuality = null;
    private static String sSavedRearHsr = null;
    private static String sSavedFrontQuality = null;
    private static String sSavedFrontHsr = null;
    private static boolean sSavedFrontSet = false;
    private static long sAccumulatedMs = 0L;
    private static long sSwitchRequestedUptime = 0L;
    private static long sLastAutoClickMs = 0L;
    private static boolean sTimerSynced = false;
    private static WeakReference<Object> sPendingNewVm = null;
    private static WeakReference<Activity> sSwitchAct = null;
    private static Object sSwitchOldVm = null;
    private static Class<?> sSwitchVmCls = null;
    private static Runnable sPendingResumeTask = null;
    private static WeakReference<Object> sTriggeredVm = null;

    private static Method mVmCheckShutter = null;
    private static Method mVmCheckRecBtn = null;
    private static Method mVmShutterClick = null;
    private static Method mVmStartRec = null;
    private static Field fldVmHandler = null;
    private static Field fldVmWaitShutter = null;
    private static Field fldVmInStartFocus = null;
    private static boolean sVmHooksResolved = false;

    private static Field fldRuntimeInfo = null;
    private static Field fldUserRecSetting = null;
    private static Field fldCallback = null;
    private static Field fldRtRecording = null;
    private static Field fldRtPaused = null;
    private static Field fldRtPausedDur = null;
    private static Field fldRtStartMs = null;
    private static Field fldRtResumeMs = null;
    private static Field fldUrsVideoFile = null;
    private static Field fldVfUri = null;
    private static Field fldVfCv = null;
    private static Field fldVfPath = null;

    private static String getGlobalCamId() {
        try {
            if (!ensureDataGlobal() || cachedGlobalGetStr == null) return "0";
            Object s = cachedGlobalGetStr.invoke(cachedDataGlobal, "pref_camera_id_key", "0");
            return (s instanceof String) ? (String) s : "0";
        } catch (Throwable ignored) {
            return "0";
        }
    }

    private static Field findFieldHierarchy(Class<?> cls, String name) {
        for (Class<?> c = cls; c != null && c != Object.class; c = c.getSuperclass()) {
            try {
                Field f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (Throwable ignored) {
            }
        }
        return null;
    }

    private static boolean ensureRuntimeFields(Object rt) {
        if (fldRtRecording != null && fldRtStartMs != null) return true;
        Field rec = null, paused = null;
        ArrayList<Field> longs = new ArrayList<Field>();
        ArrayList<Field> bools = new ArrayList<Field>();
        for (Field f : rt.getClass().getDeclaredFields()) {
            if (Modifier.isStatic(f.getModifiers())) continue;
            f.setAccessible(true);
            if (f.getType() == boolean.class) {
                if (Modifier.isVolatile(f.getModifiers())) rec = f;
                else bools.add(f);
            } else if (f.getType() == long.class) {
                longs.add(f);
            }
        }
        sortFieldsByName(bools);
        sortFieldsByName(longs);
        if (rec == null || longs.size() < 3) return false;
        paused = bools.isEmpty() ? null : bools.get(0);
        fldRtRecording = rec;
        fldRtPaused = paused;
        fldRtPausedDur = longs.get(0); // b
        fldRtStartMs = longs.get(1);   // c
        fldRtResumeMs = longs.get(2);  // e
        return true;
    }

    private static Object getRuntimeInfo(Object vm) {
        try {
            if (fldRuntimeInfo == null) fldRuntimeInfo = findFieldHierarchy(vm.getClass(), "mRecordRuntimeInfo");
            return (fldRuntimeInfo != null) ? fldRuntimeInfo.get(vm) : null;
        } catch (Throwable ignored) {
            return null;
        }
    }

    private static Object getVideoFileObj(Object vm) {
        try {
            if (fldUserRecSetting == null) fldUserRecSetting = findFieldHierarchy(vm.getClass(), "mUserRecordSetting");
            Object urs = (fldUserRecSetting != null) ? fldUserRecSetting.get(vm) : null;
            if (urs == null) return null;
            if (fldUrsVideoFile != null) return fldUrsVideoFile.get(urs);
            for (Field f : urs.getClass().getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers())) continue;
                f.setAccessible(true);
                Object v = f.get(urs);
                if (v == null) continue;
                boolean hasUri = false, hasCv = false;
                for (Field vf : v.getClass().getDeclaredFields()) {
                    if (vf.getType() == Uri.class) hasUri = true;
                    else if (vf.getType() == ContentValues.class) hasCv = true;
                }
                if (hasUri && hasCv) {
                    fldUrsVideoFile = f;
                    ensureVideoFileFields(v);
                    return v;
                }
            }
        } catch (Throwable t) {
            Log.e(TAG, "getVideoFileObj error", t);
        }
        return null;
    }

    private static void ensureVideoFileFields(Object vf) {
        if (fldVfUri != null && fldVfCv != null) return;
        ArrayList<Field> uris = new ArrayList<Field>();
        ArrayList<Field> strs = new ArrayList<Field>();
        Field cv = null;
        for (Field f : vf.getClass().getDeclaredFields()) {
            if (Modifier.isStatic(f.getModifiers())) continue;
            f.setAccessible(true);
            if (f.getType() == Uri.class) uris.add(f);
            else if (f.getType() == ContentValues.class && cv == null) cv = f;
            else if (f.getType() == String.class) strs.add(f);
        }
        sortFieldsByName(uris);
        sortFieldsByName(strs);
        fldVfUri = uris.isEmpty() ? null : uris.get(0);
        fldVfCv = cv;
        if (!strs.isEmpty()) {
            fldVfPath = strs.get(strs.size() - 1); // h = full file path (after g = title)
        }
    }

    private static void populateSegFromVideoFile(Object vf, Object[] seg) {
        if (vf == null) return;
        ensureVideoFileFields(vf);
        try {
            if (fldVfUri != null) {
                Uri u = (Uri) fldVfUri.get(vf);
                if (u != null) seg[SEG_URI] = u;
            }
            if (fldVfCv != null) {
                ContentValues cv = (ContentValues) fldVfCv.get(vf);
                if (cv != null) seg[SEG_CV] = new ContentValues(cv);
            }
            if (fldVfPath != null) {
                String p = (String) fldVfPath.get(vf);
                if (p != null && p.startsWith("/")) seg[SEG_PATH] = p;
            }
            if (seg[SEG_PATH] == null && seg[SEG_CV] != null) {
                String p = ((ContentValues) seg[SEG_CV]).getAsString("_data");
                if (p != null && p.startsWith("/")) seg[SEG_PATH] = p;
            }
        } catch (Throwable ignored) {
        }
    }

    private static int readModuleIndex(Object vm) {
        try {
            Method m = vm.getClass().getMethod("getModuleIndex");
            Object r = m.invoke(vm);
            if (r instanceof Integer) return ((Integer) r).intValue();
        } catch (Throwable ignored) {
        }
        return getCurrentMode();
    }

    private static Activity getVmActivity(Object vm) {
        try {
            if (fldCallback == null) fldCallback = findFieldHierarchy(vm.getClass(), "mCallback");
            Object cb = (fldCallback != null) ? fldCallback.get(vm) : null;
            return (cb instanceof Activity) ? (Activity) cb : null;
        } catch (Throwable ignored) {
            return null;
        }
    }

    private static Object findNewVideoModule(Activity act, Object oldVm, Class<?> vmCls) {
        for (Class<?> c = act.getClass(); c != null && c != Object.class; c = c.getSuperclass()) {
            for (Field f : c.getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers())) continue;
                try {
                    f.setAccessible(true);
                    Object v = f.get(act);
                    if (v != null && v != oldVm && vmCls.isInstance(v)) {
                        return v;
                    }
                } catch (Throwable ignored) {
                }
            }
        }
        return null;
    }

    private static void ensureVmHooks(Class<?> vmCls) {
        if (sVmHooksResolved) return;
        sVmHooksResolved = true;
        try {
            mVmCheckShutter = vmCls.getMethod("checkShutterCondition");
            mVmCheckShutter.setAccessible(true);
        } catch (Throwable ignored) {}
        try {
            mVmCheckRecBtn = vmCls.getDeclaredMethod("checkRecordButtonCondition");
            mVmCheckRecBtn.setAccessible(true);
        } catch (Throwable ignored) {}
        try {
            mVmShutterClick = vmCls.getMethod("onShutterButtonClick", int.class);
            mVmShutterClick.setAccessible(true);
        } catch (Throwable ignored) {}
        try {
            mVmStartRec = vmCls.getMethod("startVideoRecording");
            mVmStartRec.setAccessible(true);
        } catch (Throwable ignored) {}
        fldVmHandler = findFieldHierarchy(vmCls, "mHandler");
        fldVmWaitShutter = findFieldHierarchy(vmCls, "mWaitingShutterSoundFinish");
        fldVmInStartFocus = findFieldHierarchy(vmCls, "mInStartingFocusRecording");
    }

    private static boolean canStartRecordNow(Object curVm) {
        try {
            if (mVmCheckShutter != null && !Boolean.TRUE.equals(mVmCheckShutter.invoke(curVm))) return false;
            if (mVmCheckRecBtn != null && !Boolean.TRUE.equals(mVmCheckRecBtn.invoke(curVm))) return false;
            return true;
        } catch (Throwable ignored) {
            return true;
        }
    }

    private static void flushDelayedStart(Object curVm) {
        try {
            if (mVmStartRec == null || fldVmWaitShutter == null || fldVmHandler == null) return;
            if (fldVmInStartFocus != null && fldVmInStartFocus.getBoolean(curVm)) return;
            if (!fldVmWaitShutter.getBoolean(curVm)) return;
            Handler h = (Handler) fldVmHandler.get(curVm);
            if (h != null) h.removeMessages(71);
            fldVmWaitShutter.setBoolean(curVm, false);
            mVmStartRec.invoke(curVm);
        } catch (Throwable t) {
            Log.e(TAG, "flushDelayedStart error", t);
        }
    }

    private static void scheduleAutoResume(Activity act, Object oldVm, Class<?> vmCls, int attempt) {
        Runnable prev = sPendingResumeTask;
        if (prev != null) MAIN_HANDLER.removeCallbacks(prev);
        ZoomManager task = new ZoomManager(ROLE_AUTO_RESUME, act, oldVm, vmCls, attempt);
        sPendingResumeTask = task;
        MAIN_HANDLER.postDelayed(task, attempt == 0 ? 40L : 15L);
    }

    private static void runAutoResume(Activity act, Object oldVm, Class<?> vmCls, int attempt) {
        boolean readyPrev = false;
        Object mappedVm = null;
        synchronized (VIDEO_LOCK) {
            if (!sSwitchPending) return;
            if (sSegments.isEmpty() || Boolean.TRUE.equals(sSegments.get(sSegments.size() - 1)[SEG_DONE])) {
                readyPrev = true;
            }
            if (sPendingNewVm != null) {
                Object cand = sPendingNewVm.get();
                if (cand != null && cand != oldVm) mappedVm = cand;
            }
        }
        if (act == null || act.isFinishing() || act.isDestroyed()) {
            synchronized (VIDEO_LOCK) {
                sSwitchPending = false;
                sPendingNewVm = null;
                sSwitchAct = null;
                sSwitchOldVm = null;
                sTriggeredVm = null;
            }
            return;
        }
        if (readyPrev) {
            Object curVm = (mappedVm != null) ? mappedVm : findNewVideoModule(act, oldVm, vmCls);
            if (curVm != null) {
                try {
                    Object rt = getRuntimeInfo(curVm);
                    boolean alreadyRec = rt != null && ensureRuntimeFields(rt) && fldRtRecording.getBoolean(rt);
                    if (alreadyRec) {
                        synchronized (VIDEO_LOCK) {
                            sSwitchPending = false;
                            sPendingNewVm = null;
                            sSwitchAct = null;
                            sSwitchOldVm = null;
                            sTriggeredVm = null;
                        }
                        scheduleTimerSync(curVm, 0);
                        Log.i(TAG, "Auto-resumed recording on switched camera");
                        return;
                    }
                    ensureVmHooks(curVm.getClass());
                    long now = SystemClock.uptimeMillis();
                    Object trig = (sTriggeredVm != null) ? sTriggeredVm.get() : null;
                    boolean sameTrig = (trig == curVm && now - sLastAutoClickMs < 2500L);
                    if (!sameTrig && now - sLastAutoClickMs >= 500L && canStartRecordNow(curVm)) {
                        sTriggeredVm = new WeakReference<Object>(curVm);
                        sLastAutoClickMs = now;
                        Method mc = (mVmShutterClick != null) ? mVmShutterClick : curVm.getClass().getMethod("onShutterButtonClick", int.class);
                        mc.invoke(curVm, Integer.valueOf(10));
                        flushDelayedStart(curVm);
                    }
                } catch (Throwable t) {
                    Log.e(TAG, "autoResume click error", t);
                }
            }
        }
        if (attempt < 240) {
            scheduleAutoResume(act, oldVm, vmCls, attempt + 1);
        } else {
            Log.w(TAG, "Auto-resume timed out; saving existing segments");
            List<Object[]> fallback = null;
            synchronized (VIDEO_LOCK) {
                sSwitchPending = false;
                sPendingNewVm = null;
                sSwitchAct = null;
                sSwitchOldVm = null;
                sTriggeredVm = null;
                sAccumulatedMs = 0L;
                if (!sSegments.isEmpty()) {
                    fallback = new ArrayList<Object[]>(sSegments);
                    sSegments.clear();
                }
            }
            if (fallback != null) startStitchAsync(act.getApplicationContext(), null, fallback);
        }
    }

    private static void scheduleTimerSync(Object vm, int attempt) {
        MAIN_HANDLER.postDelayed(new ZoomManager(ROLE_TIMER_SYNC, vm, null, null, attempt), 20L);
    }

    private static void runTimerSync(Object vm, int attempt) {
        long acc;
        long reqUp;
        synchronized (VIDEO_LOCK) {
            if (sTimerSynced || sAccumulatedMs <= 0L) return;
            acc = sAccumulatedMs;
            reqUp = sSwitchRequestedUptime;
        }
        Object rt = getRuntimeInfo(vm);
        if (rt != null && ensureRuntimeFields(rt)) {
            try {
                boolean isRec = fldRtRecording.getBoolean(rt);
                long cVal = fldRtStartMs.getLong(rt);
                if (isRec && cVal >= reqUp) {
                    synchronized (VIDEO_LOCK) {
                        if (!sTimerSynced) {
                            fldRtStartMs.setLong(rt, cVal - acc);
                            if (fldRtResumeMs != null) {
                                long eVal = fldRtResumeMs.getLong(rt);
                                if (eVal >= reqUp) fldRtResumeMs.setLong(rt, eVal - acc);
                            }
                            sTimerSynced = true;
                            Log.i(TAG, "Timer synced across switch (+ms=" + acc + ")");
                        }
                    }
                    return;
                }
            } catch (Throwable ignored) {
            }
        }
        if (attempt < 125) scheduleTimerSync(vm, attempt + 1);
    }

    private static void snapshotRearFps(Object vm) {
        try {
            Context app = resolveAppContext(getVmActivity(vm));
            if (app == null) return;
            SharedPreferences sp = app.getSharedPreferences("camera_settings_simple_mode_local_0", Context.MODE_PRIVATE);
            String q = sp.getString("pref_video_quality_key", null);
            String h = sp.getString("pref_camera_hsr_value_key", null);
            SharedPreferences sp1 = app.getSharedPreferences("camera_settings_simple_mode_local_1", Context.MODE_PRIVATE);
            String fqPrev = sp1.getString("pref_video_quality_key", null);
            String fhPrev = sp1.getString("pref_camera_hsr_value_key", null);
            synchronized (VIDEO_LOCK) {
                if (q != null && !q.isEmpty()) sSavedRearQuality = q;
                sSavedRearHsr = h;
                if (!sSavedFrontSet) {
                    sSavedFrontQuality = fqPrev;
                    sSavedFrontHsr = fhPrev;
                    sSavedFrontSet = true;
                }
            }
            if (q != null && !q.isEmpty()) {
                String tq = q;
                if (tq.startsWith("8,") || tq.startsWith("12,")) {
                    int comma = tq.indexOf(',');
                    tq = "6" + tq.substring(comma);
                } else if ("8".equals(tq) || "12".equals(tq)) {
                    tq = "6";
                }
                SharedPreferences.Editor ed = sp1.edit();
                ed.putString("pref_video_quality_key", tq);
                if (h != null && !h.isEmpty()) {
                    ed.putString("pref_camera_hsr_value_key", h);
                } else {
                    ed.remove("pref_camera_hsr_value_key");
                }
                ed.commit();
                Log.i(TAG, "Synced Front FPS to Rear: q=" + tq + " h=" + h);
            }
        } catch (Throwable ignored) {
        }
    }

    private static void restoreFrontFpsIfNeeded(Context ctx) {
        try {
            if (ctx == null) return;
            Context app = ctx.getApplicationContext();
            if (app == null) app = ctx;
            String fq;
            String fh;
            synchronized (VIDEO_LOCK) {
                if (!sSavedFrontSet) return;
                fq = sSavedFrontQuality;
                fh = sSavedFrontHsr;
                sSavedFrontQuality = null;
                sSavedFrontHsr = null;
                sSavedFrontSet = false;
            }
            SharedPreferences.Editor ed = app.getSharedPreferences("camera_settings_simple_mode_local_1", Context.MODE_PRIVATE).edit();
            if (fq != null && !fq.isEmpty()) ed.putString("pref_video_quality_key", fq);
            else ed.remove("pref_video_quality_key");
            if (fh != null && !fh.isEmpty()) ed.putString("pref_camera_hsr_value_key", fh);
            else ed.remove("pref_camera_hsr_value_key");
            ed.commit();
        } catch (Throwable ignored) {
        }
    }

    private static void restoreRearFpsIfNeeded(Object vm) {
        try {
            String sq, sh;
            synchronized (VIDEO_LOCK) {
                sq = sSavedRearQuality;
                sh = sSavedRearHsr;
            }
            if (sq == null) return;
            Context app = resolveAppContext(getVmActivity(vm));
            if (app == null) return;
            SharedPreferences sp = app.getSharedPreferences("camera_settings_simple_mode_local_0", Context.MODE_PRIVATE);
            String cq = sp.getString("pref_video_quality_key", null);
            String ch = sp.getString("pref_camera_hsr_value_key", null);
            if (!sq.equals(cq) || (sh != null && !sh.equals(ch))) {
                SharedPreferences.Editor ed = sp.edit().putString("pref_video_quality_key", sq);
                if (sh != null) ed.putString("pref_camera_hsr_value_key", sh);
                else ed.remove("pref_camera_hsr_value_key");
                ed.commit();
                Log.i(TAG, "Restored Rear FPS prefs: quality=" + sq + " hsr=" + sh);
            }
        } catch (Throwable ignored) {
        }
    }

    /** Hooked at VideoModule.stopVideoRecording(fromRelease=true). */
    public static Object b(Object vm) {
        if (vm == null || !"VideoModule".equals(vm.getClass().getSimpleName())) return null;
        try {
            int mode = readModuleIndex(vm);
            if (mode != 162) return null;
            Object rt = getRuntimeInfo(vm);
            boolean rtOk = (rt != null && ensureRuntimeFields(rt));
            boolean isRec = rtOk && fldRtRecording.getBoolean(rt);
            String newCamId = getGlobalCamId();
            String oldCamId;
            synchronized (VIDEO_LOCK) {
                oldCamId = sActiveSessionCamId;
            }
            if (!isRec) return null;

            boolean isCameraSwitch = !newCamId.equals(oldCamId);
            if (!isCameraSwitch) {
                return null; // User backgrounded / screen off — don't auto-resume
            }
            if (!oldCamId.equals(newCamId)) {
                if ("0".equals(oldCamId)) {
                    snapshotRearFps(vm);
                } else if ("0".equals(newCamId)) {
                    restoreRearFpsIfNeeded(vm);
                    restoreFrontFpsIfNeeded(resolveAppContext(getVmActivity(vm)));
                }
            }

            long elapsed;
            if (fldRtPaused != null && fldRtPaused.getBoolean(rt) && fldRtPausedDur != null) {
                elapsed = fldRtPausedDur.getLong(rt);
            } else {
                elapsed = Math.max(0L, SystemClock.uptimeMillis() - fldRtStartMs.getLong(rt));
            }
            Object[] seg = new Object[4];
            seg[SEG_DONE] = Boolean.FALSE;
            populateSegFromVideoFile(getVideoFileObj(vm), seg);
            Activity act = getVmActivity(vm);
            if (act == null || (seg[SEG_URI] == null && seg[SEG_PATH] == null)) {
                return null;
            }

            synchronized (VIDEO_LOCK) {
                sAccumulatedMs = Math.max(sAccumulatedMs, elapsed);
                sSegments.add(seg);
                sModToSeg.put(vm, seg);
                sSwitchPending = true;
                sSwitchRequestedUptime = SystemClock.uptimeMillis();
                sLastAutoClickMs = 0L;
                sSwitchAct = new WeakReference<Activity>(act);
                sSwitchOldVm = vm;
                sSwitchVmCls = vm.getClass();
            }
            Log.i(TAG, "Flip during recording: cam " + oldCamId + "->" + newCamId
                    + " seg#" + sSegments.size() + " elapsed=" + elapsed + "ms");
            scheduleAutoResume(act, vm, vm.getClass(), 0);
        } catch (Throwable t) {
            Log.e(TAG, "VideoFlip b() error", t);
        }
        return null;
    }

    /** Hooked at VideoModule.startRecordSession(). */
    public static Object c(Object vm) {
        if (vm == null || !"VideoModule".equals(vm.getClass().getSimpleName())) return null;
        try {
            if (readModuleIndex(vm) != 162) return null;
            String camId = getGlobalCamId();
            boolean syncTimer = false;
            synchronized (VIDEO_LOCK) {
                sActiveSessionCamId = camId;
                if (sSwitchPending) {
                    sPendingNewVm = new WeakReference<Object>(vm);
                    sTimerSynced = false;
                    syncTimer = (sAccumulatedMs > 0L);
                } else {
                    sPendingNewVm = null;
                    sSegments.clear();
                    sModToSeg.clear();
                    sAccumulatedMs = 0L;
                    if ("0".equals(camId)) {
                        sSavedRearQuality = null;
                        sSavedRearHsr = null;
                    }
                }
            }
            if ("0".equals(camId) && !syncTimer) {
                snapshotRearFps(vm);
            }
            if (syncTimer) {
                scheduleTimerSync(vm, 0);
            }
        } catch (Throwable t) {
            Log.e(TAG, "VideoFlip c() error", t);
        }
        return null;
    }

    /** Hooked at VideoModule.trySaveVidoeFile(postProcessingSucceed). */
    public static Object d(Object vm) {
        if (vm == null || !"VideoModule".equals(vm.getClass().getSimpleName())) return null;
        try {
            Object vf = getVideoFileObj(vm);
            Object[] matched;
            List<Object[]> mergeList = null;
            synchronized (VIDEO_LOCK) {
                matched = sModToSeg.remove(vm);
                if (matched != null) {
                    populateSegFromVideoFile(vf, matched);
                    matched[SEG_DONE] = Boolean.TRUE;
                    VIDEO_LOCK.notifyAll();
                    if (vf != null && fldVfUri != null) {
                        fldVfUri.set(vf, null);
                    }
                    if ("0".equals(getGlobalCamId())) {
                        restoreRearFpsIfNeeded(vm);
                    }
                    Activity sa = (sSwitchAct != null) ? sSwitchAct.get() : null;
                    if (sa != null && sSwitchPending) {
                        Runnable prev = sPendingResumeTask;
                        if (prev != null) MAIN_HANDLER.removeCallbacks(prev);
                        ZoomManager task = new ZoomManager(ROLE_AUTO_RESUME, sa, sSwitchOldVm, sSwitchVmCls, 1);
                        sPendingResumeTask = task;
                        MAIN_HANDLER.post(task);
                    }
                    return null;
                }
                if (sSegments.isEmpty()) {
                    sAccumulatedMs = 0L;
                    sSwitchPending = false;
                    return null; // Single-cam recording: untouched native save
                }
                Object[] lastSeg = new Object[4];
                lastSeg[SEG_DONE] = Boolean.TRUE;
                populateSegFromVideoFile(vf, lastSeg);
                if (lastSeg[SEG_URI] != null || lastSeg[SEG_PATH] != null) {
                    sSegments.add(lastSeg);
                }
                mergeList = new ArrayList<Object[]>(sSegments);
                sSegments.clear();
                sModToSeg.clear();
                sAccumulatedMs = 0L;
                sSwitchPending = false;
                if (vf != null && fldVfUri != null) {
                    fldVfUri.set(vf, null); // Suppress raw partial tail publish
                }
            }
            if (mergeList != null && !mergeList.isEmpty()) {
                Context ctx = resolveAppContext(getVmActivity(vm));
                if (ctx != null) {
                    startStitchAsync(ctx, vm, mergeList);
                }
            }
        } catch (Throwable t) {
            Log.e(TAG, "VideoFlip d() error", t);
        }
        return null;
    }

    private static void startStitchAsync(Context ctx, Object vm, List<Object[]> clips) {
        WeakReference<Object> vmRef = (vm != null) ? new WeakReference<Object>(vm) : null;
        new Thread(new ZoomManager(ROLE_STITCH, ctx, vmRef, clips, 0), "GarnetVideoStitcher").start();
    }

    // ClipMeta tuple layout: [0]=seg(Object[]), [1]=MediaFormat vidFmt, [2]=MediaFormat audFmt, [3]=int[]{vidTrk, audTrk, rawW, rawH, rotDeg, fps}
    private static MediaExtractor openExtractor(Context ctx, Object[] seg, ParcelFileDescriptor[] pfdOut) {
        Uri uri = (Uri) seg[SEG_URI];
        String path = (String) seg[SEG_PATH];
        try {
            MediaExtractor ex = new MediaExtractor();
            if (path != null) {
                File f = new File(path);
                if (f.exists() && f.length() > 0 && f.canRead()) {
                    ex.setDataSource(path);
                    return ex;
                }
            }
            if (uri != null) {
                ParcelFileDescriptor pfd = ctx.getContentResolver().openFileDescriptor(uri, "r");
                if (pfd != null) {
                    pfdOut[0] = pfd;
                    ex.setDataSource(pfd.getFileDescriptor());
                    return ex;
                }
            }
            ex.release();
        } catch (Throwable t) {
            Log.e(TAG, "openExtractor failed uri=" + uri + " path=" + path, t);
        }
        return null;
    }

    private static int readRotation(Context ctx, Object[] seg, MediaFormat vfmt) {
        if (vfmt != null && vfmt.containsKey(MediaFormat.KEY_ROTATION)) {
            return vfmt.getInteger(MediaFormat.KEY_ROTATION);
        }
        MediaMetadataRetriever mmr = new MediaMetadataRetriever();
        ParcelFileDescriptor pfd = null;
        try {
            String path = (String) seg[SEG_PATH];
            Uri uri = (Uri) seg[SEG_URI];
            if (path != null && new File(path).canRead()) {
                mmr.setDataSource(path);
            } else if (uri != null) {
                pfd = ctx.getContentResolver().openFileDescriptor(uri, "r");
                if (pfd != null) mmr.setDataSource(pfd.getFileDescriptor());
            }
            String r = mmr.extractMetadata(MediaMetadataRetriever.METADATA_KEY_VIDEO_ROTATION);
            if (r != null) return Integer.parseInt(r);
        } catch (Throwable ignored) {
        } finally {
            try { mmr.release(); } catch (Throwable ignored2) {}
            if (pfd != null) try { pfd.close(); } catch (Throwable ignored3) {}
        }
        return 0;
    }

    private static int detectClipFps(Context ctx, Object[] seg, MediaFormat vfmt) {
        int fps = (vfmt != null && vfmt.containsKey(MediaFormat.KEY_FRAME_RATE))
                ? vfmt.getInteger(MediaFormat.KEY_FRAME_RATE) : 0;
        if (fps >= 48) return 60;
        if (vfmt != null && vfmt.containsKey(MediaFormat.KEY_CAPTURE_RATE)) {
            int cr = vfmt.getInteger(MediaFormat.KEY_CAPTURE_RATE);
            if (cr > fps) fps = cr;
            if (fps >= 48) return 60;
        }
        MediaMetadataRetriever mmr = new MediaMetadataRetriever();
        ParcelFileDescriptor pfd = null;
        try {
            String path = (String) seg[SEG_PATH];
            Uri uri = (Uri) seg[SEG_URI];
            if (path != null && new File(path).canRead()) {
                mmr.setDataSource(path);
            } else if (uri != null) {
                pfd = ctx.getContentResolver().openFileDescriptor(uri, "r");
                if (pfd != null) mmr.setDataSource(pfd.getFileDescriptor());
            }
            String cf = mmr.extractMetadata(MediaMetadataRetriever.METADATA_KEY_CAPTURE_FRAMERATE);
            if (cf != null) {
                int cfi = Math.round(Float.parseFloat(cf));
                if (cfi > fps) fps = cfi;
            }
            String fc = mmr.extractMetadata(MediaMetadataRetriever.METADATA_KEY_VIDEO_FRAME_COUNT);
            String dur = mmr.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION);
            if (fc != null && dur != null) {
                long frames = Long.parseLong(fc);
                long durMs = Long.parseLong(dur);
                if (frames > 0 && durMs > 200) {
                    int est = (int) Math.round((frames * 1000.0) / durMs);
                    if (est >= 48) return 60;
                    if (est > fps) fps = est;
                }
            }
        } catch (Throwable ignored) {
        } finally {
            try { mmr.release(); } catch (Throwable ignored2) {}
            if (pfd != null) try { pfd.close(); } catch (Throwable ignored3) {}
        }
        return (fps >= 48) ? 60 : ((fps > 0 && fps <= 60) ? fps : 30);
    }

    private static long copyFileToUri(ContentResolver cr, File src, Uri uri, String mode) {
        if (uri == null || src == null || !src.exists()) return -1L;
        try (ParcelFileDescriptor pfd = cr.openFileDescriptor(uri, mode);
             FileInputStream in = new FileInputStream(src)) {
            if (pfd == null) return -1L;
            try (FileOutputStream fos = new FileOutputStream(pfd.getFileDescriptor())) {
                fos.getChannel().truncate(0L);
                byte[] buf = new byte[65536];
                long total = 0L;
                int n;
                while ((n = in.read(buf)) > 0) {
                    fos.write(buf, 0, n);
                    total += n;
                }
                fos.getFD().sync();
                return total;
            }
        } catch (Throwable t) {
            Log.e(TAG, "copyFileToUri(" + mode + ") failed uri=" + uri, t);
            return -1L;
        }
    }

    private static void mergeAndPublish(Context ctx, WeakReference<Object> vmRef, List<Object[]> clips) {
        restoreFrontFpsIfNeeded(ctx);
        showToast(ctx, "Menyimpan video...", Toast.LENGTH_SHORT);
        ContentResolver cr = ctx.getContentResolver();
        List<Object[]> metas = new ArrayList<Object[]>();
        int maxFps = 0;
        for (Object[] s : clips) {
            if (s[SEG_URI] == null && s[SEG_PATH] == null) continue;
            ParcelFileDescriptor[] pfd = new ParcelFileDescriptor[1];
            MediaExtractor ex = openExtractor(ctx, s, pfd);
            if (ex == null) continue;
            try {
                int vidTrk = -1, audTrk = -1, rawW = 0, rawH = 0, rotDeg = 0, fps = 30;
                MediaFormat vidFmt = null, audFmt = null;
                for (int i = 0; i < ex.getTrackCount(); i++) {
                    MediaFormat f = ex.getTrackFormat(i);
                    String mime = f.getString(MediaFormat.KEY_MIME);
                    if (mime != null && mime.startsWith("video/") && vidTrk < 0) {
                        vidTrk = i;
                        vidFmt = f;
                        rawW = f.getInteger(MediaFormat.KEY_WIDTH);
                        rawH = f.getInteger(MediaFormat.KEY_HEIGHT);
                        rotDeg = readRotation(ctx, s, f);
                        fps = detectClipFps(ctx, s, f);
                    } else if (mime != null && mime.startsWith("audio/") && audTrk < 0) {
                        audTrk = i;
                        audFmt = f;
                    }
                }
                if (vidTrk >= 0) {
                    if (fps > maxFps) maxFps = fps;
                    metas.add(new Object[]{s, vidFmt, audFmt, new int[]{vidTrk, audTrk, rawW, rawH, rotDeg, fps}});
                }
            } finally {
                try { ex.release(); } catch (Throwable ignored) {}
                if (pfd[0] != null) try { pfd[0].close(); } catch (Throwable ignored2) {}
            }
        }
        if (metas.isEmpty()) {
            showToast(ctx, "Gagal membaca klip video", Toast.LENGTH_LONG);
            return;
        }

        Object[] c0 = metas.get(0);
        MediaFormat vf0 = (MediaFormat) c0[1];
        MediaFormat refAudio = (MediaFormat) c0[2];
        int[] m0 = (int[]) c0[3];
        boolean rotSwap0 = (m0[4] == 90 || m0[4] == 270);
        int outW = (rotSwap0 ? m0[3] : m0[2]) & ~1;
        int outH = (rotSwap0 ? m0[2] : m0[3]) & ~1;
        String outMime = vf0.getString(MediaFormat.KEY_MIME);
        if (outMime == null) outMime = MediaFormat.MIMETYPE_VIDEO_AVC;
        int outFps = (maxFps >= 48) ? 60 : ((m0[5] > 0 && m0[5] <= 60) ? m0[5] : 30);
        boolean isHevc = MediaFormat.MIMETYPE_VIDEO_HEVC.equalsIgnoreCase(outMime);
        boolean is4k = ((long) outW * outH >= 7000000L);
        int outBitrate = is4k ? (outFps >= 50 ? 60000000 : 45000000)
                : (outFps >= 50 ? (isHevc ? 28000000 : 36000000) : 22000000);

        File tmpOut = new File(ctx.getCacheDir(), "garnet_stitch_" + System.currentTimeMillis() + ".mp4");
        long totalUs = 0L;
        boolean mergeOk = stitchWithEgl(ctx, metas, outW, outH, outMime, outBitrate, outFps, refAudio, tmpOut);
        long tmpLen = tmpOut.length();
        if (!mergeOk || !tmpOut.exists() || tmpLen < 1024L) {
            Log.e(TAG, "stitchWithEgl failed, preserving source segments");
            tmpOut.delete();
            for (Object[] m : metas) {
                Uri u = (Uri) ((Object[]) m[0])[SEG_URI];
                if (u != null) {
                    ContentValues cv = new ContentValues();
                    cv.put("is_pending", Integer.valueOf(0));
                    try { cr.update(u, cv, null, null); } catch (Throwable ignored) {}
                }
            }
            showToast(ctx, "Gagal menggabungkan video", Toast.LENGTH_LONG);
            return;
        }
        MediaMetadataRetriever mmr = new MediaMetadataRetriever();
        try {
            mmr.setDataSource(tmpOut.getAbsolutePath());
            String dur = mmr.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION);
            if (dur != null) totalUs = Long.parseLong(dur) * 1000L;
        } catch (Throwable ignored) {
        } finally {
            try { mmr.release(); } catch (Throwable ignored2) {}
        }

        Object[] targetSeg = (Object[]) metas.get(metas.size() - 1)[0];
        Uri finalUri = (Uri) targetSeg[SEG_URI];
        String finalPath = (String) targetSeg[SEG_PATH];
        Uri publishedUri = null;
        boolean keepTargetSeg = true;
        if (finalUri != null) {
            long copied = copyFileToUri(cr, tmpOut, finalUri, "rw");
            if (copied != tmpLen) {
                copied = copyFileToUri(cr, tmpOut, finalUri, "wt");
            }
            if (copied == tmpLen) {
                ContentValues upd = new ContentValues();
                upd.put("is_pending", Integer.valueOf(0));
                upd.put("_size", Long.valueOf(tmpLen));
                upd.put("width", Integer.valueOf(outW));
                upd.put("height", Integer.valueOf(outH));
                if (totalUs > 0L) upd.put("duration", Long.valueOf(totalUs / 1000L));
                try { cr.update(finalUri, upd, null, null); } catch (Throwable ignored) {}
                publishedUri = finalUri;
            }
        }
        if (publishedUri == null && finalPath != null) {
            try (FileInputStream in = new FileInputStream(tmpOut);
                 FileOutputStream fos = new FileOutputStream(finalPath)) {
                byte[] buf = new byte[65536];
                long copied = 0L;
                int n;
                while ((n = in.read(buf)) > 0) {
                    fos.write(buf, 0, n);
                    copied += n;
                }
                fos.getFD().sync();
                if (copied == tmpLen) publishedUri = finalUri;
            } catch (Throwable t) {
                Log.e(TAG, "direct file publish error", t);
            }
        }
        if (publishedUri == null) {
            try {
                ContentValues cv = new ContentValues();
                cv.put("_display_name", "VID_" + System.currentTimeMillis() + "_merged.mp4");
                cv.put("mime_type", "video/mp4");
                cv.put("relative_path", "DCIM/Camera");
                cv.put("is_pending", Integer.valueOf(1));
                Uri ins = cr.insert(Uri.parse("content://media/external/video/media"), cv);
                if (ins != null && copyFileToUri(cr, tmpOut, ins, "rw") == tmpLen) {
                    ContentValues upd = new ContentValues();
                    upd.put("is_pending", Integer.valueOf(0));
                    upd.put("_size", Long.valueOf(tmpLen));
                    upd.put("width", Integer.valueOf(outW));
                    upd.put("height", Integer.valueOf(outH));
                    if (totalUs > 0L) upd.put("duration", Long.valueOf(totalUs / 1000L));
                    cr.update(ins, upd, null, null);
                    publishedUri = ins;
                    keepTargetSeg = false;
                    finalPath = null;
                }
            } catch (Throwable t) {
                Log.e(TAG, "fallback MediaStore insert failed", t);
            }
        }
        tmpOut.delete();
        if (publishedUri == null) {
            Log.e(TAG, "Failed to publish merged video safely");
            showToast(ctx, "Gagal menyimpan video", Toast.LENGTH_LONG);
            return;
        }

        for (int i = 0; i < clips.size(); i++) {
            Object[] s = clips.get(i);
            if (keepTargetSeg && s == targetSeg) continue;
            Uri u = (Uri) s[SEG_URI];
            String p = (String) s[SEG_PATH];
            if (u != null) try { cr.delete(u, null, null); } catch (Throwable ignored) {}
            if (p != null) try { new File(p).delete(); } catch (Throwable ignored) {}
        }

        if (finalPath != null) {
            try { MediaScannerConnection.scanFile(ctx, new String[]{finalPath}, new String[]{"video/mp4"}, null); } catch (Throwable ignored) {}
        }
        if (vmRef != null) {
            Object vm = vmRef.get();
            if (vm != null) {
                MAIN_HANDLER.post(new ZoomManager(ROLE_THUMB, vm, null, null, 0));
            }
        }
        showToast(ctx, "Video tersimpan", Toast.LENGTH_SHORT);
        Log.i(TAG, "Merged " + metas.size() + " clips -> " + outW + "x" + outH + "@" + outFps
                + " br=" + outBitrate + " durMs=" + (totalUs / 1000L));
    }

    private static final String VS =
            "attribute vec4 aPos;\n"
          + "attribute vec4 aTex;\n"
          + "uniform mat4 uMvp;\n"
          + "uniform mat4 uSt;\n"
          + "varying vec2 vUv;\n"
          + "void main() {\n"
          + "  gl_Position = uMvp * aPos;\n"
          + "  vUv = (uSt * aTex).xy;\n"
          + "}\n";
    private static final String FS =
            "#extension GL_OES_EGL_image_external : require\n"
          + "precision mediump float;\n"
          + "varying vec2 vUv;\n"
          + "uniform samplerExternalOES sTex;\n"
          + "void main() {\n"
          + "  gl_FragColor = texture2D(sTex, vUv);\n"
          + "}\n";

    private static int compileShader(int type, String src) {
        int s = GLES20.glCreateShader(type);
        GLES20.glShaderSource(s, src);
        GLES20.glCompileShader(s);
        return s;
    }

    private static void drainEncoder(MediaCodec enc, MediaCodec.BufferInfo bi, MediaMuxer mux,
                                     int[] tracks, boolean[] started, MediaFormat refAud, long timeoutUs) {
        while (true) {
            int idx = enc.dequeueOutputBuffer(bi, timeoutUs);
            if (idx == MediaCodec.INFO_TRY_AGAIN_LATER) {
                break;
            } else if (idx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                if (!started[0]) {
                    tracks[0] = mux.addTrack(enc.getOutputFormat());
                    if (refAud != null) tracks[1] = mux.addTrack(refAud);
                    mux.start();
                    started[0] = true;
                }
            } else if (idx >= 0) {
                ByteBuffer buf = enc.getOutputBuffer(idx);
                if ((bi.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0) bi.size = 0;
                if (bi.size > 0 && started[0] && buf != null) {
                    buf.position(bi.offset);
                    buf.limit(bi.offset + bi.size);
                    mux.writeSampleData(tracks[0], buf, bi);
                }
                enc.releaseOutputBuffer(idx, false);
                if ((bi.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
                    tracks[2] = 1;
                    break;
                }
            }
        }
    }

    private static boolean audioCompat(MediaFormat ref, MediaFormat cur) {
        if (ref == null || cur == null) return false;
        try {
            return ref.getInteger(MediaFormat.KEY_SAMPLE_RATE) == cur.getInteger(MediaFormat.KEY_SAMPLE_RATE)
                    && ref.getInteger(MediaFormat.KEY_CHANNEL_COUNT) == cur.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
        } catch (Throwable ignored) {
            return false;
        }
    }

    private static boolean stitchWithEgl(Context ctx, List<Object[]> metas, int outW, int outH,
                                         String mime, int bitrate, int fps, MediaFormat refAud, File outFile) {
        EGLDisplay dpy = EGL14.EGL_NO_DISPLAY;
        EGLContext eglCtx = EGL14.EGL_NO_CONTEXT;
        EGLSurface eglSurf = EGL14.EGL_NO_SURFACE;
        Surface encInput = null;
        Surface decSurf = null;
        SurfaceTexture st = null;
        HandlerThread stThread = null;
        MediaCodec enc = null;
        MediaMuxer mux = null;

        try {
            MediaFormat encFmt = MediaFormat.createVideoFormat(mime, outW, outH);
            encFmt.setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface);
            encFmt.setInteger(MediaFormat.KEY_BIT_RATE, bitrate);
            encFmt.setInteger(MediaFormat.KEY_FRAME_RATE, fps);
            encFmt.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 1);

            enc = MediaCodec.createEncoderByType(mime);
            enc.configure(encFmt, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
            encInput = enc.createInputSurface();
            enc.start();

            dpy = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
            int[] ver = new int[2];
            EGL14.eglInitialize(dpy, ver, 0, ver, 1);
            int[] cfgAttr = {
                    EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8,
                    EGL14.EGL_BLUE_SIZE, 8, EGL14.EGL_ALPHA_SIZE, 8,
                    EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                    0x3142, 1,
                    EGL14.EGL_NONE
            };
            EGLConfig[] cfgs = new EGLConfig[1];
            int[] num = new int[1];
            EGL14.eglChooseConfig(dpy, cfgAttr, 0, cfgs, 0, 1, num, 0);
            int[] ctxAttr = {EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE};
            eglCtx = EGL14.eglCreateContext(dpy, cfgs[0], EGL14.EGL_NO_CONTEXT, ctxAttr, 0);
            eglSurf = EGL14.eglCreateWindowSurface(dpy, cfgs[0], encInput, new int[]{EGL14.EGL_NONE}, 0);
            EGL14.eglMakeCurrent(dpy, eglSurf, eglSurf, eglCtx);

            int vs = compileShader(GLES20.GL_VERTEX_SHADER, VS);
            int fs = compileShader(GLES20.GL_FRAGMENT_SHADER, FS);
            int prog = GLES20.glCreateProgram();
            GLES20.glAttachShader(prog, vs);
            GLES20.glAttachShader(prog, fs);
            GLES20.glLinkProgram(prog);
            GLES20.glUseProgram(prog);

            int aPos = GLES20.glGetAttribLocation(prog, "aPos");
            int aTex = GLES20.glGetAttribLocation(prog, "aTex");
            int uMvp = GLES20.glGetUniformLocation(prog, "uMvp");
            int uSt  = GLES20.glGetUniformLocation(prog, "uSt");

            int[] tex = new int[1];
            GLES20.glGenTextures(1, tex, 0);
            GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, tex[0]);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE);

            stThread = new HandlerThread("GarnetGLFrame");
            stThread.start();
            Object frameLock = new Object();
            boolean[] frameReady = {false};
            st = new SurfaceTexture(tex[0]);
            st.setOnFrameAvailableListener(new ZoomManager(ROLE_FRAME_CB, frameLock, frameReady, null, 0),
                    new Handler(stThread.getLooper()));
            decSurf = new Surface(st);

            float[] verts = {
                    -1f, -1f, 0f, 0f, 0f,
                     1f, -1f, 0f, 1f, 0f,
                    -1f,  1f, 0f, 0f, 1f,
                     1f,  1f, 0f, 1f, 1f
            };
            FloatBuffer fb = ByteBuffer.allocateDirect(verts.length * 4).order(ByteOrder.nativeOrder()).asFloatBuffer();
            fb.put(verts).position(0);

            mux = new MediaMuxer(outFile.getAbsolutePath(), MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4);
            mux.setOrientationHint(0);
            int[] tracks = {-1, -1, 0};
            boolean[] muxStarted = {false};
            MediaCodec.BufferInfo encBi = new MediaCodec.BufferInfo();
            MediaCodec.BufferInfo decBi = new MediaCodec.BufferInfo();
            float[] stMtx = new float[16];
            float[] mvpMtx = new float[16];
            long baseUs = 0L;
            long lastVidPtsUs = -1L;
            long lastAudPtsUs = -1L;

            for (int ci = 0; ci < metas.size(); ci++) {
                Object[] cm = metas.get(ci);
                Object[] cmSeg = (Object[]) cm[0];
                MediaFormat cmVidFmt = (MediaFormat) cm[1];
                MediaFormat cmAudFmt = (MediaFormat) cm[2];
                int[] cmInts = (int[]) cm[3]; // vidTrk, audTrk, rawW, rawH, rotDeg, fps
                ParcelFileDescriptor[] pfd = new ParcelFileDescriptor[1];
                MediaExtractor ex = openExtractor(ctx, cmSeg, pfd);
                if (ex == null) continue;
                ParcelFileDescriptor[] audPfd = new ParcelFileDescriptor[1];
                MediaExtractor exAud = null;
                boolean audDone = true;
                long firstAudUs = Long.MIN_VALUE;
                ByteBuffer aBuf = null;
                MediaCodec.BufferInfo abi = null;
                if (refAud != null && cmInts[1] >= 0 && audioCompat(refAud, cmAudFmt)) {
                    exAud = openExtractor(ctx, cmSeg, audPfd);
                    if (exAud != null) {
                        exAud.selectTrack(cmInts[1]);
                        audDone = false;
                        aBuf = ByteBuffer.allocateDirect(262144);
                        abi = new MediaCodec.BufferInfo();
                    }
                }
                MediaCodec dec = null;
                try {
                    ex.selectTrack(cmInts[0]);
                    cmVidFmt.setInteger(MediaFormat.KEY_ROTATION, 0);
                    String vMime = cmVidFmt.getString(MediaFormat.KEY_MIME);
                    dec = MediaCodec.createDecoderByType(vMime);
                    dec.configure(cmVidFmt, decSurf, null, 0);
                    dec.start();

                    boolean inDone = false, outDone = false;
                    long firstClipVidUs = Long.MIN_VALUE;
                    long lastClipVidRelUs = 0L;
                    boolean firstFrameChecked = false;
                    float[] rotM = new float[16];
                    float[] scaleM = new float[16];

                    while (!outDone) {
                        for (int qFeed = 0; !inDone && qFeed < 4; qFeed++) {
                            int inIdx = dec.dequeueInputBuffer(qFeed == 0 ? 2000L : 0L);
                            if (inIdx < 0) break;
                            ByteBuffer inBuf = dec.getInputBuffer(inIdx);
                            int sampleSize = ex.readSampleData(inBuf, 0);
                            if (sampleSize < 0) {
                                dec.queueInputBuffer(inIdx, 0, 0, 0L, MediaCodec.BUFFER_FLAG_END_OF_STREAM);
                                inDone = true;
                            } else {
                                dec.queueInputBuffer(inIdx, 0, sampleSize, ex.getSampleTime(), 0);
                                ex.advance();
                            }
                        }
                        int outIdx = dec.dequeueOutputBuffer(decBi, 2000L);
                        if (outIdx >= 0) {
                            boolean render = (decBi.size != 0);
                            if ((decBi.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) outDone = true;
                            long sampleUs = decBi.presentationTimeUs;
                            if (render) {
                                synchronized (frameLock) { frameReady[0] = false; }
                            }
                            dec.releaseOutputBuffer(outIdx, render);
                            if (render) {
                                synchronized (frameLock) {
                                    long deadline = SystemClock.uptimeMillis() + 500L;
                                    while (!frameReady[0] && SystemClock.uptimeMillis() < deadline) {
                                        try { frameLock.wait(50L); } catch (InterruptedException ignored) {}
                                    }
                                }
                                st.updateTexImage();
                                st.getTransformMatrix(stMtx);
                                if (!firstFrameChecked) {
                                    firstFrameChecked = true;
                                    boolean stRotated = Math.abs(stMtx[1]) > 0.5f;
                                    int angle = stRotated ? 0 : cmInts[4];
                                    Log.i(TAG, "stitch seg=" + ci + " raw=" + cmInts[2] + "x" + cmInts[3]
                                            + " rot=" + cmInts[4] + " angle=" + angle + " fps=" + cmInts[5]
                                            + " st=[" + stMtx[0] + "," + stMtx[1] + "," + stMtx[4] + "," + stMtx[5]
                                            + "," + stMtx[12] + "," + stMtx[13] + "]");
                                    boolean rotSwap = (angle == 90 || angle == 270);
                                    float srcUw = rotSwap ? cmInts[3] : cmInts[2];
                                    float srcUh = rotSwap ? cmInts[2] : cmInts[3];
                                    float srcAsp = srcUw / srcUh;
                                    float dstAsp = (float) outW / (float) outH;
                                    float sx = (srcAsp > dstAsp) ? (srcAsp / dstAsp) : 1.0f;
                                    float sy = (srcAsp > dstAsp) ? 1.0f : (dstAsp / srcAsp);
                                    Matrix.setRotateM(rotM, 0, (float) (-angle), 0f, 0f, 1f);
                                    Matrix.setIdentityM(scaleM, 0);
                                    Matrix.scaleM(scaleM, 0, sx, sy, 1.0f);
                                    Matrix.multiplyMM(mvpMtx, 0, scaleM, 0, rotM, 0);
                                }
                                if (firstClipVidUs == Long.MIN_VALUE) firstClipVidUs = sampleUs;
                                long vidRelUs = Math.max(0L, sampleUs - firstClipVidUs);
                                lastClipVidRelUs = vidRelUs;
                                long ptsUs = baseUs + vidRelUs;
                                if (ptsUs <= lastVidPtsUs) ptsUs = lastVidPtsUs + 1000L;
                                lastVidPtsUs = ptsUs;

                                GLES20.glViewport(0, 0, outW, outH);
                                GLES20.glClearColor(0f, 0f, 0f, 1f);
                                GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
                                fb.position(0);
                                GLES20.glVertexAttribPointer(aPos, 3, GLES20.GL_FLOAT, false, 20, fb);
                                GLES20.glEnableVertexAttribArray(aPos);
                                fb.position(3);
                                GLES20.glVertexAttribPointer(aTex, 2, GLES20.GL_FLOAT, false, 20, fb);
                                GLES20.glEnableVertexAttribArray(aTex);
                                GLES20.glUniformMatrix4fv(uMvp, 1, false, mvpMtx, 0);
                                GLES20.glUniformMatrix4fv(uSt, 1, false, stMtx, 0);
                                GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4);

                                EGLExt.eglPresentationTimeANDROID(dpy, eglSurf, ptsUs * 1000L);
                                EGL14.eglSwapBuffers(dpy, eglSurf);
                                drainEncoder(enc, encBi, mux, tracks, muxStarted, refAud, 0L);

                                while (!audDone && muxStarted[0] && tracks[1] >= 0) {
                                    long sTime = exAud.getSampleTime();
                                    if (sTime < 0L) { audDone = true; break; }
                                    if (firstAudUs == Long.MIN_VALUE) firstAudUs = sTime;
                                    long relAudUs = Math.max(0L, sTime - firstAudUs);
                                    if (relAudUs > vidRelUs) break;
                                    aBuf.clear();
                                    int sz = exAud.readSampleData(aBuf, 0);
                                    if (sz < 0) { audDone = true; break; }
                                    long aPts = baseUs + relAudUs;
                                    if (aPts <= lastAudPtsUs) {
                                        if (relAudUs < 21333L) { exAud.advance(); continue; }
                                        aPts = lastAudPtsUs + 21333L;
                                    }
                                    lastAudPtsUs = aPts;
                                    aBuf.position(0);
                                    aBuf.limit(sz);
                                    abi.set(0, sz, aPts, exAud.getSampleFlags());
                                    mux.writeSampleData(tracks[1], aBuf, abi);
                                    exAud.advance();
                                }
                            }
                        } else {
                            drainEncoder(enc, encBi, mux, tracks, muxStarted, refAud, 0L);
                        }
                    }
                    for (int d = 0; d < 12 && !muxStarted[0]; d++) {
                        drainEncoder(enc, encBi, mux, tracks, muxStarted, refAud, 5000L);
                    }
                    if (!audDone && muxStarted[0] && tracks[1] >= 0) {
                        long maxAudRelUs = lastClipVidRelUs + 22000L;
                        while (!audDone) {
                            long sTime = exAud.getSampleTime();
                            if (sTime < 0L) { audDone = true; break; }
                            if (firstAudUs == Long.MIN_VALUE) firstAudUs = sTime;
                            long relAudUs = Math.max(0L, sTime - firstAudUs);
                            if (lastClipVidRelUs > 0L && relAudUs > maxAudRelUs) break;
                            aBuf.clear();
                            int sz = exAud.readSampleData(aBuf, 0);
                            if (sz < 0) { audDone = true; break; }
                            long aPts = baseUs + relAudUs;
                            if (aPts <= lastAudPtsUs) {
                                if (relAudUs < 21333L) { exAud.advance(); continue; }
                                aPts = lastAudPtsUs + 21333L;
                            }
                            lastAudPtsUs = aPts;
                            aBuf.position(0);
                            aBuf.limit(sz);
                            abi.set(0, sz, aPts, exAud.getSampleFlags());
                            mux.writeSampleData(tracks[1], aBuf, abi);
                            exAud.advance();
                        }
                    }
                    baseUs = (lastVidPtsUs >= 0L) ? (lastVidPtsUs + (1000000L / Math.max(1, fps))) : 0L;
                } finally {
                    if (dec != null) {
                        try { dec.stop(); } catch (Throwable ignored) {}
                        try { dec.release(); } catch (Throwable ignored2) {}
                    }
                    if (exAud != null) try { exAud.release(); } catch (Throwable ignored3) {}
                    if (audPfd[0] != null) try { audPfd[0].close(); } catch (Throwable ignored4) {}
                    try { ex.release(); } catch (Throwable ignored5) {}
                    if (pfd[0] != null) try { pfd[0].close(); } catch (Throwable ignored6) {}
                }
            }

            enc.signalEndOfInputStream();
            int eosIters = 0;
            while (tracks[2] == 0 && eosIters++ < 300) {
                drainEncoder(enc, encBi, mux, tracks, muxStarted, refAud, 10000L);
                if (tracks[2] == 0 && lastVidPtsUs < 0L) break;
            }
            return muxStarted[0] && lastVidPtsUs >= 0L;
        } catch (Throwable t) {
            Log.e(TAG, "stitchWithEgl exception", t);
            return false;
        } finally {
            if (decSurf != null) try { decSurf.release(); } catch (Throwable ignored) {}
            if (st != null) try { st.release(); } catch (Throwable ignored) {}
            if (stThread != null) try { stThread.quitSafely(); } catch (Throwable ignored) {}
            if (enc != null) {
                try { enc.stop(); } catch (Throwable ignored) {}
                try { enc.release(); } catch (Throwable ignored2) {}
            }
            if (mux != null) {
                try { mux.stop(); } catch (Throwable ignored) {}
                try { mux.release(); } catch (Throwable ignored2) {}
            }
            if (dpy != EGL14.EGL_NO_DISPLAY) {
                EGL14.eglMakeCurrent(dpy, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT);
                if (eglSurf != EGL14.EGL_NO_SURFACE) EGL14.eglDestroySurface(dpy, eglSurf);
                if (eglCtx != EGL14.EGL_NO_CONTEXT) EGL14.eglDestroyContext(dpy, eglCtx);
                EGL14.eglTerminate(dpy);
            }
            if (encInput != null) try { encInput.release(); } catch (Throwable ignored) {}
        }
    }
}
