package com.unity3d.player;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.Settings;
import android.util.Log;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * Keeps saves, achievements and settings files in a folder named CCRUR at the top of the device's storage, where file managers
 * can reach it and where it stays when the app is removed. That needs Android's permission. Without it, everything stays in the
 * app's private folders, as before.
 */
final class SaveFolder {
    private static final String TAG = "CcrReUnited";
    private static final String NAME = "CCRUR";
    private static final String PREFS = "save_folder";
    private static final String ASKED = "asked";
    static final int REQUEST = 27890;

    private SaveFolder() {
    }

    static boolean allowed(Activity act) {
        if (Build.VERSION.SDK_INT >= 30) return Environment.isExternalStorageManager();
        return act.checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    /** Asks only once. Permission given later in Android's settings also counts. */
    static boolean shouldAsk(Activity act) {
        return !allowed(act) && !prefs(act).getBoolean(ASKED, false);
    }

    private static SharedPreferences prefs(Activity act) {
        return act.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    /**
     * Exactly one of these follows: declined runs, onRequestPermissionsResult is called (Android 10 and older), or the
     * activity resumes after Android's settings screen (opened ran first).
     */
    static void ask(Activity act, Runnable opened, Runnable declined) {
        prefs(act).edit().putBoolean(ASKED, true).commit();
        new AlertDialog.Builder(act)
                .setTitle("Where to keep your saves")
                .setMessage("The game can keep your saves in a folder named CCRUR on your device's storage. You can then open, copy "
                        + "and back them up, and they stay if you remove the app.\n\nFor this, Android must allow the game to access "
                        + "files. Without it, saves stay in the app's private storage.")
                .setCancelable(false)
                .setPositiveButton("Use the CCRUR folder", (d, w) -> {
                    if (Build.VERSION.SDK_INT < 30) {
                        act.requestPermissions(new String[] {Manifest.permission.WRITE_EXTERNAL_STORAGE}, REQUEST);
                    } else if (open(act, new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                                    Uri.parse("package:" + act.getPackageName())))
                            || open(act, new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION))) {
                        opened.run();
                    } else {
                        declined.run();
                    }
                })
                .setNegativeButton("Keep private", (d, w) -> declined.run())
                .show();
    }

    private static boolean open(Activity act, Intent intent) {
        try {
            act.startActivity(intent);
            return true;
        } catch (RuntimeException e) {
            Log.w(TAG, "saves: no settings screen: " + e);
            return false;
        }
    }

    /** The folder to use, or null for the app's private folders. A new folder starts with copies of the private files. */
    static File get(Activity act) {
        if (!allowed(act)) return null;
        File root = Environment.getExternalStorageDirectory();
        File dir = new File(root, NAME);
        try {
            String[] had = dir.list();
            if (had == null || had.length == 0) {
                // Copy next to it and rename at the end, so that an interrupted copy is never mistaken for the real folder.
                File part = new File(root, NAME + ".part");
                if (!part.isDirectory() && !part.mkdirs()) throw new IOException("cannot create " + part);
                int n = 0;
                File own = act.getExternalFilesDir(null);
                if (own != null) n += copyAll(own, part);
                for (String name : new String[] {"achievements.json", "player_name.txt", "multiplayer_server.txt"}) {
                    File f = new File(act.getFilesDir(), name);
                    if (f.isFile()) {
                        copy(f, new File(part, name));
                        n++;
                    }
                }
                if (dir.isDirectory() && !dir.delete()) throw new IOException("cannot replace the empty " + dir);
                if (!part.renameTo(dir)) throw new IOException("cannot rename " + part);
                Log.i(TAG, "saves: copied " + n + " files to " + dir);
            }
            File probe = new File(dir, ".write_test");
            try (OutputStream out = new FileOutputStream(probe)) {
                out.write('1');
            }
            probe.delete();
            return dir;
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "saves: cannot use " + dir + ", staying private: " + e);
            return null;
        }
    }

    private static int copyAll(File from, File to) throws IOException {
        int n = 0;
        File[] files = from.listFiles();
        if (files == null) return 0;
        for (File f : files) {
            if (f.isDirectory()) {
                if (f.getName().equals("il2cpp") || f.getName().equals("Unity")) continue;     // the engine's own working files
                File sub = new File(to, f.getName());
                if (!sub.isDirectory() && !sub.mkdirs()) throw new IOException("cannot create " + sub);
                n += copyAll(f, sub);
            } else {
                copy(f, new File(to, f.getName()));
                n++;
            }
        }
        return n;
    }

    private static void copy(File from, File to) throws IOException {
        byte[] buf = new byte[65536];
        try (InputStream in = new FileInputStream(from); OutputStream out = new FileOutputStream(to)) {
            for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
        }
        to.setLastModified(from.lastModified());
        Log.i(TAG, "saves: " + from + " (" + from.length() + " bytes)");
    }
}
