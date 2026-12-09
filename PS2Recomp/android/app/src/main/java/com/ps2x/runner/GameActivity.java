package com.ps2x.runner;

import android.app.NativeActivity;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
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
// env transfer from LauncherActivity, live pause/resume without restarting, and clean quit broadcast.
public class GameActivity extends NativeActivity {

    private static final String TAG = "WotmGame";
    public static final String ACTION_QUIT_GAME = "com.ps2x.runner.ACTION_QUIT_GAME";

    static {
        try {
            System.loadLibrary("ps2EntryRunner");
        } catch (Throwable t) {
            Log.e(TAG, "Failed to preload ps2EntryRunner", t);
        }
    }

    private float targetHz = 60.0f;
    private SurfaceHolder currentHolder = null;
    private boolean quitReceiverRegistered = false;

    private final BroadcastReceiver quitReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            exitAppCompletely();
        }
    };

    private native void nativeRegisterActivity();
    private native void nativeSetPaused(boolean paused);
    private native void nativeApplyLiveSettings();

    private void applyEnvFromIntent(Intent in) {
        if (in == null) {
            return;
        }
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

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        applyEnvFromIntent(getIntent());

        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        applyPreferredDisplayMode();

        super.onCreate(savedInstanceState);
        applyPreferredDisplayMode();
        hideSystemUI();

        try {
            IntentFilter filter = new IntentFilter(ACTION_QUIT_GAME);
            if (Build.VERSION.SDK_INT >= 33) {
                registerReceiver(quitReceiver, filter, Context.RECEIVER_NOT_EXPORTED);
            } else {
                registerReceiver(quitReceiver, filter);
            }
            quitReceiverRegistered = true;
        } catch (Throwable ignored) {
        }

        try {
            nativeRegisterActivity();
            nativeSetPaused(false);
        } catch (Throwable t) {
            Log.e(TAG, "nativeRegisterActivity failed", t);
        }
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        applyEnvFromIntent(intent);
        applyPreferredDisplayMode();
        if (currentHolder != null) {
            applySurfaceFrameRate(currentHolder);
        }
        try {
            nativeApplyLiveSettings();
            nativeSetPaused(false);
        } catch (Throwable ignored) {
        }
        hideSystemUI();
    }

    // Invoked from native Touch HUD top "MENU" button or Back gesture via JNI:
    // pauses simulation & audio cleanly and brings LauncherActivity to front WITHOUT killing the match!
    public void returnToLauncher() {
        runOnUiThread(() -> {
            try {
                nativeSetPaused(true);
            } catch (Throwable ignored) {
            }
            Intent i = new Intent(GameActivity.this, LauncherActivity.class);
            i.putExtra("from_game", true);
            i.putExtra("game_paused", true);
            i.addFlags(Intent.FLAG_ACTIVITY_REORDER_TO_FRONT | Intent.FLAG_ACTIVITY_SINGLE_TOP);
            startActivity(i);
        });
    }

    public void exitAppCompletely() {
        runOnUiThread(() -> {
            try {
                nativeSetPaused(true);
            } catch (Throwable ignored) {
            }
            finishAffinity();
            new Handler(Looper.getMainLooper()).postDelayed(() -> Process.killProcess(Process.myPid()), 150);
        });
    }

    @Override
    protected void onDestroy() {
        if (quitReceiverRegistered) {
            try {
                unregisterReceiver(quitReceiver);
            } catch (Throwable ignored) {
            }
            quitReceiverRegistered = false;
        }
        super.onDestroy();
    }

    @Override
    public void onBackPressed() {
        returnToLauncher();
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        currentHolder = holder;
        super.surfaceCreated(holder);
        applySurfaceFrameRate(holder);
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        currentHolder = holder;
        super.surfaceChanged(holder, format, width, height);
        applySurfaceFrameRate(holder);
    }

    private void applyPreferredDisplayMode() {
        try {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            if (Build.VERSION.SDK_INT >= 28) {
                lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            }
            // Step 120Hz/90Hz panels down to native 60Hz VSync (eliminates 120->60 judder on HyperOS & saves AMOLED power)
            lp.preferredRefreshRate = 60.0f;
            if (Build.VERSION.SDK_INT >= 23) {
                Display display = (Build.VERSION.SDK_INT >= 30) ? getDisplay() : null;
                if (display == null) {
                    display = getWindowManager().getDefaultDisplay();
                }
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
            }
            getWindow().setAttributes(lp);
        } catch (Throwable ignored) {
        }
    }

    private void applySurfaceFrameRate(SurfaceHolder holder) {
        if (Build.VERSION.SDK_INT >= 30 && holder != null) {
            try {
                Surface surface = holder.getSurface();
                if (surface != null && surface.isValid()) {
                    if (Build.VERSION.SDK_INT >= 31) {
                        surface.setFrameRate(targetHz, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE, Surface.CHANGE_FRAME_RATE_ALWAYS);
                    } else {
                        surface.setFrameRate(targetHz, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE);
                    }
                }
            } catch (Throwable ignored) {
            }
        }
    }

    @Override
    protected void onPause() {
        try {
            nativeSetPaused(true);
        } catch (Throwable ignored) {
        }
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        applyPreferredDisplayMode();
        if (currentHolder != null) {
            applySurfaceFrameRate(currentHolder);
        }
        hideSystemUI();
        try {
            nativeSetPaused(false);
        } catch (Throwable ignored) {
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            applyPreferredDisplayMode();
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
