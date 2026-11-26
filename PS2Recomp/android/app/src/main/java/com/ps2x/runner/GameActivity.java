package com.ps2x.runner;

import android.app.NativeActivity;
import android.os.Build;
import android.os.Bundle;
import android.view.Display;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.View;
import android.view.WindowManager;

// NativeActivity with sticky immersive mode and hardware 60Hz VSync pacing to reduce GPU/display heat on 90/120Hz panels.
public class GameActivity extends NativeActivity {

    private float targetHz = 60.0f;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        int hzExtra = getIntent() != null ? getIntent().getIntExtra("target_hz", 60) : 60;
        targetHz = (hzExtra == 30) ? 30.0f : 60.0f;

        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        WindowManager.LayoutParams lp = getWindow().getAttributes();
        if (Build.VERSION.SDK_INT >= 28) {
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        }
        // Step 120Hz/90Hz panels down to native 60Hz VSync (cuts AMOLED panel + SurfaceFlinger power & eliminates 120->60 judder)
        lp.preferredRefreshRate = 60.0f;
        if (Build.VERSION.SDK_INT >= 23) {
            try {
                Display display = getWindowManager().getDefaultDisplay();
                if (display != null) {
                    Display.Mode current = display.getMode();
                    Display.Mode best60 = null;
                    float bestDiff = 999.0f;
                    for (Display.Mode m : display.getSupportedModes()) {
                        if (m.getPhysicalWidth() == current.getPhysicalWidth()
                                && m.getPhysicalHeight() == current.getPhysicalHeight()) {
                            float diff = Math.abs(m.getRefreshRate() - 60.0f);
                            if (diff < 2.5f && diff < bestDiff) {
                                bestDiff = diff;
                                best60 = m;
                            }
                        }
                    }
                    if (best60 != null) {
                        lp.preferredDisplayModeId = best60.getModeId();
                    }
                }
            } catch ( Throwable ignored ) {
            }
        }
        getWindow().setAttributes(lp);

        super.onCreate(savedInstanceState);
        hideSystemUI();
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        super.surfaceCreated(holder);
        applySurfaceFrameRate(holder);
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        super.surfaceChanged(holder, format, width, height);
        applySurfaceFrameRate(holder);
    }

    private void applySurfaceFrameRate(SurfaceHolder holder) {
        if (Build.VERSION.SDK_INT >= 30 && holder != null) {
            try {
                Surface surface = holder.getSurface();
                if (surface != null && surface.isValid()) {
                    surface.setFrameRate(targetHz, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE);
                }
            } catch (Throwable ignored) {
            }
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        hideSystemUI();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            hideSystemUI();
        }
    }

    private void hideSystemUI() {
        View decorView = getWindow().getDecorView();
        decorView.setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                        | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_FULLSCREEN);
    }
}
