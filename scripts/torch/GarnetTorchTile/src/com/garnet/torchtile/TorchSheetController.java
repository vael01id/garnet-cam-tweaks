package com.garnet.torchtile;

import android.animation.ValueAnimator;
import android.app.Dialog;
import android.content.Context;
import android.content.DialogInterface;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.animation.DecelerateInterpolator;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Shared native OxygenOS 16 flashlight bottom-sheet controller.
 * Used both by TileService.showDialog() (keeps Control Center open!) and TorchSliderActivity.
 */
final class TorchSheetController {
    private static final long LIVE_DRAG_MS = 32L;
    private static final int LIVE_DRAG_MIN_DELTA_MA = 1;
    private static final long POLL_MS = 2500L;
    private static final float OFF_THRESHOLD = 0.04f;
    private static final int PENDING_NONE = -1;
    private static final int PENDING_OFF = 0;

    private final Context ctx;
    private final Runnable onDismissReq;
    private final boolean autoTurnOnIfOff;
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private final AtomicInteger pendingMa = new AtomicInteger(PENDING_NONE);
    private final AtomicBoolean workerScheduled = new AtomicBoolean(false);

    private FrameLayout rootBackdrop;
    private LinearLayout sheet;
    private TextView tvValue;
    private TextView tvNotice;
    private TextView btnAction;
    private OosCapsuleSlider slider;

    private boolean isDark;
    private int colTitle;
    private int colSub;
    private int colSheet;
    private int colTrack;
    private int colFill;
    private int colIconOnFill;
    private int colIconOnTrack;
    private int colBtnBg;
    private int colBtnRipple;

    private int selectedMa;
    private int committedMa = -1;
    private boolean isOn = false;
    private boolean daemonOnline = true;
    private boolean dragging = false;
    private boolean polling = false;
    private boolean closing = false;
    private boolean didAutoTurnOn = false;
    private int lastHapticStep = -1;
    private long lastLiveSendMs = 0L;

    private final Runnable pollTask = new Runnable() {
        @Override
        public void run() {
            if (!polling) return;
            queryStatusAsync();
            mainHandler.postDelayed(this, POLL_MS);
        }
    };

    private final Runnable drainWorker = new Runnable() {
        @Override
        public void run() {
            for (;;) {
                int target = pendingMa.getAndSet(PENDING_NONE);
                if (target == PENDING_NONE) {
                    workerScheduled.set(false);
                    if (pendingMa.get() == PENDING_NONE) return;
                    if (!workerScheduled.compareAndSet(false, true)) return;
                    continue;
                }
                final TorchClient.Status st = (target == PENDING_OFF)
                        ? TorchClient.offQs()
                        : TorchClient.setQsMa(target);
                if (!dragging) {
                    TorchTileService.requestRefresh(ctx);
                }
                mainHandler.post(new Runnable() {
                    @Override
                    public void run() {
                        applyStatus(st);
                    }
                });
            }
        }
    };

    TorchSheetController(Context ctx, boolean autoTurnOnIfOff, Runnable onDismissReq) {
        this.ctx = ctx;
        this.autoTurnOnIfOff = autoTurnOnIfOff;
        this.onDismissReq = onDismissReq;
        this.selectedMa = TorchClient.loadSavedMa(ctx);
        resolveThemePalette();
    }

    /** Creates an overlay Dialog suitable for TileService.showDialog() without closing Control Center. */
    static Dialog createQsDialog(Context ctx, boolean autoTurnOnIfOff) {
        final Dialog dlg = new Dialog(ctx, R.style.Theme_TorchDialog);
        dlg.requestWindowFeature(Window.FEATURE_NO_TITLE);
        final TorchSheetController ctrl = new TorchSheetController(ctx, autoTurnOnIfOff, new Runnable() {
            @Override
            public void run() {
                if (dlg.isShowing()) dlg.dismiss();
            }
        });
        View root = ctrl.buildView();
        dlg.setContentView(root);
        dlg.setCanceledOnTouchOutside(true);

        Window w = dlg.getWindow();
        if (w != null) {
            w.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            w.setLayout(WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT);
            w.setGravity(Gravity.BOTTOM);
            WindowManager.LayoutParams lp = w.getAttributes();
            lp.dimAmount = 0.35f;
            if (Build.VERSION.SDK_INT >= 31) {
                lp.setBlurBehindRadius(ctrl.dp(10));
            }
            w.setAttributes(lp);
            w.addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
        }

        dlg.setOnShowListener(new DialogInterface.OnShowListener() {
            @Override
            public void onShow(DialogInterface d) {
                ctrl.start();
            }
        });
        dlg.setOnDismissListener(new DialogInterface.OnDismissListener() {
            @Override
            public void onDismiss(DialogInterface d) {
                ctrl.stop();
                TorchTileService.requestRefresh(ctx);
            }
        });
        return dlg;
    }

