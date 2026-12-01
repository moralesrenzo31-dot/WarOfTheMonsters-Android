package com.ps2x.runner;

import android.app.NativeActivity;
import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.system.Os;
import android.util.Log;
import android.view.Display;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.View;
import android.view.WindowManager;

// NativeActivity in dedicated :game process with sticky immersive mode, hardware 60Hz VSync pacing,
// env transfer from LauncherActivity, and clean return-to-launcher bridge.
public class GameActivity extends NativeActivity {

    private static final String TAG = "WotmGame";

    static {
        try {
            System.loadLibrary("ps2EntryRunner");
        } catch (Throwable t) {
            Log.e(TAG, "Failed to preload ps2EntryRunner", t);
        }
    }

    private float targetHz = 60.0f;

    private native void nativeRegisterActivity();

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        Intent in = getIntent();
        if (in != null) {
            int hzExtra = in.getIntExtra("target_hz", 60);
            targetHz = (hzExtra == 30) ? 30.0f : 60.0f;
            Bundle envBundle = in.getBundleExtra("wotm_env");
            if (envBundle != null) {
                for (String key : envBundle.keySet()) {
                    String val = envBundle.getString(key);
                    try {
                        if (val == null) {
                            Os.unsetenv(key);
                        } else {
                            Os.setenv(key, val, true);
                        }
                    } catch (Throwable ignored) {
                    }
                }
            }
        }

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
            } catch (Throwable ignored) {
            }
        }
        getWindow().setAttributes(lp);

        super.onCreate(savedInstanceState);
        hideSystemUI();

        try {
            nativeRegisterActivity();
        } catch (Throwable t) {
            Log.e(TAG, "nativeRegisterActivity failed", t);
        }
    }

    // Invoked from native Touch HUD top "MENU / SALIR?" button or Back gesture via JNI
    public void returnToLauncher() {
        runOnUiThread(() -> {
            Intent i = new Intent(GameActivity.this, LauncherActivity.class);
            i.putExtra("from_game", true);
            i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_SINGLE_TOP);
            startActivity(i);
            finish();
            new Handler(Looper.getMainLooper()).postDelayed(() -> Process.killProcess(Process.myPid()), 250);
        });
    }

    public void exitAppCompletely() {
        runOnUiThread(() -> {
            finishAffinity();
            new Handler(Looper.getMainLooper()).postDelayed(() -> Process.killProcess(Process.myPid()), 150);
        });
    }

    @Override
    public void onBackPressed() {
        returnToLauncher();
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
