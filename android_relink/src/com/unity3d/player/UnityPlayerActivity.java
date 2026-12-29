package com.unity3d.player;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.os.Bundle;
import android.util.Log;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Window;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Enumeration;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/**
 * Minimal Unity 2020.3.12f1 Activity hosting the relinked iOS 1.3.0 ARM64 libil2cpp.so.
 * Pre-loads libccr_android_rt.so before UnityPlayer initializes libunity.so / libil2cpp.so.
 */
public class UnityPlayerActivity extends Activity implements IUnityPlayerLifecycleEvents {
    static {
        System.loadLibrary("ccr_android_rt");
    }

    private static native void nativeInitReUnited(String defsPath, String saveDir, String streamingDir);

    protected UnityPlayer mUnityPlayer;

    private static void deleteTreeContents(File dir) {
        if (dir == null || !dir.isDirectory()) return;
        File[] children = dir.listFiles();
        if (children == null) return;
        for (File child : children) {
            if (child.isDirectory()) {
                deleteTreeContents(child);
            }
            child.delete();
        }
    }

    private void extractStreamingAssets(File saDir) {
        long stamp = 0L;
        try {
            PackageInfo pi = getPackageManager().getPackageInfo(getPackageName(), 0);
            stamp = pi.lastUpdateTime;
        } catch (PackageManager.NameNotFoundException ignored) {
        }
        File marker = new File(saDir, ".extracted_" + stamp);
        if (stamp != 0L && marker.isFile()) return;
        deleteTreeContents(getCacheDir());
        deleteTreeContents(getCodeCacheDir());
        deleteTreeContents(getExternalCacheDir());
        Log.i("CcrReUnited", "Cleared app caches for APK update (stamp=" + stamp + ")");
        String[] prefixes = new String[] {
            "assets/AssetBundles/",
            "assets/Game Definitions/",
            "assets/Language Strings/",
            "assets/Legal Text/"
        };
        int count = 0;
        long bytes = 0;
        long t0 = System.currentTimeMillis();
        byte[] buf = new byte[65536];
        try (ZipFile zip = new ZipFile(getApplicationInfo().sourceDir)) {
            Enumeration<? extends ZipEntry> entries = zip.entries();
            while (entries.hasMoreElements()) {
                ZipEntry e = entries.nextElement();
                if (e.isDirectory()) continue;
                String name = e.getName();
                if (name.contains("..")) continue;
                boolean match = false;
                for (String p : prefixes) {
                    if (name.startsWith(p)) {
                        match = true;
                        break;
                    }
                }
                if (!match) continue;
                File outFile = new File(saDir, name.substring("assets/".length()));
                File parent = outFile.getParentFile();
                if (parent != null && !parent.isDirectory()) {
                    parent.mkdirs();
                }
                try (InputStream in = zip.getInputStream(e);
                     OutputStream out = new FileOutputStream(outFile)) {
                    int n;
                    while ((n = in.read(buf)) > 0) {
                        out.write(buf, 0, n);
                        bytes += n;
                    }
                }
                count++;
            }
            if (saDir.isDirectory() || saDir.mkdirs()) {
                File[] old = saDir.listFiles();
                if (old != null) {
                    for (File f : old) {
                        String fn = f.getName();
                        if (fn.startsWith(".extracted_") && !fn.equals(marker.getName())) {
                            f.delete();
                        }
                    }
                }
                try (OutputStream out = new FileOutputStream(marker)) {
                    out.write('1');
                }
            }
            Log.i("CcrReUnited", "Extracted " + count + " streaming assets (" + bytes + " bytes) in "
                    + (System.currentTimeMillis() - t0) + " ms");
        } catch (IOException ex) {
            Log.e("CcrReUnited", "Failed extracting streaming assets: " + ex);
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        super.onCreate(savedInstanceState);
        File saDir = new File(getFilesDir(), "sa");
        extractStreamingAssets(saDir);
        File defsFile = new File(saDir, "Game Definitions/game_definitions.bytes");
        nativeInitReUnited(
                defsFile.isFile() ? defsFile.getAbsolutePath() : "",
                getFilesDir().getAbsolutePath(),
                saDir.getAbsolutePath());
        mUnityPlayer = new UnityPlayer(this, this);
        setContentView(mUnityPlayer);
        mUnityPlayer.requestFocus();
    }

    @Override
    public void onUnityPlayerUnloaded() {
        moveTaskToBack(true);
    }

    @Override
    public void onUnityPlayerQuitted() {
    }

    @Override
    protected void onNewIntent(Intent intent) {
        setIntent(intent);
        mUnityPlayer.newIntent(intent);
    }

    @Override
    protected void onDestroy() {
        if (mUnityPlayer != null) mUnityPlayer.destroy();
        super.onDestroy();
    }

    @Override
    protected void onStop() {
        super.onStop();
        if (mUnityPlayer != null) mUnityPlayer.pause();
    }

    @Override
    protected void onStart() {
        super.onStart();
        if (mUnityPlayer != null) mUnityPlayer.resume();
    }

    @Override
    protected void onPause() {
        super.onPause();
        if (mUnityPlayer != null) mUnityPlayer.pause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (mUnityPlayer != null) mUnityPlayer.resume();
    }

    @Override
    public void onLowMemory() {
        super.onLowMemory();
        if (mUnityPlayer != null) mUnityPlayer.lowMemory();
    }

    @Override
    public void onTrimMemory(int level) {
        super.onTrimMemory(level);
        if (level == TRIM_MEMORY_RUNNING_CRITICAL && mUnityPlayer != null) {
            mUnityPlayer.lowMemory();
        }
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        if (mUnityPlayer != null) mUnityPlayer.configurationChanged(newConfig);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (mUnityPlayer != null) mUnityPlayer.windowFocusChanged(hasFocus);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getAction() == KeyEvent.ACTION_MULTIPLE && mUnityPlayer != null) {
            return mUnityPlayer.injectEvent(event);
        }
        return super.dispatchKeyEvent(event);
    }

    @Override
    public boolean onKeyUp(int keyCode, KeyEvent event) {
        return mUnityPlayer != null && mUnityPlayer.onKeyUp(keyCode, event);
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        return mUnityPlayer != null && mUnityPlayer.onKeyDown(keyCode, event);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        return mUnityPlayer != null && mUnityPlayer.onTouchEvent(event);
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        return mUnityPlayer != null && mUnityPlayer.onGenericMotionEvent(event);
    }
}
