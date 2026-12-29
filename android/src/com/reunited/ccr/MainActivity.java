package com.reunited.ccr;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.Color;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;
import android.os.Build;
import android.os.Bundle;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

public class MainActivity extends Activity implements SurfaceHolder.Callback, Runnable {
    private static final int SAMPLE_RATE = 22050;
    private static final String[] MODE_NAMES = {"Puzzle", "Challenge", "Battle", "Boss"};

    private static final class BoardEntry {
        final String file;
        final String title;
        final int mode;
        final boolean story;

        BoardEntry(String file, String title, int mode, boolean story) {
            this.file = file;
            this.title = title;
            this.mode = mode;
            this.story = story;
        }
    }

    private long handle = 0;
    private SurfaceView surfaceView;
    private TextView hudText;
    private Button playButton;
    private ZipFile boardZip;
    private final List<BoardEntry> boards = new ArrayList<>();
    private final java.util.Map<String, Integer> solved = new java.util.HashMap<>();
    private int currentIndex = 0;
    private String edition = "";

    private volatile boolean running = false;
    private volatile boolean playing = false;
    private volatile boolean surfaceReady = false;
    private Thread renderThread;
    private final ExecutorService audioExec = Executors.newSingleThreadExecutor();
    private AudioTrack audioTrack;
    private final short[] pcmBuf = new short[SAMPLE_RATE / 4 + 64];
    private long lastTouchNanos = 0;
    private float viewDpi = 320.0f;
    private OnBackInvokedCallback backCallback;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        DisplayMetrics dm = getResources().getDisplayMetrics();
        viewDpi = dm.xdpi > 10.0f ? dm.xdpi : dm.densityDpi;
        handle = NativeBridge.nativeCreate(Math.max(1, dm.widthPixels), Math.max(1, dm.heightPixels), viewDpi);

        loadProgress();
        loadBoardArchive();

        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(Color.rgb(18, 24, 52));

        surfaceView = new SurfaceView(this);
        surfaceView.getHolder().addCallback(this);
        surfaceView.setOnTouchListener(this::handleTouch);
        root.addView(surfaceView, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        LinearLayout bar = new LinearLayout(this);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setBackgroundColor(Color.argb(175, 16, 22, 48));
        int pad = dp(6);
        bar.setPadding(pad, pad, pad, pad);

        bar.addView(makeButton("Levels", v -> showBoardPicker()));
        bar.addView(makeButton("<", v -> switchBoard(-1)));
        bar.addView(makeButton(">", v -> switchBoard(1)));
        playButton = makeButton("Play", v -> togglePlay());
        bar.addView(playButton);
        bar.addView(makeButton("Reset", v -> resetBoard(false)));
        bar.addView(makeButton("Clear", v -> resetBoard(true)));

        hudText = new TextView(this);
        hudText.setTextColor(Color.WHITE);
        hudText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        hudText.setPadding(dp(10), 0, dp(4), 0);
        hudText.setSingleLine(true);
        bar.addView(hudText, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));

