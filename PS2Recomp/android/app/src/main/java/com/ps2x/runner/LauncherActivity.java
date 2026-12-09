package com.ps2x.runner;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.AssetManager;
import android.content.res.ColorStateList;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.system.Os;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;
import android.widget.Toast;

import java.io.BufferedInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.zip.Inflater;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

public class LauncherActivity extends Activity {

    private static final int REQ_PICK_ISO = 1001;
    private static final int REQ_EXPORT_LOG = 1002;
    private static final String PREFS_NAME = "wotm_launcher_prefs";
    private static final String KEY_ISO_PATH = "iso_path";
    private static final String KEY_ISO_NAME = "iso_name";
    private static final String KEY_ISO_SIZE = "iso_size";
    private static final String KEY_DISC_ID = "disc_id";

    // Configurable Settings keys
    private static final String KEY_LANG = "pref_lang";                   // "es", "en", "pt"
    private static final String KEY_RES = "pref_res";                     // "360", "448", "540", "720", "1080"
    private static final String KEY_HZ = "pref_hz";                       // "60", "30"
    private static final String KEY_INTERP = "pref_interp";               // "0", "1"
    private static final String KEY_GSTRUNC = "pref_gstrunc";             // "0", "1"
    private static final String KEY_TEXFILTER = "pref_texfilter";         // "0", "1", "4", "8"
    private static final String KEY_SHADOWS = "pref_shadows";             // "1", "0"
    private static final String KEY_SHOW_FPS = "pref_show_fps";           // "0", "1"
    private static final String KEY_FX_DENSITY = "pref_fx_density";       // "0" (Optimized), "1" (Full PS2)
    private static final String KEY_CAMERA = "pref_camera";               // "1", "0"
    private static final String KEY_TOUCH_CAM = "pref_touch_cam";         // "1" (Center Zone), "0" (Off)
    private static final String KEY_TOUCH_CAM_SENS = "pref_touch_cam_sens"; // "0.7", "1.1", "1.5", "2.2", "3.0"
    private static final String KEY_SKIP_LAUNCHER = "pref_skip_launcher"; // "0", "1"
    private static final String KEY_LOCKTOGGLE = "pref_locktoggle";       // "1", "0"
    private static final String KEY_HUD_SHOW = "pref_hud_show";           // "1", "0"
    private static final String KEY_HUD_SCALE = "pref_hud_scale";         // "0.85", "1.0", "1.2"
    private static final String KEY_HUD_OPACITY = "pref_hud_opacity";     // "0.40", "0.70", "0.85", "1.00"
    private static final String KEY_FMV = "pref_fmv";                     // "1", "0"
    private static final String KEY_ANNOUNCER = "pref_announcer";         // "2", "1", "0"
    private static final String KEY_ENEMYBARS = "pref_enemybars";         // "1", "0"
    private static final String KEY_UNLOCK_ALL = "pref_unlock_all";       // "0" (Normal), "1" (Unlock All)

    private static final long EXPECTED_ELF_SIZE = 7414808L;
    private static final String EXPECTED_ELF_SHA1 = "1ed7f8457436a9170d8f85386e267369c7fcdd4f";

    private static final int TAB_HOME = 0;
    private static final int TAB_SETTINGS = 1;
    private static final int TAB_ABOUT = 2;

    private FrameLayout contentContainer;
    private View setupCardView;
    private View launchScreenView;
    private View settingsCardView;
    private View aboutCardView;

    private TextView setupStatusText;
    private ProgressBar setupProgressBar;
    private TextView chooseIsoBtn;

    private TextView isoInfoText;
    private TextView activePresetChip;
    private LinearLayout launchBtnView;
    private TextView launchBigText;
    private TextView launchSmallText;
    private TextView restartGameBtn;
    private LinearLayout[] presetCards;
    private TextView[] presetBadges;
    private TextView navHomeBtn;
    private TextView navSettingsBtn;
    private TextView navAboutBtn;

    private int activeTab = TAB_HOME;
    private boolean isImporting = false;
    private long lastBackPressMs = 0L;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setFlags(
                WindowManager.LayoutParams.FLAG_FULLSCREEN,
                WindowManager.LayoutParams.FLAG_FULLSCREEN
        );
        hideSystemUI();

        if (savedInstanceState != null) {
            activeTab = savedInstanceState.getInt("active_tab", TAB_HOME);
        }

        ensureBundledRuntimeAssets();
        migratePerformanceDefaults();
        buildUI();
        refreshState();

