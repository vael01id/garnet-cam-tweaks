import android.animation.ValueAnimator;
import android.app.Activity;
import android.app.Application;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.SurfaceTexture;
import android.graphics.Typeface;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.CaptureResult;
import android.hardware.camera2.params.TonemapCurve;
import android.media.AudioFormat;
import android.media.AudioRecord;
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
import android.util.SparseBooleanArray;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.Surface;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.animation.LinearInterpolator;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.OutputStream;
import java.lang.ref.WeakReference;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.lang.reflect.Proxy;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.IdentityHashMap;
import java.util.List;
import java.util.Map;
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
        Runnable, SurfaceTexture.OnFrameAvailableListener, View.OnClickListener,
        ViewGroup.OnHierarchyChangeListener {
    private static final int ROLE_TICK = 0;
    private static final int ROLE_OG_RES = 1;
    private static final int ROLE_OG_CLICK = 2;
    private static final int ROLE_AUTO_RESUME = 3;
    private static final int ROLE_TIMER_SYNC = 4;
    private static final int ROLE_STITCH = 5;
    private static final int ROLE_THUMB = 6;
    private static final int ROLE_FRAME_CB = 7;
    private static final int ROLE_TOAST = 8;
    // Reserved ROLE IDs: 13..14 Dual Video, 15..17 C-Log Pill & Shared Lifecycle, 20..22 Video Torch Pill
    private static final int ROLE_DUAL_RES = 13;
    private static final int ROLE_DUAL_CLICK = 14;
    private static final int ROLE_CLOG_PILL_CLICK = 15;
    private static final int ROLE_CLOG_PILL_SYNC = 16;
    private static final int ROLE_CLOG_PILL_LC = 17;
    private static final int ROLE_CLOG_RELOAD = 18;
    private static final int ROLE_TORCH_SYNC = 20;
    private static final int ROLE_TORCH_CLICK = 21;
    private static final int ROLE_TORCH_IPC = 22;
    private static final int ROLE_EXPAND_POST = 23;
    private static final int ROLE_TOP_EXPAND_ITEM = 24;
    private static final int ROLE_MM_SYNC = 25;
    private static final int ROLE_OIS_RES = 26;
    private static final int ROLE_OIS_CLICK = 27;
    private static final int ROLE_OIS_PILL_CLICK = 28;
    private static final int ROLE_OIS_PILL_SYNC = 29;
    private static final int OG_CONFIG_ITEM_ID = 777;
    private static final int MODE_DUAL_VIDEO_ITEM_ID = 780;
    private static final int OIS_OFF_ITEM_ID = 781;
    private static final int TARGET_MODE_DUAL_VIDEO = 204;
    private static final String OG_PREFS_NAME = "garnet_cam_tweaks";
    private static final String OG_PREF_KEY = "open_gate_43";
    private static final String PREF_CLOG_TIER_KEY = "clog_bitrate_tier";
    private static final String PREF_OIS_OFF_KEY = "ois_off_lock";
    private static final String PREF_VIDEO_TORCH_MA = "video_torch_ma";
    private static final String TAG_PILL_BAR = "garnet_pill_bar";
    private static final String TAG_CLOG_PILL = "garnet_clog_pill";
    private static final String TAG_TORCH_PILL = "garnet_torch_pill";
    private static final String TAG_MM_PILL = "garnet_mm_pill";
    private static final String TAG_OIS_PILL = "garnet_ois_pill";
    private static final int TORCH_DAEMON_PORT = 27419;
    private static final int TORCH_LOW_MA = 70;
    private static final int TORCH_MED_MA = 130;
    private static final int TORCH_HIGH_MA = 200;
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
    private static Class<?> cachedRepoCls = null;
    private static Object cachedDataConfig = null;
    private static Method cachedConfigGetStr = null;
    private static Method cachedConfigEditor = null;
    private static Method cachedConfigPutStr = null;
    private static Method cachedConfigApply = null;
    private static Object cachedDataRunning = null;
    private static Method cachedRunningGetStr = null;
    private static Boolean lastLoggedVideoLog = null;

    // Open Gate 4:3, Native 2.7K selector, OIS Lock, & C-Log Bitrate Pill state
    private static boolean openGateLoaded = false;
    private static boolean openGateEnabled = false;
    private static boolean oisOffEnabled = false;
    private static boolean sOisPillShown = false;
    private static int sLastLoggedOisResult = -1;
    private static Runnable sPendingOisSync = null;
    private static String lastQualityWhenOgOn = null;
    private static int clogBitrateTier = 1; // 0=65M/35M, 1=85M/45M (default), 2=100M/55M (HEVC)
    private static boolean sLastVideoHevc = true;
    private static boolean sClogPillShown = false;
    private static boolean sClogLifecycleRegistered = false;
    private static WeakReference<Activity> sClogActivity = null;
    private static Runnable sPendingClogSync = null;
    private static Runnable sPendingClogReload = null;

    // Cached reflection handles for ComponentConfigVideoQuality (native 2.7K injection)
    private static Class<?> cachedCcvqCls = null;
    private static Class<?> cachedP0aCls = null;
    private static Field fldCcvqA = null;
    private static Field fldCcvqB = null;
    private static Field fldCcvqCaps = null;
    private static Field fldCapsChars = null;
    private static Field fldCcvqD = null;
    private static Field fldCcvqSubQ = null;
    private static Field fldCcvqSubF = null;
    private static Field fldCcvqItems = null;
    private static Field fldSubQItems = null;
    private static Field fldSubFItems = null;
    private static Field fldCdiValue = null;
    private static Field fldCdiIsText = null;
    private static Field fldP0aList = null;
    private static Field fldP0aB = null;
    private static Field fldP0aC = null;
    private static Field fldP0aD = null;
    private static Field fldP0aE = null;
    private static Field fldP0aF = null;
    private static Method mSubQRebuild = null;
    private static Method mSubFRebuild = null;
    private static Method mCcvqGetPrefVal = null;

    // Cached 1440 native vector badge bitmaps (white & selected gold) & UI view reflection handles
    private static Bitmap cached1440WhiteBmp = null;
    private static Bitmap cached1440GoldBmp = null;
    private static float cached27kBmpDensity = 0f;
    private static int cachedTopExpandViewId = 0;
    private static final String TAG_TOP_EXPAND_HOOKED = "garnet_top_expand_hooked";
    private static Field fldVqStartView = null;
    private static Method mVqSetStartDesc = null;
    private static Method mVqSetEndDesc = null;
    private static Field fldLabelMainIv = null;

    private static int cachedOgIconRes = 0;
    private static int cachedDualIconRes = 0;
    private static int cachedOisIconRes = 0;
    private static Method cachedGlobalEditor = null;
    private static Method cachedGlobalPutInt = null;
    private static boolean cachedGlobalPutIntFirst = true;
    private static Method cachedGlobalApply = null;
    private static Method cachedOnModeSelected = null;

    // Video Torch intensity pill & daemon IPC state (Item #5)
    private static boolean sTorchPrefLoaded = false;
    private static int sVideoTorchMa = TORCH_MED_MA;
    private static boolean sVideoTorchActive = false;
    private static Runnable sPendingTorchSync = null;
    private static Handler sTorchIpcHandler = null;
    private static final Object TORCH_IPC_LOCK = new Object();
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
            case ROLE_CLOG_PILL_SYNC:
                runClogPillSync((Activity) arg0);
                break;
            case ROLE_CLOG_RELOAD:
                runClogTierReload((Activity) arg0);
                break;
            case ROLE_TORCH_SYNC:
                runTorchSync(argInt);
                break;
            case ROLE_TORCH_IPC:
                sendTorchDaemonCmd((String) arg0);
                break;
            case ROLE_EXPAND_POST:
                applyExpand1440Drawable((View) arg0);
                break;
            case ROLE_TOP_EXPAND_ITEM:
                polishTopBarExpandChild((View) arg0);
                break;
            case ROLE_MM_SYNC:
                runMmPillSync((String) arg0, argInt);
                break;
            case ROLE_OIS_PILL_SYNC:
                runOisPillSync((Activity) arg0);
                break;
        }
    }

    @Override
    public void onClick(View v) {
        if (role == ROLE_CLOG_PILL_CLICK) {
            handleClogPillClick(v);
        } else if (role == ROLE_TORCH_CLICK) {
            handleTorchPillClick(v);
        } else if (role == ROLE_OIS_PILL_CLICK) {
            handleOisToggleClick(v, false);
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
        if (role == ROLE_CLOG_PILL_LC) {
            return handleClogLifecycleCallback(name, args);
        }
        if (role == ROLE_OG_RES) {
            return buildExtraToggleResource(
                    "Open Gate",
                    openGateEnabled ? "Open Gate, On" : "Open Gate, Off",
                    openGateEnabled,
                    cachedOgIconRes);
        }
        if (role == ROLE_DUAL_RES) {
            return buildExtraToggleResource(
                    "Dual Video",
                    "Dual Video, Switch mode",
                    false,
                    cachedDualIconRes);
        }
        if (role == ROLE_OIS_RES) {
            return buildExtraToggleResource(
                    "OIS Off",
                    oisOffEnabled ? "OIS Off, Active" : "OIS Off, Inactive",
                    oisOffEnabled,
                    cachedOisIconRes);
        }
        if (args != null && args.length >= 1 && args[0] instanceof View) {
            if (role == ROLE_OG_CLICK) handleVideoToggleClick((View) args[0], OG_CONFIG_ITEM_ID);
            else if (role == ROLE_DUAL_CLICK) handleDualVideoClick((View) args[0]);
            else if (role == ROLE_OIS_CLICK) handleOisToggleClick((View) args[0], true);
        }
        return null;
    }

    public static Object apply(Object obj) {
        if (obj == null) return null;
        if ("OIS: ".equals(obj)) {
            ensureOpenGatePref(null);
            return isOisOffEffective(getCurrentMode()) ? Boolean.TRUE : null;
        }
        if (obj instanceof CaptureRequest.Builder) {
            return applyVideoLog((CaptureRequest.Builder) obj);
        }
        if (obj instanceof MediaFormat) {
            applyMediaFormat((MediaFormat) obj);
            return null;
        }
        if (obj instanceof Uri) {
            return resolveLutUri((Uri) obj);
        }
        try {
            if (obj instanceof View && tryPolishVideoQualityUi((View) obj)) {
                return null;
            }
            if (tryInject27kQuality(obj)) {
                return null;
            }
            if (tryOverrideAudioSource(obj)) {
                return null;
            }
            if (tryTagLivePhoto(obj)) {
                return null;
            }
            String sname = obj.getClass().getSimpleName();
            if ("FragmentLut".equals(sname)) {
                openLutPicker(obj);
            } else if ("ExtraAdapter".equals(sname)) {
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

    private static void openLutPicker(Object frag) {
        try {
            Activity act = null;
            try {
                Object a = frag.getClass().getMethod("getActivity").invoke(frag);
                if (a instanceof Activity) act = (Activity) a;
            } catch (Throwable ignored) {}
            if (act == null) act = resolveClogActivity(null);
            if (act == null || act.isFinishing()) {
                Log.w(TAG, "openLutPicker: no active activity");
                return;
            }
            Intent it = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            it.addCategory(Intent.CATEGORY_OPENABLE);
            it.setType("*/*");
            try {
                act.startActivityForResult(it, 35895);
                Log.i(TAG, "openLutPicker: ACTION_OPEN_DOCUMENT req=35895");
            } catch (Throwable t) {
                Intent fb = new Intent(Intent.ACTION_GET_CONTENT);
                fb.addCategory(Intent.CATEGORY_OPENABLE);
                fb.setType("*/*");
                act.startActivityForResult(fb, 35895);
                Log.i(TAG, "openLutPicker: fallback ACTION_GET_CONTENT req=35895");
            }
        } catch (Throwable t) {
            Log.e(TAG, "openLutPicker error", t);
        }
    }

    private static String[] resolveLutUri(Uri uri) {
        String name = null;
        try {
            Context ctx = resolveAppContext(null);
            if (ctx != null) {
                Cursor c = null;
                try {
                    c = ctx.getContentResolver().query(uri, new String[]{"_display_name"}, null, null, null);
                    if (c != null && c.moveToFirst()) name = c.getString(0);
                } catch (Throwable ignored) {
                } finally {
                    if (c != null) try { c.close(); } catch (Throwable ignored) {}
                }
            }
        } catch (Throwable ignored) {}
        if (name == null || name.trim().isEmpty()) {
            String seg = uri.getLastPathSegment();
            if (seg == null) seg = uri.getPath();
            if (seg != null) {
                int colon = seg.lastIndexOf(':');
                if (colon >= 0) seg = seg.substring(colon + 1);
                name = seg;
            }
        }
        if (name != null) {
            int s1 = name.lastIndexOf('/');
            if (s1 >= 0) name = name.substring(s1 + 1);
            int s2 = name.lastIndexOf('\\');
            if (s2 >= 0) name = name.substring(s2 + 1);
            name = name.trim();
        }
        if (name == null || name.isEmpty()) {
            name = "lut_" + System.currentTimeMillis() + ".cube";
        }
        int dot = name.lastIndexOf('.');
        if (dot <= 0 || dot == name.length() - 1) {
            name = name + ".cube";
            dot = name.lastIndexOf('.');
        }
        String ext = name.substring(dot);
        Log.i(TAG, "resolveLutUri: " + uri + " -> name=" + name + " ext=" + ext);
        return new String[]{name, ext};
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
        if (zm instanceof CaptureResult) {
            return onPreviewCaptureResult((CaptureResult) zm);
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
            if (openGateEnabled) {
                syncOpenGateProp();
            }
            if (isOpenGateEffective(curMode)) {
                String qVal = getActiveVideoQuality(curMode);
                int ogFps = (qVal != null && qVal.endsWith(",24")) ? 24 : 30;
                builder.set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE,
                        Range.create(Integer.valueOf(ogFps), Integer.valueOf(ogFps)));
            }
            boolean oisOffNow = isOisOffEffective(curMode);
            if (oisOffNow) {
                builder.set(CaptureRequest.LENS_OPTICAL_STABILIZATION_MODE,
                        Integer.valueOf(CaptureRequest.LENS_OPTICAL_STABILIZATION_MODE_OFF));
            }
            if (sOisPillShown != oisOffNow) {
                syncOisPillAsync(null);
            }
            boolean active = isProVideoLogEnabled();
            boolean changed = (lastLoggedVideoLog == null || lastLoggedVideoLog.booleanValue() != active);
            if (changed) {
                lastLoggedVideoLog = Boolean.valueOf(active);
                syncClogMarkerFile(active);
                Log.i(TAG, "videoLog curve " + (active ? "enabled" : "disabled"));
            }
            if (active) {
                builder.set(CaptureRequest.TONEMAP_MODE,
                        Integer.valueOf(CaptureRequest.TONEMAP_MODE_CONTRAST_CURVE));
                builder.set(CaptureRequest.TONEMAP_CURVE, getLogCurve());
                builder.set(CaptureRequest.EDGE_MODE,
                        Integer.valueOf(CaptureRequest.EDGE_MODE_OFF));
                builder.set(CaptureRequest.NOISE_REDUCTION_MODE,
                        Integer.valueOf(CaptureRequest.NOISE_REDUCTION_MODE_MINIMAL));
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
                    builder.set(CaptureRequest.NOISE_REDUCTION_MODE,
                            Integer.valueOf(CaptureRequest.NOISE_REDUCTION_MODE_FAST));
                }
            }
            if (changed || sClogPillShown != active) {
                syncClogPillAsync(null);
            }
            if ((curMode != 167 && curMode != 180) || !isFullManualByPrefs(curMode)) {
                if (sMmPillShown) hideMmPillAsync();
            }
            onCameraBuilderTorchCheck(builder);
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
                            cachedRepoCls = repoCls;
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

    private static boolean ensureDataRunning() {
        if (cachedDataRunning != null && cachedRunningGetStr != null) return true;
        if (!ensureDataGlobal() || cachedRepoCls == null) return false;
        try {
            for (Method m : cachedRepoCls.getDeclaredMethods()) {
                if (!Modifier.isStatic(m.getModifiers()) || m.getParameterTypes().length != 0) continue;
                try {
                    m.setAccessible(true);
                    Object obj = m.invoke(null);
                    if (obj == null) continue;
                    Method ma = obj.getClass().getMethod("a");
                    if (ma.getReturnType() == String.class
                            && "camera_running".equals(ma.invoke(obj))) {
                        Method gs = findTwoArgGetter(obj.getClass(), "l", String.class);
                        if (gs != null) {
                            cachedDataRunning = obj;
                            cachedRunningGetStr = gs;
                            return true;
                        }
                    }
                } catch (Throwable ignored) {
                }
            }
        } catch (Throwable ignored) {
        }
        return false;
    }

    private static String getRunningString(String key, String def) {
        try {
            if (!ensureDataRunning() || cachedRunningGetStr == null) return def;
            Object v = cachedRunningGetStr.invoke(cachedDataRunning, key, def);
            return (v instanceof String) ? (String) v : def;
        } catch (Throwable ignored) {
            return def;
        }
    }

    private static boolean isProMacroLens(int mode) {
        return mode == 180 && "macro".equals(getConfigString("pref_camera_pro_video_lens", "wide"));
    }

    private static boolean isVideoSuperEisOrMacro(int mode) {
        if ("ON".equals(getRunningString("pref_camera_macro_scene_mode_key_" + mode, "OFF"))) {
            return true;
        }
        String eisKey = (mode == 162) ? "pref_camera_super_eis" : ("pref_camera_super_eis_" + mode);
        String eisVal = getRunningString(eisKey, "OFF");
        return eisVal != null && !eisVal.isEmpty() && !"OFF".equalsIgnoreCase(eisVal);
    }

    private static boolean isOpenGateSupportedNow(int mode) {
        return (mode == 162 || mode == 180)
                && !"1".equals(getGlobalCamId())
                && !isProMacroLens(mode)
                && !isVideoSuperEisOrMacro(mode);
    }

    private static boolean isOpenGateEffective(int mode) {
        return openGateEnabled && isOpenGateSupportedNow(mode);
    }

    private static boolean isOisOffSupportedNow(int mode) {
        return (mode == 162 || mode == 180) && !"1".equals(getGlobalCamId());
    }

    private static boolean isOisOffEffective(int mode) {
        return oisOffEnabled && isOisOffSupportedNow(mode);
    }

    private static void syncOpenGateProp() {
        try {
            if (isOpenGateEffective(getCurrentMode())) {
                System.setProperty("4x3", "1");
            } else {
                System.clearProperty("4x3");
            }
        } catch (Throwable ignored) {
        }
    }

    private static boolean ensureDataConfig() {
        if (cachedDataConfig != null && cachedConfigGetStr != null) return true;
        if (!ensureDataGlobal() || cachedRepoCls == null) return false;
        try {
            for (Method m : cachedRepoCls.getDeclaredMethods()) {
                if (!Modifier.isStatic(m.getModifiers()) || m.getParameterTypes().length != 0) continue;
                try {
                    m.setAccessible(true);
                    Object obj = m.invoke(null);
                    if (obj == null) continue;
                    Method ma = obj.getClass().getMethod("a");
                    Object tag = (ma.getReturnType() == String.class) ? ma.invoke(obj) : null;
                    if (tag instanceof String && ((String) tag).startsWith("camera_settings_simple_mode_local_")) {
                        Method gs = findTwoArgGetter(obj.getClass(), "l", String.class);
                        Method ed = null, ps = null, ap = null;
                        for (Class<?> c = obj.getClass(); c != null && c != Object.class; c = c.getSuperclass()) {
                            for (Method dm : c.getDeclaredMethods()) {
                                Class<?>[] pt = dm.getParameterTypes();
                                Class<?> rt = dm.getReturnType();
                                if (pt.length == 2 && pt[0] == String.class && pt[1] == String.class
                                        && rt != String.class && rt != void.class && !rt.isPrimitive()) {
                                    if (ps == null || "q".equals(dm.getName())) { dm.setAccessible(true); ps = dm; }
                                } else if (pt.length == 0 && rt == c && ("f".equals(dm.getName()) || ed == null)) {
                                    dm.setAccessible(true); ed = dm;
                                } else if (pt.length == 0 && rt == void.class && "b".equals(dm.getName())) {
                                    dm.setAccessible(true); ap = dm;
                                }
                            }
                        }
                        if (gs != null) {
                            cachedDataConfig = obj;
                            cachedConfigGetStr = gs;
                            cachedConfigEditor = ed;
                            cachedConfigPutStr = ps;
                            cachedConfigApply = ap;
                            Log.i(TAG, "bound DataItemConfig " + cachedRepoCls.getName() + "." + m.getName()
                                    + " tag=" + tag + " ps=" + (ps != null ? ps.getName() : "null"));
                            return true;
                        }
                    }
                } catch (Throwable ignored) {
                }
            }
        } catch (Throwable ignored) {
        }
        return false;
    }

    private static String getConfigString(String key, String def) {
        try {
            if (!ensureDataConfig() || cachedConfigGetStr == null) return def;
            Object v = cachedConfigGetStr.invoke(cachedDataConfig, key, def);
            return (v instanceof String) ? (String) v : def;
        } catch (Throwable ignored) {
            return def;
        }
    }

    private static void putConfigString(String key, String val) {
        try {
            if (!ensureDataConfig() || cachedConfigPutStr == null) return;
            Object ed = (cachedConfigEditor != null) ? cachedConfigEditor.invoke(cachedDataConfig) : cachedDataConfig;
            if (ed == null) ed = cachedDataConfig;
            cachedConfigPutStr.invoke(ed, key, val);
            if (cachedConfigApply != null) cachedConfigApply.invoke(ed);
        } catch (Throwable t) {
            Log.e(TAG, "putConfigString error: " + key, t);
        }
    }

    private static boolean isProNonWideLens() {
        String lens = getConfigString("pref_camera_pro_video_lens", "wide");
        return lens != null && !lens.isEmpty() && !"wide".equals(lens);
    }

    private static boolean isProUltraWideLens() {
        String lens = getConfigString("pref_camera_pro_video_lens", "wide");
        return "ultra".equals(lens) || "ultra_wide".equals(lens);
    }

    private static void applyMediaFormat(MediaFormat fmt) {
        try {
            String mime = fmt.getString(MediaFormat.KEY_MIME);
            if (mime == null || !mime.startsWith("video/")) return;
            ensureOpenGatePref(null);
            boolean hevc = "video/hevc".equals(mime);
            sLastVideoHevc = hevc;
            boolean logOn = isProVideoLogEnabled();
            syncClogMarkerFile(logOn);
            int w = fmt.containsKey(MediaFormat.KEY_WIDTH)
                    ? fmt.getInteger(MediaFormat.KEY_WIDTH) : 1920;
            int h = fmt.containsKey(MediaFormat.KEY_HEIGHT)
                    ? fmt.getInteger(MediaFormat.KEY_HEIGHT) : 1080;
            int fps = fmt.containsKey(MediaFormat.KEY_FRAME_RATE)
                    ? fmt.getInteger(MediaFormat.KEY_FRAME_RATE) : 30;
            int curBr = fmt.containsKey(MediaFormat.KEY_BIT_RATE)
                    ? fmt.getInteger(MediaFormat.KEY_BIT_RATE) : 0;
            Log.i(TAG, "MediaFormat IN: " + fmt);

            if (logOn) {
                int tier = clogBitrateTier;
                if (tier < 0 || tier > 2) tier = 1;
                int logBr = getClogBitrate(w, h, hevc);
                fmt.setInteger(MediaFormat.KEY_BIT_RATE, logBr);
                // Target 3: Canon Log VPU Quality Hack (0.5s GOP + per-tier MAX_QP; daily SDR untouched)
                fmt.setFloat(MediaFormat.KEY_I_FRAME_INTERVAL, 0.5f);
                int nP = Math.max(1, Math.round(fps * 0.5f) - 1);
                fmt.setInteger("vendor.qti-ext-enc-intra-period.n-pframes", nP);
                fmt.setInteger("vendor.qti-ext-enc-intra-period.n-bframes", 0);
                int qpI = (tier == 0) ? 27 : (tier == 2 ? 21 : 24);
                int qpP = (tier == 0) ? 29 : (tier == 2 ? 23 : 26);
                int qpB = (tier == 0) ? 31 : (tier == 2 ? 25 : 28);
                fmt.setInteger("video-qp-i-min", 1);
                fmt.setInteger("video-qp-i-max", qpI);
                fmt.setInteger("video-qp-p-min", 1);
                fmt.setInteger("video-qp-p-max", qpP);
                fmt.setInteger("video-qp-b-min", 1);
                fmt.setInteger("video-qp-b-max", qpB);
                fmt.setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT709);
                fmt.setInteger(MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.COLOR_TRANSFER_SDR_VIDEO);
                fmt.setInteger(MediaFormat.KEY_COLOR_RANGE, MediaFormat.COLOR_RANGE_FULL);
            } else if (curBr > 100000000) {
                fmt.setInteger(MediaFormat.KEY_BIT_RATE, 100000000);
            }
            Log.i(TAG, "MediaFormat OUT: " + fmt);
        } catch (Throwable t) {
            Log.e(TAG, "applyMediaFormat error", t);
        }
    }

    private static void syncClogMarkerFile(boolean active) {
        try {
            Context app = resolveAppContext(null);
            if (app == null) return;
            File f = new File(app.getCacheDir(), "garnet_clog_active");
            if (active) {
                if (!f.exists()) f.createNewFile();
            } else {
                if (f.exists()) f.delete();
            }
        } catch (Throwable ignored) {
        }
    }

    private static boolean tryOverrideAudioSource(Object obj) {
        Class<?> cls = obj.getClass();
        boolean hasAf = false, hasAr = false;
        for (Field f : cls.getDeclaredFields()) {
            if (Modifier.isStatic(f.getModifiers())) continue;
            if (f.getType() == AudioFormat.class) hasAf = true;
            else if (f.getType() == AudioRecord.class) hasAr = true;
        }
        if (!hasAf || !hasAr) return false;
        // Target 4: AudioSource.UNPROCESSED (9) in Pro Video Canon Log (zero AGC pumping, matched stereo);
        // daily SDR video keeps native AudioSource.CAMCORDER (5).
        if (!isProVideoLogEnabled()) return true;
        try {
            for (Field f : cls.getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers()) || f.getType() != int.class) continue;
                f.setAccessible(true);
                int cur = f.getInt(obj);
                if (cur == 5 || cur == 1 || cur == 6) {
                    f.setInt(obj, 9);
                    Log.i(TAG, "AudioSource override: " + cur + " -> 9 (field " + f.getName() + ")");
                    break;
                }
            }
        } catch (Throwable t) {
            Log.e(TAG, "tryOverrideAudioSource error", t);
        }
        return true;
    }


    private static void ensureOpenGatePref(Context hint) {
        if (!openGateLoaded) {
            Context ctx = resolveAppContext(hint);
            if (ctx != null) {
                try {
                    SharedPreferences sp = ctx.getSharedPreferences(OG_PREFS_NAME, Context.MODE_PRIVATE);
                    openGateEnabled = sp.getBoolean(OG_PREF_KEY, false);
                    oisOffEnabled = sp.getBoolean(PREF_OIS_OFF_KEY, false);
                    int tier = sp.getInt(PREF_CLOG_TIER_KEY, 1);
                    clogBitrateTier = (tier < 0 || tier > 2) ? 1 : tier;
                    openGateLoaded = true;
                    syncOpenGateProp();
                    Log.i(TAG, "VPU prefs loaded: og=" + openGateEnabled
                            + " oisOff=" + oisOffEnabled
                            + " clogTier=" + clogBitrateTier);
                } catch (Throwable ignored) {
                }
            }
        }
    }

    private static void persistOpenGatePref(Context hint) {
        Context app = resolveAppContext(hint);
        if (app == null) return;
        try {
            app.getSharedPreferences(OG_PREFS_NAME, Context.MODE_PRIVATE)
                    .edit()
                    .putBoolean(OG_PREF_KEY, openGateEnabled)
                    .putBoolean(PREF_OIS_OFF_KEY, oisOffEnabled)
                    .putInt(PREF_CLOG_TIER_KEY, clogBitrateTier)
                    .apply();
        } catch (Throwable ignored) {
        }
    }

    private static String getActiveVideoQuality(int mode) {
        String key = (mode == 180 || mode == 164)
                ? "pref_camera_pro_video_quality" : "pref_video_quality_key";
        return getConfigString(key, "6");
    }

    // ==================== Native 2.7K (2560x1440 @ 24/30/60fps) Selector Injection ====================
    private static void ensureMutableListField(Field fItems, Object holder) {
        if (fItems == null || holder == null) return;
        try {
            Object raw = fItems.get(holder);
            if (raw instanceof List && !(raw instanceof ArrayList)) {
                fItems.set(holder, new ArrayList<Object>((List<?>) raw));
            }
        } catch (Throwable ignored) {
        }
    }

    private static int getSensorActiveWidth(Object ccvqObj) {
        if (fldCcvqCaps == null || fldCapsChars == null || ccvqObj == null) return -1;
        try {
            Object caps = fldCcvqCaps.get(ccvqObj);
            if (caps == null) return -1;
            Object ccObj = fldCapsChars.get(caps);
            if (!(ccObj instanceof CameraCharacteristics)) return -1;
            Rect r = ((CameraCharacteristics) ccObj).get(CameraCharacteristics.SENSOR_INFO_ACTIVE_ARRAY_SIZE);
            return (r != null) ? r.width() : -1;
        } catch (Throwable ignored) {
            return -1;
        }
    }

    private static Object buildFallbackP0a(boolean seesawMutex) {
        if (cachedP0aCls == null) return null;
        try {
            Object p = newBlankInstance(cachedP0aCls);
            if (p == null) return null;
            if (fldP0aList != null) fldP0aList.set(p, null);
            if (fldP0aB != null) fldP0aB.setInt(p, 0xbb900);
            if (fldP0aC != null) fldP0aC.setInt(p, 0x500);
            if (fldP0aD != null) fldP0aD.setInt(p, 120);
            if (fldP0aE != null) fldP0aE.setInt(p, 24);
            if (fldP0aF != null) fldP0aF.setBoolean(p, seesawMutex);
            return p;
        } catch (Throwable t) {
            Log.e(TAG, "buildFallbackP0a error", t);
            return null;
        }
    }

    @SuppressWarnings("unchecked")
    private static boolean tryInject27kQuality(Object obj) {
        Class<?> cls = obj.getClass();
        if (cachedCcvqCls != null) {
            if (cls != cachedCcvqCls) return false;
        } else {
            if (!probeCcvqClass(cls)) return false;
        }
        try {
            // Bug #1 guard: b0.U.v(0x0094) calls mItems.clear() on non-video mode switch; keep mutable ArrayList always.
            ensureMutableListField(fldCcvqItems, obj);
            Object subQ = (fldCcvqSubQ != null) ? fldCcvqSubQ.get(obj) : null;
            Object subF = (fldCcvqSubF != null) ? fldCcvqSubF.get(obj) : null;
            ensureMutableListField(fldSubQItems, subQ);
            ensureMutableListField(fldSubFItems, subF);

            ensureOpenGatePref(null);
            int mode = getCurrentMode();
            if (mode != 162 && mode != 180) {
                syncClogPillAsync(null);
                return true;
            }

            String curVal = getActiveVideoQuality(mode);
            if (openGateEnabled) {
                if (lastQualityWhenOgOn == null) {
                    lastQualityWhenOgOn = curVal;
                } else if (curVal != null && !curVal.equals(lastQualityWhenOgOn)) {
                    openGateEnabled = false;
                    lastQualityWhenOgOn = null;
                    syncOpenGateProp();
                    persistOpenGatePref(null);
                    Log.i(TAG, "OpenGate auto-cleared on resolution switch -> " + curVal);
                }
            } else {
                syncOpenGateProp();
            }

            boolean isFront = "1".equals(getGlobalCamId());
            boolean isMacroOrEis = isProMacroLens(mode) || isVideoSuperEisOrMacro(mode);
            boolean isProUw = (mode == 180 && isProUltraWideLens());
            boolean isProBlockedLens = (mode == 180 && isProNonWideLens() && !isProUw);
            if (isFront || isMacroOrEis || isProBlockedLens) {
                syncOpenGateProp();
                syncClogPillAsync(null);
                return true;
            }

            SparseBooleanArray arrA = (SparseBooleanArray) fldCcvqA.get(obj);
            SparseBooleanArray arrB = (fldCcvqB != null) ? (SparseBooleanArray) fldCcvqB.get(obj) : null;
            if (arrA == null) {
                syncClogPillAsync(null);
                return true;
            }

            // Enable native 1440P (2560x1440): Wide 1x (OV64B40) gets 24/30/60fps; UW 0.6x (IMX355 3280x1848) gets 24/30fps.
            int activeW = getSensorActiveWidth(obj);
            boolean has4k30 = arrA.get(0x81e);
            boolean can1440p = isProUw
                    ? (activeW < 0 || activeW >= 3200)
                    : ((activeW < 0 || activeW >= 3840) && has4k30);
            if (!can1440p) {
                syncClogPillAsync(null);
                return true;
            }

            boolean allow60 = !isProUw && arrA.get(0x63c);
            arrA.put(0x718, true);
            arrA.put(0x71e, true);
            if (allow60) arrA.put(0x73c, true);
            else arrA.delete(0x73c);

            if (arrB != null && arrB != arrA) {
                arrB.put(0x718, true);
                arrB.put(0x71e, true);
                if (allow60) arrB.put(0x73c, true);
                else arrB.delete(0x73c);
            }

            // Bug #1B: Lb0/U;.d is NULL in Video 162 & Pro Video 180; build valid fallback P0$a so SubQ/SubF never NPE.
            Object p0a = fldCcvqD.get(obj);
            Object effP0a = p0a;
            if (effP0a == null) {
                effP0a = buildFallbackP0a(mode == 180);
            } else if (fldP0aList != null) {
                Object rngObj = fldP0aList.get(effP0a);
                if (rngObj instanceof List) {
                    List<?> rngRaw = (List<?>) rngObj;
                    if (!rngRaw.isEmpty()) {
                        ArrayList<Object> rngMut = (rngRaw instanceof ArrayList)
                                ? (ArrayList<Object>) rngRaw : new ArrayList<Object>(rngRaw);
                        if (!rngMut.contains(Integer.valueOf(0x718))) rngMut.add(Integer.valueOf(0x718));
                        if (!rngMut.contains(Integer.valueOf(0x71e))) rngMut.add(Integer.valueOf(0x71e));
                        if (allow60 && !rngMut.contains(Integer.valueOf(0x73c))) rngMut.add(Integer.valueOf(0x73c));
                        if (rngMut != rngRaw) fldP0aList.set(effP0a, rngMut);
                    }
                }
            }

            // Inject "7,60" (if allow60), "7", "7,24" into ComponentConfigVideoQuality.mItems (ALWAYS mutable ArrayList!)
            if (fldCcvqItems != null) {
                List<?> rawItems = (List<?>) fldCcvqItems.get(obj);
                if (rawItems != null && !rawItems.isEmpty()) {
                    if (fldCdiValue == null) {
                        fldCdiValue = detectCdiValueField(rawItems);
                    }
                    if (fldCdiValue != null) {
                        boolean has7 = false;
                        boolean has760 = false;
                        Object tmpl = null;
                        int insertIdx = rawItems.size();
                        for (int i = 0; i < rawItems.size(); i++) {
                            Object it = rawItems.get(i);
                            if (it == null) continue;
                            Object vv = fldCdiValue.get(it);
                            if ("7".equals(vv)) has7 = true;
                            else if ("7,60".equals(vv)) has760 = true;
                            if (tmpl == null && ("6".equals(vv) || "8".equals(vv))) tmpl = it;
                            if (insertIdx == rawItems.size() && vv instanceof String
                                    && (((String) vv).equals("6") || ((String) vv).startsWith("6,"))) {
                                insertIdx = i;
                            }
                        }
                        if ((!has7 && tmpl != null) || (has760 && !allow60)) {
                            ArrayList<Object> updated = new ArrayList<Object>();
                            for (int i = 0; i < rawItems.size(); i++) {
                                Object it = rawItems.get(i);
                                if (!allow60 && it != null && "7,60".equals(fldCdiValue.get(it))) continue;
                                updated.add(it);
                            }
                            if (!has7 && tmpl != null) {
                                int idx = Math.min(insertIdx, updated.size());
                                if (allow60) {
                                    Object c60 = cloneCdiItem(tmpl, "7,60", "1440P 60fps");
                                    if (c60 != null) updated.add(idx++, c60);
                                }
                                Object c30 = cloneCdiItem(tmpl, "7", "1440P 30fps");
                                if (c30 != null) updated.add(idx++, c30);
                                Object c24 = cloneCdiItem(tmpl, "7,24", "1440P 24fps");
                                if (c24 != null) updated.add(idx, c24);
                            }
                            fldCcvqItems.set(obj, updated);
                        }
                    }
                }
            }

            // Rebuild native SubQuality & SubFPS components from updated SparseBooleanArray with non-null effP0a
            if (effP0a != null) {
                SparseBooleanArray copyA = arrA.clone();
                if (subQ != null && mSubQRebuild != null) {
                    mSubQRebuild.invoke(subQ, arrA, effP0a, copyA);
                    ensureMutableListField(fldSubQItems, subQ);
                    polishSubQuality27kLabel(subQ);
                }

                if (subF != null && mSubFRebuild != null) {
                    String prefVal = curVal;
                    if (mCcvqGetPrefVal != null) {
                        try {
                            Object pv = mCcvqGetPrefVal.invoke(obj, Integer.valueOf(mode));
                            if (pv instanceof String && !((String) pv).isEmpty()) prefVal = (String) pv;
                        } catch (Throwable ignored) {
                        }
                    }
                    int curHex = 0x600;
                    if (prefVal != null) {
                        if (prefVal.equals("7") || prefVal.startsWith("7,")) curHex = 0x700;
                        else if (prefVal.equals("8") || prefVal.startsWith("8,")) curHex = 0x800;
                        else if (prefVal.equals("5") || prefVal.startsWith("5,")) curHex = 0x500;
                        else if (prefVal.equals("3001") || prefVal.startsWith("3001,")) curHex = 0xbb900;
                    }
                    mSubFRebuild.invoke(subF, arrA, effP0a, Integer.valueOf(curHex), copyA);
                    ensureMutableListField(fldSubFItems, subF);
                }
            }

            syncClogPillAsync(null);
            Log.i(TAG, "Native 1440P injected (mode=" + mode + " w=" + activeW
                    + " uw=" + isProUw + " allow60=" + allow60 + " p0aFb=" + (p0a == null) + " cur=" + curVal + ")");
        } catch (Throwable t) {
            Log.e(TAG, "tryInject27kQuality error", t);
        }
        return true;
    }


    private static boolean probeCcvqClass(Class<?> cls) {
        try {
            ArrayList<Field> sbas = new ArrayList<Field>();
            Field subQ = null, subF = null;
            Method mQ = null, mF = null;
            Class<?> p0aCls = null;

            for (Field f : cls.getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers())) continue;
                Class<?> ft = f.getType();
                if (ft == SparseBooleanArray.class) {
                    f.setAccessible(true);
                    sbas.add(f);
                } else if (!ft.isPrimitive() && ft != String.class && !ft.isArray()) {
                    for (Method dm : ft.getDeclaredMethods()) {
                        if (dm.getReturnType() != void.class) continue;
                        Class<?>[] pt = dm.getParameterTypes();
                        if (pt.length == 3 && pt[0] == SparseBooleanArray.class
                                && pt[2] == SparseBooleanArray.class && subQ == null) {
                            f.setAccessible(true);
                            dm.setAccessible(true);
                            subQ = f;
                            mQ = dm;
                            p0aCls = pt[1];
                        } else if (pt.length == 4 && pt[0] == SparseBooleanArray.class
                                && pt[2] == int.class && pt[3] == SparseBooleanArray.class && subF == null) {
                            f.setAccessible(true);
                            dm.setAccessible(true);
                            subF = f;
                            mF = dm;
                        }
                    }
                }
            }
            if (sbas.size() < 2 || subQ == null || subF == null || p0aCls == null) return false;
            sortFieldsByName(sbas);

            Field fD = null;
            Field fCaps = null;
            Field fChars = null;
            for (Field f : cls.getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers())) continue;
                Class<?> ft = f.getType();
                if (ft == p0aCls && fD == null) {
                    f.setAccessible(true);
                    fD = f;
                } else if (fCaps == null && !ft.isPrimitive() && ft != String.class
                        && ft != SparseBooleanArray.class && ft != p0aCls
                        && f != subQ && f != subF && !ft.isArray()
                        && !ft.getName().startsWith("java.")) {
                    for (Field cf : ft.getDeclaredFields()) {
                        if (!Modifier.isStatic(cf.getModifiers()) && cf.getType() == CameraCharacteristics.class) {
                            f.setAccessible(true);
                            cf.setAccessible(true);
                            fCaps = f;
                            fChars = cf;
                            break;
                        }
                    }
                }
            }
            if (fD == null) return false;

            Field fItems = findFieldHierarchy(cls, "mItems");
            if (fItems == null) {
                for (Class<?> c = cls.getSuperclass(); c != null && c != Object.class; c = c.getSuperclass()) {
                    for (Field f : c.getDeclaredFields()) {
                        if (!Modifier.isStatic(f.getModifiers()) && f.getType() == List.class) {
                            f.setAccessible(true);
                            fItems = f;
                            break;
                        }
                    }
                    if (fItems != null) break;
                }
            }

            Field fP0aList = null;
            Field fP0aF = null;
            ArrayList<Field> p0aInts = new ArrayList<Field>();
            for (Field f : p0aCls.getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers())) continue;
                f.setAccessible(true);
                Class<?> ft = f.getType();
                if (ft == List.class && fP0aList == null) fP0aList = f;
                else if (ft == int.class) p0aInts.add(f);
                else if (ft == boolean.class && fP0aF == null) fP0aF = f;
            }
            sortFieldsByName(p0aInts);

            Method mPref = null;
            try {
                mPref = cls.getMethod("getPreferComponentValue", int.class);
                mPref.setAccessible(true);
            } catch (Throwable ignored) {
                try {
                    mPref = cls.getMethod("getComponentValue", int.class);
                    mPref.setAccessible(true);
                } catch (Throwable ignored2) {
                }
            }

            fldCcvqA = sbas.get(0);
            fldCcvqB = sbas.get(1);
            fldCcvqCaps = fCaps;
            fldCapsChars = fChars;
            fldCcvqD = fD;
            fldCcvqSubQ = subQ;
            fldCcvqSubF = subF;
            fldCcvqItems = fItems;
            fldSubQItems = findFieldHierarchy(subQ.getType(), "mItems");
            if (fldSubQItems == null) fldSubQItems = fItems;
            fldSubFItems = findFieldHierarchy(subF.getType(), "mItems");
            if (fldSubFItems == null) fldSubFItems = fItems;
            cachedP0aCls = p0aCls;
            fldP0aList = fP0aList;
            if (p0aInts.size() >= 4) {
                fldP0aB = p0aInts.get(0);
                fldP0aC = p0aInts.get(1);
                fldP0aD = p0aInts.get(2);
                fldP0aE = p0aInts.get(3);
            }
            fldP0aF = fP0aF;
            mSubQRebuild = mQ;
            mSubFRebuild = mF;
            mCcvqGetPrefVal = mPref;
            cachedCcvqCls = cls;
            Log.i(TAG, "Bound CCVQ " + cls.getName() + " subQ=" + subQ.getName() + "." + mQ.getName()
                    + " subF=" + subF.getName() + "." + mF.getName()
                    + " caps=" + (fCaps != null ? fCaps.getName() : "none"));
            return true;
        } catch (Throwable ignored) {
            return false;
        }
    }

    private static Field detectCdiValueField(List<?> items) {
        for (Object it : items) {
            if (it == null) continue;
            for (Field f : it.getClass().getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers()) || f.getType() != String.class) continue;
                try {
                    f.setAccessible(true);
                    Object v = f.get(it);
                    if ("6".equals(v) || "8".equals(v) || "5".equals(v)
                            || "6,60".equals(v) || "6,24".equals(v) || "8,24".equals(v)) {
                        return f;
                    }
                } catch (Throwable ignored) {
                }
            }
        }
        return null;
    }

    private static Field detectCdiIsTextField(Class<?> itemCls) {
        if (fldCdiIsText != null) return fldCdiIsText;
        ArrayList<Field> lowerBools = new ArrayList<Field>();
        for (Field f : itemCls.getDeclaredFields()) {
            if (Modifier.isStatic(f.getModifiers()) || f.getType() != boolean.class) continue;
            String n = f.getName();
            // Skip single uppercase base-26 overflow fields ('A'..'Z' on HOS4/UNIV come after 'z')
            if (n.length() == 1 && n.charAt(0) >= 'A' && n.charAt(0) <= 'Z') continue;
            f.setAccessible(true);
            lowerBools.add(f);
        }
        sortFieldsByName(lowerBools);
        // Canonical data/d boolean order: [0]=p/q (isShowText for SlideSwitchButton), [1]=r/s (disabled), [2]=s/t
        if (!lowerBools.isEmpty()) {
            fldCdiIsText = lowerBools.get(0);
        }
        return fldCdiIsText;
    }

    private static Object cloneCdiItem(Object tmpl, String newVal, String newLabel) {
        try {
            Class<?> cls = tmpl.getClass();
            Object copy = newBlankInstance(cls);
            if (copy == null) return null;
            for (Class<?> c = cls; c != null && c != Object.class; c = c.getSuperclass()) {
                for (Field f : c.getDeclaredFields()) {
                    if (Modifier.isStatic(f.getModifiers())) continue;
                    f.setAccessible(true);
                    f.set(copy, f.get(tmpl));
                }
            }
            fldCdiValue.set(copy, newVal);
            for (Field f : cls.getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers()) || f.getType() != String.class || f.equals(fldCdiValue)) {
                    continue;
                }
                f.setAccessible(true);
                Object s = f.get(copy);
                if (s instanceof String && (((String) s).contains("1080") || ((String) s).contains("4K"))) {
                    f.set(copy, newLabel);
                }
            }
            return copy;
        } catch (Throwable t) {
            Log.e(TAG, "cloneCdiItem error: " + newVal, t);
            return null;
        }
    }

    private static void polishSubQuality27kLabel(Object subQ) {
        if (fldSubQItems == null) return;
        try {
            Object raw = fldSubQItems.get(subQ);
            if (!(raw instanceof List)) return;
            List<?> items = (List<?>) raw;
            if (fldCdiValue == null) fldCdiValue = detectCdiValueField(items);
            for (Object it : items) {
                if (it == null) continue;
                boolean is7 = (fldCdiValue != null && "7".equals(fldCdiValue.get(it)));
                boolean hasShortLabel = false;
                for (Field f : it.getClass().getDeclaredFields()) {
                    if (Modifier.isStatic(f.getModifiers()) || f.getType() != String.class) continue;
                    f.setAccessible(true);
                    Object v = f.get(it);
                    if (v instanceof String) {
                        String s = (String) v;
                        if (is7 && (s.contains("2.8K") || s.contains("2.8k") || s.contains("2.7K"))) {
                            s = s.replace("2.8K", "1440P").replace("2.8k", "1440P").replace("2.7K", "1440P");
                            f.set(it, s);
                        }
                        if (!f.equals(fldCdiValue) && s.length() >= 2 && s.length() <= 6) {
                            hasShortLabel = true;
                        }
                    }
                }
                // Bug #2A (Swipe-Down Top Menu SlideSwitchButton & TopAlertSlideSwitchButton):
                // Render all SubQuality items uniformly as crisp native text ("720P | 1080P | 2.7K | 4K")
                // instead of falling back to hardcoded "2.8K" vector glyphs.
                if (hasShortLabel) {
                    Field fTxt = detectCdiIsTextField(it.getClass());
                    if (fTxt != null) {
                        fTxt.setBoolean(it, true);
                    }
                }
            }
        } catch (Throwable ignored) {
        }
    }

    // ==================== Native MiuiCam Vector Glyphs ("1440" Top Bar & "1440P" Expand) ====================
    // Exact geometry extracted from MiuiCam's own ic_top_bar_quality_1080 (1, 0), 4k (4), and 1080p_top_mm (P).
    private static void addNativeGlyph1(Path p, float dx, float sc) {
        p.moveTo((7.017f + dx) * sc, 26.08f * sc);
        p.lineTo((5.193f + dx) * sc, 26.08f * sc);
        p.lineTo((5.193f + dx) * sc, 15.792f * sc);
        p.lineTo((2.681f + dx) * sc, 17.104f * sc);
        p.lineTo((2.681f + dx) * sc, 15.20f * sc);
        p.lineTo((5.577f + dx) * sc, 13.712f * sc);
        p.lineTo((7.017f + dx) * sc, 13.712f * sc);
        p.close();
    }

    private static void addNativeGlyph4(Path p, float dx, float sc) {
        p.moveTo((17.49f + dx) * sc, 21.792f * sc);
        p.lineTo((19.01f + dx) * sc, 21.792f * sc);
        p.lineTo((19.01f + dx) * sc, 23.472f * sc);
        p.lineTo((17.49f + dx) * sc, 23.472f * sc);
        p.lineTo((17.49f + dx) * sc, 26.08f * sc);
        p.lineTo((15.667f + dx) * sc, 26.08f * sc);
        p.lineTo((15.667f + dx) * sc, 23.472f * sc);
        p.lineTo((10.146f + dx) * sc, 23.472f * sc);
        p.lineTo((10.146f + dx) * sc, 22.208f * sc);
        p.lineTo((14.915f + dx) * sc, 13.712f * sc);
        p.lineTo((17.49f + dx) * sc, 13.712f * sc);
        p.close();
        p.moveTo((15.667f + dx) * sc, 15.728f * sc);
        p.lineTo((12.274f + dx) * sc, 21.792f * sc);
        p.lineTo((15.667f + dx) * sc, 21.792f * sc);
        p.close();
    }

    private static void addNativeGlyph0(Path p, float dx, float sc) {
        p.moveTo((32.896f + dx) * sc, 26.304f * sc);
        p.cubicTo((30.176f + dx) * sc, 26.304f * sc, (28.624f + dx) * sc, 24.016f * sc, (28.624f + dx) * sc, 19.904f * sc);
        p.cubicTo((28.624f + dx) * sc, 15.776f * sc, (30.176f + dx) * sc, 13.488f * sc, (32.896f + dx) * sc, 13.488f * sc);
        p.cubicTo((35.616f + dx) * sc, 13.488f * sc, (37.168f + dx) * sc, 15.776f * sc, (37.168f + dx) * sc, 19.904f * sc);
        p.cubicTo((37.168f + dx) * sc, 24.016f * sc, (35.616f + dx) * sc, 26.304f * sc, (32.896f + dx) * sc, 26.304f * sc);
        p.close();
        p.moveTo((32.896f + dx) * sc, 24.624f * sc);
        p.cubicTo((34.416f + dx) * sc, 24.624f * sc, (35.312f + dx) * sc, 22.944f * sc, (35.312f + dx) * sc, 19.904f * sc);
        p.cubicTo((35.312f + dx) * sc, 16.864f * sc, (34.416f + dx) * sc, 15.168f * sc, (32.896f + dx) * sc, 15.168f * sc);
        p.cubicTo((31.376f + dx) * sc, 15.168f * sc, (30.48f + dx) * sc, 16.864f * sc, (30.48f + dx) * sc, 19.904f * sc);
        p.cubicTo((30.48f + dx) * sc, 22.944f * sc, (31.376f + dx) * sc, 24.624f * sc, (32.896f + dx) * sc, 24.624f * sc);
        p.close();
    }

    private static Bitmap getOrCreate1440Bitmap(Context ctx, boolean selectedGold) {
        float d = ctx.getResources().getDisplayMetrics().density;
        if (Math.abs(cached27kBmpDensity - d) >= 0.01f) {
            cached1440WhiteBmp = null;
            cached1440GoldBmp = null;
            cached27kBmpDensity = d;
        }
        Bitmap cached = selectedGold ? cached1440GoldBmp : cached1440WhiteBmp;
        if (cached != null && !cached.isRecycled()) return cached;

        int sz = Math.max(40, Math.round(40.0f * d));
        Bitmap bmp = Bitmap.createBitmap(sz, sz, Bitmap.Config.ARGB_8888);
        Canvas cv = new Canvas(bmp);

        Path path = new Path();
        path.setFillType(Path.FillType.EVEN_ODD);
        // Exact 40x40dp viewport (1:1 parity with native ic_top_bar_quality_1080, 720, 4k, fps_30/60)
        float sc = sz / 40.0f;
        addNativeGlyph1(path, -0.35f, sc);
        addNativeGlyph4(path, -1.75f, sc);
        addNativeGlyph4(path, 8.25f, sc);
        addNativeGlyph0(path, 0.20f, sc);

        Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setStrokeWidth(1.2f * sc);
        stroke.setStrokeJoin(Paint.Join.ROUND);
        stroke.setColor(0x3D000000);
        cv.drawPath(path, stroke);

        Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        fill.setStyle(Paint.Style.FILL);
        fill.setColor(selectedGold ? 0xFFFFCE16 : 0xFFFFFFFF);
        cv.drawPath(path, fill);

        if (selectedGold) cached1440GoldBmp = bmp;
        else cached1440WhiteBmp = bmp;
        return bmp;
    }

    private static boolean tryPolishVideoQualityUi(View v) {
        String sname = v.getClass().getSimpleName();
        if ("VideoQualityImageView".equals(sname)) {
            polishTopBarVideoQualityView(v);
            return true;
        }
        if ("LabelItemViewMM".equals(sname)) {
            polishExpandLabelItemView(v);
            return true;
        }
        return false;
    }

    private static void polishTopBarVideoQualityView(View v) {
        try {
            int mode = getCurrentMode();
            boolean isVideoOrPro = (mode == 162 || mode == 180);
            String qLabel = null;
            String fpsLabel = null;
            if (isVideoOrPro) {
                String qVal = getActiveVideoQuality(mode);
                qLabel = "1080P";
                fpsLabel = "30";
                if (qVal != null) {
                    if (qVal.equals("7") || qVal.startsWith("7,")) qLabel = "1440P";
                    else if (qVal.equals("8") || qVal.startsWith("8,")) qLabel = "4K";
                    else if (qVal.equals("5") || qVal.startsWith("5,")) qLabel = "720P";
                    else if (qVal.equals("3001") || qVal.startsWith("3001,")) qLabel = "8K";
                    if (qVal.endsWith(",24")) fpsLabel = "24";
                    else if (qVal.endsWith(",60")) fpsLabel = "60";
                    else if (qVal.endsWith(",120")) fpsLabel = "120";
                }
            }

            // Preserve full TalkBack accessibility on Top Bar quality & FPS buttons
            Class<?> cls = v.getClass();
            if (mVqSetStartDesc == null) {
                try {
                    mVqSetStartDesc = cls.getMethod("setStartImageContentDescription", String.class);
                } catch (Throwable ignored) {
                }
            }
            if (mVqSetEndDesc == null) {
                try {
                    mVqSetEndDesc = cls.getMethod("setEndImageContentDescription", String.class);
                } catch (Throwable ignored) {
                }
            }
            if (mVqSetStartDesc != null) {
                mVqSetStartDesc.invoke(v, qLabel != null ? ("Video quality, " + qLabel) : "Video quality");
            }
            if (mVqSetEndDesc != null) {
                mVqSetEndDesc.invoke(v, fpsLabel != null ? ("Frame rate, " + fpsLabel) : "Frame rate");
            }

            if (isVideoOrPro) {
                hookTopBarExpandView(v);
            }
            if (!isVideoOrPro || !"1440P".equals(qLabel)) return;
            if ("1".equals(getGlobalCamId()) || isProMacroLens(mode)
                    || (mode == 180 && isProNonWideLens() && !isProUltraWideLens())
                    || isVideoSuperEisOrMacro(mode)) return;

            View startV = null;
            if (fldVqStartView == null) {
                fldVqStartView = findFieldHierarchy(cls, "mStartView");
            }
            if (fldVqStartView != null) {
                Object sv = fldVqStartView.get(v);
                if (sv instanceof View) startV = (View) sv;
            }
            if (startV == null && v instanceof ViewGroup && ((ViewGroup) v).getChildCount() > 0) {
                startV = ((ViewGroup) v).getChildAt(0);
            }
            if (startV instanceof ImageView) {
                Context ctx = v.getContext();
                Bitmap bmp = getOrCreate1440Bitmap(ctx, false);
                ((ImageView) startV).setImageDrawable(new BitmapDrawable(ctx.getResources(), bmp));
            }
        } catch (Throwable t) {
            Log.e(TAG, "polishTopBarVideoQualityView error", t);
        }
    }

    private static void hookTopBarExpandView(View anyTopView) {
        try {
            Context ctx = anyTopView.getContext();
            if (cachedTopExpandViewId == 0) {
                cachedTopExpandViewId = ctx.getResources().getIdentifier(
                        "top_bar_expand_view", "id", ctx.getPackageName());
            }
            if (cachedTopExpandViewId == 0) return;
            View ev = null;
            Activity act = resolveClogActivity(ctx);
            if (act != null && act.getWindow() != null) {
                View decor = act.getWindow().getDecorView();
                if (decor != null) ev = decor.findViewById(cachedTopExpandViewId);
            }
            if (ev == null) {
                View root = anyTopView.getRootView();
                if (root != null) ev = root.findViewById(cachedTopExpandViewId);
            }
            if (!(ev instanceof ViewGroup)) return;
            ViewGroup vg = (ViewGroup) ev;
            if (!TAG_TOP_EXPAND_HOOKED.equals(vg.getTag(cachedTopExpandViewId))) {
                vg.setTag(cachedTopExpandViewId, TAG_TOP_EXPAND_HOOKED);
                vg.setOnHierarchyChangeListener(new ZoomManager(ROLE_TOP_EXPAND_ITEM));
            }
            for (int i = 0; i < vg.getChildCount(); i++) {
                View ch = vg.getChildAt(i);
                if (ch instanceof ImageView) {
                    polishTopBarExpandChild(ch);
                }
            }
        } catch (Throwable ignored) {
        }
    }

    private static boolean isExpandChild28k(View ch) {
        CharSequence cd = ch.getContentDescription();
        if (cd != null) {
            String s = cd.toString();
            if (s.contains("2.8K") || s.contains("2.8k") || s.contains("2,8K")
                    || s.contains("2.7K") || s.contains("1440")) {
                return true;
            }
        }
        // Fallback: check tag (ComponentDataItem with value == "7") or position between "1080" and "4K"
        Object tag = ch.getTag();
        if (tag != null) {
            try {
                for (Field f : tag.getClass().getDeclaredFields()) {
                    if (Modifier.isStatic(f.getModifiers()) || f.getType() != String.class) continue;
                    f.setAccessible(true);
                    Object v = f.get(tag);
                    if ("7".equals(v)) return true;
                }
            } catch (Throwable ignored) {
            }
        }
        if (ch.getParent() instanceof ViewGroup) {
            ViewGroup p = (ViewGroup) ch.getParent();
            int idx = p.indexOfChild(ch);
            if (idx > 0 && idx + 1 < p.getChildCount()) {
                CharSequence prev = p.getChildAt(idx - 1).getContentDescription();
                CharSequence next = p.getChildAt(idx + 1).getContentDescription();
                if (prev != null && next != null
                        && prev.toString().contains("1080")
                        && next.toString().contains("4K")) {
                    return true;
                }
            }
        }
        return false;
    }

    private static void polishTopBarExpandChild(View ch) {
        if (!(ch instanceof ImageView)) return;
        try {
            if (!isExpandChild28k(ch)) return;
            ImageView iv = (ImageView) ch;
            Context ctx = iv.getContext();
            boolean hasTint = (iv.getColorFilter() != null || iv.getImageTintList() != null);
            boolean sel = iv.isSelected();
            if (!sel && !hasTint) {
                // Check active video quality preference in case TopBarExpandView uses tint instead of isSelected()
                String q = getActiveVideoQuality(getCurrentMode());
                if (q != null && (q.equals("7") || q.startsWith("7,"))) {
                    sel = true;
                }
            }
            Bitmap bmp = getOrCreate1440Bitmap(ctx, sel && !hasTint);
            iv.setImageDrawable(new BitmapDrawable(ctx.getResources(), bmp));
            iv.setContentDescription(sel ? "1440, selected" : "1440");
        } catch (Throwable ignored) {
        }
    }

    private static void polishExpandLabelItemView(View v) {
        applyExpand1440Drawable(v);
        v.post(new ZoomManager(ROLE_EXPAND_POST, v, null, null, 0));
    }

    private static void applyExpand1440Drawable(View v) {
        if (v == null) return;
        try {
            CharSequence cd = v.getContentDescription();
            if (cd == null) return;
            String s = cd.toString();
            boolean is1440 = s.contains("1440") || s.contains("2.8K") || s.contains("2.8k") || s.contains("2.7K");
            if (is1440) {
                v.setContentDescription(v.isSelected() ? "1440, selected" : "1440");
            } else {
                if (v.isSelected() && !s.contains("selected")) {
                    v.setContentDescription(s + ", selected");
                }
                return;
            }

            ImageView mainIv = null;
            if (fldLabelMainIv == null) {
                fldLabelMainIv = findFieldHierarchy(v.getClass(), "mMainImageView");
            }
            if (fldLabelMainIv != null) {
                Object o = fldLabelMainIv.get(v);
                if (o instanceof ImageView) mainIv = (ImageView) o;
            }
            if (mainIv == null && v instanceof ViewGroup) {
                ViewGroup vg = (ViewGroup) v;
                for (int i = 0; i < vg.getChildCount(); i++) {
                    View ch = vg.getChildAt(i);
                    if (ch instanceof ImageView && ch.getVisibility() == View.VISIBLE) {
                        mainIv = (ImageView) ch;
                        break;
                    }
                }
            }
            if (mainIv != null && mainIv.getVisibility() == View.VISIBLE) {
                Context ctx = v.getContext();
                boolean hasTint = (mainIv.getColorFilter() != null || mainIv.getImageTintList() != null);
                Bitmap bmp = getOrCreate1440Bitmap(ctx, v.isSelected() && !hasTint);
                mainIv.setImageDrawable(new BitmapDrawable(ctx.getResources(), bmp));
            }
        } catch (Throwable t) {
            Log.e(TAG, "polishExpandLabelItemView error", t);
        }
    }

    // ==================== Item #4: Pro Video C-Log Bitrate Floating Pill ====================
    private static int getClogBitrate(int w, int h, boolean hevc) {
        long pixels = (long) w * (long) h;
        int tier = clogBitrateTier;
        if (tier < 0 || tier > 2) tier = 1;
        if (pixels > 2500000L) {
            // 4K (3840x2160), Open Gate 3.3K (3280x2464), 2.7K (2560x1440)
            if (hevc) {
                return (tier == 0) ? 65000000 : (tier == 2 ? 100000000 : 85000000);
            }
            return (tier == 0) ? 75000000 : (tier == 2 ? 100000000 : 95000000);
        } else if (pixels >= 1800000L) {
            // 1080p (1920x1080)
            if (hevc) {
                return (tier == 0) ? 35000000 : (tier == 2 ? 55000000 : 45000000);
            }
            return (tier == 0) ? 45000000 : (tier == 2 ? 65000000 : 55000000);
        }
        // 720p fallback
        if (hevc) {
            return (tier == 0) ? 20000000 : (tier == 2 ? 35000000 : 28000000);
        }
        return (tier == 0) ? 26000000 : (tier == 2 ? 45000000 : 35000000);
    }

    private static int getActiveClogDisplayMbps() {
        return getClogBitrateForTier(clogBitrateTier) / 1000000;
    }

    private static int getClogBitrateForTier(int tier) {
        int saved = clogBitrateTier;
        clogBitrateTier = tier;
        int mode = getCurrentMode();
        int w = 1920, h = 1080;
        if (isOpenGateEffective(mode)) {
            w = 3280; h = 2464;
        } else {
            String q = getActiveVideoQuality(mode);
            if (q != null) {
                if (q.equals("8") || q.startsWith("8,") || q.equals("3001") || q.startsWith("3001,")) {
                    w = 3840; h = 2160;
                } else if (q.equals("7") || q.startsWith("7,")) {
                    w = 2560; h = 1440;
                } else if (q.equals("5") || q.startsWith("5,")) {
                    w = 1280; h = 720;
                }
            }
        }
        int br = getClogBitrate(w, h, sLastVideoHevc);
        clogBitrateTier = saved;
        return br;
    }

    private static boolean isCameraViewfinderActivity(Activity a) {
        if (a == null || a.isFinishing() || a.isDestroyed()) return false;
        String n = a.getClass().getName();
        if (n.contains("Preference") || n.contains("Setting") || n.contains("Watermark")
                || n.contains("Editor") || n.contains("Crop") || n.contains("Music")
                || n.contains("Workspace") || n.contains("Comparison") || n.contains("Prompter")) {
            return false;
        }
        return n.endsWith(".Camera") || n.endsWith("Camera");
    }

    private static void captureClogActivity(Context ctx) {
        Context cur = ctx;
        while (cur instanceof ContextWrapper) {
            if (cur instanceof Activity) {
                Activity a = (Activity) cur;
                if (isCameraViewfinderActivity(a)) {
                    sClogActivity = new WeakReference<Activity>(a);
                }
                break;
            }
            cur = ((ContextWrapper) cur).getBaseContext();
        }
        ensureClogLifecycleRegistered(ctx);
    }

    private static void ensureClogLifecycleRegistered(Context hint) {
        if (sClogLifecycleRegistered) return;
        Context app = resolveAppContext(hint);
        if (!(app instanceof Application)) return;
        try {
            Class<?> cbCls = Application.ActivityLifecycleCallbacks.class;
            Object proxy = Proxy.newProxyInstance(
                    cbCls.getClassLoader(),
                    new Class<?>[]{cbCls},
                    new ZoomManager(ROLE_CLOG_PILL_LC));
            ((Application) app).registerActivityLifecycleCallbacks(
                    (Application.ActivityLifecycleCallbacks) proxy);
            sClogLifecycleRegistered = true;
        } catch (Throwable t) {
            Log.w(TAG, "C-Log pill lifecycle register failed", t);
        }
    }

    private static Object handleClogLifecycleCallback(String methodName, Object[] args) {
        if (args != null && args.length >= 1 && args[0] instanceof Activity) {
            Activity act = (Activity) args[0];
            if ("onActivityResumed".equals(methodName)) {
                if (isCameraViewfinderActivity(act)) {
                    sClogActivity = new WeakReference<Activity>(act);
                    syncClogPillAsync(act);
                    syncOisPillAsync(act);
                    if (sVideoTorchActive) {
                        updateTorchPillVisibility(act, true);
                    }
                } else {
                    Activity prev = (sClogActivity != null) ? sClogActivity.get() : null;
                    if (prev != null) {
                        sClogPillShown = false;
                        updateClogPillVisibility(prev, false);
                        hideTorchPillAndDisarm(prev);
                        hideMmPillImmediate(prev);
                        hideOisPillImmediate(prev);
                    }
                }
            } else if ("onActivityPaused".equals(methodName)
                    || "onActivityStopped".equals(methodName)
                    || "onActivityDestroyed".equals(methodName)) {
                if (isCameraViewfinderActivity(act)) {
                    sClogPillShown = false;
                    updateClogPillVisibility(act, false);
                    hideTorchPillAndDisarm(act);
                    hideMmPillImmediate(act);
                    hideOisPillImmediate(act);
                }
            }
        }
        return null;
    }

    private static Activity resolveClogActivity(Context hint) {
        captureClogActivity(hint);
        Activity a = (sClogActivity != null) ? sClogActivity.get() : null;
        if (isCameraViewfinderActivity(a)) return a;
        Activity sa = (sSwitchAct != null) ? sSwitchAct.get() : null;
        if (isCameraViewfinderActivity(sa)) {
            sClogActivity = new WeakReference<Activity>(sa);
            return sa;
        }
        try {
            Class<?> atCls = Class.forName("android.app.ActivityThread");
            Object at = atCls.getMethod("currentActivityThread").invoke(null);
            if (at != null) {
                Field fActs = atCls.getDeclaredField("mActivities");
                fActs.setAccessible(true);
                Object mapObj = fActs.get(at);
                if (mapObj instanceof Map) {
                    for (Object rec : ((Map<?, ?>) mapObj).values()) {
                        if (rec == null) continue;
                        Field fPaused = rec.getClass().getDeclaredField("paused");
                        fPaused.setAccessible(true);
                        if (fPaused.getBoolean(rec)) continue;
                        Field fAct = rec.getClass().getDeclaredField("activity");
                        fAct.setAccessible(true);
                        Object ao = fAct.get(rec);
                        if (ao instanceof Activity) {
                            Activity found = (Activity) ao;
                            if (isCameraViewfinderActivity(found)) {
                                sClogActivity = new WeakReference<Activity>(found);
                                return found;
                            }
                        }
                    }
                }
            }
        } catch (Throwable ignored) {
        }
        return null;
    }

    private static void syncClogPillAsync(Activity hintAct) {
        ensureClogLifecycleRegistered(hintAct);
        Runnable prev = sPendingClogSync;
        if (prev != null) {
            MAIN_HANDLER.removeCallbacks(prev);
        }
        ZoomManager task = new ZoomManager(ROLE_CLOG_PILL_SYNC, hintAct, null, null, 0);
        sPendingClogSync = task;
        MAIN_HANDLER.post(task);
    }

    private static void runClogPillSync(Activity hintAct) {
        sPendingClogSync = null;
        try {
            ensureOpenGatePref(hintAct);
            boolean show = isProVideoLogEnabled();
            Activity act = isCameraViewfinderActivity(hintAct)
                    ? hintAct : resolveClogActivity(null);
            sClogPillShown = show;
            if (act != null) {
                updateClogPillVisibility(act, show);
            }
        } catch (Throwable t) {
            Log.e(TAG, "runClogPillSync error", t);
        }
    }

    /** Shared vertical pill bar in Camera DecorView (aligned with @torch-ui-eng #98). */
    private static LinearLayout ensurePillBar(Activity act) {
        if (!isCameraViewfinderActivity(act)) return null;
        Window w = act.getWindow();
        if (w == null) return null;
        View decor = w.getDecorView();
        if (!(decor instanceof ViewGroup)) return null;
        ViewGroup root = (ViewGroup) decor;

        float d = act.getResources().getDisplayMetrics().density;
        boolean landscape = (act.getResources().getConfiguration().orientation
                == Configuration.ORIENTATION_LANDSCAPE);
        int wantTop = Math.round((landscape ? 68f : 128f) * d);
        int wantRight = Math.round((landscape ? 88f : 14f) * d);

        View existing = root.findViewWithTag(TAG_PILL_BAR);
        if (existing instanceof LinearLayout) {
            LinearLayout bar = (LinearLayout) existing;
            ViewGroup.LayoutParams raw = bar.getLayoutParams();
            if (raw instanceof FrameLayout.LayoutParams) {
                FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) raw;
                if (lp.topMargin != wantTop || lp.rightMargin != wantRight) {
                    lp.topMargin = wantTop;
                    lp.rightMargin = wantRight;
                    bar.setLayoutParams(lp);
                }
            }
            return bar;
        }
        LinearLayout bar = new LinearLayout(act);
        bar.setTag(TAG_PILL_BAR);
        bar.setOrientation(LinearLayout.VERTICAL);
        bar.setGravity(Gravity.END);
        bar.setElevation(12f * d);
        bar.setClickable(false);
        bar.setFocusable(false);
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.END);
        lp.topMargin = wantTop;
        lp.rightMargin = wantRight;
        root.addView(bar, lp);
        return bar;
    }

    private static TextView ensureClogPill(Activity act) {
        LinearLayout bar = ensurePillBar(act);
        if (bar == null) return null;
        View existing = bar.findViewWithTag(TAG_CLOG_PILL);
        if (existing instanceof TextView) {
            return (TextView) existing;
        }
        float d = act.getResources().getDisplayMetrics().density;
        TextView pill = new TextView(act);
        pill.setTag(TAG_CLOG_PILL);
        pill.setGravity(Gravity.CENTER);
        pill.setSingleLine(true);
        pill.setTextColor(Color.WHITE);
        pill.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f);
        pill.setTypeface(Typeface.DEFAULT_BOLD);
        int hPad = Math.round(14f * d);
        pill.setPadding(hPad, 0, hPad, 0);
        pill.setMinWidth(Math.round(96f * d));
        pill.setClickable(true);
        pill.setFocusable(true);
        pill.setFocusableInTouchMode(false);
        pill.setOnClickListener(new ZoomManager(ROLE_CLOG_PILL_CLICK));
        pill.setVisibility(View.GONE);

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                Math.round(36f * d));
        bar.addView(pill, 0, lp); // Child 0 (above garnet_torch_pill if present)
        styleClogPill(pill, d);
        return pill;
    }

    private static void styleClogPill(TextView pill, float d) {
        int mbps = getActiveClogDisplayMbps();
        int nextMbps = getClogBitrateForTier((clogBitrateTier + 1) % 3) / 1000000;
        int strokeColor = (clogBitrateTier == 0) ? 0x44FFFFFF
                : (clogBitrateTier == 2 ? 0xAAFFB300 : 0x66FFD54F);
        pill.setText("LOG \u00B7 " + mbps + "M");
        pill.setContentDescription("C-Log bitrate " + mbps + " megabits per second. Double tap for "
                + nextMbps + " megabits per second.");
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(0x99141414);
        bg.setCornerRadius(18f * d);
        bg.setStroke(Math.max(1, Math.round(1f * d)), strokeColor);
        pill.setBackground(new RippleDrawable(ColorStateList.valueOf(0x44FFFFFF), bg, null));
    }

    private static void syncPillBarGaps(LinearLayout bar, float d) {
        if (bar == null) return;
        int gap = Math.round(8f * d);
        boolean seenVisible = false;
        int count = bar.getChildCount();
        for (int i = 0; i < count; i++) {
            View ch = bar.getChildAt(i);
            if (ch == null || ch.getVisibility() != View.VISIBLE) continue;
            ViewGroup.LayoutParams rawLp = ch.getLayoutParams();
            if (rawLp instanceof LinearLayout.LayoutParams) {
                LinearLayout.LayoutParams lp = (LinearLayout.LayoutParams) rawLp;
                int wantTop = seenVisible ? gap : 0;
                if (lp.topMargin != wantTop) {
                    lp.topMargin = wantTop;
                    ch.setLayoutParams(lp);
                }
            }
            seenVisible = true;
        }
    }

    private static void updateClogPillVisibility(Activity act, boolean visible) {
        if (!isCameraViewfinderActivity(act)) return;
        LinearLayout bar = ensurePillBar(act);
        if (bar == null) return;
        float d = act.getResources().getDisplayMetrics().density;
        View existing = bar.findViewWithTag(TAG_CLOG_PILL);
        if (!visible) {
            if (existing != null) existing.setVisibility(View.GONE);
            syncPillBarGaps(bar, d);
            return;
        }
        TextView pill = ensureClogPill(act);
        if (pill == null) return;
        styleClogPill(pill, d);
        pill.setVisibility(View.VISIBLE);
        syncPillBarGaps(bar, d);
        bar.bringToFront();
    }

    @Override
    public void onChildViewAdded(View parent, View child) {
        if (child instanceof ImageView) {
            polishTopBarExpandChild(child);
            child.post(new ZoomManager(ROLE_TOP_EXPAND_ITEM, child, null, null, 0));
        }
    }

    @Override
    public void onChildViewRemoved(View parent, View child) {
    }

    private static void handleClogPillClick(View v) {
        if (v == null) return;
        v.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
        Context ctx = v.getContext();
        ensureOpenGatePref(ctx);
        clogBitrateTier = (clogBitrateTier + 1) % 3;
        persistOpenGatePref(ctx);
        int mbps = getActiveClogDisplayMbps();
        if (v instanceof TextView) {
            styleClogPill((TextView) v, ctx.getResources().getDisplayMetrics().density);
        }
        v.announceForAccessibility("C-Log bitrate " + mbps + " megabits per second");
        Log.i(TAG, "C-Log bitrate pill tapped -> tier=" + clogBitrateTier + " (" + mbps + "M)");
        scheduleClogTierReload(unwrapActivity(ctx));
    }

    private static void scheduleClogTierReload(Activity act) {
        if (act == null && sClogActivity != null) act = sClogActivity.get();
        if (!isCameraViewfinderActivity(act)) return;
        if (sPendingClogReload != null) MAIN_HANDLER.removeCallbacks(sPendingClogReload);
        Runnable task = new ZoomManager(ROLE_CLOG_RELOAD, act, null, null, 0);
        sPendingClogReload = task;
        MAIN_HANDLER.postDelayed(task, 250L);
    }

    private static boolean isActivityVideoRecording(Activity act) {
        if (act == null) return false;
        for (Class<?> c = act.getClass(); c != null && c != Object.class; c = c.getSuperclass()) {
            for (Field f : c.getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers())) continue;
                try {
                    f.setAccessible(true);
                    Object mod = f.get(act);
                    if (mod == null) continue;
                    String cn = mod.getClass().getName();
                    if (!cn.contains("Video") && !cn.contains("video")) continue;
                    Object rt = getRuntimeInfo(mod);
                    if (rt != null && ensureRuntimeFields(rt) && fldRtRecording.getBoolean(rt)) {
                        return true;
                    }
                } catch (Throwable ignored) {
                }
            }
        }
        return false;
    }

    private static void runClogTierReload(Activity act) {
        sPendingClogReload = null;
        try {
            if (!isCameraViewfinderActivity(act)) return;
            int mode = getCurrentMode();
            if (mode != 180 || !isProVideoLogEnabled()) return;
            if (isActivityVideoRecording(act)) {
                Log.i(TAG, "C-Log tier reload deferred (recording active)");
                return;
            }
            ClassLoader cl = act.getClass().getClassLoader();
            Class<?> scCls = Class.forName(
                    "com.android.camera.module.loader.base.StartControl", false, cl);
            Method onModeSelected = findOnModeSelectedMethod(act.getClass(), scCls);
            if (onModeSelected == null) return;
            Object sc = scCls.getMethod("create", int.class).invoke(null, Integer.valueOf(mode));
            sc = scCls.getMethod("setViewConfigType", int.class).invoke(sc, Integer.valueOf(1));
            sc = scCls.getMethod("setResetType", int.class).invoke(sc, Integer.valueOf(8));
            sc = scCls.getMethod("setNeedBlurAnimation", boolean.class).invoke(sc, Boolean.FALSE);
            onModeSelected.invoke(act, sc);
            Log.i(TAG, "C-Log tier reload triggered -> tier=" + clogBitrateTier
                    + " (" + getActiveClogDisplayMbps() + "M)");
        } catch (Throwable t) {
            Log.e(TAG, "runClogTierReload error", t);
        }
    }

    // ==================== Video Torch Floating Pill (Item #5) ====================

    private static void ensureTorchPref(Context hint) {
        if (sTorchPrefLoaded) return;
        Context app = resolveAppContext(hint);
        if (app == null) return;
        try {
            int saved = app.getSharedPreferences(OG_PREFS_NAME, Context.MODE_PRIVATE)
                    .getInt(PREF_VIDEO_TORCH_MA, TORCH_MED_MA);
            sVideoTorchMa = snapVideoTorchMa(saved);
            sTorchPrefLoaded = true;
        } catch (Throwable ignored) {
        }
    }

    private static int snapVideoTorchMa(int ma) {
        if (ma < 100) return TORCH_LOW_MA;
        if (ma < 165) return TORCH_MED_MA;
        return TORCH_HIGH_MA;
    }

    private static void saveTorchPref(Context hint, int ma) {
        sVideoTorchMa = snapVideoTorchMa(ma);
        sTorchPrefLoaded = true;
        Context app = resolveAppContext(hint);
        if (app == null) return;
        try {
            app.getSharedPreferences(OG_PREFS_NAME, Context.MODE_PRIVATE)
                    .edit()
                    .putInt(PREF_VIDEO_TORCH_MA, sVideoTorchMa)
                    .apply();
        } catch (Throwable ignored) {
        }
    }

    private static boolean isVideoTorchMode(int mode) {
        return mode == 162 || mode == 180 || mode == 164
                || mode == 169 || mode == 172 || mode == 183
                || mode == 204 || mode == 209 || mode == 214;
    }

    private static void onCameraBuilderTorchCheck(CaptureRequest.Builder builder) {
        if (builder == null) return;
        int fmVal = -1;
        try {
            Integer fm = builder.get(CaptureRequest.FLASH_MODE);
            if (fm != null) fmVal = fm.intValue();
        } catch (Throwable ignored) {
        }
        ensureClogLifecycleRegistered(null);
        Runnable prev = sPendingTorchSync;
        if (prev != null) {
            MAIN_HANDLER.removeCallbacks(prev);
        }
        ZoomManager task = new ZoomManager(ROLE_TORCH_SYNC, null, null, null, fmVal);
        sPendingTorchSync = task;
        MAIN_HANDLER.postDelayed(task, 25L);
    }

    private static void runTorchSync(int builderFlashMode) {
        sPendingTorchSync = null;
        try {
            ensureTorchPref(null);
            int curMode = getCurrentMode();
            boolean isFront = "1".equals(getGlobalCamId());
            boolean torchOn = false;
            if (!isFront && isVideoTorchMode(curMode)) {
                String cfgFlash = getConfigString("pref_camera_video_flashmode_key", "__NONE__");
                if (cfgFlash != null && !"__NONE__".equals(cfgFlash) && !cfgFlash.isEmpty()) {
                    torchOn = "2".equals(cfgFlash) || "torch".equalsIgnoreCase(cfgFlash);
                } else {
                    torchOn = (builderFlashMode == CaptureRequest.FLASH_MODE_TORCH);
                }
            }

            Activity act = resolveClogActivity(null);
            if (torchOn) {
                boolean newlyOn = !sVideoTorchActive;
                sVideoTorchActive = true;
                if (act != null) {
                    updateTorchPillVisibility(act, true);
                }
                if (newlyOn) {
                    postTorchDaemonCmd("GTORCH1 VID_SET " + sVideoTorchMa + "\n");
                }
            } else if (sVideoTorchActive) {
                hideTorchPillAndDisarm(act);
            } else if (act != null) {
                updateTorchPillVisibility(act, false);
            }
        } catch (Throwable t) {
            Log.e(TAG, "runTorchSync error", t);
        }
    }

    private static void hideTorchPillAndDisarm(Activity act) {
        Runnable prev = sPendingTorchSync;
        if (prev != null) {
            MAIN_HANDLER.removeCallbacks(prev);
            sPendingTorchSync = null;
        }
        boolean wasActive = sVideoTorchActive;
        sVideoTorchActive = false;
        if (act != null) {
            updateTorchPillVisibility(act, false);
        }
        if (wasActive) {
            postTorchDaemonCmd("GTORCH1 VID_OFF\n");
        }
    }

    private static TextView ensureTorchPill(Activity act) {
        LinearLayout bar = ensurePillBar(act);
        if (bar == null) return null;
        View existing = bar.findViewWithTag(TAG_TORCH_PILL);
        if (existing instanceof TextView) {
            return (TextView) existing;
        }
        float d = act.getResources().getDisplayMetrics().density;
        TextView pill = new TextView(act);
        pill.setTag(TAG_TORCH_PILL);
        pill.setGravity(Gravity.CENTER);
        pill.setSingleLine(true);
        pill.setTextColor(Color.WHITE);
        pill.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f);
        pill.setTypeface(Typeface.DEFAULT_BOLD);
        int hPad = Math.round(14f * d);
        pill.setPadding(hPad, 0, hPad, 0);
        pill.setMinWidth(Math.round(96f * d));
        pill.setClickable(true);
        pill.setFocusable(true);
        pill.setFocusableInTouchMode(false);
        pill.setOnClickListener(new ZoomManager(ROLE_TORCH_CLICK));
        pill.setVisibility(View.GONE);

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                Math.round(36f * d));
        bar.addView(pill, lp);
        styleTorchPill(pill, d);
        return pill;
    }

    private static void styleTorchPill(TextView pill, float d) {
        String label;
        String desc;
        int strokeColor;
        if (sVideoTorchMa <= TORCH_LOW_MA) {
            label = "Torch Low \u00B7 70mA";
            desc = "Video torch intensity Low, 70 milliamps. Double tap for Medium 130 milliamps.";
            strokeColor = 0x44FFFFFF;
        } else if (sVideoTorchMa <= TORCH_MED_MA) {
            label = "Torch Med \u00B7 130mA";
            desc = "Video torch intensity Medium, 130 milliamps. Double tap for High 200 milliamps.";
            strokeColor = 0x66FFD54F;
        } else {
            label = "Torch High \u00B7 200mA";
            desc = "Video torch intensity High, 200 milliamps. Double tap for Low 70 milliamps.";
            strokeColor = 0xAAFFB300;
        }
        pill.setText(label);
        pill.setContentDescription(desc);
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(0x99141414);
        bg.setCornerRadius(18f * d);
        bg.setStroke(Math.max(1, Math.round(1f * d)), strokeColor);
        pill.setBackground(new RippleDrawable(ColorStateList.valueOf(0x44FFFFFF), bg, null));
    }

    private static void updateTorchPillVisibility(Activity act, boolean visible) {
        if (!isCameraViewfinderActivity(act)) return;
        LinearLayout bar = ensurePillBar(act);
        if (bar == null) return;
        View existing = bar.findViewWithTag(TAG_TORCH_PILL);
        float d = act.getResources().getDisplayMetrics().density;
        if (!visible) {
            if (existing != null) existing.setVisibility(View.GONE);
            syncPillBarGaps(bar, d);
            return;
        }
        TextView pill = ensureTorchPill(act);
        if (pill == null) return;
        styleTorchPill(pill, d);
        pill.setVisibility(View.VISIBLE);
        syncPillBarGaps(bar, d);
        bar.bringToFront();
    }

    private static void handleTorchPillClick(View v) {
        if (v == null) return;
        v.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
        Context ctx = v.getContext();
        ensureTorchPref(ctx);
        int next;
        String tierName;
        if (sVideoTorchMa <= TORCH_LOW_MA) {
            next = TORCH_MED_MA;
            tierName = "Medium";
        } else if (sVideoTorchMa <= TORCH_MED_MA) {
            next = TORCH_HIGH_MA;
            tierName = "High";
        } else {
            next = TORCH_LOW_MA;
            tierName = "Low";
        }
        saveTorchPref(ctx, next);
        if (v instanceof TextView) {
            styleTorchPill((TextView) v, ctx.getResources().getDisplayMetrics().density);
        }
        v.announceForAccessibility("Video torch " + tierName + ", " + next + " milliamps");
        postTorchDaemonCmd("GTORCH1 VID_SET " + next + "\n");
    }

    private static void postTorchDaemonCmd(String cmd) {
        synchronized (TORCH_IPC_LOCK) {
            if (sTorchIpcHandler == null) {
                HandlerThread ht = new HandlerThread("GarnetTorchIPC");
                ht.start();
                sTorchIpcHandler = new Handler(ht.getLooper());
            }
            sTorchIpcHandler.post(new ZoomManager(ROLE_TORCH_IPC, cmd, null, null, 0));
        }
    }

    private static void sendTorchDaemonCmd(String cmd) {
        if (cmd == null || cmd.isEmpty()) return;
        Socket sock = null;
        try {
            sock = new Socket();
            InetAddress lo = InetAddress.getByAddress(new byte[]{127, 0, 0, 1});
            sock.connect(new InetSocketAddress(lo, TORCH_DAEMON_PORT), 250);
            sock.setSoTimeout(300);
            OutputStream os = sock.getOutputStream();
            os.write(cmd.getBytes(StandardCharsets.US_ASCII));
            os.flush();
            byte[] buf = new byte[96];
            sock.getInputStream().read(buf);
        } catch (Throwable t) {
            Log.w(TAG, "garnet_torchd IPC failed: " + t.getClass().getSimpleName());
        } finally {
            if (sock != null) {
                try {
                    sock.close();
                } catch (Throwable ignored) {
                }
            }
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
        captureClogActivity(ctx);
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
                    if (val == OG_CONFIG_ITEM_ID || val == MODE_DUAL_VIDEO_ITEM_ID || val == OIS_OFF_ITEM_ID) return; // already injected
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
                    "ic_top_config_aspect_ratio_3_4",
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

        // Resolve Dual Video icon once (40dp monochrome vector on OOS16 / HOS4 / UNIV)
        if (cachedDualIconRes == 0) {
            Resources r = ctx.getResources();
            String pkg = ctx.getPackageName();
            String[] dualNames = {
                    "ic_mode_dual_video_cv",
                    "ic_dual_video_rechoose_mm"
            };
            for (String n : dualNames) {
                int id = r.getIdentifier(n, "drawable", pkg);
                if (id != 0) {
                    cachedDualIconRes = id;
                    Log.i(TAG, "DualVideo icon resolved: " + n + " = 0x" + Integer.toHexString(id));
                    break;
                }
            }
            if (cachedDualIconRes == 0 && cachedResIconFld != null) {
                try {
                    cachedDualIconRes = cachedResIconFld.getInt(sampleResObj);
                } catch (Throwable ignored) {
                }
            }
        }

        // Resolve OIS Off icon once (40dp monochrome stabilization-off vector on OOS16 / HOS4 / UNIV)
        if (cachedOisIconRes == 0) {
            Resources r = ctx.getResources();
            String pkg = ctx.getPackageName();
            String[] oisNames = {
                    "ic_config_super_eis_off_mm",
                    "ic_config_super_eis_off_top_mm",
                    "ic_config_super_eis_off"
            };
            for (String n : oisNames) {
                int id = r.getIdentifier(n, "drawable", pkg);
                if (id != 0) {
                    cachedOisIconRes = id;
                    Log.i(TAG, "OIS Off icon resolved: " + n + " = 0x" + Integer.toHexString(id));
                    break;
                }
            }
            if (cachedOisIconRes == 0 && cachedResIconFld != null) {
                try {
                    cachedOisIconRes = cachedResIconFld.getInt(sampleResObj);
                } catch (Throwable ignored) {
                }
            }
        }

        // Construct & inject Open Gate (777), OIS Off (781, Rear Video/Pro Video), & Dual Video (780, Video 162)
        syncOpenGateProp();
        boolean ogSupported = isOpenGateSupportedNow(mode);
        boolean oisSupported = isOisOffSupportedNow(mode);
        int insIdx = 0;
        if (ogSupported) {
            Object ogItem = buildExtraToggleItem(itemCls, sampleItem, cfgFld, gravFld, extraResFld, clickFld,
                    OG_CONFIG_ITEM_ID, ROLE_OG_RES, ROLE_OG_CLICK);
            if (ogItem != null) {
                list.add(insIdx++, ogItem);
            }
        }
        if (oisSupported) {
            Object oisItem = buildExtraToggleItem(itemCls, sampleItem, cfgFld, gravFld, extraResFld, clickFld,
                    OIS_OFF_ITEM_ID, ROLE_OIS_RES, ROLE_OIS_CLICK);
            if (oisItem != null) {
                list.add(insIdx++, oisItem);
            }
        }
        if (mode == 162) {
            Object dualItem = buildExtraToggleItem(itemCls, sampleItem, cfgFld, gravFld, extraResFld, clickFld,
                    MODE_DUAL_VIDEO_ITEM_ID, ROLE_DUAL_RES, ROLE_DUAL_CLICK);
            if (dualItem != null) {
                list.add(insIdx++, dualItem);
            }
        }
        if (insIdx > 0) {
            Log.i(TAG, "Video extra buttons injected (mode=" + mode
                    + " ogSup=" + ogSupported + " og=" + openGateEnabled
                    + " oisSup=" + oisSupported + " oisOff=" + oisOffEnabled
                    + " dualShortcut=" + (mode == 162) + ")");
        }
    }

    private static Object buildExtraToggleItem(Class<?> itemCls, Object sampleItem, Field cfgFld,
            Field gravFld, Field extraResFld, Field clickFld, int itemId, int resRole, int clickRole) {
        Object item = null;
        try {
            Constructor<?> ctor = itemCls.getDeclaredConstructor();
            ctor.setAccessible(true);
            item = ctor.newInstance();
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
                                item = bm.invoke(b);
                                break;
                            }
                        }
                        if (item != null) break;
                    } catch (Throwable ignored2) {
                    }
                }
            } catch (Throwable ignored3) {
            }
        }
        if (item == null) return null;
        try {
            ClassLoader cl = itemCls.getClassLoader();
            Object resProxy = Proxy.newProxyInstance(
                    cl, new Class<?>[]{extraResFld.getType()}, new ZoomManager(resRole));
            Object clickProxy = Proxy.newProxyInstance(
                    cl, new Class<?>[]{View.OnClickListener.class}, new ZoomManager(clickRole));
            for (Field f : itemCls.getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers())) continue;
                f.setAccessible(true);
                if (f.equals(cfgFld)) {
                    f.setInt(item, itemId);
                } else if (f.equals(gravFld)) {
                    f.setInt(item, f.getInt(sampleItem));
                } else if (f.equals(extraResFld)) {
                    f.set(item, resProxy);
                } else if (f.equals(clickFld)) {
                    f.set(item, clickProxy);
                } else if (f.getType() == boolean.class) {
                    f.setBoolean(item, true);
                } else if (f.getType() == int.class) {
                    f.setInt(item, 0);
                } else {
                    f.set(item, null);
                }
            }
            return item;
        } catch (Throwable t) {
            Log.e(TAG, "buildExtraToggleItem error id=" + itemId, t);
            return null;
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
        // Sort fields by name without Comparator inner class (keep class_defs_size == 2)
        sortFieldsByName(ints);
        sortFieldsByName(strs);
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

    private static Object buildExtraToggleResource(String label, String contentDesc, boolean active, int iconRes) {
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
            if (cachedResIconFld != null) {
                cachedResIconFld.setInt(res, (iconRes != 0) ? iconRes : cachedOgIconRes);
            }
            if (cachedResBgFld != null) cachedResBgFld.setInt(res, 0);
            if (cachedResTextIdFld != null) cachedResTextIdFld.setInt(res, -1);
            if (cachedResDescIdFld != null) cachedResDescIdFld.setInt(res, -1);
            if (cachedResStrFlds != null) {
                if (cachedResStrFlds.length >= 2) {
                    // Canonical ExtraResource (Lq2/a; / Lr2/a;): [0]=e (contentDescription), [1]=f (visible label)
                    cachedResStrFlds[0].set(res, (contentDesc != null) ? contentDesc : label);
                    cachedResStrFlds[1].set(res, label);
                } else {
                    for (Field sf : cachedResStrFlds) {
                        sf.set(res, label);
                    }
                }
            }
            if (cachedResBoolFlds != null) {
                // Canonical Lq2/a; booleans: [0]=g(isActivated), [1]=h(isEnable/showText), [2]=j(isDisable)
                if (cachedResBoolFlds.length > 0) cachedResBoolFlds[0].setBoolean(res, active);
                if (cachedResBoolFlds.length > 1) cachedResBoolFlds[1].setBoolean(res, true);
                if (cachedResBoolFlds.length > 2) cachedResBoolFlds[2].setBoolean(res, false);
            }
            return res;
        } catch (Throwable t) {
            Log.e(TAG, "buildExtraToggleResource error", t);
            return null;
        }
    }

    private static void handleVideoToggleClick(View v, int itemId) {
        try {
            if (itemId != OG_CONFIG_ITEM_ID) return;
            Context ctx = v.getContext();
            int mode = getCurrentMode();
            if (mode != 162 && mode != 180) mode = 162;

            openGateEnabled = !openGateEnabled;
            openGateLoaded = true;
            lastQualityWhenOgOn = openGateEnabled ? getActiveVideoQuality(mode) : null;
            syncOpenGateProp();
            persistOpenGatePref(ctx);
            Log.i(TAG, "OpenGate toggled -> og=" + openGateEnabled + " (mode=" + mode + ")");

            Activity act = unwrapActivity(ctx);
            if (act == null) return;

            ClassLoader cl = act.getClass().getClassLoader();
            Class<?> scCls = Class.forName(
                    "com.android.camera.module.loader.base.StartControl", false, cl);
            Method onModeSelected = findOnModeSelectedMethod(act.getClass(), scCls);
            if (onModeSelected == null) return;
            Object sc = scCls.getMethod("create", int.class).invoke(null, Integer.valueOf(mode));
            sc = scCls.getMethod("setViewConfigType", int.class).invoke(sc, Integer.valueOf(2));
            sc = scCls.getMethod("setResetType", int.class).invoke(sc, Integer.valueOf(64));
            sc = scCls.getMethod("setNeedBlurAnimation", boolean.class).invoke(sc, Boolean.TRUE);
            onModeSelected.invoke(act, sc);
            Log.i(TAG, "VideoToggle triggered reload via " + act.getClass().getSimpleName() + "." + onModeSelected.getName());
        } catch (Throwable t) {
            Log.e(TAG, "handleVideoToggleClick error", t);
        }
    }

    private static void handleOisToggleClick(View v, boolean fromExtraMenu) {
        try {
            if (v == null) return;
            Context ctx = v.getContext();
            Activity act = unwrapActivity(ctx);
            if (act != null && isActivityVideoRecording(act)) {
                showToast(ctx, "Stop recording to toggle OIS", Toast.LENGTH_SHORT);
                return;
            }
            v.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
            ensureOpenGatePref(ctx);
            int mode = getCurrentMode();
            if (mode != 162 && mode != 180) mode = 162;

            oisOffEnabled = !oisOffEnabled;
            openGateLoaded = true;
            persistOpenGatePref(ctx);
            Log.i(TAG, "OIS Lock toggled -> oisOff=" + oisOffEnabled + " (mode=" + mode + ")");
            syncOisPillAsync(act);

            if (act == null) act = resolveClogActivity(ctx);
            if (act == null) return;
            ClassLoader cl = act.getClass().getClassLoader();
            Class<?> scCls = Class.forName(
                    "com.android.camera.module.loader.base.StartControl", false, cl);
            Method onModeSelected = findOnModeSelectedMethod(act.getClass(), scCls);
            if (onModeSelected == null) return;
            Object sc = scCls.getMethod("create", int.class).invoke(null, Integer.valueOf(mode));
            sc = scCls.getMethod("setViewConfigType", int.class).invoke(sc,
                    Integer.valueOf(fromExtraMenu ? 2 : 1));
            sc = scCls.getMethod("setResetType", int.class).invoke(sc,
                    Integer.valueOf(fromExtraMenu ? 64 : 8));
            sc = scCls.getMethod("setNeedBlurAnimation", boolean.class).invoke(sc, Boolean.FALSE);
            onModeSelected.invoke(act, sc);
            Log.i(TAG, "OIS Lock triggered reload (oisOff=" + oisOffEnabled + " menu=" + fromExtraMenu + ")");
        } catch (Throwable t) {
            Log.e(TAG, "handleOisToggleClick error", t);
        }
    }

    private static void syncOisPillAsync(Activity hintAct) {
        ensureClogLifecycleRegistered(hintAct);
        Runnable prev = sPendingOisSync;
        if (prev != null) MAIN_HANDLER.removeCallbacks(prev);
        Runnable task = new ZoomManager(ROLE_OIS_PILL_SYNC, hintAct, null, null, 0);
        sPendingOisSync = task;
        MAIN_HANDLER.post(task);
    }

    private static void hideOisPillImmediate(Activity act) {
        sOisPillShown = false;
        if (!isCameraViewfinderActivity(act)) return;
        LinearLayout bar = ensurePillBar(act);
        if (bar == null) return;
        View existing = bar.findViewWithTag(TAG_OIS_PILL);
        if (existing != null) existing.setVisibility(View.GONE);
        syncPillBarGaps(bar, act.getResources().getDisplayMetrics().density);
    }

    private static TextView ensureOisPill(Activity act) {
        LinearLayout bar = ensurePillBar(act);
        if (bar == null) return null;
        View existing = bar.findViewWithTag(TAG_OIS_PILL);
        if (existing instanceof TextView) return (TextView) existing;

        float d = act.getResources().getDisplayMetrics().density;
        TextView pill = new TextView(act);
        pill.setTag(TAG_OIS_PILL);
        pill.setGravity(Gravity.CENTER);
        pill.setSingleLine(true);
        pill.setText("OIS OFF");
        pill.setTextColor(0xFFFFD54F);
        pill.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f);
        pill.setTypeface(Typeface.DEFAULT_BOLD);
        int hPad = Math.round(13f * d);
        pill.setPadding(hPad, 0, hPad, 0);
        pill.setMinWidth(Math.round(84f * d));
        pill.setClickable(true);
        pill.setFocusable(true);
        pill.setFocusableInTouchMode(false);
        pill.setContentDescription("OIS locked off. Tap to re-enable OIS.");
        pill.setOnClickListener(new ZoomManager(ROLE_OIS_PILL_CLICK));
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(0x99141414);
        bg.setCornerRadius(17f * d);
        bg.setStroke(Math.max(1, Math.round(1f * d)), 0xAAFFB300);
        pill.setBackground(new RippleDrawable(ColorStateList.valueOf(0x44FFFFFF), bg, null));
        pill.setVisibility(View.GONE);

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                Math.round(34f * d));
        bar.addView(pill, lp);
        return pill;
    }

    private static void runOisPillSync(Activity hintAct) {
        sPendingOisSync = null;
        try {
            ensureOpenGatePref(hintAct);
            boolean show = isOisOffEffective(getCurrentMode());
            sOisPillShown = show;
            Activity act = resolveClogActivity(hintAct);
            if (!isCameraViewfinderActivity(act)) return;
            LinearLayout bar = ensurePillBar(act);
            if (bar == null) return;
            float d = act.getResources().getDisplayMetrics().density;
            if (!show) {
                View existing = bar.findViewWithTag(TAG_OIS_PILL);
                if (existing != null && existing.getVisibility() != View.GONE) {
                    existing.setVisibility(View.GONE);
                    syncPillBarGaps(bar, d);
                }
                return;
            }
            TextView pill = ensureOisPill(act);
            if (pill == null) return;
            if (pill.getVisibility() != View.VISIBLE) {
                pill.setVisibility(View.VISIBLE);
                syncPillBarGaps(bar, d);
                bar.bringToFront();
            }
        } catch (Throwable ignored) {
        }
    }

    private static Activity unwrapActivity(Context ctx) {
        Context cur = ctx;
        while (cur instanceof ContextWrapper) {
            if (cur instanceof Activity) return (Activity) cur;
            cur = ((ContextWrapper) cur).getBaseContext();
        }
        return (cur instanceof Activity) ? (Activity) cur : null;
    }

    private static Method findOnModeSelectedMethod(Class<?> actCls, Class<?> scCls) {
        if (cachedOnModeSelected != null
                && cachedOnModeSelected.getDeclaringClass().isAssignableFrom(actCls)) {
            return cachedOnModeSelected;
        }
        for (Class<?> c = actCls; c != null && c != Object.class; c = c.getSuperclass()) {
            for (Class<?> iface : c.getInterfaces()) {
                for (Method im : iface.getMethods()) {
                    Class<?>[] pt = im.getParameterTypes();
                    if (pt.length == 1 && pt[0] == scCls && im.getReturnType() == void.class) {
                        try {
                            Method concrete = actCls.getMethod(im.getName(), scCls);
                            concrete.setAccessible(true);
                            cachedOnModeSelected = concrete;
                            Log.i(TAG, "bound onModeSelected via " + iface.getName()
                                    + " -> " + actCls.getSimpleName() + "." + concrete.getName());
                            return concrete;
                        } catch (Throwable ignored) {
                            im.setAccessible(true);
                            cachedOnModeSelected = im;
                            return im;
                        }
                    }
                }
            }
        }
        for (Method m : actCls.getMethods()) {
            Class<?>[] pt = m.getParameterTypes();
            if (pt.length == 1 && pt[0] == scCls && m.getReturnType() == void.class) {
                m.setAccessible(true);
                cachedOnModeSelected = m;
                return m;
            }
        }
        return null;
    }

    private static boolean setGlobalCurrentMode(int targetMode) {
        try {
            if (!ensureDataGlobal() || cachedDataGlobal == null) return false;
            if (cachedGlobalEditor == null || cachedGlobalPutInt == null || cachedGlobalApply == null) {
                Class<?> baseCls = null;
                for (Class<?> c = cachedDataGlobal.getClass(); c != null && c != Object.class; c = c.getSuperclass()) {
                    for (Method dm : c.getDeclaredMethods()) {
                        if (Modifier.isStatic(dm.getModifiers())) continue;
                        Class<?>[] pt = dm.getParameterTypes();
                        Class<?> rt = dm.getReturnType();
                        if (pt.length == 2 && rt == c
                                && ((pt[0] == int.class && pt[1] == String.class)
                                || (pt[0] == String.class && pt[1] == int.class))) {
                            baseCls = c;
                            dm.setAccessible(true);
                            cachedGlobalPutInt = dm;
                            cachedGlobalPutIntFirst = (pt[0] == int.class);
                            break;
                        }
                    }
                    if (baseCls != null) break;
                }
                if (baseCls == null) return false;

                Method ed = null;
                Method edFallback = null;
                Method ap = null;
                for (Method dm : baseCls.getDeclaredMethods()) {
                    if (Modifier.isStatic(dm.getModifiers())) continue;
                    Class<?>[] pt = dm.getParameterTypes();
                    if (pt.length != 0) continue;
                    Class<?> rt = dm.getReturnType();
                    String mn = dm.getName();
                    if (rt == void.class) {
                        if (ap == null || "b".equals(mn)) {
                            dm.setAccessible(true);
                            ap = dm;
                        }
                    } else if (rt == baseCls) {
                        if ("f".equals(mn)) {
                            dm.setAccessible(true);
                            ed = dm;
                        } else if (!"c".equals(mn)) {
                            if (edFallback == null || mn.compareTo(edFallback.getName()) > 0) {
                                dm.setAccessible(true);
                                edFallback = dm;
                            }
                        }
                    }
                }
                cachedGlobalEditor = (ed != null) ? ed : edFallback;
                cachedGlobalApply = ap;
            }
            if (cachedGlobalEditor == null || cachedGlobalPutInt == null || cachedGlobalApply == null) {
                return false;
            }
            Object ed = cachedGlobalEditor.invoke(cachedDataGlobal);
            if (ed == null) ed = cachedDataGlobal;
            if (cachedGlobalPutIntFirst) {
                cachedGlobalPutInt.invoke(ed, Integer.valueOf(targetMode), "pref_camera_mode_key_intent_0");
            } else {
                cachedGlobalPutInt.invoke(ed, "pref_camera_mode_key_intent_0", Integer.valueOf(targetMode));
            }
            cachedGlobalApply.invoke(ed);
            return true;
        } catch (Throwable t) {
            Log.e(TAG, "setGlobalCurrentMode(" + targetMode + ") error", t);
            return false;
        }
    }

    private static void handleDualVideoClick(View v) {
        try {
            Activity act = unwrapActivity(v.getContext());
            if (act == null) return;
            ClassLoader cl = act.getClass().getClassLoader();
            Class<?> scCls = Class.forName(
                    "com.android.camera.module.loader.base.StartControl", false, cl);
            Method onModeSelected = findOnModeSelectedMethod(act.getClass(), scCls);
            if (onModeSelected == null) return;
            Object sc = scCls.getMethod("create", int.class).invoke(null, Integer.valueOf(TARGET_MODE_DUAL_VIDEO));
            sc = scCls.getMethod("setResetType", int.class).invoke(sc, Integer.valueOf(8));
            sc = scCls.getMethod("setNeedBlurAnimation", boolean.class).invoke(sc, Boolean.TRUE);
            sc = scCls.getMethod("setViewConfigType", int.class).invoke(sc, Integer.valueOf(2));
            if (!setGlobalCurrentMode(TARGET_MODE_DUAL_VIDEO)) return;
            sClogPillShown = false;
            updateClogPillVisibility(act, false);
            hideTorchPillAndDisarm(act);
            onModeSelected.invoke(act, sc);
            Log.i(TAG, "DualVideo (204) launched via " + act.getClass().getSimpleName()
                    + "." + onModeSelected.getName());
        } catch (Throwable t) {
            Log.e(TAG, "handleDualVideoClick error", t);
        }
    }

    private static void setUrsFpsFields(Object urs, int origFps, int newFps) {
        if (origFps < 20 || origFps > 240) return;
        for (Field f : urs.getClass().getDeclaredFields()) {
            if (Modifier.isStatic(f.getModifiers()) || f.getType() != int.class) continue;
            try {
                f.setAccessible(true);
                if (f.getInt(urs) == origFps) {
                    f.setInt(urs, newFps);
                }
            } catch (Throwable ignored) {
            }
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
            // Target 4: Always enforce AAC 320kbps 48kHz Stereo across video recording modes
            p.audioBitRate = 320000;
            p.audioSampleRate = 48000;
            p.audioChannels = 2;

            int mode = getCurrentMode();
            boolean logOn = isProVideoLogEnabled();
            boolean hevc = (p.videoCodec == 5); // MediaRecorder.VideoEncoder.HEVC
            sLastVideoHevc = hevc;
            boolean isFront = "1".equals(getGlobalCamId());
            boolean isProUw = (mode == 180 && isProUltraWideLens());
            boolean isRearWideOrUw = !isFront && !isProMacroLens(mode)
                    && !(mode == 180 && isProNonWideLens() && !isProUw);
            int origFps = p.videoFrameRate;
            String qVal = getActiveVideoQuality(mode);
            boolean is27k = (qVal != null && (qVal.equals("7") || qVal.startsWith("7,")));

            syncOpenGateProp();
            if (isOpenGateEffective(mode)) {
                // Native 8.08MP 4:3 Open Gate (30fps default, respects optional 24fps cinema mode)
                int ogFps = (p.videoFrameRate == 24) ? 24 : 30;
                p.videoFrameWidth = 3280;
                p.videoFrameHeight = 2464;
                p.videoFrameRate = ogFps;
                p.videoBitRate = logOn ? getClogBitrate(3280, 2464, hevc) : (hevc ? 45000000 : 58000000);
                if (rangeFld != null) {
                    rangeFld.set(userRecordSetting, Range.create(Integer.valueOf(ogFps), Integer.valueOf(ogFps)));
                }
                Log.i(TAG, "OpenGate 4:3 active (mode=" + mode + " log=" + logOn
                        + " 3280x2464@" + ogFps + "fps br=" + p.videoBitRate + ")");
            } else if (is27k && (mode == 162 || mode == 180) && isRearWideOrUw
                    && !isVideoSuperEisOrMacro(mode)) {
                // Native 1440P (2560x1440): Wide 1x @ 24/30/60fps, UW 0.6x (IMX355) @ 24/30fps
                int targetFps = 30;
                if ("7,60".equals(qVal) && !isProUw) {
                    targetFps = 60;
                } else if ("7,24".equals(qVal)) {
                    targetFps = 24;
                }
                p.videoFrameWidth = 2560;
                p.videoFrameHeight = 1440;
                p.videoFrameRate = targetFps;
                if (logOn) {
                    p.videoBitRate = getClogBitrate(2560, 1440, hevc);
                } else {
                    p.videoBitRate = (targetFps >= 50)
                            ? (hevc ? 40000000 : 52000000)
                            : (hevc ? 32000000 : 42000000);
                }
                setUrsFpsFields(userRecordSetting, origFps, targetFps);
                if (rangeFld != null) {
                    rangeFld.set(userRecordSetting, Range.create(Integer.valueOf(targetFps), Integer.valueOf(targetFps)));
                }
                Log.i(TAG, "Native 1440P active (mode=" + mode + " uw=" + isProUw + " log=" + logOn + " q=" + qVal
                        + " 2560x1440@" + targetFps + "fps br=" + p.videoBitRate + ")");
            } else if (mode == 162 || mode == 180) {
                // Smart bitrate split: daily SDR untouched (v2.5.4) vs live C-Log pill tier
                long pixels = (long) p.videoFrameWidth * (long) p.videoFrameHeight;
                if (logOn) {
                    p.videoBitRate = getClogBitrate(p.videoFrameWidth, p.videoFrameHeight, hevc);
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
            if (logOn) {
                syncClogPillAsync(null);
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
            captureClogActivity(getVmActivity(vm));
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

    // ---- Live Metered-Manual (M.M.) EV Meter (Pro Photo 167 & Pro Video 180 Full Manual) ----
    private static volatile boolean sMmKeysResolved = false;
    private static CaptureResult.Key<?> sKeyFrameLuma = null;
    private static CaptureResult.Key<?> sKeyFrameLumaTarget = null;
    private static CaptureResult.Key<?> sKeyHistStats = null;
    private static CaptureResult.Key<?> sKeyXiaomiHist = null;
    private static volatile boolean sMmPillShown = false;
    private static boolean sMmHasEma = false;
    private static double sMmEmaEv = 0.0;
    private static long sMmLastUiMs = 0L;
    private static String sMmLastLabel = null;
    private static int sMmLastStyle = -1;

    private static boolean isManualPrefVal(String v) {
        return v != null && v.length() > 0 && !"0".equals(v) && !"auto".equalsIgnoreCase(v);
    }

    private static boolean isFullManualByPrefs(int mode) {
        if (mode == 180) {
            return isManualPrefVal(getConfigString("pref_qc_camera_pro_video_exposuretime_key", "0"))
                    && isManualPrefVal(getConfigString("pref_qc_pro_video_camera_iso_key", "0"));
        }
        if (mode == 167) {
            return isManualPrefVal(getConfigString("pref_qc_camera_exposuretime_key", "0"))
                    && isManualPrefVal(getConfigString("pref_qc_camera_iso_key", "0"));
        }
        return false;
    }

    private static int sMmKeyScanCount = 0;
    private static long sMmLastKeyScanMs = 0L;

    private static void resolveMmKeysOnce(CaptureResult res) {
        if (sMmKeysResolved) return;
        long now = SystemClock.uptimeMillis();
        if (sMmKeyScanCount > 0 && (now - sMmLastKeyScanMs) < 500L) return;
        sMmLastKeyScanMs = now;
        sMmKeyScanCount++;
        java.util.List<CaptureResult.Key<?>> keys = res.getKeys();
        if (keys == null || keys.isEmpty()) return;
        for (int i = 0; i < keys.size(); i++) {
            CaptureResult.Key<?> k = keys.get(i);
            String n = k.getName();
            if ("com.qti.chi.statsaec.frameLuma".equals(n)) sKeyFrameLuma = k;
            else if ("com.qti.chi.statsaec.frameLumaTarget".equals(n)) sKeyFrameLumaTarget = k;
            else if ("org.codeaurora.qcamera3.histogram.stats".equals(n)) sKeyHistStats = k;
            else if ("xiaomi.histogram.stats".equals(n)) sKeyXiaomiHist = k;
        }
        if ((sKeyFrameLuma != null && sKeyFrameLumaTarget != null && sKeyHistStats != null)
                || sMmKeyScanCount >= 16) {
            sMmKeysResolved = true;
        }
    }

    private static Object onPreviewCaptureResult(CaptureResult res) {
        try {
            int mode = getCurrentMode();
            Integer oisRes = res.get(CaptureResult.LENS_OPTICAL_STABILIZATION_MODE);
            if (oisRes != null && oisRes.intValue() != sLastLoggedOisResult) {
                sLastLoggedOisResult = oisRes.intValue();
                Log.i(TAG, "HAL OIS mode=" + sLastLoggedOisResult
                        + " (oisOff=" + oisOffEnabled + " mode=" + mode + ")");
            }
            if (mode != 167 && mode != 180) {
                if (sMmPillShown) hideMmPillAsync();
                return null;
            }
            Integer aeMode = res.get(CaptureResult.CONTROL_AE_MODE);
            boolean fullManual = (aeMode != null && aeMode.intValue() == CaptureRequest.CONTROL_AE_MODE_OFF)
                    || isFullManualByPrefs(mode);
            if (!fullManual) {
                if (sMmPillShown) hideMmPillAsync();
                return null;
            }

            resolveMmKeysOnce(res);

            // 1. Primary EV source: Qualcomm linear Bayer hardware stats
            //    - Auto EV 0.0 in SDR converges near 0.82 * frameLumaTarget (~37 vs 45 with ADRC).
            //    - Canon Log 1 (k=5.46, +2.45-stop OETF lift) puts highlight-safe midtones near 0.50 * target (~22.5).
            boolean isLog = isProVideoLogEnabled();
            double rawEv = Double.NaN;
            float dbgFl = -1f, dbgTgt = -1f;
            if (sKeyFrameLuma != null) {
                Object flObj = res.get(sKeyFrameLuma);
                if (flObj instanceof float[] && ((float[]) flObj).length > 0) {
                    float fl = ((float[]) flObj)[0];
                    if (fl > 0.0f) {
                        float baseTgt = 45.0f;
                        if (sKeyFrameLumaTarget != null) {
                            Object ftObj = res.get(sKeyFrameLumaTarget);
                            if (ftObj instanceof float[] && ((float[]) ftObj).length > 0 && ((float[]) ftObj)[0] > 1.0f) {
                                baseTgt = ((float[]) ftObj)[0];
                            }
                        }
                        float effTgt = baseTgt * (isLog ? 0.50f : 0.82f);
                        dbgFl = fl;
                        dbgTgt = effTgt;
                        double ratio = Math.max((double) fl, 0.05) / (double) effTgt;
                        rawEv = Math.log(ratio) / 0.6931471805599453;
                    }
                }
            }

            // 2. Hardware 256-bin histogram: highlight clip detector + gamma-aware fallback EV
            //    Qualcomm int[768] stores luma/primary channel at hist[b * stride] (matching HistogramSimpleASD).
            //    Video/C-Log highlight rolloff & BT.709 limited-range ceiling pile clipped pixels in bins 235..255.
            boolean clip = false;
            double dbgClipHi = 0.0, dbgClipCeil = 0.0;
            int[] hist = null;
            if (sKeyHistStats != null) {
                Object ho = res.get(sKeyHistStats);
                if (ho instanceof int[]) hist = (int[]) ho;
            }
            if ((hist == null || hist.length < 256) && sKeyXiaomiHist != null) {
                Object ho = res.get(sKeyXiaomiHist);
                if (ho instanceof int[]) hist = (int[]) ho;
            }
            if (hist != null && hist.length >= 256) {
                int stride = hist.length / 256;
                long total = 0L;
                long hiSum = 0L;
                long ceilSum = 0L;
                boolean needFallbackEv = Double.isNaN(rawEv);
                double linSum = 0.0;
                for (int b = 0; b < 256; b++) {
                    int v = hist[b * stride];
                    if (v <= 0) continue;
                    total += v;
                    if (b >= 235) hiSum += v;
                    if (b >= 248) ceilSum += v;
                    if (needFallbackEv) {
                        double y = (b + 0.5) / 256.0;
                        double x;
                        if (isLog) {
                            x = (y <= 0.0730597) ? 0.0
                                    : (Math.pow(10.0, (y - 0.0730597) / 0.529136) - 1.0) / (10.1596 * 5.45962524);
                        } else {
                            x = (y <= 0.04045) ? (y / 12.92) : Math.pow((y + 0.055) / 1.055, 2.4);
                        }
                        linSum += x * (double) v;
                    }
                }
                if (total > 0L) {
                    dbgClipHi = (double) hiSum / (double) total;
                    dbgClipCeil = (double) ceilSum / (double) total;
                    clip = (dbgClipCeil >= 0.008) || (dbgClipHi >= 0.035);
                    if (needFallbackEv) {
                        double meanLin = Math.max(linSum / (double) total, 0.001);
                        double refLin = isLog ? 0.09 : 0.18;
                        rawEv = Math.log(meanLin / refLin) / 0.6931471805599453;
                    }
                }
            }
            if (Double.isNaN(rawEv)) return null;
            if (rawEv >= 2.5) clip = true;

            // 3. Light EMA smoothing (~130ms @ 30fps)
            if (!sMmHasEma) {
                sMmEmaEv = rawEv;
                sMmHasEma = true;
            } else {
                sMmEmaEv += 0.25 * (rawEv - sMmEmaEv);
            }

            long now = SystemClock.uptimeMillis();
            if (sMmPillShown && (now - sMmLastUiMs) < 65L) return null;
            sMmLastUiMs = now;

            // Snap to standard 1/3-EV camera stops (-3.0 .. +3.0)
            double ev = sMmEmaEv;
            boolean over = (ev > 3.15);
            boolean under = (ev < -3.15);
            double clamped = Math.max(-3.0, Math.min(3.0, ev));
            int thirds = (int) Math.round(clamped * 3.0);
            String label = formatMmLabel(thirds, over, under, clip);

            // Style code: 0 = dead-on 0.0 (green tint), 1 = normal white, 2 = amber warn, 3 = red clip alert
            int style;
            if (clip && thirds >= 2) style = 3;
            else if (clip || Math.abs(thirds) >= 6) style = 2;
            else if (thirds == 0) style = 0;
            else style = 1;

            if (sMmPillShown && style == sMmLastStyle && label.equals(sMmLastLabel)) {
                return null;
            }
            Log.d(TAG, "MM mode=" + mode + " log=" + isLog + " fl=" + dbgFl + "/" + dbgTgt
                    + " ev=" + String.format(java.util.Locale.US, "%.2f", ev)
                    + " hi=" + String.format(java.util.Locale.US, "%.3f", dbgClipHi)
                    + " ceil=" + String.format(java.util.Locale.US, "%.3f", dbgClipCeil)
                    + " -> " + label);
            sMmLastLabel = label;
            sMmLastStyle = style;
            sMmPillShown = true;
            MAIN_HANDLER.post(new ZoomManager(ROLE_MM_SYNC, label, null, null, style));
        } catch (Throwable ignored) {
        }
        return null;
    }

    private static String formatMmLabel(int thirds, boolean over, boolean under, boolean clip) {
        String val;
        if (over) {
            val = ">+3.0";
        } else if (under) {
            val = "<-3.0";
        } else if (thirds == 0) {
            val = " 0.0";
        } else {
            int abs = Math.abs(thirds);
            int whole = abs / 3;
            int rem = abs % 3;
            int dec = (rem == 0) ? 0 : (rem == 1 ? 3 : 7);
            val = (thirds > 0 ? "+" : "-") + whole + "." + dec;
        }
        return clip ? ("MM " + val + " \u25B2") : ("MM " + val);
    }

    private static void hideMmPillAsync() {
        sMmPillShown = false;
        sMmHasEma = false;
        sMmLastLabel = null;
        sMmLastStyle = -1;
        MAIN_HANDLER.post(new ZoomManager(ROLE_MM_SYNC, null, null, null, -1));
    }

    private static void hideMmPillImmediate(Activity act) {
        sMmPillShown = false;
        sMmHasEma = false;
        sMmLastLabel = null;
        sMmLastStyle = -1;
        if (!isCameraViewfinderActivity(act)) return;
        LinearLayout bar = ensurePillBar(act);
        if (bar == null) return;
        View existing = bar.findViewWithTag(TAG_MM_PILL);
        if (existing != null) existing.setVisibility(View.GONE);
        syncPillBarGaps(bar, act.getResources().getDisplayMetrics().density);
    }

    private static TextView ensureMmPill(Activity act) {
        LinearLayout bar = ensurePillBar(act);
        if (bar == null) return null;
        View existing = bar.findViewWithTag(TAG_MM_PILL);
        if (existing instanceof TextView) return (TextView) existing;

        float d = act.getResources().getDisplayMetrics().density;
        TextView pill = new TextView(act);
        pill.setTag(TAG_MM_PILL);
        pill.setGravity(Gravity.CENTER);
        pill.setSingleLine(true);
        pill.setTextColor(Color.WHITE);
        pill.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f);
        pill.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        int hPad = Math.round(13f * d);
        pill.setPadding(hPad, 0, hPad, 0);
        pill.setMinWidth(Math.round(86f * d));
        pill.setClickable(false);
        pill.setFocusable(false);
        pill.setVisibility(View.GONE);

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                Math.round(34f * d));
        bar.addView(pill, lp);
        return pill;
    }

    private static void runMmPillSync(String label, int style) {
        try {
            Activity act = resolveClogActivity(null);
            if (!isCameraViewfinderActivity(act)) return;
            LinearLayout bar = ensurePillBar(act);
            if (bar == null) return;
            float d = act.getResources().getDisplayMetrics().density;
            if (label == null || style < 0 || !sMmPillShown) {
                View existing = bar.findViewWithTag(TAG_MM_PILL);
                if (existing != null && existing.getVisibility() != View.GONE) {
                    existing.setVisibility(View.GONE);
                    syncPillBarGaps(bar, d);
                }
                return;
            }
            TextView pill = ensureMmPill(act);
            if (pill == null) return;
            int textColor;
            int strokeColor;
            if (style == 3) {
                textColor = 0xFFFF6B6B;
                strokeColor = 0xCCFF5252;
            } else if (style == 2) {
                textColor = 0xFFFFD54F;
                strokeColor = 0xAAFFB300;
            } else if (style == 0) {
                textColor = 0xFFFFFFFF;
                strokeColor = 0x8866BB6A;
            } else {
                textColor = 0xFFFFFFFF;
                strokeColor = 0x44FFFFFF;
            }
            pill.setText(label);
            pill.setTextColor(textColor);
            pill.setContentDescription("Metered manual exposure " + label);
            GradientDrawable bg = new GradientDrawable();
            bg.setColor(0x99141414);
            bg.setCornerRadius(17f * d);
            bg.setStroke(Math.max(1, Math.round(1f * d)), strokeColor);
            pill.setBackground(bg);
            boolean wasHidden = (pill.getVisibility() != View.VISIBLE);
            if (wasHidden) {
                pill.setVisibility(View.VISIBLE);
                syncPillBarGaps(bar, d);
                bar.bringToFront();
            }
        } catch (Throwable ignored) {
        }
    }
}
