package com.garnet.torchtile;

import android.app.Activity;
import android.os.Build;
import android.os.Bundle;
import android.view.Window;
import android.view.WindowManager;

public final class TorchSliderActivity extends Activity {
    private TorchSheetController controller;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        requestWindowFeature(Window.FEATURE_NO_TITLE);

        controller = new TorchSheetController(this, false, new Runnable() {
            @Override
            public void run() {
                finish();
            }
        });

        Window w = getWindow();
        if (w != null) {
            w.setBackgroundDrawableResource(android.R.color.transparent);
            w.setLayout(WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT);
            if (Build.VERSION.SDK_INT >= 31) {
                WindowManager.LayoutParams lp = w.getAttributes();
                lp.setBlurBehindRadius(controller.dp(12));
                w.setAttributes(lp);
            }
        }

        setContentView(controller.buildView());
    }

    @Override
    protected void onResume() {
        super.onResume();
        controller.start();
    }

    @Override
    protected void onPause() {
        controller.stop();
        super.onPause();
    }

    @Override
    @SuppressWarnings("deprecation")
    public void onBackPressed() {
        controller.dismissAnimated();
    }
}