        boolean fromGame = getIntent() != null && getIntent().getBooleanExtra("from_game", false);
        if (savedInstanceState == null && !fromGame
                && "1".equals(getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE).getString(KEY_SKIP_LAUNCHER, "0"))
                && isConfiguredAndValid()) {
            launchNativeGame();
        }
    }

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        outState.putInt("active_tab", activeTab);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        hideSystemUI();
        refreshState();
    }

    @Override
    public void onBackPressed() {
        if (activeTab != TAB_HOME) {
            activeTab = TAB_HOME;
            refreshState();
            return;
        }
        long now = System.currentTimeMillis();
        if (now - lastBackPressMs <= 2200L) {
            exitLauncherApp();
        } else {
            lastBackPressMs = now;
            Toast.makeText(this,
                    tr("Pulsa Atrás otra vez para salir", "Press Back again to exit", "Pressione Voltar novamente para sair"),
                    Toast.LENGTH_SHORT).show();
        }
    }

    private boolean isGameSessionRunning() {
        try {
            ActivityManager am = (ActivityManager) getSystemService(Context.ACTIVITY_SERVICE);
            if (am == null) return false;
            List<ActivityManager.RunningAppProcessInfo> procs = am.getRunningAppProcesses();
            if (procs == null) return false;
            String gameProc = getPackageName() + ":game";
            for (ActivityManager.RunningAppProcessInfo info : procs) {
                if (gameProc.equals(info.processName)) {
                    return true;
                }
            }
        } catch (Throwable ignored) {
        }
        return false;
    }

    private void exitLauncherApp() {
        try {
            Intent quit = new Intent(GameActivity.ACTION_QUIT_GAME);
            quit.setPackage(getPackageName());
            sendBroadcast(quit);
        } catch (Throwable ignored) {
        }
        try {
            finishAffinity();
        } catch (Throwable ignored) {
            finish();
        }
        new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(() -> {
            android.os.Process.killProcess(android.os.Process.myPid());
            System.exit(0);
        }, 120);
    }

    private String tr(String es, String en, String pt) {
        String lang = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE).getString(KEY_LANG, "es");
        if ("en".equals(lang)) return en;
        if ("pt".equals(lang)) return pt;
        return es;
    }

    private void migratePerformanceDefaults() {
        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        if (!prefs.getBoolean("perf_opt_v2", false)) {
            SharedPreferences.Editor ed = prefs.edit();
            // Disable frame interpolation by default on mobile to eliminate +33ms touch lag & thermal oscillation
            ed.putString(KEY_INTERP, "0");
            // Step existing 1080p preset down once to crisp 720p HD (2.25x less GPU fillrate/heat; 1080p stays selectable)
            if ("1080".equals(prefs.getString(KEY_RES, "540"))) {
                ed.putString(KEY_RES, "720");
            }
            ed.putBoolean("perf_opt_v2", true);
            ed.apply();
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        hideSystemUI();
        refreshState();
    }

    private void hideSystemUI() {
        View decorView = getWindow().getDecorView();
        decorView.setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                        | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_FULLSCREEN
        );
    }

    private void ensureBundledRuntimeAssets() {
        try {
            AssetManager am = getAssets();
            File filesDir = getFilesDir();
            File assetsOutDir = new File(filesDir, "assets");
            if (!assetsOutDir.exists()) {
                assetsOutDir.mkdirs();
            }
            copyAssetIfNeeded(am, "Oswald-Medium.ttf", new File(assetsOutDir, "Oswald-Medium.ttf"), -1L);
            copyAssetIfNeeded(am, "prompts.png", new File(assetsOutDir, "prompts.png"), -1L);
            copyAssetIfNeeded(am, "SCUS_971.97", new File(filesDir, "SCUS_971.97"), EXPECTED_ELF_SIZE);
        } catch (Exception ignored) {
        }
    }

    private void copyAssetIfNeeded(AssetManager am, String assetName, File outFile, long expectedLen) {
        try {
            if (outFile.exists() && (expectedLen <= 0 ? outFile.length() > 0 : outFile.length() == expectedLen)) {
                return;
            }
            try (InputStream in = am.open(assetName);
                 FileOutputStream out = new FileOutputStream(outFile)) {
                byte[] buf = new byte[128 * 1024];
                int n;
                while ((n = in.read(buf)) > 0) {
                    out.write(buf, 0, n);
                }
                out.getFD().sync();
            }
        } catch (Exception ignored) {
        }
    }

    private int dp(int value) {
        return (int) TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP,
                value,
                getResources().getDisplayMetrics()
        );
    }

    private GradientDrawable roundedBox(int fillColor, int strokeColor, int strokeWidthDp, int radiusDp) {
        GradientDrawable gd = new GradientDrawable();
        gd.setShape(GradientDrawable.RECTANGLE);
        gd.setColor(fillColor);
        gd.setCornerRadius(dp(radiusDp));
        if (strokeWidthDp > 0) {
            gd.setStroke(dp(strokeWidthDp), strokeColor);
        }
        return gd;
    }

    private void buildUI() {
        FrameLayout root = new FrameLayout(this);
        GradientDrawable bg = new GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                new int[]{Color.parseColor("#240E0B"), Color.parseColor("#110A09"), Color.parseColor("#090606")}
        );
        root.setBackground(bg);

        // Monster hero cover art background with dark veil
        ImageView cover = new ImageView(this);
        cover.setImageResource(R.drawable.wotm_cover);
        cover.setScaleType(ImageView.ScaleType.CENTER_CROP);
        root.addView(cover, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        View veil = new View(this);
        veil.setBackground(new GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                new int[]{Color.parseColor("#88090606"), Color.parseColor("#AA110A09"), Color.parseColor("#EE090606")}
        ));
        root.addView(veil, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        // Top Header Bar (52dp): Title + v1.2.0 badge + live preset chip + persistent EXIT button
        LinearLayout topHeader = new LinearLayout(this);
        topHeader.setOrientation(LinearLayout.HORIZONTAL);
        topHeader.setGravity(Gravity.CENTER_VERTICAL);
        topHeader.setPadding(dp(18), dp(8), dp(18), dp(8));
        topHeader.setBackground(new GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                new int[]{Color.parseColor("#CC140C0B"), Color.parseColor("#44140C0B")}
        ));

        TextView hdrTitle = new TextView(this);
        hdrTitle.setText("WAR OF THE MONSTERS");
        hdrTitle.setTextColor(Color.WHITE);
        hdrTitle.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        hdrTitle.setTypeface(Typeface.SERIF, Typeface.BOLD);
        hdrTitle.setLetterSpacing(0.06f);
        topHeader.addView(hdrTitle);

        TextView verBadge = new TextView(this);
        verBadge.setText("v1.3.0 NATIVE");
        verBadge.setTextColor(Color.parseColor("#FFE299"));
        verBadge.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9);
        verBadge.setTypeface(Typeface.DEFAULT_BOLD);
        verBadge.setPadding(dp(8), dp(3), dp(8), dp(3));
        verBadge.setBackground(roundedBox(Color.parseColor("#3B2418"), Color.parseColor("#D4A359"), 1, 8));
        LinearLayout.LayoutParams badgeLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        badgeLp.leftMargin = dp(10);
        topHeader.addView(verBadge, badgeLp);

        View hdrSpacer = new View(this);
        topHeader.addView(hdrSpacer, new LinearLayout.LayoutParams(0, 1, 1f));

        activePresetChip = new TextView(this);
        activePresetChip.setTextColor(Color.parseColor("#E8DDD6"));
        activePresetChip.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10);
        activePresetChip.setTypeface(Typeface.DEFAULT_BOLD);
        activePresetChip.setPadding(dp(10), dp(4), dp(10), dp(4));
        activePresetChip.setBackground(roundedBox(Color.parseColor("#241816"), Color.parseColor("#5A3E36"), 1, 10));
        activePresetChip.setOnClickListener(v -> {
            activeTab = TAB_SETTINGS;
            refreshState();
        });
        LinearLayout.LayoutParams chipLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        chipLp.rightMargin = dp(10);
        topHeader.addView(activePresetChip, chipLp);

        TextView exitBtn = new TextView(this);
        exitBtn.setText(tr("✕ SALIR", "✕ EXIT", "✕ SAIR"));
        exitBtn.setTextColor(Color.WHITE);
        exitBtn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        exitBtn.setTypeface(Typeface.DEFAULT_BOLD);
        exitBtn.setGravity(Gravity.CENTER);
        exitBtn.setPadding(dp(14), dp(6), dp(14), dp(6));
        exitBtn.setBackground(roundedBox(Color.parseColor("#5C1B18"), Color.parseColor("#F0786C"), 1, 10));
        exitBtn.setOnClickListener(v -> exitLauncherApp());
        topHeader.addView(exitBtn);

        root.addView(topHeader, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(50), Gravity.TOP));

        contentContainer = new FrameLayout(this);
        FrameLayout.LayoutParams contentLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
        );
        contentLp.topMargin = dp(50);
        contentLp.bottomMargin = dp(60);
        root.addView(contentContainer, contentLp);

        setupCardView = buildSetupCard();
        launchScreenView = buildLaunchScreen();
        settingsCardView = buildSettingsCard();
        aboutCardView = buildAboutCard();

        contentContainer.addView(setupCardView);
        contentContainer.addView(launchScreenView);
        contentContainer.addView(settingsCardView);
        contentContainer.addView(aboutCardView);

        LinearLayout bottomNav = new LinearLayout(this);
        bottomNav.setOrientation(LinearLayout.HORIZONTAL);
        bottomNav.setGravity(Gravity.CENTER);
        bottomNav.setPadding(dp(4), dp(4), dp(4), dp(4));
        bottomNav.setBackground(roundedBox(
                Color.parseColor("#1D1412"),
                Color.parseColor("#B68B4C"),
                1,
                24
        ));

        FrameLayout.LayoutParams navLp = new FrameLayout.LayoutParams(
                dp(430),
                dp(44),
                Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL
        );
        navLp.bottomMargin = dp(10);

        navHomeBtn = new TextView(this);
        navHomeBtn.setText(tr("INICIO", "HOME", "INÍCIO"));
        navHomeBtn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        navHomeBtn.setTypeface(Typeface.DEFAULT_BOLD);
        navHomeBtn.setGravity(Gravity.CENTER);
        navHomeBtn.setOnClickListener(v -> {
            activeTab = TAB_HOME;
            refreshState();
        });

        navSettingsBtn = new TextView(this);
        navSettingsBtn.setText(tr("AJUSTES", "SETTINGS", "AJUSTES"));
        navSettingsBtn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        navSettingsBtn.setTypeface(Typeface.DEFAULT_BOLD);
        navSettingsBtn.setGravity(Gravity.CENTER);
        navSettingsBtn.setOnClickListener(v -> {
            activeTab = TAB_SETTINGS;
            refreshState();
        });

        navAboutBtn = new TextView(this);
        navAboutBtn.setText(tr("INFO", "ABOUT", "SOBRE"));
        navAboutBtn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        navAboutBtn.setTypeface(Typeface.DEFAULT_BOLD);
        navAboutBtn.setGravity(Gravity.CENTER);
        navAboutBtn.setOnClickListener(v -> {
            activeTab = TAB_ABOUT;
            refreshState();
        });

        LinearLayout.LayoutParams tabLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f);
        bottomNav.addView(navHomeBtn, tabLp);
        bottomNav.addView(navSettingsBtn, tabLp);
        bottomNav.addView(navAboutBtn, tabLp);

        root.addView(bottomNav, navLp);
        setContentView(root);
    }

    private View buildSetupCard() {
        FrameLayout wrapper = new FrameLayout(this);

        View backBar = new View(this);
        backBar.setBackground(roundedBox(
                Color.parseColor("#6B1D16"),
                Color.parseColor("#9E382E"),
                1,
                14
        ));
        FrameLayout.LayoutParams barLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                dp(74),
                Gravity.CENTER
        );
        barLp.leftMargin = dp(32);
        barLp.rightMargin = dp(32);
        wrapper.addView(backBar, barLp);

        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(26), dp(22), dp(26), dp(22));
        card.setBackground(roundedBox(
                Color.parseColor("#211714"),
                Color.parseColor("#D4A359"),
                2,
                18
        ));

        FrameLayout.LayoutParams cardLp = new FrameLayout.LayoutParams(
                dp(450),
                ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.CENTER
        );

        TextView header = new TextView(this);
        header.setText(tr("CONFIGURACIÓN INICIAL", "INITIAL SETUP", "CONFIGURAÇÃO INICIAL"));
        header.setTextColor(Color.parseColor("#E5A93C"));
        header.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        header.setTypeface(Typeface.DEFAULT_BOLD);
        header.setLetterSpacing(0.12f);
        card.addView(header);

        TextView title = new TextView(this);
        title.setText(tr("Selecciona tu ISO del juego", "Select your Game ISO", "Selecione a ISO do jogo"));
        title.setTextColor(Color.WHITE);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 22);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        LinearLayout.LayoutParams titleLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
        );
        titleLp.topMargin = dp(6);
        card.addView(title, titleLp);

        setupStatusText = new TextView(this);
        setupStatusText.setText(tr(
                "Selecciona la imagen de disco de War of the Monsters (.iso, .zip, .bin o .cso).",
                "Select your War of the Monsters PS2 USA disc image (.iso, .zip, .bin, or .cso).",
                "Selecione sua imagem de disco de War of the Monsters (.iso, .zip, .bin ou .cso)."));
        setupStatusText.setTextColor(Color.parseColor("#CFC3BD"));
        setupStatusText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        LinearLayout.LayoutParams descLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
        );
        descLp.topMargin = dp(8);
        card.addView(setupStatusText, descLp);

        setupProgressBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        setupProgressBar.setMax(100);
        setupProgressBar.setProgress(0);
        setupProgressBar.setVisibility(View.GONE);
        LinearLayout.LayoutParams progLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                dp(10)
        );
        progLp.topMargin = dp(12);
        card.addView(setupProgressBar, progLp);

        chooseIsoBtn = new TextView(this);
        chooseIsoBtn.setText(tr("ELEGIR ISO DEL JUEGO", "CHOOSE GAME ISO", "ESCOLHER ISO DO JOGO"));
        chooseIsoBtn.setTextColor(Color.WHITE);
        chooseIsoBtn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        chooseIsoBtn.setTypeface(Typeface.DEFAULT_BOLD);
        chooseIsoBtn.setGravity(Gravity.CENTER);
        chooseIsoBtn.setBackground(roundedBox(
                Color.parseColor("#E84435"),
                Color.parseColor("#F59B8E"),
                1,
                12
        ));
        chooseIsoBtn.setOnClickListener(v -> openIsoPicker());

        LinearLayout.LayoutParams btnLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                dp(46)
        );
        btnLp.topMargin = dp(18);
        card.addView(chooseIsoBtn, btnLp);

        wrapper.addView(card, cardLp);
        return wrapper;
    }

    private View buildLaunchScreen() {
        ScrollView outerScroll = new ScrollView(this);
        outerScroll.setFillViewport(true);
        outerScroll.setVerticalScrollBarEnabled(false);

        FrameLayout centerFrame = new FrameLayout(this);
        int screenW = getResources().getDisplayMetrics().widthPixels;
        int dashW = Math.min(screenW - dp(36), dp(900));

        LinearLayout dash = new LinearLayout(this);
        dash.setOrientation(LinearLayout.HORIZONTAL);
        dash.setGravity(Gravity.CENTER_VERTICAL);
        dash.setPadding(dp(8), dp(6), dp(8), dp(6));

        // Left Column: Hero Play CTA + Selected ISO Card
        LinearLayout leftCol = new LinearLayout(this);
        leftCol.setOrientation(LinearLayout.VERTICAL);
        leftCol.setGravity(Gravity.CENTER_VERTICAL);

        LinearLayout heroCard = new LinearLayout(this);
        heroCard.setOrientation(LinearLayout.VERTICAL);
        heroCard.setPadding(dp(20), dp(18), dp(20), dp(18));
        heroCard.setBackground(roundedBox(Color.parseColor("#D91A1210"), Color.parseColor("#B68B4C"), 1, 16));

        TextView heroEyebrow = new TextView(this);
        heroEyebrow.setText(tr("RECOMPILACIÓN ESTÁTICA NATIVA • ARM64", "STATIC NATIVE RECOMPILATION • ARM64", "RECOMPILAÇÃO ESTÁTICA NATIVA • ARM64"));
        heroEyebrow.setTextColor(Color.parseColor("#E5A93C"));
        heroEyebrow.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9);
        heroEyebrow.setTypeface(Typeface.DEFAULT_BOLD);
        heroEyebrow.setLetterSpacing(0.12f);
        heroCard.addView(heroEyebrow);

        TextView gameTitle = new TextView(this);
        gameTitle.setText("WAR OF THE MONSTERS");
        gameTitle.setTextColor(Color.WHITE);
        gameTitle.setTextSize(TypedValue.COMPLEX_UNIT_SP, 23);
        gameTitle.setTypeface(Typeface.SERIF, Typeface.BOLD);
        gameTitle.setLetterSpacing(0.04f);
        LinearLayout.LayoutParams gtLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        gtLp.topMargin = dp(4);
        gtLp.bottomMargin = dp(14);
        heroCard.addView(gameTitle, gtLp);

        LinearLayout launchBtn = new LinearLayout(this);
        launchBtn.setOrientation(LinearLayout.VERTICAL);
        launchBtn.setGravity(Gravity.CENTER);
        GradientDrawable playBg = new GradientDrawable(
                GradientDrawable.Orientation.LEFT_RIGHT,
                new int[]{Color.parseColor("#E84435"), Color.parseColor("#B52418")}
        );
        playBg.setCornerRadius(dp(14));
        playBg.setStroke(dp(2), Color.parseColor("#F5B698"));
        launchBtn.setBackground(playBg);
        launchBtn.setOnClickListener(v -> launchNativeGame());

        TextView launchBig = new TextView(this);
        launchBig.setText(tr("▶  JUGAR AHORA", "▶  PLAY NOW", "▶  JOGAR AGORA"));
        launchBig.setTextColor(Color.WHITE);
        launchBig.setTextSize(TypedValue.COMPLEX_UNIT_SP, 20);
        launchBig.setTypeface(Typeface.SERIF, Typeface.BOLD);
        launchBig.setGravity(Gravity.CENTER);
        launchBig.setLetterSpacing(0.05f);
        launchBtn.addView(launchBig);

        TextView launchSmall = new TextView(this);
        launchSmall.setText(tr("INICIAR MOTOR NATIVO CON CONFIGURACIÓN GUARDADA", "LAUNCH NATIVE ENGINE WITH SAVED PROFILE", "INICIAR MOTOR NATIVO COM PERFIL SALVO"));
        launchSmall.setTextColor(Color.parseColor("#FFE4DF"));
        launchSmall.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9);
        launchSmall.setTypeface(Typeface.DEFAULT_BOLD);
        launchSmall.setGravity(Gravity.CENTER);
        launchSmall.setLetterSpacing(0.10f);
        launchBtn.addView(launchSmall);

        launchBtnView = launchBtn;
        launchBigText = launchBig;
        launchSmallText = launchSmall;
        heroCard.addView(launchBtn, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(64)));

        restartGameBtn = new TextView(this);
        restartGameBtn.setText(tr("↻  REINICIAR PARTIDA DESDE CERO", "↻  RESTART MATCH FROM SCRATCH", "↻  REINICIAR PARTIDA DO ZERO"));
        restartGameBtn.setTextColor(Color.parseColor("#FFD2C8"));
        restartGameBtn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        restartGameBtn.setTypeface(Typeface.DEFAULT_BOLD);
        restartGameBtn.setGravity(Gravity.CENTER);
        restartGameBtn.setBackground(roundedBox(Color.parseColor("#3B1A16"), Color.parseColor("#D46A5E"), 1, 10));
        restartGameBtn.setOnClickListener(v -> restartNativeGame());
        restartGameBtn.setVisibility(View.GONE);
        LinearLayout.LayoutParams rstLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(36));
        rstLp.topMargin = dp(8);
        heroCard.addView(restartGameBtn, rstLp);

        LinearLayout paramCard = new LinearLayout(this);
        paramCard.setOrientation(LinearLayout.HORIZONTAL);
        paramCard.setGravity(Gravity.CENTER_VERTICAL);
        paramCard.setPadding(dp(12), dp(10), dp(12), dp(10));
        paramCard.setBackground(roundedBox(Color.parseColor("#241916"), Color.parseColor("#543A32"), 1, 12));
        LinearLayout.LayoutParams paramLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        paramLp.topMargin = dp(12);

        LinearLayout paramTextCol = new LinearLayout(this);
        paramTextCol.setOrientation(LinearLayout.VERTICAL);

        TextView paramHead = new TextView(this);
        paramHead.setText(tr("DISCO ISO ACTIVO", "ACTIVE DISC ISO", "DISCO ISO ATIVO"));
        paramHead.setTextColor(Color.parseColor("#D4A359"));
        paramHead.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9);
        paramHead.setTypeface(Typeface.DEFAULT_BOLD);
        paramHead.setLetterSpacing(0.10f);
        paramTextCol.addView(paramHead);

        isoInfoText = new TextView(this);
        isoInfoText.setText("War of the Monsters.iso");
        isoInfoText.setTextColor(Color.WHITE);
        isoInfoText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        isoInfoText.setTypeface(Typeface.DEFAULT_BOLD);
        paramTextCol.addView(isoInfoText);

        paramCard.addView(paramTextCol, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        TextView changeBtn = new TextView(this);
        changeBtn.setText(tr("CAMBIAR", "CHANGE", "TROCAR"));
        changeBtn.setTextColor(Color.WHITE);
        changeBtn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10);
        changeBtn.setTypeface(Typeface.DEFAULT_BOLD);
        changeBtn.setGravity(Gravity.CENTER);
        changeBtn.setPadding(dp(12), dp(7), dp(12), dp(7));
        changeBtn.setBackground(roundedBox(Color.parseColor("#3B2420"), Color.parseColor("#D4A359"), 1, 8));
        changeBtn.setOnClickListener(v -> openIsoPicker());
        paramCard.addView(changeBtn);

        heroCard.addView(paramCard, paramLp);
        leftCol.addView(heroCard);

        // Right Column: 3 One-Tap Performance Presets
        LinearLayout rightCol = new LinearLayout(this);
        rightCol.setOrientation(LinearLayout.VERTICAL);
        rightCol.setPadding(dp(16), dp(14), dp(16), dp(14));
        rightCol.setBackground(roundedBox(Color.parseColor("#D91A1210"), Color.parseColor("#543A32"), 1, 16));

        TextView profHdr = new TextView(this);
        profHdr.setText(tr("PERFILES DE RENDIMIENTO (1 TOQUE)", "1-TAP PERFORMANCE PROFILES", "PERFIS DE DESEMPENHO (1 TOQUE)"));
        profHdr.setTextColor(Color.parseColor("#E5A93C"));
        profHdr.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10);
        profHdr.setTypeface(Typeface.DEFAULT_BOLD);
        profHdr.setLetterSpacing(0.10f);
        LinearLayout.LayoutParams phLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        phLp.bottomMargin = dp(8);
        rightCol.addView(profHdr, phLp);

        presetCards = new LinearLayout[3];
        presetBadges = new TextView[3];
        String[] pTitles = {
                tr("⚡ Gama Media / Máx. FPS", "⚡ Mid-Range / Max FPS", "⚡ Intermediário / Máx. FPS"),
                tr("⚖️ Equilibrado (Recomendado)", "⚖️ Balanced (Recommended)", "⚖️ Equilibrado (Recomendado)"),
                tr("💎 Ultra Calidad (Gama Alta)", "💎 Ultra Quality (Flagship)", "💎 Ultra Qualidade (Topo de Linha)")
        };
        String[] pDescs = {
                tr("360p • 60 FPS • FX Opt. • Sin Sombras CPU — Ideal Snapdragon 7s/6xx", "360p • 60 FPS • Opt. FX • Shadows Off — Ideal Snapdragon 7s/6xx", "360p • 60 FPS • FX Otim. • Sem Sombras — Ideal Snapdragon 7s/6xx"),
                tr("540p • 60 FPS • FX Opt. • Sombras 30Hz — Fluido y Nítido", "540p • 60 FPS • Opt. FX • Shadows 30Hz — Smooth & Crisp", "540p • 60 FPS • FX Otim. • Sombras 30Hz — Fluido e Nítido"),
                tr("720p HD • 60 FPS • FX Completos • Aniso 4x — Snapdragon 8+ Gen 1+", "720p HD • 60 FPS • Full FX • Aniso 4x — Snapdragon 8+ Gen 1+", "720p HD • 60 FPS • FX Completos • Aniso 4x — Snapdragon 8+ Gen 1+")
        };
        for (int idx = 0; idx < 3; ++idx) {
            final int presetIdx = idx;
            LinearLayout card = new LinearLayout(this);
            card.setOrientation(LinearLayout.VERTICAL);
            card.setPadding(dp(12), dp(9), dp(12), dp(9));
            card.setOnClickListener(v -> applyPerformancePreset(presetIdx));

            LinearLayout topLine = new LinearLayout(this);
            topLine.setOrientation(LinearLayout.HORIZONTAL);
            topLine.setGravity(Gravity.CENTER_VERTICAL);

            TextView t = new TextView(this);
            t.setText(pTitles[idx]);
            t.setTextColor(Color.WHITE);
            t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
            t.setTypeface(Typeface.DEFAULT_BOLD);
            topLine.addView(t, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

            TextView b = new TextView(this);
            b.setText(tr("ACTIVO", "ACTIVE", "ATIVO"));
            b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9);
            b.setTypeface(Typeface.DEFAULT_BOLD);
            b.setPadding(dp(6), dp(2), dp(6), dp(2));
            topLine.addView(b);

            TextView d = new TextView(this);
            d.setText(pDescs[idx]);
            d.setTextColor(Color.parseColor("#C7BAB3"));
            d.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10);
            LinearLayout.LayoutParams dLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            dLp.topMargin = dp(2);

            card.addView(topLine);
            card.addView(d, dLp);

            LinearLayout.LayoutParams pcLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            if (idx < 2) pcLp.bottomMargin = dp(8);
            rightCol.addView(card, pcLp);

            presetCards[idx] = card;
            presetBadges[idx] = b;
        }

        LinearLayout.LayoutParams leftLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.08f);
        leftLp.rightMargin = dp(12);
        dash.addView(leftCol, leftLp);
        dash.addView(rightCol, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));

        centerFrame.addView(dash, new FrameLayout.LayoutParams(dashW, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
        outerScroll.addView(centerFrame);
        return outerScroll;
    }

    private void applyPerformancePreset(int idx) {
        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        SharedPreferences.Editor ed = prefs.edit();
        ed.putString(KEY_HZ, "60");
        ed.putString(KEY_INTERP, "0");
        ed.putString(KEY_GSTRUNC, "0");
        if (idx == 0) {
            ed.putString(KEY_RES, "360");
            ed.putString(KEY_SHADOWS, "0");
            ed.putString(KEY_FX_DENSITY, "0");
            ed.putString(KEY_TEXFILTER, "0");
        } else if (idx == 1) {
            ed.putString(KEY_RES, "540");
            ed.putString(KEY_SHADOWS, "1");
            ed.putString(KEY_FX_DENSITY, "0");
            ed.putString(KEY_TEXFILTER, "0");
        } else {
            ed.putString(KEY_RES, "720");
            ed.putString(KEY_SHADOWS, "1");
            ed.putString(KEY_FX_DENSITY, "1");
            ed.putString(KEY_TEXFILTER, "4");
        }
        ed.apply();

        // Rebuild Settings controls so segmented buttons reflect the newly chosen preset
        if (settingsCardView != null && contentContainer != null) {
            int vis = settingsCardView.getVisibility();
            contentContainer.removeView(settingsCardView);
            settingsCardView = buildSettingsCard();
            settingsCardView.setVisibility(vis);
            contentContainer.addView(settingsCardView);
        }
        updateHeaderAndPresets();
        Toast.makeText(this, tr("Perfil aplicado correctamente", "Profile applied", "Perfil aplicado"), Toast.LENGTH_SHORT).show();
    }

    private void updateHeaderAndPresets() {
        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        String res = prefs.getString(KEY_RES, "540");
        String hz = prefs.getString(KEY_HZ, "60");
        String fx = prefs.getString(KEY_FX_DENSITY, "0");
        String shadows = prefs.getString(KEY_SHADOWS, "1");
        String texFilter = prefs.getString(KEY_TEXFILTER, "0");

        if (activePresetChip != null) {
            String fxStr = "1".equals(fx) ? tr("FX Full", "FX Full", "FX Full") : tr("FX Opt.", "FX Opt.", "FX Otim.");
            activePresetChip.setText(res + "p • " + hz + " FPS • " + fxStr);
        }

        int matched = -1;
        if ("360".equals(res) && "0".equals(shadows) && "0".equals(fx)) {
            matched = 0;
        } else if ("540".equals(res) && "1".equals(shadows) && "0".equals(fx) && "0".equals(texFilter)) {
            matched = 1;
        } else if (("720".equals(res) || "1080".equals(res)) && "1".equals(shadows) && "1".equals(fx)) {
            matched = 2;
        }

        if (presetCards != null && presetBadges != null) {
            for (int i = 0; i < 3; ++i) {
                boolean active = (i == matched);
                if (presetCards[i] != null) {
                    presetCards[i].setBackground(roundedBox(
                            active ? Color.parseColor("#3B1C18") : Color.parseColor("#241916"),
                            active ? Color.parseColor("#E84435") : Color.parseColor("#4A3430"),
                            active ? 2 : 1, 12
                    ));
                }
                if (presetBadges[i] != null) {
                    presetBadges[i].setVisibility(active ? View.VISIBLE : View.INVISIBLE);
                    presetBadges[i].setTextColor(Color.WHITE);
                    presetBadges[i].setBackground(roundedBox(Color.parseColor("#E84435"), 0, 0, 6));
                }
            }
        }
    }

    // ---------------- Full Settings Card ----------------
    private View buildSettingsCard() {
        FrameLayout wrapper = new FrameLayout(this);

        int screenW = getResources().getDisplayMetrics().widthPixels;
        int panelW = Math.min(screenW - dp(36), dp(820));

        ScrollView scroll = new ScrollView(this);
        scroll.setVerticalScrollBarEnabled(true);
        FrameLayout.LayoutParams scrollLp = new FrameLayout.LayoutParams(
                panelW,
                ViewGroup.LayoutParams.MATCH_PARENT,
                Gravity.CENTER_HORIZONTAL
        );
        scrollLp.topMargin = dp(6);
        scrollLp.bottomMargin = dp(6);

        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(22), dp(16), dp(22), dp(20));
        card.setBackground(roundedBox(
                Color.parseColor("#E61A1210"),
                Color.parseColor("#D4A359"),
                1,
                16
        ));

        TextView header = new TextView(this);
        header.setText(tr("AJUSTES Y PERSONALIZACIÓN", "SETTINGS & CUSTOMIZATION", "AJUSTES E PERSONALIZAÇÃO"));
        header.setTextColor(Color.parseColor("#E5A93C"));
        header.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        header.setTypeface(Typeface.DEFAULT_BOLD);
        header.setLetterSpacing(0.12f);
        card.addView(header);

        // Section: Idioma y General
        addSectionHeader(card, tr("IDIOMA E INICIO", "LANGUAGE & STARTUP", "IDIOMA E INÍCIO"));
        addSegmentedOption(card, tr("Idioma (Launcher y HUD)", "Language (Launcher & HUD)", "Idioma (Launcher e HUD)"), KEY_LANG, "es",
                new String[]{"Español", "English", "Português-BR"},
                new String[]{"es", "en", "pt"});

        addSegmentedOption(card, tr("Saltar Launcher (vuelve con botón MENU arriba o Atrás)", "Skip Launcher (return via top MENU button or Back)", "Pular Launcher (volte pelo botão MENU no topo)"), KEY_SKIP_LAUNCHER, "0",
                new String[]{tr("Desactivado", "Off", "Desativado"), tr("Activado (Directo al Juego)", "On (Launch Directly)", "Ativado (Direto ao Jogo)")},
                new String[]{"0", "1"});

        // Section: Rendimiento y Gráficos
        addSectionHeader(card, tr("GRÁFICOS Y RENDIMIENTO", "GRAPHICS & PERFORMANCE", "GRÁFICOS E DESEMPENHO"));
        addSegmentedOption(card, tr("Resolución de Renderizado", "Render Resolution", "Resolução de Renderização"), KEY_RES, "540",
                new String[]{"360p", "448p (PS2)", "540p", "720p (HD)", "1080p (FHD)"},
                new String[]{"360", "448", "540", "720", "1080"});

        addSegmentedOption(card, tr("Tasa de Fotogramas", "Frame Rate", "Taxa de Quadros"), KEY_HZ, "60",
                new String[]{tr("60 FPS (Fluido)", "60 FPS (Smooth)", "60 FPS (Fluido)"), tr("30 FPS (Frío / Batería)", "30 FPS (Cool / Battery)", "30 FPS (Frio / Bateria)")},
                new String[]{"60", "30"});

        addSegmentedOption(card, tr("Contador de FPS en Pantalla", "On-Screen FPS Counter", "Contador de FPS na Tela"), KEY_SHOW_FPS, "0",
                new String[]{tr("Oculto", "Hidden", "Oculto"), tr("Visible (FPS)", "Visible (FPS)", "Visível (FPS)")},
                new String[]{"0", "1"});

        addSegmentedOption(card, tr("Partículas y Explosiones (FPS Boost)", "Particles & Explosions Density", "Partículas e Explosões (FPS Boost)"), KEY_FX_DENSITY, "0",
                new String[]{tr("Optimizado (Recomendado)", "Optimized (Recommended)", "Otimizado (Recomendado)"), tr("Completo PS2", "Full PS2", "Completo PS2")},
                new String[]{"0", "1"});

        addSegmentedOption(card, tr("Sombras Dinámicas (CPU)", "Dynamic Shadows (CPU)", "Sombras Dinâmicas (CPU)"), KEY_SHADOWS, "1",
                new String[]{tr("Rápidas 64p / 30Hz (Recom.)", "Fast 64p / 30Hz (Recom.)", "Rápidas 64p / 30Hz (Recom.)"), tr("Desactivadas (Máx FPS)", "Off (Max FPS)", "Desativadas (Máx FPS)")},
                new String[]{"1", "0"});

        addSegmentedOption(card, tr("Interpolación de Fotogramas", "Frame Interpolation", "Interpolação de Quadros"), KEY_INTERP, "0",
                new String[]{tr("Desactivada (Sin Lag)", "Off (Low Latency)", "Desativada (Sem Lag)"), tr("Activada (Suavizado)", "On (Smooth)", "Ativada (Suave)")},
                new String[]{"0", "1"});

        addSegmentedOption(card, tr("Truncado de Vértices GS", "GS Vertex Truncation", "Truncamento de Vértices GS"), KEY_GSTRUNC, "0",
                new String[]{tr("Optimizado (Recomendado)", "Optimized (Recommended)", "Otimizado (Recomendado)"), tr("Rígido (PS2 Exacto)", "Strict (PS2 Exact)", "Rígido (PS2 Exato)")},
                new String[]{"0", "1"});

        addSegmentedOption(card, tr("Filtro y Nitidez de Texturas", "Texture Filtering", "Filtro de Texturas"), KEY_TEXFILTER, "0",
                new String[]{"Bilinear", "Trilinear", "Aniso 4x", "Aniso 8x"},
                new String[]{"0", "1", "4", "8"});

        // Section: Controles y HUD Táctil
        addSectionHeader(card, tr("CÁMARA, CONTROLES Y HUD", "CAMERA, CONTROLS & HUD", "CÂMERA, CONTROLES E HUD"));
        addSegmentedOption(card, tr("Modo de Cámara", "Camera Style", "Estilo de Câmera"), KEY_CAMERA, "1",
                new String[]{tr("Orbital Suave (Moderna)", "Smooth Orbital (Modern)", "Orbital Suave (Moderna)"), tr("Clásica PS2", "Classic PS2", "Clássica PS2")},
                new String[]{"1", "0"});

        addSegmentedOption(card, tr("Giro Táctil de Cámara (Zona Central)", "Touch Camera Swipe (Center Zone)", "Giro Tátil da Câmera (Zona Central)"), KEY_TOUCH_CAM, "1",
                new String[]{tr("Zona Central Segura", "Safe Center Zone", "Zona Central Segura"), tr("Desactivado", "Off", "Desativado")},
                new String[]{"1", "0"});

        addSensitivitySlider(card);

        addSegmentedOption(card, tr("Modo de Fijar Objetivo (Lock-On)", "Target Lock-On Mode", "Modo de Travar Alvo (Lock-On)"), KEY_LOCKTOGGLE, "1",
                new String[]{tr("Moderno (Toque R1 / L1 Escudo)", "Modern (Tap R1 / L1 Block)", "Moderno (Toque R1 / L1 Defesa)"), tr("Clásico (Mantener L1+R1)", "Classic (Hold L1+R1)", "Clássico (Segurar L1+R1)")},
                new String[]{"1", "0"});

        addSegmentedOption(card, tr("HUD Táctil en Pantalla", "On-Screen Touch HUD", "HUD Tátil na Tela"), KEY_HUD_SHOW, "1",
                new String[]{tr("Mostrar Controles", "Show Controls", "Mostrar Controles"), tr("Ocultar (Para Mando BT)", "Hide (For Gamepad)", "Ocultar (Para Controle)")},
                new String[]{"1", "0"});

        addSegmentedOption(card, tr("Tamaño de Botones Táctiles", "Touch Button Size", "Tamanho dos Botões Táteis"), KEY_HUD_SCALE, "1.0",
                new String[]{tr("85% (Pequeño)", "85% (Small)", "85% (Pequeno)"), tr("100% (Normal)", "100% (Normal)", "100% (Normal)"), tr("120% (Grande)", "120% (Large)", "120% (Grande)")},
                new String[]{"0.85", "1.0", "1.2"});

        addSegmentedOption(card, tr("Opacidad de Botones Táctiles", "Touch Button Opacity", "Opacidade dos Botões Táteis"), KEY_HUD_OPACITY, "0.85",
                new String[]{tr("40% (Sutil)", "40% (Subtle)", "40% (Sutil)"), tr("70% (Medio)", "70% (Medium)", "70% (Médio)"), tr("85% (Normal)", "85% (Normal)", "85% (Normal)"), tr("100% (Sólido)", "100% (Solid)", "100% (Sólido)")},
                new String[]{"0.40", "0.70", "0.85", "1.00"});

        // Section: Cinemáticas y Audio
        addSectionHeader(card, tr("CINEMÁTICAS Y AUDIO", "CINEMATICS & AUDIO", "CINEMÁTICAS E ÁUDIO"));
        addSegmentedOption(card, tr("Cinemáticas de Historia (.PSS FMV)", "Story Cutscenes (.PSS FMV)", "Cinemáticas de História (.PSS FMV)"), KEY_FMV, "1",
                new String[]{tr("Reproducir Todas", "Play All", "Reproduzir Todas"), tr("Omitir Automáticamente", "Skip Automatically", "Pular Automaticamente")},
                new String[]{"1", "0"});

        addSegmentedOption(card, tr("Narrador de Combate", "Battle Announcer", "Narrador de Combate"), KEY_ANNOUNCER, "2",
                new String[]{tr("Con Rugidos de Monstruo", "Monster Roars", "Rugidos de Monstro"), tr("Voz Clásica", "Classic Voice", "Voz Clássica"), tr("Silencio", "Mute", "Silêncio")},
                new String[]{"2", "1", "0"});

        addSegmentedOption(card, tr("Barras de Vida Enemigas", "Enemy Health Bars", "Barras de Vida Inimigas"), KEY_ENEMYBARS, "1",
                new String[]{tr("Siempre Visibles", "Always Visible", "Sempre Visíveis"), tr("Solo al Fijar", "Lock-On Only", "Apenas ao Travar")},
                new String[]{"1", "0"});

        // Section: Mods y Desbloqueos (opcional, reversible y sin alterar el save)
        addSectionHeader(card, tr("MODS Y DESBLOQUEOS (OPCIONAL)", "MODS & UNLOCKS (OPTIONAL)", "MODS E DESBLOQUEIOS (OPCIONAL)"));
        addSegmentedOption(card, tr("Desbloquear Todo (Monstruos, Trajes y Mapas)", "Unlock Everything (Monsters, Skins & Maps)", "Desbloquear Tudo (Monstros, Trajes e Mapas)"), KEY_UNLOCK_ALL, "0",
                new String[]{tr("Normal (Progreso Propio)", "Normal (Own Progress)", "Normal (Progresso Próprio)"), tr("Todo Desbloqueado (100%)", "Unlock All (100%)", "Tudo Desbloqueado (100%)")},
                new String[]{"0", "1"});
        TextView unlockHint = new TextView(this);
        unlockHint.setText(tr(
                "Opcional: libera a Raptros, Zorgulon, Mecha Sweet Tooth, todos los trajes, escenarios y minijuegos al instante sin sobrescribir tu progreso guardado.",
                "Optional: instantly unlocks Raptros, Zorgulon, Mecha Sweet Tooth, all skins, stages & minigames without overwriting your saved progress.",
                "Opcional: libera Raptros, Zorgulon, Mecha Sweet Tooth, todos os trajes, fases e minigames na hora sem sobrescrever seu progresso salvo."));
        unlockHint.setTextColor(Color.parseColor("#BBA99C"));
        unlockHint.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10);
        LinearLayout.LayoutParams uhLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        uhLp.topMargin = dp(2);
        uhLp.bottomMargin = dp(4);
        card.addView(unlockHint, uhLp);

        // Section: Mantenimiento
        addSectionHeader(card, tr("ACCIONES RÁPIDAS", "QUICK ACTIONS", "AÇÕES RÁPIDAS"));
        LinearLayout actionsRow = new LinearLayout(this);
        actionsRow.setOrientation(LinearLayout.HORIZONTAL);
        actionsRow.setPadding(0, dp(6), 0, dp(6));

        TextView resetBtn = new TextView(this);
        resetBtn.setText(tr("RESTABLECER AJUSTES", "RESET SETTINGS", "REDEFINIR AJUSTES"));
        resetBtn.setTextColor(Color.WHITE);
        resetBtn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        resetBtn.setTypeface(Typeface.DEFAULT_BOLD);
        resetBtn.setGravity(Gravity.CENTER);
        resetBtn.setPadding(dp(16), dp(10), dp(16), dp(10));
        resetBtn.setBackground(roundedBox(Color.parseColor("#3B2420"), Color.parseColor("#D4A359"), 1, 10));
        resetBtn.setOnClickListener(v -> {
            SharedPreferences.Editor ed = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE).edit();
            ed.remove(KEY_LANG).remove(KEY_RES).remove(KEY_HZ).remove(KEY_INTERP).remove(KEY_GSTRUNC).remove(KEY_TEXFILTER)
              .remove(KEY_SHADOWS).remove(KEY_SHOW_FPS).remove(KEY_FX_DENSITY).remove(KEY_CAMERA).remove(KEY_TOUCH_CAM)
              .remove(KEY_TOUCH_CAM_SENS).remove(KEY_SKIP_LAUNCHER).remove(KEY_LOCKTOGGLE).remove(KEY_HUD_SHOW).remove(KEY_HUD_SCALE)
              .remove(KEY_HUD_OPACITY).remove(KEY_FMV).remove(KEY_ANNOUNCER).remove(KEY_ENEMYBARS).remove(KEY_UNLOCK_ALL).apply();
            Toast.makeText(this, tr("Ajustes restablecidos.", "Settings reset to defaults.", "Ajustes redefinidos."), Toast.LENGTH_SHORT).show();
            recreate();
        });
        actionsRow.addView(resetBtn);

        TextView exportLogBtn = new TextView(this);
        exportLogBtn.setText(tr("EXPORTAR LOGS (.LOG)", "EXPORT LOGS (.LOG)", "EXPORTAR LOGS (.LOG)"));
        exportLogBtn.setTextColor(Color.WHITE);
        exportLogBtn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        exportLogBtn.setTypeface(Typeface.DEFAULT_BOLD);
        exportLogBtn.setGravity(Gravity.CENTER);
        exportLogBtn.setPadding(dp(16), dp(10), dp(16), dp(10));
        exportLogBtn.setBackground(roundedBox(Color.parseColor("#24323B"), Color.parseColor("#6BB8E8"), 1, 10));
        exportLogBtn.setOnClickListener(v -> {
            Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("text/plain");
            intent.putExtra(Intent.EXTRA_TITLE, "wotm_android_log.txt");
            startActivityForResult(intent, REQ_EXPORT_LOG);
        });
        LinearLayout.LayoutParams logLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        logLp.leftMargin = dp(10);
        actionsRow.addView(exportLogBtn, logLp);

        card.addView(actionsRow);

        scroll.addView(card, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        wrapper.addView(scroll, scrollLp);
        return wrapper;
    }

    private void addSectionHeader(LinearLayout parent, String title) {
        TextView tv = new TextView(this);
        tv.setText(title);
        tv.setTextColor(Color.parseColor("#E5A93C"));
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        tv.setTypeface(Typeface.DEFAULT_BOLD);
        tv.setLetterSpacing(0.08f);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(16);
        lp.bottomMargin = dp(6);
        parent.addView(tv, lp);
    }

    private void addSegmentedOption(LinearLayout parent, String label, String prefKey, String defVal,
                                   String[] displayLabels, String[] values) {
        TextView l = new TextView(this);
        l.setText(label);
        l.setTextColor(Color.parseColor("#E0D6D0"));
        l.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        l.setTypeface(Typeface.DEFAULT_BOLD);
        LinearLayout.LayoutParams lLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lLp.topMargin = dp(6);
        parent.addView(l, lLp);

        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        String currentVal = prefs.getString(prefKey, defVal);

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setPadding(0, dp(4), 0, dp(4));

        List<TextView> btnList = new ArrayList<>();
        for (int i = 0; i < values.length; ++i) {
            final String val = values[i];
            TextView btn = new TextView(this);
            btn.setText(displayLabels[i]);
            btn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10);
            btn.setTypeface(Typeface.DEFAULT_BOLD);
            btn.setGravity(Gravity.CENTER);
            btn.setPadding(dp(8), dp(6), dp(8), dp(6));

            boolean selected = val.equals(currentVal);
            btn.setBackground(roundedBox(
                    selected ? Color.parseColor("#E84435") : Color.parseColor("#2C1D1A"),
                    selected ? Color.parseColor("#F59B8E") : Color.parseColor("#4A3430"),
                    1, 8
            ));
            btn.setTextColor(selected ? Color.WHITE : Color.parseColor("#CFC3BD"));

            btn.setOnClickListener(v -> {
                prefs.edit().putString(prefKey, val).apply();
                if (KEY_LANG.equals(prefKey)) {
                    recreate();
                    return;
                }
                updateHeaderAndPresets();
                for (int j = 0; j < values.length; ++j) {
                    boolean isSel = values[j].equals(val);
                    TextView b = btnList.get(j);
                    b.setBackground(roundedBox(
                            isSel ? Color.parseColor("#E84435") : Color.parseColor("#2C1D1A"),
                            isSel ? Color.parseColor("#F59B8E") : Color.parseColor("#4A3430"),
                            1, 8
                    ));
                    b.setTextColor(isSel ? Color.WHITE : Color.parseColor("#CFC3BD"));
                }
            });

            LinearLayout.LayoutParams btnLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
            btnLp.rightMargin = (i < values.length - 1) ? dp(4) : 0;
            row.addView(btn, btnLp);
            btnList.add(btn);
        }
        parent.addView(row);
    }

    private void addSensitivitySlider(LinearLayout parent) {
        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        float initial = 1.5f;
        try {
            initial = Float.parseFloat(prefs.getString(KEY_TOUCH_CAM_SENS, "1.5"));
        } catch (Exception ignored) {
        }
        if (initial < 0.3f) initial = 0.3f;
        if (initial > 4.0f) initial = 4.0f;

        LinearLayout headerRow = new LinearLayout(this);
        headerRow.setOrientation(LinearLayout.HORIZONTAL);
        headerRow.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams hLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        hLp.topMargin = dp(8);
        parent.addView(headerRow, hLp);

        TextView labelTv = new TextView(this);
        labelTv.setText(tr("Sensibilidad de Cámara Táctil", "Touch Camera Sensitivity", "Sensibilidade da Câmera Tátil"));
        labelTv.setTextColor(Color.parseColor("#E0D6D0"));
        labelTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        labelTv.setTypeface(Typeface.DEFAULT_BOLD);
        headerRow.addView(labelTv, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        TextView valChip = new TextView(this);
        valChip.setTextColor(Color.parseColor("#FFE299"));
        valChip.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        valChip.setTypeface(Typeface.DEFAULT_BOLD);
        valChip.setPadding(dp(10), dp(3), dp(10), dp(3));
        valChip.setBackground(roundedBox(Color.parseColor("#3B2418"), Color.parseColor("#D4A359"), 1, 8));
        headerRow.addView(valChip);

        final int initProg = Math.max(0, Math.min(37, Math.round((initial - 0.3f) * 10.0f)));
        Runnable updateChip = () -> {
            float cur = 1.5f;
            try {
                cur = Float.parseFloat(prefs.getString(KEY_TOUCH_CAM_SENS, "1.5"));
            } catch (Exception ignored) {
            }
            String formatted = String.format(Locale.US, "%.1fx", cur);
            if (Math.abs(cur - 1.5f) < 0.05f) {
                valChip.setText(formatted + " (" + tr("Recom.", "Recom.", "Recom.") + ")");
            } else {
                valChip.setText(formatted);
            }
        };
        updateChip.run();

        LinearLayout sliderBox = new LinearLayout(this);
        sliderBox.setOrientation(LinearLayout.VERTICAL);
        sliderBox.setPadding(dp(10), dp(6), dp(10), dp(6));
        sliderBox.setBackground(roundedBox(Color.parseColor("#241715"), Color.parseColor("#4A3430"), 1, 8));
        LinearLayout.LayoutParams boxLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        boxLp.topMargin = dp(4);
        boxLp.bottomMargin = dp(4);
        parent.addView(sliderBox, boxLp);

        SeekBar seekBar = new SeekBar(this);
        seekBar.setMax(37); // 0.3x .. 4.0x in 0.1x steps
        seekBar.setProgress(initProg);
        seekBar.setProgressTintList(ColorStateList.valueOf(Color.parseColor("#E84435")));
        seekBar.setThumbTintList(ColorStateList.valueOf(Color.parseColor("#E5A93C")));
        seekBar.setProgressBackgroundTintList(ColorStateList.valueOf(Color.parseColor("#5C433E")));
        seekBar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override
            public void onProgressChanged(SeekBar sb, int progress, boolean fromUser) {
                float val = 0.3f + (progress * 0.1f);
                String strVal = String.format(Locale.US, "%.1f", val);
                prefs.edit().putString(KEY_TOUCH_CAM_SENS, strVal).apply();
                updateChip.run();
            }

            @Override
            public void onStartTrackingTouch(SeekBar sb) { }

            @Override
            public void onStopTrackingTouch(SeekBar sb) { }
        });
        sliderBox.addView(seekBar, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout ticksRow = new LinearLayout(this);
        ticksRow.setOrientation(LinearLayout.HORIZONTAL);
        ticksRow.setPadding(dp(4), dp(2), dp(4), 0);
        TextView minTv = new TextView(this);
        minTv.setText(tr("0.3x (Lenta)", "0.3x (Slow)", "0.3x (Lenta)"));
        minTv.setTextColor(Color.parseColor("#A89890"));
        minTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9);
        ticksRow.addView(minTv, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        TextView midTv = new TextView(this);
        midTv.setText("1.5x");
        midTv.setGravity(Gravity.CENTER);
        midTv.setTextColor(Color.parseColor("#D4A359"));
        midTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9);
        ticksRow.addView(midTv, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        TextView maxTv = new TextView(this);
        maxTv.setText(tr("4.0x (Rápida)", "4.0x (Fast)", "4.0x (Rápida)"));
        maxTv.setGravity(Gravity.END);
        maxTv.setTextColor(Color.parseColor("#A89890"));
        maxTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9);
        ticksRow.addView(maxTv, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        sliderBox.addView(ticksRow, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
    }

    private View buildAboutCard() {
        FrameLayout wrapper = new FrameLayout(this);
        int screenW = getResources().getDisplayMetrics().widthPixels;
        int panelW = Math.min(screenW - dp(40), dp(740));

        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(24), dp(20), dp(24), dp(20));
        card.setBackground(roundedBox(
                Color.parseColor("#E61A1210"),
                Color.parseColor("#D4A359"),
                1,
                16
        ));
        FrameLayout.LayoutParams cardLp = new FrameLayout.LayoutParams(
                panelW,
                ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.CENTER
        );

        TextView h = new TextView(this);
        h.setText(tr("ACERCA DEL PORT NATIVO", "ABOUT THIS NATIVE PORT", "SOBRE O PORT NATIVO"));
        h.setTextColor(Color.parseColor("#E5A93C"));
        h.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        h.setTypeface(Typeface.DEFAULT_BOLD);
        h.setLetterSpacing(0.12f);
        card.addView(h);

        TextView t = new TextView(this);
        t.setText(tr("War of the Monsters — Port Nativo v1.3.0", "War of the Monsters — Native Port v1.3.0", "War of the Monsters — Port Nativo v1.3.0"));
        t.setTextColor(Color.WHITE);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        LinearLayout.LayoutParams tLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
        );
        tLp.topMargin = dp(6);
        card.addView(t, tLp);

        TextView body = new TextView(this);
        body.setText(tr(
                "• HUD Atómico Minimalista v1.3: Botones rediseñados con siluetas e íconos temáticos de Kaiju (garras, impacto, agarre, escudo Aegis y símbolos PS reales).\n" +
                "• Botón ULTI Unificado: Un solo núcleo radiactivo — presiona y desliza izquierda (ESPECIAL) o derecha (RUGIDO), o tócalo para desplegar ambos.\n" +
                "• Mods y Desbloqueo Opcional: Activa o desactiva 'Desbloquear Todo' desde Ajustes en cualquier momento sin sobrescribir tu progreso real.\n" +
                "• Cámara Orbital + Slider: Control deslizante preciso (0.3x – 4.0x) de sensibilidad táctil y fijado R1 prioritario.\n" +
                "• Motor AOT ARM64: Compilación estática nativa con batching GPU VtxStream, JobPool multi-hilo, FMVs MPEG-2 (.PSS) y mandos Bluetooth/USB.",
                "• Minimalist Atomic HUD v1.3: Redesigned buttons with Kaiju-themed silhouettes & icons (claws, smash, grab, Aegis shield & real PS shape badges).\n" +
                "• Unified ULTI Selector: Single radioactive core — press & slide left (SPECIAL) or right (ROAR), or tap to expand both wings.\n" +
                "• Optional Unlock All Mod: Toggle 100% unlocks (Raptros, Zorgulon, Mecha Sweet Tooth, all skins & stages) anytime without overwriting your save.\n" +
                "• Orbital Camera + Slider: Smooth sensitivity slider (0.3x – 4.0x) for touch swipe camera plus reliable R1 lock-on.\n" +
                "• ARM64 AOT Engine: Static native recompilation with GPU VtxStream batching, multi-thread JobPool, MPEG-2 (.PSS) FMVs & Bluetooth/USB gamepads.",
                "• HUD Atômico Minimalista v1.3: Botões redesenhados com silhuetas e ícones temáticos de Kaiju (garras, impacto, agarrão, escudo Aegis e símbolos PS reais).\n" +
                "• Botão ULTI Unificado: Um único núcleo radioativo — pressione e deslize à esquerda (ESPECIAL) ou direita (RUGIDO), ou toque para abrir ambos.\n" +
                "• Mod de Desbloqueio Opcional: Ative ou desative 'Desbloquear Tudo' nos Ajustes a qualquer momento sem sobrescrever seu progresso salvo.\n" +
                "• Câmera Orbital + Slider: Controle deslizante preciso (0.3x – 4.0x) de sensibilidade tátil e trava de alvo R1.\n" +
                "• Motor AOT ARM64: Recompilação estática nativa com batching GPU VtxStream, JobPool multi-thread, FMVs MPEG-2 (.PSS) e controles Bluetooth/USB."));
        body.setTextColor(Color.parseColor("#D6CBC5"));
        body.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        LinearLayout.LayoutParams bLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
        );
        bLp.topMargin = dp(10);
        card.addView(body, bLp);

        wrapper.addView(card, cardLp);
        return wrapper;
    }

    private boolean isConfiguredAndValid() {
        ensureBundledRuntimeAssets();
        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        String isoPath = prefs.getString(KEY_ISO_PATH, null);
        File elfFile = new File(getFilesDir(), "SCUS_971.97");
        if (isoPath == null || !elfFile.exists() || elfFile.length() != EXPECTED_ELF_SIZE) {
            return false;
        }
        File isoFile = new File(isoPath);
        return isoFile.exists() && isoFile.canRead() && isoFile.length() > 64 * 1024L;
    }

    private void refreshState() {
        updateHeaderAndPresets();
        // Tab indicator styling
        navHomeBtn.setBackground(activeTab == TAB_HOME ? roundedBox(Color.parseColor("#E84435"), 0, 0, 24) : null);
        navHomeBtn.setTextColor(activeTab == TAB_HOME ? Color.WHITE : Color.parseColor("#BFB3AD"));

        navSettingsBtn.setBackground(activeTab == TAB_SETTINGS ? roundedBox(Color.parseColor("#E84435"), 0, 0, 24) : null);
        navSettingsBtn.setTextColor(activeTab == TAB_SETTINGS ? Color.WHITE : Color.parseColor("#BFB3AD"));

        navAboutBtn.setBackground(activeTab == TAB_ABOUT ? roundedBox(Color.parseColor("#E84435"), 0, 0, 24) : null);
        navAboutBtn.setTextColor(activeTab == TAB_ABOUT ? Color.WHITE : Color.parseColor("#BFB3AD"));

        if (activeTab == TAB_SETTINGS) {
            setupCardView.setVisibility(View.GONE);
            launchScreenView.setVisibility(View.GONE);
            aboutCardView.setVisibility(View.GONE);
            settingsCardView.setVisibility(View.VISIBLE);
            return;
        }

        if (activeTab == TAB_ABOUT) {
            setupCardView.setVisibility(View.GONE);
            launchScreenView.setVisibility(View.GONE);
            settingsCardView.setVisibility(View.GONE);
            aboutCardView.setVisibility(View.VISIBLE);
            return;
        }

        // TAB_HOME
        settingsCardView.setVisibility(View.GONE);
        aboutCardView.setVisibility(View.GONE);

        if (isConfiguredAndValid() && !isImporting) {
            SharedPreferences prefs = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
            String isoName = prefs.getString(KEY_ISO_NAME, "War of the Monsters.iso");
            long isoSize = prefs.getLong(KEY_ISO_SIZE, 0L);
            String discId = prefs.getString(KEY_DISC_ID, "SCUS_971.97");
            double mb = isoSize / (1024.0 * 1024.0);
            isoInfoText.setText(String.format(Locale.US, "%s (%.0f MB) • %s %s", isoName, mb, discId, tr("Listo", "Ready", "Pronto")));

            boolean running = isGameSessionRunning();
            if (launchBtnView != null && launchBigText != null && launchSmallText != null) {
                GradientDrawable bg = new GradientDrawable(
                        GradientDrawable.Orientation.LEFT_RIGHT,
                        running
                                ? new int[]{Color.parseColor("#1D8449"), Color.parseColor("#11522D")}
                                : new int[]{Color.parseColor("#E84435"), Color.parseColor("#B52418")}
                );
                bg.setCornerRadius(dp(14));
                bg.setStroke(dp(2), Color.parseColor(running ? "#7FE8AB" : "#F5B698"));
                launchBtnView.setBackground(bg);
                launchBigText.setText(running
                        ? tr("▶  REANUDAR PARTIDA", "▶  RESUME MATCH", "▶  RETOMAR PARTIDA")
                        : tr("▶  JUGAR AHORA", "▶  PLAY NOW", "▶  JOGAR AGORA"));
                launchSmallText.setText(running
                        ? tr("PARTIDA EN PAUSA — CONTINÚA DONDE QUEDASTE CON LOS AJUSTES NUEVOS", "PAUSED SESSION — CONTINUE RIGHT WHERE YOU LEFT OFF", "PARTIDA EM PAUSA — CONTINUE DE ONDE PAROU")
                        : tr("INICIAR MOTOR NATIVO CON CONFIGURACIÓN GUARDADA", "LAUNCH NATIVE ENGINE WITH SAVED PROFILE", "INICIAR MOTOR NATIVO COM PERFIL SALVO"));
            }
            if (restartGameBtn != null) {
                restartGameBtn.setVisibility(running ? View.VISIBLE : View.GONE);
            }

            setupCardView.setVisibility(View.GONE);
            launchScreenView.setVisibility(View.VISIBLE);
        } else {
            launchScreenView.setVisibility(View.GONE);
            setupCardView.setVisibility(View.VISIBLE);
        }
    }

    private void openIsoPicker() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{
                "application/octet-stream",
                "application/x-iso9660-image",
                "application/zip",
                "*/*"
        });
        startActivityForResult(intent, REQ_PICK_ISO);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_PICK_ISO && resultCode == RESULT_OK && data != null) {
            Uri uri = data.getData();
            if (uri != null) {
                try {
                    getContentResolver().takePersistableUriPermission(
                            uri,
                            Intent.FLAG_GRANT_READ_URI_PERMISSION
                    );
                } catch (Exception ignored) {
                }
                importAndVerifyIso(uri);
            }
        } else if (requestCode == REQ_EXPORT_LOG && resultCode == RESULT_OK && data != null) {
            Uri uri = data.getData();
            if (uri != null) {
                exportLogsToUri(uri);
            }
        }
    }

    private void exportLogsToUri(Uri uri) {
        new Thread(() -> {
            try (java.io.OutputStream os = getContentResolver().openOutputStream(uri)) {
                if (os == null) throw new Exception("Cannot open output stream");
                StringBuilder sb = new StringBuilder();
                SharedPreferences p = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
                sb.append("=== War of the Monsters Native Android v1.3.0 Diagnostic Log ===\n");
                sb.append("Device: ").append(android.os.Build.MANUFACTURER).append(" ").append(android.os.Build.MODEL)
                  .append(" (").append(android.os.Build.HARDWARE).append(")\n");
                sb.append("Android: ").append(android.os.Build.VERSION.RELEASE)
                  .append(" (API ").append(android.os.Build.VERSION.SDK_INT).append(")\n");
                sb.append("Settings: res=").append(p.getString(KEY_RES, "540"))
                  .append(" hz=").append(p.getString(KEY_HZ, "60"))
                  .append(" fxDensity=").append(p.getString(KEY_FX_DENSITY, "0"))
                  .append(" shadows=").append(p.getString(KEY_SHADOWS, "1"))
                  .append(" interp=").append(p.getString(KEY_INTERP, "0"))
                  .append(" camera=").append(p.getString(KEY_CAMERA, "1"))
                  .append(" touchCam=").append(p.getString(KEY_TOUCH_CAM, "1"))
                  .append(" touchCamSens=").append(p.getString(KEY_TOUCH_CAM_SENS, "1.5"))
                  .append(" texFilter=").append(p.getString(KEY_TEXFILTER, "0"))
                  .append(" unlockAll=").append(p.getString(KEY_UNLOCK_ALL, "0"))
                  .append(" lang=").append(p.getString(KEY_LANG, "es")).append("\n\n");
                sb.append("=== logcat (last 600 lines) ===\n");
                try {
                    Process proc = Runtime.getRuntime().exec(new String[]{"logcat", "-d", "-t", "600", "-v", "time"});
                    try (java.io.BufferedReader br = new java.io.BufferedReader(
                            new java.io.InputStreamReader(proc.getInputStream(), StandardCharsets.UTF_8))) {
                        String line;
                        while ((line = br.readLine()) != null) {
                            sb.append(line).append('\n');
                        }
                    }
                    proc.waitFor();
                } catch (Exception le) {
                    sb.append("logcat error: ").append(le.getMessage()).append('\n');
                }
                os.write(sb.toString().getBytes(StandardCharsets.UTF_8));
                os.flush();
                runOnUiThread(() -> Toast.makeText(this,
                        tr("Log exportado correctamente.", "Log exported successfully.", "Log exportado com sucesso."),
                        Toast.LENGTH_SHORT).show());
            } catch (Exception e) {
                runOnUiThread(() -> Toast.makeText(this, "Export error: " + e.getMessage(), Toast.LENGTH_LONG).show());
            }
        }).start();
    }

    private String queryDisplayName(Uri uri) {
        String name = null;
        try (Cursor cursor = getContentResolver().query(uri, null, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (idx >= 0) {
                    name = cursor.getString(idx);
                }
            }
        } catch (Exception ignored) {
        }
        if (name == null || name.isEmpty()) {
            name = uri.getLastPathSegment();
        }
        return name != null ? name : "WarOfTheMonsters.iso";
    }

    private long queryFileSize(Uri uri) {
        long sz = -1;
        try (Cursor cursor = getContentResolver().query(uri, null, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int idx = cursor.getColumnIndex(OpenableColumns.SIZE);
                if (idx >= 0) {
                    sz = cursor.getLong(idx);
                }
            }
        } catch (Exception ignored) {
        }
        return sz;
    }

    private void updateProgressUi(final String text, final int pct) {
        runOnUiThread(() -> {
            setupStatusText.setText(text);
            if (pct >= 0) {
                setupProgressBar.setIndeterminate(false);
                setupProgressBar.setProgress(pct);
            } else {
                setupProgressBar.setIndeterminate(true);
            }
        });
    }

    private void importAndVerifyIso(final Uri uri) {
        isImporting = true;
        activeTab = TAB_HOME;
        refreshState();
        setupProgressBar.setVisibility(View.VISIBLE);
        setupProgressBar.setProgress(0);
        setupStatusText.setTextColor(Color.parseColor("#CFC3BD"));
        chooseIsoBtn.setEnabled(false);
        chooseIsoBtn.setText("MONTANDO ISO...");

        final String displayName = queryDisplayName(uri);
        final long expectedSize = queryFileSize(uri);

        new Thread(() -> {
            try {
                ensureBundledRuntimeAssets();

                File extDir = getExternalFilesDir(null);
                if (extDir == null) {
                    extDir = getFilesDir();
                }
                if (!extDir.exists()) {
                    extDir.mkdirs();
                }
                File destIso = new File(extDir, "WarOfTheMonsters.iso");

                byte[] header = new byte[64];
                int headerRead = 0;
                try (InputStream probe = getContentResolver().openInputStream(uri)) {
                    if (probe == null) {
                        throw new Exception("No se pudo abrir el archivo seleccionado.");
                    }
                    while (headerRead < header.length) {
                        int r = probe.read(header, headerRead, header.length - headerRead);
                        if (r <= 0) break;
                        headerRead += r;
                    }
                }

                if (headerRead < 16) {
                    throw new Exception("El archivo seleccionado está vacío (" + displayName + ").");
                }

                if ((header[0] & 0xFF) == 0x37 && (header[1] & 0xFF) == 0x7A && (header[2] & 0xFF) == 0xBC && (header[3] & 0xFF) == 0xAF) {
                    throw new Exception("El archivo '" + displayName + "' está en formato .7z. Descomprímelo primero (por ejemplo con ZArchiver) para obtener el archivo .iso.");
                }
                if (header[0] == 'R' && header[1] == 'a' && header[2] == 'r' && header[3] == '!') {
                    throw new Exception("El archivo '" + displayName + "' está en formato .rar. Descomprímelo primero para obtener el archivo .iso.");
                }
                if (header[0] == 'M' && header[1] == 'C' && header[2] == 'o' && header[3] == 'm' && header[4] == 'p' && header[5] == 'r' && header[6] == 'H' && header[7] == 'D') {
                    throw new Exception("El archivo '" + displayName + "' está en formato .chd. Se requiere la imagen .iso sin comprimir.");
                }

                boolean isZip = (header[0] == 'P' && header[1] == 'K' && header[2] == 3 && header[3] == 4);
                boolean isCso = (header[0] == 'C' && header[1] == 'I' && header[2] == 'S' && header[3] == 'O');
                boolean isRawBin = ((header[0] & 0xFF) == 0x00 && (header[1] & 0xFF) == 0xFF && (header[2] & 0xFF) == 0xFF
                        && (header[3] & 0xFF) == 0xFF && (header[4] & 0xFF) == 0xFF && (header[5] & 0xFF) == 0xFF
                        && (header[6] & 0xFF) == 0xFF && (header[7] & 0xFF) == 0xFF && (header[8] & 0xFF) == 0xFF
                        && (header[9] & 0xFF) == 0xFF && (header[10] & 0xFF) == 0xFF && (header[11] & 0xFF) == 0x00);

                if (isZip) {
                    extractIsoFromZipStream(uri, displayName, destIso);
                } else if (isCso) {
                    decompressCsoStream(uri, displayName, destIso);
                } else if (isRawBin) {
                    convertRawBinStreamToIso(uri, displayName, expectedSize, destIso);
                } else {
                    copyRawIsoStream(uri, displayName, expectedSize, destIso);
                }

                updateProgressUi("Verificando sistema de archivos ISO9660...", 96);

                IsoInspectionResult info = inspectAndExtractIso(destIso, new File(getFilesDir(), "SCUS_971.97"));
                if (!info.validIso9660) {
                    throw new Exception("El archivo '" + displayName + "' no es una imagen de disco PS2 ISO9660 válida.");
                }

                File elfOut = new File(getFilesDir(), "SCUS_971.97");
                if (!elfOut.exists() || elfOut.length() != EXPECTED_ELF_SIZE) {
                    copyAssetIfNeeded(getAssets(), "SCUS_971.97", elfOut, EXPECTED_ELF_SIZE);
                }
                if (!elfOut.exists() || elfOut.length() != EXPECTED_ELF_SIZE) {
                    throw new Exception("No se pudo preparar el ejecutable SCUS_971.97.");
                }

                SharedPreferences prefs = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
                prefs.edit()
                        .putString(KEY_ISO_PATH, destIso.getAbsolutePath())
                        .putString(KEY_ISO_NAME, displayName)
                        .putLong(KEY_ISO_SIZE, destIso.length())
                        .putString(KEY_DISC_ID, info.discId != null ? info.discId : "SCUS_971.97")
                        .apply();

                runOnUiThread(() -> {
                    isImporting = false;
                    setupProgressBar.setVisibility(View.GONE);
                    chooseIsoBtn.setEnabled(true);
                    chooseIsoBtn.setText("ELEGIR ISO DEL JUEGO");
                    refreshState();
                    Toast.makeText(LauncherActivity.this, "¡ISO montado y verificado correctamente!", Toast.LENGTH_SHORT).show();
                });
            } catch (final Exception e) {
                runOnUiThread(() -> {
                    isImporting = false;
                    setupProgressBar.setVisibility(View.GONE);
                    chooseIsoBtn.setEnabled(true);
                    chooseIsoBtn.setText("ELEGIR ISO DEL JUEGO");
                    setupStatusText.setText("Error: " + e.getMessage());
                    setupStatusText.setTextColor(Color.parseColor("#FF7A70"));
                });
            }
        }).start();
    }

    private void copyRawIsoStream(Uri uri, String displayName, long expectedSize, File destIso) throws Exception {
        try (InputStream in = getContentResolver().openInputStream(uri);
             FileOutputStream out = new FileOutputStream(destIso)) {
            if (in == null) {
                throw new Exception("No se pudo abrir el flujo de lectura del ISO.");
            }
            byte[] buf = new byte[1024 * 1024];
            long copied = 0;
            int n;
            int lastPct = -1;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
                copied += n;
                if (expectedSize > 0) {
                    int pct = (int) ((copied * 95L) / expectedSize);
                    if (pct != lastPct) {
                        lastPct = pct;
                        double mb = copied / (1024.0 * 1024.0);
                        double totalMb = expectedSize / (1024.0 * 1024.0);
                        updateProgressUi(String.format(Locale.US, "Montando %s... %.0f / %.0f MB (%d%%)", displayName, mb, totalMb, pct), pct);
                    }
                }
            }
            out.getFD().sync();
        }
    }

    private void extractIsoFromZipStream(Uri uri, String displayName, File destIso) throws Exception {
        try (InputStream rawIn = getContentResolver().openInputStream(uri);
             ZipInputStream zis = new ZipInputStream(new BufferedInputStream(rawIn, 512 * 1024))) {
            ZipEntry entry;
            boolean found = false;
            while ((entry = zis.getNextEntry()) != null) {
                if (entry.isDirectory()) continue;
                String lower = entry.getName().toLowerCase(Locale.US);
                if (lower.endsWith(".iso") || lower.endsWith(".bin") || entry.getSize() > 100L * 1024L * 1024L) {
                    found = true;
                    long total = entry.getSize();
                    try (FileOutputStream out = new FileOutputStream(destIso)) {
                        byte[] buf = new byte[1024 * 1024];
                        long copied = 0;
                        int n;
                        int lastPct = -1;
                        while ((n = zis.read(buf)) > 0) {
                            out.write(buf, 0, n);
                            copied += n;
                            if (total > 0) {
                                int pct = (int) ((copied * 95L) / total);
                                if (pct != lastPct) {
                                    lastPct = pct;
                                    double mb = copied / (1024.0 * 1024.0);
                                    double totalMb = total / (1024.0 * 1024.0);
                                    updateProgressUi(String.format(Locale.US, "Extrayendo %s... %.0f / %.0f MB (%d%%)", entry.getName(), mb, totalMb, pct), pct);
                                }
                            } else if ((copied & 0x7FFFFFL) == 0) {
                                double mb = copied / (1024.0 * 1024.0);
                                updateProgressUi(String.format(Locale.US, "Extrayendo %s... %.0f MB", entry.getName(), mb), -1);
                            }
                        }
                        out.getFD().sync();
                    }
                    break;
                }
            }
            if (!found) {
                throw new Exception("El archivo ZIP '" + displayName + "' no contiene ningún archivo .iso.");
            }
        }
    }

    private void convertRawBinStreamToIso(Uri uri, String displayName, long expectedSize, File destIso) throws Exception {
        try (InputStream in = new BufferedInputStream(getContentResolver().openInputStream(uri), 1024 * 1024);
             FileOutputStream out = new FileOutputStream(destIso)) {
            byte[] sector = new byte[2352];
            long readTotal = 0;
            int lastPct = -1;
            int dataOffset = -1;
            while (true) {
                int off = 0;
                while (off < 2352) {
                    int r = in.read(sector, off, 2352 - off);
                    if (r <= 0) break;
                    off += r;
                }
                if (off < 2352) break;
                readTotal += 2352;
                if (dataOffset < 0) {
                    int mode = sector[15] & 0xFF;
                    dataOffset = (mode == 2) ? 24 : 16;
                }
                out.write(sector, dataOffset, 2048);
                if (expectedSize > 0) {
                    int pct = (int) ((readTotal * 95L) / expectedSize);
                    if (pct != lastPct) {
                        lastPct = pct;
                        double mb = readTotal / (1024.0 * 1024.0);
                        double totalMb = expectedSize / (1024.0 * 1024.0);
                        updateProgressUi(String.format(Locale.US, "Convirtiendo BIN a ISO (%s)... %.0f / %.0f MB", displayName, mb, totalMb), pct);
                    }
                }
            }
            out.getFD().sync();
        }
    }

    private void decompressCsoStream(Uri uri, String displayName, File destIso) throws Exception {
        File tmpCso = new File(destIso.getParentFile(), "temp_import.cso");
        try {
            copyRawIsoStream(uri, displayName, queryFileSize(uri), tmpCso);
            try (RandomAccessFile raf = new RandomAccessFile(tmpCso, "r");
                 FileOutputStream out = new FileOutputStream(destIso)) {
                byte[] hdr = new byte[24];
                raf.readFully(hdr);
                long totalBytes = (hdr[8] & 0xFFL) | ((hdr[9] & 0xFFL) << 8) | ((hdr[10] & 0xFFL) << 16) | ((hdr[11] & 0xFFL) << 24)
                        | ((hdr[12] & 0xFFL) << 32) | ((hdr[13] & 0xFFL) << 40) | ((hdr[14] & 0xFFL) << 48) | ((hdr[15] & 0xFFL) << 56);
                int blockSize = readLe32(hdr, 16);
                int align = hdr[21] & 0xFF;
                if (blockSize <= 0 || totalBytes <= 0) {
                    throw new Exception("Encabezado CSO inválido.");
                }
                int totalBlocks = (int) ((totalBytes + blockSize - 1) / blockSize);
                byte[] idxBuf = new byte[(totalBlocks + 1) * 4];
                raf.readFully(idxBuf);
                byte[] inBuf = new byte[blockSize * 2];
                byte[] outBuf = new byte[blockSize];
                Inflater inflater = new Inflater(true);
                int lastPct = -1;
                for (int b = 0; b < totalBlocks; b++) {
                    int idx0 = readLe32(idxBuf, b * 4);
                    int idx1 = readLe32(idxBuf, (b + 1) * 4);
                    boolean plain = (idx0 & 0x80000000) != 0;
                    long pos0 = (idx0 & 0x7FFFFFFFL) << align;
                    long pos1 = (idx1 & 0x7FFFFFFFL) << align;
                    int readLen = (int) (pos1 - pos0);
                    raf.seek(pos0);
                    if (plain) {
                        raf.readFully(outBuf, 0, blockSize);
                        out.write(outBuf, 0, blockSize);
                    } else {
                        raf.readFully(inBuf, 0, readLen);
                        inflater.reset();
                        inflater.setInput(inBuf, 0, readLen);
                        int n = inflater.inflate(outBuf, 0, blockSize);
                        out.write(outBuf, 0, n);
                    }
                    int pct = (b * 95) / Math.max(1, totalBlocks);
                    if (pct != lastPct) {
                        lastPct = pct;
                        updateProgressUi(String.format(Locale.US, "Descomprimiendo CSO... %d%%", pct), pct);
                    }
                }
                inflater.end();
                out.getFD().sync();
            }
        } finally {
            if (tmpCso.exists()) {
                tmpCso.delete();
            }
        }
    }

    private static int readLe32(byte[] b, int off) {
        return (b[off] & 0xFF)
                | ((b[off + 1] & 0xFF) << 8)
                | ((b[off + 2] & 0xFF) << 16)
                | ((b[off + 3] & 0xFF) << 24);
    }

    private static class IsoInspectionResult {
        boolean validIso9660 = false;
        boolean extractedElf = false;
        String discId = null;
        String sha1 = null;
    }

    private static IsoInspectionResult inspectAndExtractIso(File isoFile, File outElfFile) throws Exception {
        IsoInspectionResult res = new IsoInspectionResult();
        try (RandomAccessFile raf = new RandomAccessFile(isoFile, "r")) {
            if (raf.length() < 17L * 2048L) {
                return res;
            }
            byte[] pvd = new byte[2048];
            boolean foundPvd = false;
            for (int sec = 16; sec <= 31; sec++) {
                if ((long) (sec + 1) * 2048L > raf.length()) break;
                raf.seek((long) sec * 2048L);
                raf.readFully(pvd);
                if (pvd[1] == 'C' && pvd[2] == 'D' && pvd[3] == '0' && pvd[4] == '0' && pvd[5] == '1') {
                    if ((pvd[0] & 0xFF) == 1) {
                        foundPvd = true;
                        break;
                    } else if ((pvd[0] & 0xFF) == 255) {
                        break;
                    }
                }
            }
            if (!foundPvd) {
                return res;
            }
            res.validIso9660 = true;

            int rootLba = readLe32(pvd, 156 + 2);
            int rootSize = readLe32(pvd, 156 + 10);
            if (rootSize <= 0 || rootSize > (2 << 20)) {
                return res;
            }
            byte[] dir = new byte[rootSize];
            raf.seek((long) rootLba * 2048L);
            raf.readFully(dir);

            int o = 0;
            while (o < dir.length) {
                int len = dir[o] & 0xFF;
                if (len == 0) {
                    o = ((o / 2048) + 1) * 2048;
                    continue;
                }
                if (o + len > dir.length || len < 34) {
                    break;
                }
                int nameLen = dir[o + 32] & 0xFF;
                if (nameLen <= len - 33) {
                    String id = new String(dir, o + 33, nameLen, StandardCharsets.US_ASCII);
                    int sc = id.indexOf(';');
                    if (sc >= 0) {
                        id = id.substring(0, sc);
                    }
                    id = id.trim();
                    int flags = dir[o + 25] & 0xFF;
                    long fLba = readLe32(dir, o + 2) & 0xFFFFFFFFL;
                    long fSize = readLe32(dir, o + 10) & 0xFFFFFFFFL;

                    if ((flags & 2) == 0 && id.equalsIgnoreCase("SYSTEM.CNF") && fSize > 0 && fSize <= 4096) {
                        byte[] cnf = new byte[(int) fSize];
                        raf.seek(fLba * 2048L);
                        raf.readFully(cnf);
                        String cnfStr = new String(cnf, StandardCharsets.US_ASCII);
                        int cdromIdx = cnfStr.toUpperCase(Locale.US).indexOf("CDROM0:");
                        if (cdromIdx >= 0) {
                            int endIdx = cnfStr.indexOf(';', cdromIdx);
                            if (endIdx < 0) endIdx = cnfStr.indexOf('\n', cdromIdx);
                            if (endIdx < 0) endIdx = cnfStr.length();
                            String bootPath = cnfStr.substring(cdromIdx + 7, endIdx).replace('\\', '/').replace("/", "").trim();
                            if (!bootPath.isEmpty()) {
                                res.discId = bootPath;
                            }
                        }
                    }

                    if ((flags & 2) == 0 && id.equalsIgnoreCase("SCUS_971.97") && fSize > 0 && fSize <= (64L << 20)) {
                        res.discId = "SCUS_971.97";
                        raf.seek(fLba * 2048L);
                        MessageDigest md = MessageDigest.getInstance("SHA-1");
                        try (FileOutputStream fos = new FileOutputStream(outElfFile)) {
                            byte[] buf = new byte[128 * 1024];
                            long rem = fSize;
                            while (rem > 0) {
                                int toRead = (int) Math.min(buf.length, rem);
                                int r = raf.read(buf, 0, toRead);
                                if (r <= 0) {
                                    throw new Exception("Fin de archivo inesperado leyendo SCUS_971.97");
                                }
                                fos.write(buf, 0, r);
                                md.update(buf, 0, r);
                                rem -= r;
                            }
                            fos.getFD().sync();
                        }
                        byte[] digest = md.digest();
                        StringBuilder sb = new StringBuilder(40);
                        for (byte b : digest) {
                            sb.append(String.format(Locale.US, "%02x", b & 0xFF));
                        }
                        res.sha1 = sb.toString();
                        res.extractedElf = true;
                    }
                }
                o += len;
            }
        }
        return res;
    }

    private void restartNativeGame() {
        try {
            Intent quit = new Intent(GameActivity.ACTION_QUIT_GAME);
            quit.setPackage(getPackageName());
            sendBroadcast(quit);
        } catch (Throwable ignored) {
        }
        if (restartGameBtn != null) {
            restartGameBtn.setEnabled(false);
        }
        new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(() -> {
            if (restartGameBtn != null) {
                restartGameBtn.setEnabled(true);
            }
            launchNativeGame();
        }, 280);
    }

    private void launchNativeGame() {
        if (!isConfiguredAndValid()) {
            refreshState();
            return;
        }
        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        String isoPath = prefs.getString(KEY_ISO_PATH, "");
        File elfFile = new File(getFilesDir(), "SCUS_971.97");
        File assetsDir = new File(getFilesDir(), "assets");
        String dataDir = getFilesDir().getAbsolutePath();

        Bundle envBundle = new Bundle();
        try {
            // Core paths & native scene flags
            envBundle.putString("PS2X_BOOT_ELF", elfFile.getAbsolutePath());
            envBundle.putString("PS2X_CD_IMAGE", isoPath);
            envBundle.putString("WOTM_ISO", isoPath);
            envBundle.putString("WOTM_ASSET_DIR", assetsDir.getAbsolutePath());
            envBundle.putString("HOME", dataDir);
            envBundle.putString("XDG_DATA_HOME", dataDir);
            envBundle.putString("PS2X_NO_VU1", "1");
            envBundle.putString("PS2X_NO_VIF1", "1");
            envBundle.putString("PS2X_NO_GS", "1");
            envBundle.putString("PS2X_SCENE", "1");

            // Read user settings or defaults
            String lang = prefs.getString(KEY_LANG, "es");
            String res = prefs.getString(KEY_RES, "540");
            String hz = prefs.getString(KEY_HZ, "60");
            String interp = prefs.getString(KEY_INTERP, "0");
            String gsTrunc = prefs.getString(KEY_GSTRUNC, "0");
            String texFilter = prefs.getString(KEY_TEXFILTER, "0");
            String shadows = prefs.getString(KEY_SHADOWS, "1");
            String showFps = prefs.getString(KEY_SHOW_FPS, "0");
            String fxDensity = prefs.getString(KEY_FX_DENSITY, "0");
            String camera = prefs.getString(KEY_CAMERA, "1");
            String touchCam = prefs.getString(KEY_TOUCH_CAM, "1");
            String touchCamSens = prefs.getString(KEY_TOUCH_CAM_SENS, "1.5");
            String lockToggle = prefs.getString(KEY_LOCKTOGGLE, "1");
            String fmv = prefs.getString(KEY_FMV, "1");
            String hudShow = prefs.getString(KEY_HUD_SHOW, "1");
            String hudScale = prefs.getString(KEY_HUD_SCALE, "1.0");
            String hudOpacity = prefs.getString(KEY_HUD_OPACITY, "0.85");
            String announcer = prefs.getString(KEY_ANNOUNCER, "2");
            String enemyBars = prefs.getString(KEY_ENEMYBARS, "1");
            String unlockAll = prefs.getString(KEY_UNLOCK_ALL, "0");

            // Cinemáticas .PSS con decodificador nativo o salto
            if ("1".equals(fmv)) {
                envBundle.putString("PS2X_FMV", "1");
                envBundle.putString("WOTM_SKIPINTRO", "0");
                envBundle.putString("PS2X_SKIP_MOVIES", null);
                envBundle.putString("PS2X_SKIP_CMOVIE", null);
            } else {
                envBundle.putString("PS2X_SKIP_MOVIES", "1");
                envBundle.putString("PS2X_SKIP_CMOVIE", "1");
                envBundle.putString("WOTM_SKIPINTRO", "1");
                envBundle.putString("PS2X_FMV", null);
            }

            // Rendimiento y gráficos
            envBundle.putString("WOTM_LANG", lang);
            envBundle.putString("WOTM_RES", res);
            envBundle.putString("WOTM_HZ", hz);
            envBundle.putString("WOTM_INTERP", interp);
            envBundle.putString("WOTM_GSTRUNC", gsTrunc);
            envBundle.putString("WOTM_TEXFILTER", texFilter);
            envBundle.putString("WOTM_SHOW_FPS", showFps);
            envBundle.putString("WOTM_FX_DENSITY", fxDensity);
            envBundle.putString("WOTM_NOSHADOW", "0".equals(shadows) ? "1" : null);

            // Controles y cámara
            envBundle.putString("WOTM_LOCKTOGGLE", lockToggle);
            envBundle.putString("WOTM_CAMERA", camera);
            envBundle.putString("WOTM_TOUCH_CAM", touchCam);
            envBundle.putString("WOTM_TOUCH_CAM_SENS", touchCamSens);
            envBundle.putString("WOTM_HUD_SHOW", hudShow);
            envBundle.putString("WOTM_HUD_SCALE", hudScale);
            envBundle.putString("WOTM_HUD_OPACITY", hudOpacity);

            // Gameplay & Audio
            envBundle.putString("WOTM_ANNOUNCER", announcer);
            envBundle.putString("WOTM_ENEMYBARS", enemyBars);
            envBundle.putString("WOTM_UNLOCK_ALL", "1".equals(unlockAll) ? "1" : "0");
            envBundle.putString("WOTM_NATSEL", "0"); // Pantalla auténtica original de selección de monstruos PS2

            // Also mirror locally in case same-process fallback is ever used
            for (String key : envBundle.keySet()) {
                String val = envBundle.getString(key);
                if (val == null) {
                    try { Os.unsetenv(key); } catch (Exception ignored) { }
                } else {
                    Os.setenv(key, val, true);
                }
            }
        } catch (Exception e) {
            Toast.makeText(this, "Env error: " + e.getMessage(), Toast.LENGTH_LONG).show();
            return;
        }

        Intent gameIntent = new Intent(this, GameActivity.class);
        gameIntent.putExtra("target_hz", "30".equals(prefs.getString(KEY_HZ, "60")) ? 30 : 60);
        gameIntent.putExtra("wotm_env", envBundle);
        gameIntent.addFlags(Intent.FLAG_ACTIVITY_REORDER_TO_FRONT | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        startActivity(gameIntent);
    }
}