    View buildView() {
        rootBackdrop = new FrameLayout(ctx);
        rootBackdrop.setBackgroundColor(Color.TRANSPARENT);
        rootBackdrop.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                dismissAnimated();
            }
        });

        sheet = new LinearLayout(ctx);
        sheet.setOrientation(LinearLayout.VERTICAL);
        sheet.setPadding(dp(22), dp(22), dp(22), dp(20));
        sheet.setBackground(roundRect(colSheet, dp(28)));
        sheet.setClickable(true);
        sheet.setElevation(dp(8));

        LinearLayout hdr = new LinearLayout(ctx);
        hdr.setOrientation(LinearLayout.HORIZONTAL);
        hdr.setGravity(Gravity.CENTER_VERTICAL);

        TextView tvTitle = new TextView(ctx);
        tvTitle.setText("Flashlight");
        tvTitle.setTextColor(colTitle);
        tvTitle.setTextSize(TypedValue.COMPLEX_UNIT_SP, 17f);
        tvTitle.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        hdr.addView(tvTitle, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        tvValue = new TextView(ctx);
        tvValue.setTextColor(colSub);
        tvValue.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f);
        tvValue.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        tvValue.setFontFeatureSettings("tnum");
        hdr.addView(tvValue);
        sheet.addView(hdr);

        slider = new OosCapsuleSlider(ctx);
        slider.setFraction(TorchClient.maToFraction(selectedMa), false);
        LinearLayout.LayoutParams slLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(60));
        slLp.topMargin = dp(18);
        sheet.addView(slider, slLp);

        tvNotice = new TextView(ctx);
        tvNotice.setTextColor(isDark ? 0xFFFFB74D : 0xFFC65D00);
        tvNotice.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f);
        tvNotice.setGravity(Gravity.CENTER_HORIZONTAL);
        tvNotice.setVisibility(View.GONE);
        LinearLayout.LayoutParams nLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        nLp.topMargin = dp(10);
        sheet.addView(tvNotice, nLp);

        btnAction = new TextView(ctx);
        btnAction.setGravity(Gravity.CENTER);
        btnAction.setTextColor(colTitle);
        btnAction.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f);
        btnAction.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        btnAction.setBackground(pillRipple(colBtnBg, colBtnRipple, dp(22)));
        btnAction.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                v.performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
                if (!daemonOnline) {
                    queryStatusAsync();
                    return;
                }
                if (isOn) {
                    isOn = false;
                    committedMa = 0;
                    slider.setFraction(0f, true);
                    syncLabels(0f, false);
                    enqueueHwTarget(PENDING_OFF);
                } else {
                    isOn = true;
                    committedMa = selectedMa;
                    float frac = TorchClient.maToFraction(selectedMa);
                    slider.setFraction(frac, true);
                    syncLabels(frac, true);
                    TorchClient.saveMa(ctx, selectedMa);
                    enqueueHwTarget(selectedMa);
                }
            }
        });
        LinearLayout.LayoutParams btnLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(46));
        btnLp.topMargin = dp(14);
        sheet.addView(btnAction, btnLp);

        int maxW = Math.min(ctx.getResources().getDisplayMetrics().widthPixels - dp(24), dp(376));
        final FrameLayout.LayoutParams sheetLp = new FrameLayout.LayoutParams(
                maxW, FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        sheetLp.bottomMargin = dp(20);
        rootBackdrop.addView(sheet, sheetLp);

        rootBackdrop.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
            @Override
            public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
                int navBottom = insets.getInsets(WindowInsets.Type.navigationBars()).bottom;
                sheetLp.bottomMargin = navBottom + dp(16);
                sheet.setLayoutParams(sheetLp);
                return insets;
            }
        });

        syncLabels(TorchClient.maToFraction(selectedMa), false);
        return rootBackdrop;
    }

    void start() {
        closing = false;
        polling = true;
        animateEnter();
        mainHandler.removeCallbacks(pollTask);
        queryStatusAsync();
        mainHandler.postDelayed(pollTask, POLL_MS);
    }

    void stop() {
        polling = false;
        mainHandler.removeCallbacks(pollTask);
    }

    void dismissAnimated() {
        if (closing) return;
        closing = true;
        sheet.animate()
                .alpha(0f)
                .translationY(dp(36))
                .setDuration(150L)
                .setInterpolator(new DecelerateInterpolator(1.6f))
                .withEndAction(onDismissReq)
                .start();
    }

    private void animateEnter() {
        sheet.setAlpha(0f);
        sheet.setTranslationY(dp(44));
        sheet.animate()
                .alpha(1f)
                .translationY(0f)
                .setDuration(220L)
                .setInterpolator(new DecelerateInterpolator(2.2f))
                .start();
    }

    private void resolveThemePalette() {
        int night = ctx.getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK;
        isDark = (night == Configuration.UI_MODE_NIGHT_YES);
        if (isDark) {
            colSheet = 0xF0202124;
            colTitle = 0xF5FFFFFF;
            colSub = 0x8FFFFFFF;
            colTrack = 0x1FFFFFFF;
            colFill = 0xFFFFFFFF;
            colIconOnFill = 0xFF1C1C1E;
            colIconOnTrack = 0xCCFFFFFF;
            colBtnBg = 0x18FFFFFF;
            colBtnRipple = 0x30FFFFFF;
        } else {
            colSheet = 0xF5FFFFFF;
            colTitle = 0xE6141518;
            colSub = 0x7A141518;
            colTrack = 0x12000000;
            colFill = getOosAccentColor();
            colIconOnFill = 0xFFFFFFFF;
            colIconOnTrack = 0x99141518;
            colBtnBg = 0x0D000000;
            colBtnRipple = 0x1F000000;
        }
    }

    private int getOosAccentColor() {
        if (Build.VERSION.SDK_INT >= 31) {
            try {
                return ctx.getColor(android.R.color.system_accent1_500);
            } catch (Throwable ignored) {
            }
        }
        return 0xFF1875F5;
    }

    private void syncLabels(float frac, boolean active) {
        if (!active || frac < OFF_THRESHOLD) {
            tvValue.setText("Off");
            btnAction.setText("Turn on");
        } else {
            int ma = TorchClient.fractionToMa(frac);
            tvValue.setText(TorchClient.maToPercent(ma) + "%");
            btnAction.setText("Turn off");
        }
    }

    private void enqueueHwTarget(int maOrOff) {
        pendingMa.set(maOrOff);
        if (workerScheduled.compareAndSet(false, true)) {
            TorchClient.EXEC.execute(drainWorker);
        }
    }

    private void sendLiveDragUpdate(float frac) {
        long now = SystemClock.uptimeMillis();
        if (now - lastLiveSendMs < LIVE_DRAG_MS) return;
        if (frac < OFF_THRESHOLD) {
            if (committedMa != 0) {
                lastLiveSendMs = now;
                isOn = false;
                committedMa = 0;
                enqueueHwTarget(PENDING_OFF);
            }
            return;
        }
        int ma = TorchClient.fractionToMa(frac);
        if (committedMa <= 0 || Math.abs(ma - committedMa) >= LIVE_DRAG_MIN_DELTA_MA) {
            lastLiveSendMs = now;
            selectedMa = ma;
            isOn = true;
            committedMa = ma;
            enqueueHwTarget(ma);
        }
    }

    private void commitSliderValue(boolean save) {
        float frac = slider.getFraction();
        if (frac < OFF_THRESHOLD) {
            isOn = false;
            committedMa = 0;
            slider.setFraction(0f, true);
            syncLabels(0f, false);
            enqueueHwTarget(PENDING_OFF);
            return;
        }
        int ma = TorchClient.fractionToMa(frac);
        selectedMa = ma;
        if (save) {
            TorchClient.saveMa(ctx, ma);
        }
        isOn = true;
        committedMa = ma;
        syncLabels(frac, true);
        enqueueHwTarget(ma);
    }

    private void queryStatusAsync() {
        TorchClient.EXEC.execute(new Runnable() {
            @Override
            public void run() {
                final TorchClient.Status st = TorchClient.status();
                mainHandler.post(new Runnable() {
                    @Override
                    public void run() {
                        applyStatus(st);
                    }
                });
            }
        });
    }

    private void applyStatus(TorchClient.Status st) {
        if (st == null || !st.reachable) {
            daemonOnline = false;
            slider.setEnabled(false);
            slider.setAlpha(0.45f);
            tvNotice.setText("Torch service unavailable");
            tvNotice.setVisibility(View.VISIBLE);
            btnAction.setText("Retry");
            return;
        }
        daemonOnline = true;
        slider.setEnabled(true);
        slider.setAlpha(1f);

        if (st.thermalLockout) {
            isOn = false;
            committedMa = 0;
            if (!dragging) {
                slider.setFraction(0f, true);
                syncLabels(0f, false);
            }
            tvNotice.setText("Too warm \u00B7 cooling down");
            tvNotice.setVisibility(View.VISIBLE);
            return;
        }

        if (st.thermLvl >= 1 && st.targetMa > st.effMa) {
            tvNotice.setText("Device warm \u00B7 brightness limited");
            tvNotice.setVisibility(View.VISIBLE);
        } else {
            tvNotice.setVisibility(View.GONE);
        }

        if (dragging) return;

        if (st.isQsOn()) {
            isOn = true;
            int eff = TorchClient.clampMa(st.effMa > 0 ? st.effMa : selectedMa);
            selectedMa = eff;
            committedMa = eff;
            float frac = TorchClient.maToFraction(eff);
            slider.setFraction(frac, true);
            syncLabels(frac, true);
        } else if (autoTurnOnIfOff && !didAutoTurnOn && !("VID".equals(st.mode) && st.hwOn)) {
            didAutoTurnOn = true;
            isOn = true;
            committedMa = selectedMa;
            float frac = TorchClient.maToFraction(selectedMa);
            slider.setFraction(frac, true);
            syncLabels(frac, true);
            enqueueHwTarget(selectedMa);
        } else {
            isOn = false;
            committedMa = 0;
            slider.setFraction(0f, true);
            syncLabels(0f, false);
        }
    }

    private GradientDrawable roundRect(int color, int radiusPx) {
        GradientDrawable gd = new GradientDrawable();
        gd.setColor(color);
        gd.setCornerRadius(radiusPx);
        return gd;
    }

    private RippleDrawable pillRipple(int bgColor, int rippleColor, int radiusPx) {
        GradientDrawable content = roundRect(bgColor, radiusPx);
        GradientDrawable mask = roundRect(Color.WHITE, radiusPx);
        return new RippleDrawable(ColorStateList.valueOf(rippleColor), content, mask);
    }

    int dp(int v) {
        return Math.round(v * ctx.getResources().getDisplayMetrics().density);
    }

    private final class OosCapsuleSlider extends View {
        private final Paint trackPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint dotPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint iconPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint iconStroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF bounds = new RectF();
        private final Path clipPath = new Path();
        private final Path headPath = new Path();
        private float fraction = 0f;
        private float downX = 0f;
        private boolean moved = false;
        private ValueAnimator anim = null;

        OosCapsuleSlider(Context c) {
            super(c);
            trackPaint.setColor(colTrack);
            fillPaint.setColor(colFill);
            dotPaint.setColor(isDark ? 0x2BFFFFFF : 0x24000000);
            iconPaint.setStyle(Paint.Style.FILL);
            iconStroke.setStyle(Paint.Style.STROKE);
            iconStroke.setStrokeCap(Paint.Cap.ROUND);
            iconStroke.setStrokeWidth(dp(2));
        }

        float getFraction() {
            return fraction;
        }

        void setFraction(float target, boolean animate) {
            float clamped = Math.max(0f, Math.min(1f, target));
            if (anim != null) {
                anim.cancel();
                anim = null;
            }
            if (!animate || Math.abs(clamped - fraction) < 0.005f) {
                fraction = clamped;
                invalidate();
                return;
            }
            anim = ValueAnimator.ofFloat(fraction, clamped);
            anim.setDuration(140L);
            anim.setInterpolator(new DecelerateInterpolator(2f));
            anim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() {
                @Override
                public void onAnimationUpdate(ValueAnimator a) {
                    fraction = (Float) a.getAnimatedValue();
                    invalidate();
                }
            });
            anim.start();
        }

        @Override
        protected void onDraw(Canvas c) {
            int w = getWidth();
            int h = getHeight();
            if (w <= 0 || h <= 0) return;

            float r = dp(22);
            bounds.set(0f, 0f, w, h);
            clipPath.reset();
            clipPath.addRoundRect(bounds, r, r, Path.Direction.CW);

            c.save();
            c.clipPath(clipPath);
            c.drawRect(bounds, trackPaint);

            float cy = h * 0.5f;
            float dotR = dp(2) * 0.75f;
            float fillW = fraction > 0.001f ? Math.max(h * 0.65f * Math.min(1f, fraction / 0.12f), w * fraction) : 0f;
            for (int i = 1; i <= 4; i++) {
                float dx = w * (i * 0.2f);
                if (dx > fillW + dp(6)) {
                    c.drawCircle(dx, cy, dotR, dotPaint);
                }
            }

            if (fillW > 0f) {
                c.drawRect(0f, 0f, fillW, h, fillPaint);
            }

            float ix = dp(28);
            boolean covered = fillW >= ix + dp(4);
            drawTorchGlyph(c, ix, cy, dp(10), covered ? colIconOnFill : colIconOnTrack, fraction >= OFF_THRESHOLD);
            c.restore();
        }

        private void drawTorchGlyph(Canvas c, float cx, float cy, float s, int color, boolean lit) {
            iconPaint.setColor(color);
            iconStroke.setColor(color);
            float bw = s * 0.34f;
            float topY = cy - s * 0.15f;
            float botY = cy + s * 0.92f;
            c.drawRoundRect(cx - bw, topY, cx + bw, botY, bw * 0.55f, bw * 0.55f, iconPaint);

            headPath.reset();
            headPath.moveTo(cx - s * 0.56f, cy - s * 0.65f);
            headPath.lineTo(cx + s * 0.56f, cy - s * 0.65f);
            headPath.lineTo(cx + bw, topY + s * 0.05f);
            headPath.lineTo(cx - bw, topY + s * 0.05f);
            headPath.close();
            c.drawPath(headPath, iconPaint);

            if (lit) {
                float ry1 = cy - s * 0.88f;
                float ry2 = cy - s * 1.15f;
                c.drawLine(cx, ry1, cx, ry2, iconStroke);
                c.drawLine(cx - s * 0.44f, ry1 + s * 0.06f, cx - s * 0.64f, ry2 + s * 0.14f, iconStroke);
                c.drawLine(cx + s * 0.44f, ry1 + s * 0.06f, cx + s * 0.64f, ry2 + s * 0.14f, iconStroke);
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (!isEnabled() || !daemonOnline) return false;
            int w = getWidth();
            if (w <= 0) return false;

            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    dragging = true;
                    moved = false;
                    downX = e.getX();
                    lastHapticStep = Math.round(fraction * 5f);
                    if (anim != null) {
                        anim.cancel();
                        anim = null;
                    }
                    if (downX > dp(52) || !isOn) {
                        updateDragVisual(e.getX(), w);
                        sendLiveDragUpdate(fraction);
                    }
                    return true;

                case MotionEvent.ACTION_MOVE:
                    if (Math.abs(e.getX() - downX) > dp(4)) {
                        moved = true;
                    }
                    if (moved) {
                        updateDragVisual(e.getX(), w);
                        sendLiveDragUpdate(fraction);
                    }
                    return true;

                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    dragging = false;
                    if (!moved && downX <= dp(52) && isOn) {
                        performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
                        setFraction(0f, true);
                        commitSliderValue(false);
                    } else {
                        if (!moved) {
                            float target = Math.max(0f, Math.min(1f, e.getX() / w));
                            setFraction(target, true);
                            syncLabels(target, target >= OFF_THRESHOLD);
                            fraction = target;
                        }
                        commitSliderValue(true);
                    }
                    performClick();
                    return true;

                default:
                    return false;
            }
        }

        @Override
        public boolean performClick() {
            return super.performClick();
        }

        private void updateDragVisual(float x, int w) {
            float raw = Math.max(0f, Math.min(1f, x / w));
            fraction = raw < OFF_THRESHOLD ? 0f : raw;
            int step = Math.round(fraction * 5f);
            if (step != lastHapticStep) {
                lastHapticStep = step;
                performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
            }
            syncLabels(fraction, fraction >= OFF_THRESHOLD);
            invalidate();
        }
    }
}
