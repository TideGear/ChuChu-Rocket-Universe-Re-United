package com.unity3d.player;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.os.Bundle;
import android.text.InputFilter;
import android.text.InputType;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Window;
import android.widget.EditText;
import android.widget.Toast;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Enumeration;
import java.util.Locale;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;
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

    private static native void nativeInitReUnited(String defsPath, String saveDir, String streamingDir, String gameDir);
    private static native void nativeSubmitOnlineInvite(String text);
    private static native void nativeSetDedicatedServer(String addr);
    private static native void nativeSetPlayerName(String name);
    private static native void nativeSetLocale(String lang, String country);
    private static native void nativeSetPadY(float y);
    private static native void nativeIntroFinished();

    private static volatile UnityPlayerActivity sInstance;

    private IntroVideo mIntro;
    private boolean mResumed;
    private boolean mInSettings;       // Android's file access screen is open; the game starts when we come back

    /** Called by the game when it wants to play its intro. nativeIntroFinished() always follows, unless stopIntro() came first. */
    public static void playIntro() {
        final UnityPlayerActivity act = sInstance;
        if (act == null) throw new IllegalStateException("no activity");
        act.runOnUiThread(() -> {
            if (act.mIntro == null) act.mIntro = new IntroVideo(act, () -> nativeIntroFinished());
        });
    }

    public static void stopIntro() {
        final UnityPlayerActivity act = sInstance;
        if (act == null) return;
        act.runOnUiThread(() -> {
            if (act.mIntro != null) act.mIntro.close();
            act.mIntro = null;
        });
    }

    /** The system's language and region. Java still uses the old codes of three languages on some versions. */
    private static void sendLocale() {
        Locale loc = Resources.getSystem().getConfiguration().getLocales().get(0);
        String lang = loc.getLanguage();
        if (lang.equals("iw")) lang = "he";
        else if (lang.equals("in")) lang = "id";
        else if (lang.equals("ji")) lang = "yi";
        String country = loc.getCountry();
        nativeSetLocale(lang, country.length() == 2 ? country : "");
    }

    public static String getClipboardText() {
        final UnityPlayerActivity act = sInstance;
        if (act == null) return "";
        final AtomicReference<String> out = new AtomicReference<>("");
        final CountDownLatch latch = new CountDownLatch(1);
        act.runOnUiThread(() -> {
            try {
                ClipboardManager cm = (ClipboardManager) act.getSystemService(Context.CLIPBOARD_SERVICE);
                if (cm != null && cm.hasPrimaryClip()) {
                    ClipData clip = cm.getPrimaryClip();
                    if (clip != null && clip.getItemCount() > 0) {
                        CharSequence cs = clip.getItemAt(0).coerceToText(act);
                        if (cs != null) out.set(cs.toString());
                    }
                }
            } catch (Throwable t) {
                Log.w("CcrReUnited", "getClipboardText failed: " + t);
            } finally {
                latch.countDown();
            }
        });
        try {
            latch.await(1, TimeUnit.SECONDS);
        } catch (InterruptedException ignored) {
        }
        String r = out.get();
        return r != null ? r : "";
    }

    public static boolean setClipboardText(final String text, final String toastMsg) {
        final UnityPlayerActivity act = sInstance;
        if (act == null) return false;
        final String safe = text != null ? text : "";
        act.runOnUiThread(() -> {
            try {
                ClipboardManager cm = (ClipboardManager) act.getSystemService(Context.CLIPBOARD_SERVICE);
                if (cm != null) {
                    cm.setPrimaryClip(ClipData.newPlainText("ChuChu Invite", safe));
                }
                if (toastMsg != null && !toastMsg.isEmpty()) {
                    Toast.makeText(act, toastMsg, Toast.LENGTH_SHORT).show();
                }
            } catch (Throwable t) {
                Log.w("CcrReUnited", "setClipboardText failed: " + t);
            }
        });
        return true;
    }

    public static void showToast(final String msg) {
        final UnityPlayerActivity act = sInstance;
        if (act == null || msg == null || msg.isEmpty()) return;
        act.runOnUiThread(() -> {
            try {
                Toast.makeText(act, msg, Toast.LENGTH_SHORT).show();
            } catch (Throwable t) {
                Log.w("CcrReUnited", "showToast failed: " + t);
            }
        });
    }

    public static void shareText(final String text, final String toastMsg) {
        final UnityPlayerActivity act = sInstance;
        if (act == null) return;
        final String safe = text != null ? text : "";
        setClipboardText(safe, toastMsg);
        act.runOnUiThread(() -> {
            try {
                Intent sendIntent = new Intent(Intent.ACTION_SEND);
                sendIntent.setType("text/plain");
                sendIntent.putExtra(Intent.EXTRA_TEXT, safe);
                Intent chooser = Intent.createChooser(sendIntent, "Share Online Invite");
                act.startActivity(chooser);
            } catch (Throwable t) {
                Log.w("CcrReUnited", "shareText failed: " + t);
            }
        });
    }

    public static void promptOnlineInvite(final String currentText) {
        final UnityPlayerActivity act = sInstance;
        if (act == null) return;
        final String initial = currentText != null ? currentText : "";
        act.runOnUiThread(() -> {
            try {
                final EditText input = new EditText(act);
                input.setSingleLine(true);
                input.setHint("ABCD-XXXXXX-XXXXXX-XXXXXX-XXXXXX");
                input.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
                input.setFilters(new InputFilter[] { new InputFilter.AllCaps(), new InputFilter.LengthFilter(64) });
                input.setText(initial);
                input.setSelection(input.getText().length());

                final AlertDialog dialog = new AlertDialog.Builder(act)
                        .setTitle("Enter Online Invite")
                        .setMessage("Type or paste your friend's Online Invite (dashes optional).")
                        .setView(input)
                        .setPositiveButton("Join", (d, w) -> nativeSubmitOnlineInvite(input.getText().toString()))
                        .setNeutralButton("Paste", null)
                        .setNegativeButton("Cancel", null)
                        .create();
                dialog.setOnShowListener(d -> {
                    dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> {
                        ClipboardManager cm = (ClipboardManager) act.getSystemService(Context.CLIPBOARD_SERVICE);
                        if (cm != null && cm.hasPrimaryClip()) {
                            ClipData clip = cm.getPrimaryClip();
                            if (clip != null && clip.getItemCount() > 0) {
                                CharSequence cs = clip.getItemAt(0).coerceToText(act);
                                if (cs != null) {
                                    input.setText(cs.toString().trim());
                                    input.setSelection(input.getText().length());
                                }
                            }
                        }
                    });
                });
                dialog.show();
            } catch (Throwable t) {
                Log.w("CcrReUnited", "promptOnlineInvite failed: " + t);
            }
        });
    }

    public static void promptDedicatedServer(final String currentServer) {
        final UnityPlayerActivity act = sInstance;
        if (act == null) return;
        final String initial = currentServer != null ? currentServer : "";
        act.runOnUiThread(() -> {
            try {
                final EditText input = new EditText(act);
                input.setSingleLine(true);
                input.setHint("play.example.com:27890");
                input.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
                input.setFilters(new InputFilter[] { new InputFilter.LengthFilter(200) });
                input.setText(initial);
                input.setSelection(input.getText().length());

                new AlertDialog.Builder(act)
                        .setTitle("Dedicated Server")
                        .setMessage("Enter server IP or hostname (default port 27890). Tap Clear Server for built-in LAN / Online P2P.")
                        .setView(input)
                        .setPositiveButton("Save", (d, w) -> nativeSetDedicatedServer(input.getText().toString()))
                        .setNeutralButton("Clear Server", (d, w) -> nativeSetDedicatedServer(""))
                        .setNegativeButton("Cancel", null)
                        .show();
            } catch (Throwable t) {
                Log.w("CcrReUnited", "promptDedicatedServer failed: " + t);
            }
        });
    }

    public static void promptPlayerName(final String currentName) {
        final UnityPlayerActivity act = sInstance;
        if (act == null) return;
        final String initial = currentName != null ? currentName : "";
        act.runOnUiThread(() -> {
            try {
                final EditText input = new EditText(act);
                input.setSingleLine(true);
                input.setHint("Player (max 24 chars)");
                input.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS | InputType.TYPE_TEXT_VARIATION_PERSON_NAME);
                input.setFilters(new InputFilter[] { new InputFilter.LengthFilter(24) });
                input.setText(initial);
                input.setSelection(input.getText().length());

                new AlertDialog.Builder(act)
                        .setTitle("Player Name")
                        .setMessage("Enter your multiplayer display name (max 24 chars).")
                        .setView(input)
                        .setPositiveButton("Save", (d, w) -> nativeSetPlayerName(input.getText().toString()))
                        .setNeutralButton("Reset", (d, w) -> nativeSetPlayerName(""))
                        .setNegativeButton("Cancel", null)
                        .show();
            } catch (Throwable t) {
                Log.w("CcrReUnited", "promptPlayerName failed: " + t);
            }
        });
    }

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
        sInstance = this;
        if (SaveFolder.shouldAsk(this)) {
            SaveFolder.ask(this, () -> mInSettings = true, this::startGame);
        } else {
            startGame();
        }
    }

    private void startGame() {
        if (mUnityPlayer != null || isDestroyed()) return;
        File saDir = new File(getFilesDir(), "sa");
        extractStreamingAssets(saDir);
        File defsFile = new File(saDir, "Game Definitions/game_definitions.bytes");
        sendLocale();
        File saves = SaveFolder.get(this);
        nativeInitReUnited(
                defsFile.isFile() ? defsFile.getAbsolutePath() : "",
                saves != null ? saves.getAbsolutePath() : getFilesDir().getAbsolutePath(),
                saDir.getAbsolutePath(),
                saves != null ? saves.getAbsolutePath() : "");
        mUnityPlayer = new UnityPlayer(this, this);
        setContentView(mUnityPlayer);
        mUnityPlayer.requestFocus();
        if (mResumed) {
            mUnityPlayer.resume();
            mUnityPlayer.windowFocusChanged(hasWindowFocus());
        }
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(code, permissions, results);
        if (code == SaveFolder.REQUEST) startGame();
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
        if (mUnityPlayer != null) mUnityPlayer.newIntent(intent);
    }

    @Override
    protected void onDestroy() {
        if (mIntro != null) mIntro.close();
        mIntro = null;
        if (sInstance == this) sInstance = null;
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
        mResumed = false;
        nativeSetPadY(0);
        if (mUnityPlayer != null) mUnityPlayer.pause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        mResumed = true;
        if (mInSettings) {
            mInSettings = false;
            startGame();
        }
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

    /** Unity reads the controller itself. This only copies the stick for the Achievements page, which scrolls with it. */
    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (event.isFromSource(InputDevice.SOURCE_JOYSTICK) && event.getActionMasked() == MotionEvent.ACTION_MOVE) {
            float down = 0;
            for (int axis : new int[] {MotionEvent.AXIS_Y, MotionEvent.AXIS_RZ, MotionEvent.AXIS_HAT_Y}) {
                float v = event.getAxisValue(axis);
                if (Math.abs(v) > Math.abs(down)) down = v;
            }
            nativeSetPadY(Math.abs(down) < 0.2f ? 0 : -down);
        }
        return super.dispatchGenericMotionEvent(event);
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