        FrameLayout.LayoutParams barParams = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP);
        root.addView(bar, barParams);

        setContentView(root);
        initAudio();
        if (!boards.isEmpty()) selectBoard(0);

        if (Build.VERSION.SDK_INT >= 33) {
            backCallback = () -> {
                if (handle != 0 && NativeBridge.nativeBack(handle) == 3) {
                    finish();
                }
            };
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                    OnBackInvokedDispatcher.PRIORITY_DEFAULT, backCallback);
        }
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }

    private Button makeButton(String label, View.OnClickListener listener) {
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        b.setPadding(dp(10), dp(4), dp(10), dp(4));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.rightMargin = dp(4);
        b.setLayoutParams(lp);
        b.setOnClickListener(listener);
        return b;
    }

    private void initAudio() {
        int minBuf = AudioTrack.getMinBufferSize(
                SAMPLE_RATE, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT);
        int bufSize = Math.max(minBuf, pcmBuf.length * 2);
        audioTrack = new AudioTrack.Builder()
                .setAudioAttributes(new AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_GAME)
                        .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
                        .build())
                .setAudioFormat(new AudioFormat.Builder()
                        .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                        .setSampleRate(SAMPLE_RATE)
                        .setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
                        .build())
                .setBufferSizeInBytes(bufSize)
                .setTransferMode(AudioTrack.MODE_STREAM)
                .build();
        audioTrack.play();
    }

    private void playPendingEvents() {
        if (handle == 0) return;
        final int mask = NativeBridge.nativeConsumeEvents(handle);
        if (mask == 0 || audioTrack == null) return;
        audioExec.execute(() -> {
            synchronized (pcmBuf) {
                int n = NativeBridge.nativeSynthPcm(mask, pcmBuf, SAMPLE_RATE);
                if (n > 0 && audioTrack != null) {
                    try {
                        audioTrack.write(pcmBuf, 0, n);
                    } catch (Throwable ignored) {}
                }
            }
        });
    }

    private void loadBoardArchive() {
        try {
            File cache = new File(getCacheDir(), "boards.zip");
            long assetLen = -1;
            try (InputStream is = getAssets().open("boards.zip")) {
                if (!cache.exists() || cache.length() == 0) {
                    try (FileOutputStream fos = new FileOutputStream(cache)) {
                        byte[] tmp = new byte[65536];
                        int r;
                        while ((r = is.read(tmp)) > 0) fos.write(tmp, 0, r);
                    }
                }
                assetLen = cache.length();
            }
            if (assetLen <= 0) return;
            boardZip = new ZipFile(cache);
            ZipEntry mf = boardZip.getEntry("manifest.json");
            if (mf != null) {
                String jsonStr = new String(readEntry(mf), StandardCharsets.UTF_8);
                JSONObject root = new JSONObject(jsonStr);
                edition = root.optString("edition", "");
                JSONArray arr = root.optJSONArray("boards");
                if (arr != null) {
                    for (int i = 0; i < arr.length(); i++) {
                        JSONObject obj = arr.getJSONObject(i);
                        boards.add(new BoardEntry(
                                obj.getString("file"),
                                obj.optString("title", obj.getString("file")),
                                obj.optInt("mode", 255),
                                obj.optBoolean("story", false)));
                    }
                }
            }
        } catch (Throwable e) {
            if (hudText != null) hudText.setText("Load error: " + e.getMessage());
        }
    }

    private byte[] readEntry(ZipEntry entry) throws Exception {
        try (InputStream is = boardZip.getInputStream(entry);
             ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] tmp = new byte[16384];
            int r;
            while ((r = is.read(tmp)) > 0) out.write(tmp, 0, r);
            return out.toByteArray();
        }
    }

    private void loadProgress() {
        File f = new File(getFilesDir(), "progress.json");
        if (!f.exists()) return;
        try (FileInputStream fis = new FileInputStream(f);
             ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] tmp = new byte[4096];
            int r;
            while ((r = fis.read(tmp)) > 0) out.write(tmp, 0, r);
            JSONObject obj = new JSONObject(new String(out.toByteArray(), StandardCharsets.UTF_8));
            JSONArray keys = obj.names();
            if (keys != null) {
                for (int i = 0; i < keys.length(); i++) {
                    String k = keys.getString(i);
                    int v = obj.optInt(k, obj.optBoolean(k, false) ? 1 : 0);
                    if (v > 0) solved.put(k, v);
                }
            }
        } catch (Throwable ignored) {}
    }

    private void markSolved(String file, int stars) {
        int prev = solved.getOrDefault(file, 0);
        int next = Math.max(1, Math.min(3, stars));
        if (next <= prev) return;
        solved.put(file, next);
        try {
            JSONObject obj = new JSONObject();
            for (java.util.Map.Entry<String, Integer> e : solved.entrySet()) obj.put(e.getKey(), e.getValue());
            File f = new File(getFilesDir(), "progress.json");
            try (FileOutputStream fos = new FileOutputStream(f)) {
                fos.write(obj.toString().getBytes(StandardCharsets.UTF_8));
            }
        } catch (Throwable ignored) {}
    }

    private String starString(String file) {
        int n = solved.getOrDefault(file, 0);
        if (n <= 0) return "";
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < n; i++) sb.append('\u2605');
        sb.append(' ');
        return sb.toString();
    }

    private void selectBoard(int index) {
        if (boards.isEmpty() || boardZip == null || handle == 0) return;
        currentIndex = ((index % boards.size()) + boards.size()) % boards.size();
        BoardEntry be = boards.get(currentIndex);
        try {
            ZipEntry entry = boardZip.getEntry(be.file);
            if (entry != null) {
                byte[] data = readEntry(entry);
                NativeBridge.nativeLoadBoard(handle, data);
                playing = false;
                if (playButton != null) playButton.setText("Play");
                updateHud(NativeBridge.nativeStatus(handle));
            }
        } catch (Throwable e) {
            if (hudText != null) hudText.setText("Board error: " + e.getMessage());
        }
    }

    private void switchBoard(int delta) {
        selectBoard(currentIndex + delta);
    }

    private void showBoardPicker() {
        if (boards.isEmpty()) return;
        String[] labels = new String[boards.size()];
        for (int i = 0; i < boards.size(); i++) {
            BoardEntry be = boards.get(i);
            String star = starString(be.file);
            String mode = (be.mode >= 0 && be.mode < MODE_NAMES.length) ? MODE_NAMES[be.mode] : "Level";
            labels[i] = star + be.title + " [" + mode + "]";
        }
        new AlertDialog.Builder(this)
                .setTitle("Boards (" + edition + ": " + boards.size() + ")")
                .setSingleChoiceItems(labels, currentIndex, (d, which) -> {
                    selectBoard(which);
                    d.dismiss();
                })
                .setNegativeButton("Close", null)
                .show();
    }

    private void togglePlay() {
        playing = !playing;
        playButton.setText(playing ? "Pause" : "Play");
    }

    private void resetBoard(boolean clearArrows) {
        playing = false;
        playButton.setText("Play");
        if (handle != 0) {
            NativeBridge.nativeReset(handle, clearArrows);
            updateHud(NativeBridge.nativeStatus(handle));
        }
    }

    private boolean handleTouch(View v, MotionEvent ev) {
        if (handle == 0) return false;
        long now = System.nanoTime();
        float dt = lastTouchNanos == 0 ? 0.016f : Math.min(0.1f, (now - lastTouchNanos) * 1e-9f);
        lastTouchNanos = now;

        int action = ev.getActionMasked();
        int actionIdx = ev.getActionIndex();
        int count = Math.min(ev.getPointerCount(), 16);
        int[] ids = new int[count];
        float[] xs = new float[count];
        float[] ys = new float[count];
        int[] phases = new int[count];
        float[] pressures = new float[count];

        for (int i = 0; i < count; i++) {
            ids[i] = ev.getPointerId(i);
            xs[i] = ev.getX(i);
            ys[i] = ev.getY(i);
            pressures[i] = ev.getPressure(i);
            if (action == MotionEvent.ACTION_CANCEL) {
                phases[i] = 4;
            } else if (action == MotionEvent.ACTION_DOWN || (action == MotionEvent.ACTION_POINTER_DOWN && i == actionIdx)) {
                phases[i] = 0;
            } else if (action == MotionEvent.ACTION_UP || (action == MotionEvent.ACTION_POINTER_UP && i == actionIdx)) {
                phases[i] = 3;
            } else if (action == MotionEvent.ACTION_MOVE) {
                phases[i] = 1;
            } else {
                phases[i] = 2;
            }
        }
        NativeBridge.nativeTouch(handle, ids, xs, ys, phases, pressures, count, dt);
        playPendingEvents();
        return true;
    }

    @Override
    @SuppressWarnings("deprecation")
    public void onBackPressed() {
        if (handle != 0 && NativeBridge.nativeBack(handle) != 3) {
            return;
        }
        super.onBackPressed();
    }

    private void updateHud(int[] st) {
        if (st == null || st.length < 6 || hudText == null || boards.isEmpty()) return;
        BoardEntry be = boards.get(currentIndex);
        String state = st[5] == 1 ? "WIN!" : (st[5] == -1 ? "FAIL" : (playing ? "RUN" : "EDIT"));
        int[] ex = NativeBridge.nativeExtraStatus(handle);
        if (st[5] == 1) {
            markSolved(be.file, (ex != null && ex.length >= 2) ? ex[1] : 1);
            playing = false;
            playButton.setText("Play");
        }
        String star = starString(be.file);
        String bonus = (ex != null && ex.length >= 4 && ex[3] > 0) ? (" B:" + ex[2] + "/" + ex[3]) : "";
        hudText.setText(star + be.title + " | " + state + " | T:" + st[0] + " R:" + st[2] + " D:" + st[3] + " A:" + st[4] + bonus);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        surfaceReady = true;
        startLoop();
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        if (handle != 0) NativeBridge.nativeResize(handle, width, height, viewDpi);
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        surfaceReady = false;
        stopLoop();
    }

    private void startLoop() {
        if (running) return;
        running = true;
        renderThread = new Thread(this, "ccr-render");
        renderThread.start();
    }

    private void stopLoop() {
        running = false;
        if (renderThread != null) {
            try { renderThread.join(500); } catch (InterruptedException ignored) {}
            renderThread = null;
        }
    }

    @Override
    public void run() {
        long prev = System.nanoTime();
        float tickAcc = 0.0f;
        int hudCounter = 0;
        while (running) {
            long now = System.nanoTime();
            float dt = Math.min(0.1f, (now - prev) * 1e-9f);
            prev = now;

            if (handle != 0) {
                NativeBridge.nativeTouch(handle, null, null, null, null, null, 0, dt);
                if (playing) {
                    tickAcc += dt;
                    if (tickAcc >= 0.25f) {
                        tickAcc -= 0.25f;
                        int[] st = NativeBridge.nativeStep(handle, 1);
                        playPendingEvents();
                        if (st != null) runOnUiThread(() -> updateHud(st));
                    }
                }
                if (surfaceReady) {
                    Surface surf = surfaceView.getHolder().getSurface();
                    if (surf != null && surf.isValid()) {
                        float interp = playing ? Math.min(1.0f, tickAcc / 0.25f) : 1.0f;
                        NativeBridge.nativeRenderToSurfaceEx(handle, surf, interp);
                    }
                }
                if (++hudCounter >= 15) {
                    hudCounter = 0;
                    int[] st = NativeBridge.nativeStatus(handle);
                    if (st != null) runOnUiThread(() -> updateHud(st));
                }
            }
            long frameMs = (System.nanoTime() - now) / 1_000_000L;
            if (frameMs < 16) {
                try { Thread.sleep(16 - frameMs); } catch (InterruptedException ignored) {}
            }
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (surfaceReady) startLoop();
    }

    @Override
    protected void onPause() {
        stopLoop();
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        stopLoop();
        if (Build.VERSION.SDK_INT >= 33 && backCallback != null) {
            getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback(backCallback);
        }
        audioExec.shutdownNow();
        if (audioTrack != null) {
            try { audioTrack.stop(); audioTrack.release(); } catch (Throwable ignored) {}
            audioTrack = null;
        }
        if (boardZip != null) {
            try { boardZip.close(); } catch (Throwable ignored) {}
            boardZip = null;
        }
        if (handle != 0) {
            NativeBridge.nativeDestroy(handle);
            handle = 0;
        }
        super.onDestroy();
    }
}
