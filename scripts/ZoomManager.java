import android.animation.ValueAnimator;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.animation.LinearInterpolator;
import java.lang.ref.WeakReference;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;

/**
 * Klee-style per-frame exponential log-zoom smoother injected directly into
 * com.android.camera (no LSPosed/Vector required).
 *
 * Hooked from ZoomManager's (FI)Z setter (e.g. Lt5/f;.a0, LW5/j;.l0, LM5/g;.c0)
 * via a zero-resize trampoline using existing DEX string/method IDs
 * ("ZoomManager" / "apply"). Fully ProGuard-independent.
 */
public final class ZoomManager {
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

    private ZoomManager() {}

    /**
     * Entrypoint called from Lt5/f;.a0(FI)Z.
     *
     * @return Boolean.TRUE if intercepted by the smoother (caller returns true),
     *         or null to fall through to the original Lt5/f;.a0 implementation.
     */
    public static Object apply(Object zm, Object ratioObj, Object modeObj) {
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
        anim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() {
            @Override
            public void onAnimationUpdate(ValueAnimator animation) {
                onTick();
            }
        });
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
}
