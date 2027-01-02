package com.reunited.ccr.builder;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.AssetManager;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.os.StatFs;
import android.os.SystemClock;
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.util.Log;
import android.view.ContextThemeWrapper;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import com.chaquo.python.PyObject;
import com.chaquo.python.Python;
import com.chaquo.python.android.AndroidPlatform;
import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Locale;

/**
 * On-device builder for ChuChu Rocket! Universe Re-United (inspired by Re-Nyastered's SetupActivity).
 * Builds and signs a real 16 KB-aligned native ARM64 APK directly from the user's iOS 1.3.0 .ipa.
 */
public class BuilderActivity extends Activity {
    private static final String TAG = "ReUnitedBuilder";
    private static final String GAME_PKG = "com.reunited.ccr.unity";
    private static final int REQ_PICK_IPA = 2001;
    private static final int REQ_PICK_CUT = 2004;
    private Uri cutUri;
    private Button cutButton;
    private static final int REQ_UNKNOWN_SOURCES = 2002;
    private static final int REQ_SAVE_APK = 2003;
    private static final long MIN_FREE_BYTES = 2_500_000_000L;

    static {
        // Preload native ARM64 PVRTC decoder + NEON ASTC 6x6 encoder for Chaquopy ctypes shims.
        System.loadLibrary("ccr_texconv");
    }

    public interface ProgressCallback {
        void onProgress(double fraction, String message);
    }

    private TextView descView;
    private TextView statusView;
    private TextView timeView;
    private LinearLayout buttons;
    private LinearLayout working;
    private ProgressBar bar;
    private Button pickButton;
    private Button installButton;
    private Button saveButton;
    private Button launchButton;
    private float density = 1f;

    private volatile boolean busy = false;
    private volatile String stepText = "";
    private volatile double stepFrac = 0.0;
    private long startedAt = 0L;
    private String buildDate = "";
    private File builtApk;
    private boolean pendingInstallAfterPermission = false;

    private String getBuildDate() {
        try {
            String vn = getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
            if (vn != null && !vn.isEmpty()) return vn;
        } catch (Throwable ignored) {
        }
        return "unknown";
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        buildDate = getBuildDate();
        builtApk = new File(new File(getFilesDir(), "output"),
                "ChuChuRocketUniverse-ReUnited-v" + buildDate + ".apk");

        float dp = getResources().getDisplayMetrics().density;
        density = dp;
        ScrollView scroller = new ScrollView(this);
        scroller.setFillViewport(true);
        scroller.setBackgroundColor(Color.parseColor("#101428"));

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setGravity(Gravity.CENTER);
        root.setPadding((int) (24 * dp), (int) (32 * dp), (int) (24 * dp), (int) (32 * dp));
        scroller.addView(root, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT, ScrollView.LayoutParams.WRAP_CONTENT));

        TextView title = new TextView(this);
        title.setText("ChuChu Rocket! Universe Re-United");
        title.setTextColor(Color.parseColor("#FFD84D"));
        title.setTextSize(22);
        title.setGravity(Gravity.CENTER);
        root.addView(title);

        TextView subtitle = new TextView(this);
        subtitle.setText("On-Device Android Builder  ·  v" + buildDate);
        subtitle.setTextColor(Color.parseColor("#8FA0FF"));
        subtitle.setTextSize(14);
        subtitle.setGravity(Gravity.CENTER);
        subtitle.setPadding(0, (int) (4 * dp), 0, (int) (16 * dp));
        root.addView(subtitle);

        descView = new TextView(this);
        descView.setText(
                "Select your own iOS 1.3.0 .ipa to build and install the native 60 fps Android APK right on this device.\n\n"
                + "For Cut Levels, first select a ZIP of the Mac 1.2.1 .app. Normal play only needs the IPA.\n\n"
                + "First run downloads the Unity 2020.3.12f1 Android player from Unity's servers (~241 MB, cached for rebuilds). "
                + "No copyrighted game files are included.");
        descView.setTextColor(Color.parseColor("#CFD6FF"));
        descView.setTextSize(14);
        descView.setGravity(Gravity.CENTER);
        descView.setPadding(0, 0, 0, (int) (24 * dp));
        root.addView(descView);
        cutButton = makeButton("Add Mac 1.2.1 ZIP (optional)", v -> {
            if (cutUri == null) openPicker(REQ_PICK_CUT);
            else {
                cutUri = null;
                cutButton.setText("Add Mac 1.2.1 ZIP (optional)");
            }
        });
        root.addView(cutButton);

        buttons = new LinearLayout(this);
        buttons.setGravity(Gravity.CENTER);

        pickButton = makeButton("Select iOS IPA", v -> openPicker(REQ_PICK_IPA));
        buttons.addView(pickButton);

        installButton = makeButton("Install Game", v -> installBuiltApk());
        buttons.addView(installButton);

        saveButton = makeButton("Save APK As...", v -> openSaveApkPicker());
        buttons.addView(saveButton);

        launchButton = makeButton("Launch Game", v -> launchGame());
        buttons.addView(launchButton);

        root.addView(buttons);

        statusView = new TextView(this);
        statusView.setTextColor(Color.WHITE);
        statusView.setTextSize(14);
        statusView.setGravity(Gravity.CENTER);
        statusView.setPadding(0, (int) (20 * dp), 0, 0);
        root.addView(statusView);

        working = new LinearLayout(this);
        working.setOrientation(LinearLayout.VERTICAL);
        working.setGravity(Gravity.CENTER);
        working.setPadding(0, (int) (18 * dp), 0, 0);
        ColorStateList yellow = ColorStateList.valueOf(Color.parseColor("#FFD84D"));
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        bar.setProgressTintList(yellow);
        LinearLayout.LayoutParams barLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, (int) (18 * dp));
        working.addView(bar, barLp);

        LinearLayout timeRow = new LinearLayout(this);
        timeRow.setGravity(Gravity.CENTER);
        timeRow.setPadding(0, (int) (12 * dp), 0, 0);
        ProgressBar spinner = new ProgressBar(new ContextThemeWrapper(this, android.R.style.Theme_Material));
        spinner.setIndeterminateTintList(yellow);
        timeRow.addView(spinner, new LinearLayout.LayoutParams((int) (22 * dp), (int) (22 * dp)));
        timeView = new TextView(this);
        timeView.setTextColor(Color.parseColor("#CFD6FF"));
        timeView.setTextSize(14);
        timeView.setPadding((int) (10 * dp), 0, 0, 0);
        timeRow.addView(timeView);
        working.addView(timeRow);
        working.setVisibility(View.GONE);
        root.addView(working);

        setContentView(scroller);
        applyResponsiveLayout(getResources().getConfiguration());
        refreshButtons();
        maybeHandleIntentIpa(getIntent());
    }

    private Button makeButton(String label, View.OnClickListener listener) {
        Button b = new Button(this);
        b.setText(label);
        b.setSingleLine(true);
        b.setOnClickListener(listener);
        return b;
    }

    private void applyResponsiveLayout(Configuration cfg) {
        if (buttons == null) return;
        float dp = density;
        int screenWidthDp = cfg.screenWidthDp > 0
                ? cfg.screenWidthDp
                : Math.round(getResources().getDisplayMetrics().widthPixels / dp);
        boolean compact = screenWidthDp < 600;
        buttons.setOrientation(compact ? LinearLayout.VERTICAL : LinearLayout.HORIZONTAL);
        Button[] all = { pickButton, installButton, saveButton, launchButton };
        for (Button b : all) {
            if (b == null) continue;
            LinearLayout.LayoutParams lp = compact
                    ? new LinearLayout.LayoutParams((int) (240 * dp), LinearLayout.LayoutParams.WRAP_CONTENT)
                    : new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            if (compact) {
                lp.setMargins(0, (int) (6 * dp), 0, (int) (6 * dp));
            } else {
                lp.setMargins((int) (8 * dp), 0, (int) (8 * dp), 0);
            }
            b.setLayoutParams(lp);
        }
        if (bar != null) {
            int maxW = Math.min((int) (420 * dp), Math.max((int) (200 * dp), (int) ((screenWidthDp - 48) * dp)));
            bar.setLayoutParams(new LinearLayout.LayoutParams(maxW, (int) (18 * dp)));
        }
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        applyResponsiveLayout(newConfig);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        maybeHandleIntentIpa(intent);
    }

    @Override
    protected void onResume() {
        super.onResume();
        refreshButtons();
        if (pendingInstallAfterPermission && builtApk.isFile()) {
            pendingInstallAfterPermission = false;
            if (getPackageManager().canRequestPackageInstalls()) {
                launchInstaller(builtApk);
            }
        }
    }

    private void maybeHandleIntentIpa(Intent intent) {
        if (intent == null || busy) return;
        String ipaPath = intent.getStringExtra("ipa_path");
        if (ipaPath != null && !ipaPath.isEmpty()) {
            File f = new File(ipaPath);
            if (f.isFile()) {
                intent.removeExtra("ipa_path");
                startBuild(null, f);
            } else {
                statusView.setText("IPA file not found: " + ipaPath);
            }
        }
    }

    private void refreshButtons() {
        boolean hasApk = builtApk != null && builtApk.isFile();
        boolean hasGame = isGameInstalled();
        buttons.setVisibility(busy ? View.GONE : View.VISIBLE);
        cutButton.setVisibility(busy ? View.GONE : View.VISIBLE);
        working.setVisibility(busy ? View.VISIBLE : View.GONE);
        installButton.setVisibility(hasApk ? View.VISIBLE : View.GONE);
        saveButton.setVisibility(hasApk ? View.VISIBLE : View.GONE);
        launchButton.setVisibility(hasGame ? View.VISIBLE : View.GONE);
        if (!busy && statusView.getText().length() == 0) {
            if (hasApk) {
                statusView.setText("Built APK is ready. Tap Install Game or Save APK As...");
            } else {
                statusView.setText("Waiting for iOS 1.3.0 .ipa...");
            }
        }
    }

    private boolean isGameInstalled() {
        try {
            getPackageManager().getPackageInfo(GAME_PKG, 0);
            return true;
        } catch (PackageManager.NameNotFoundException e) {
            return false;
        }
    }

    private void openPicker(int request) {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        try {
            startActivityForResult(intent, request);
        } catch (ActivityNotFoundException e) {
            statusView.setText("No file picker available on this device.");
        }
    }

    private void openSaveApkPicker() {
        if (builtApk == null || !builtApk.isFile()) {
            statusView.setText("No built APK found yet.");
            return;
        }
        Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("application/vnd.android.package-archive");
        intent.putExtra(Intent.EXTRA_TITLE, builtApk.getName());
        try {
            startActivityForResult(intent, REQ_SAVE_APK);
        } catch (ActivityNotFoundException e) {
            statusView.setText("No file saver available on this device.");
        }
    }

    private String displayNameForUri(Uri uri) {
        try (Cursor c = getContentResolver().query(uri, new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                String n = c.getString(0);
                if (n != null && !n.isEmpty()) return n;
            }
        } catch (Throwable ignored) {
        }
        return builtApk != null ? builtApk.getName() : ("ChuChuRocketUniverse-ReUnited-v" + buildDate + ".apk");
    }

    private void exportApkToUri(Uri dstUri) {
        if (busy || builtApk == null || !builtApk.isFile()) return;
        busy = true;
        stepFrac = 0.0;
        stepText = "Saving APK...";
        startedAt = SystemClock.elapsedRealtime();
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        refreshButtons();
        scheduleUiTick();

        new Thread(() -> {
            try (InputStream in = new java.io.FileInputStream(builtApk);
                 OutputStream out = getContentResolver().openOutputStream(dstUri, "w")) {
                if (out == null) throw new IOException("Could not open destination for writing");
                long total = Math.max(1L, builtApk.length());
                long copied = 0L;
                byte[] buf = new byte[262144];
                int n;
                while ((n = in.read(buf)) > 0) {
                    out.write(buf, 0, n);
                    copied += n;
                    stepFrac = Math.min(1.0, (double) copied / total);
                }
                out.flush();
                String savedName = displayNameForUri(dstUri);
                runOnUiThread(() -> {
                    busy = false;
                    getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                    statusView.setText("Saved APK: " + savedName);
                    refreshButtons();
                });
            } catch (Throwable t) {
                Log.e(TAG, "Failed saving APK to destination", t);
                String msg = t.getMessage() != null ? t.getMessage() : t.getClass().getSimpleName();
                runOnUiThread(() -> {
                    busy = false;
                    getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                    statusView.setText("Could not save APK: " + msg);
                    refreshButtons();
                });
            }
        }, "ReUnitedApkExport").start();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != RESULT_OK || data == null || data.getData() == null) return;
        if (requestCode == REQ_PICK_CUT) {
            cutUri = data.getData();
            cutButton.setText("Mac 1.2.1 selected (tap to remove)");
        } else if (requestCode == REQ_PICK_IPA) {
            startBuild(data.getData(), null);
        } else if (requestCode == REQ_SAVE_APK) {
            exportApkToUri(data.getData());
        }
    }

    private long getFreeBytes() {
        try {
            StatFs sf = new StatFs(getFilesDir().getAbsolutePath());
            return sf.getAvailableBytes();
        } catch (Throwable t) {
            return MIN_FREE_BYTES;
        }
    }

    private void startBuild(Uri ipaUri, File directIpa) {
        if (busy) return;
        long free = getFreeBytes();
        if (free < MIN_FREE_BYTES) {
            double gb = free / (1024.0 * 1024.0 * 1024.0);
            statusView.setText(String.format(Locale.US,
                    "Need at least 2.5 GB free to build (%.2f GB available).", gb));
            return;
        }
        busy = true;
        stepFrac = 0.0;
        stepText = "Preparing builder...";
        startedAt = SystemClock.elapsedRealtime();
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        refreshButtons();
        scheduleUiTick();

        new Thread(() -> {
            File inputCopy = new File(getCacheDir(), "input.ipa");
            File cutCopy = new File(getCacheDir(), "cut.zip");
            File unsignedApk = new File(new File(getFilesDir(), "output"), "unsigned.apk");
            try {
                File ipaToUse = directIpa;
                if (ipaToUse == null) {
                    updateProgress(0.01, "Copying selected IPA to app cache...");
                    copyUriToFile(ipaUri, inputCopy);
                    ipaToUse = inputCopy;
                }
                File builderAssets = extractBuilderAssets();
                if (!Python.isStarted()) {
                    Python.start(new AndroidPlatform(BuilderActivity.this));
                }
                PyObject mod = Python.getInstance().getModule("ccr_builder_android");
                ProgressCallback cb = (fraction, message) -> updateProgress(fraction, message);
                if (unsignedApk.getParentFile() != null) unsignedApk.getParentFile().mkdirs();
                if (unsignedApk.exists()) unsignedApk.delete();

                File workDir = new File(getCacheDir(), "build_work");
                File unityCache = new File(getFilesDir(), "unity_cache");

                if (cutUri != null) copyUriToFile(cutUri, cutCopy);
                mod.callAttr(
                        "build_game_apk",
                        ipaToUse.getAbsolutePath(),
                        workDir.getAbsolutePath(),
                        unityCache.getAbsolutePath(),
                        builderAssets.getAbsolutePath(),
                        unsignedApk.getAbsolutePath(),
                        cb, cutUri == null ? null : cutCopy.getAbsolutePath()
                );

                updateProgress(0.97, "Signing APK with device-local key...");
                ApkLocalSigner.signApk(getFilesDir(), unsignedApk, builtApk);
                unsignedApk.delete();
                if (inputCopy.exists()) inputCopy.delete();

                updateProgress(1.0, "Build complete!");
                Log.i(TAG, "Built signed APK: " + builtApk.getAbsolutePath() + " (" + builtApk.length() + " bytes)");
                runOnUiThread(() -> {
                    busy = false;
                    getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                    statusView.setText(String.format(Locale.US,
                            "Ready (%.0f MB). Tap Install Game or Save APK As...",
                            builtApk.length() / (1024.0 * 1024.0)));
                    refreshButtons();
                    if (getIntent() == null || !getIntent().getBooleanExtra("no_prompt", false)) {
                        installBuiltApk();
                    }
                });
            } catch (Throwable t) {
                Log.e(TAG, "On-device build failed", t);
                if (unsignedApk.exists()) unsignedApk.delete();
                if (inputCopy.exists()) inputCopy.delete();
                String msg = t.getMessage() != null ? t.getMessage() : t.getClass().getSimpleName();
                runOnUiThread(() -> {
                    busy = false;
                    getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                    statusView.setText("Build failed: " + msg);
                    refreshButtons();
                });
            } finally {
                cutCopy.delete();
            }
        }, "ReUnitedBuilder").start();
    }

    private void updateProgress(double frac, String msg) {
        stepFrac = Math.max(0.0, Math.min(1.0, frac));
        stepText = msg;
        Log.i(TAG, String.format(Locale.US, "[%3d%%] %s", Math.round(stepFrac * 100.0), msg));
    }

    private void scheduleUiTick() {
        bar.postDelayed(new Runnable() {
            @Override
            public void run() {
                if (!busy) return;
                int p = (int) Math.round(stepFrac * 1000.0);
                bar.setProgress(p);
                statusView.setText(stepText);
                long sec = (SystemClock.elapsedRealtime() - startedAt) / 1000L;
                timeView.setText(String.format(Locale.US, "%d%%  ·  %d:%02d", p / 10, sec / 60L, sec % 60L));
                bar.postDelayed(this, 400);
            }
        }, 100);
    }

    private void copyUriToFile(Uri uri, File dst) throws IOException {
        try (InputStream in = getContentResolver().openInputStream(uri);
             OutputStream out = new FileOutputStream(dst)) {
            if (in == null) throw new IOException("Could not open selected file");
            byte[] buf = new byte[262144];
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
            }
        }
    }

    private File extractBuilderAssets() throws IOException {
        File dir = new File(getFilesDir(), "builder_assets");
        if (!dir.isDirectory()) dir.mkdirs();
        AssetManager am = getAssets();
        String[] files = { "libccr_android_rt.so", "game_classes.dex", "template_base.apk" };
        byte[] buf = new byte[65536];
        for (String name : files) {
            File out = new File(dir, name);
            try (InputStream in = am.open("builder/" + name);
                 OutputStream os = new FileOutputStream(out)) {
                int n;
                while ((n = in.read(buf)) > 0) {
                    os.write(buf, 0, n);
                }
            }
        }
        return dir;
    }

    private void installBuiltApk() {
        if (!builtApk.isFile()) {
            statusView.setText("No built APK found yet.");
            return;
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && !getPackageManager().canRequestPackageInstalls()) {
            pendingInstallAfterPermission = true;
            statusView.setText("Allow installing apps from Re-United Builder, then return here.");
            Intent perm = new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                    Uri.parse("package:" + getPackageName()));
            try {
                startActivityForResult(perm, REQ_UNKNOWN_SOURCES);
            } catch (ActivityNotFoundException e) {
                statusView.setText("Enable unknown-app installs for Re-United Builder in Settings.");
            }
            return;
        }
        launchInstaller(builtApk);
    }

    private void launchInstaller(File apk) {
        Uri uri = Uri.parse("content://" + getPackageName() + ".files/built.apk");
        Intent install = new Intent(Intent.ACTION_VIEW);
        install.setDataAndType(uri, "application/vnd.android.package-archive");
        install.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK);
        try {
            startActivity(install);
        } catch (ActivityNotFoundException e) {
            statusView.setText("Could not open Android package installer.");
        }
    }

    private void launchGame() {
        Intent launch = getPackageManager().getLaunchIntentForPackage(GAME_PKG);
        if (launch != null) {
            startActivity(launch);
        } else {
            statusView.setText("Game is not installed yet.");
        }
    }

    /** Minimal zero-dependency ContentProvider serving only filesDir/output/ChuChuRocketUniverse-ReUnited.apk. */
    public static class ApkFileProvider extends ContentProvider {
        @Override
        public boolean onCreate() { return true; }

        private File targetFile() {
            File outDir = new File(getContext().getFilesDir(), "output");
            File[] files = outDir.listFiles((d, name) -> name.endsWith(".apk"));
            if (files != null && files.length > 0) {
                File newest = files[0];
                for (File f : files) {
                    if (f.lastModified() > newest.lastModified()) newest = f;
                }
                return newest;
            }
            return new File(outDir, "ChuChuRocketUniverse-ReUnited.apk");
        }

        @Override
        public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
            File f = targetFile();
            if (!f.isFile()) throw new FileNotFoundException(f.getAbsolutePath());
            return ParcelFileDescriptor.open(f, ParcelFileDescriptor.MODE_READ_ONLY);
        }

        @Override
        public String getType(Uri uri) {
            return "application/vnd.android.package-archive";
        }

        @Override
        public Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) {
            File f = targetFile();
            String[] cols = projection != null ? projection : new String[] { OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE };
            MatrixCursor cursor = new MatrixCursor(cols, 1);
            Object[] row = new Object[cols.length];
            for (int i = 0; i < cols.length; i++) {
                if (OpenableColumns.DISPLAY_NAME.equals(cols[i])) row[i] = f.getName();
                else if (OpenableColumns.SIZE.equals(cols[i])) row[i] = f.length();
            }
            cursor.addRow(row);
            return cursor;
        }

        @Override public Uri insert(Uri uri, ContentValues values) { return null; }
        @Override public int delete(Uri uri, String selection, String[] selectionArgs) { return 0; }
        @Override public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) { return 0; }
    }
}
