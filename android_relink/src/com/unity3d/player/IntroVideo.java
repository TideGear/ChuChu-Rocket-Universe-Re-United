package com.unity3d.player;

import android.app.Activity;
import android.content.res.AssetFileDescriptor;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.media.MediaPlayer;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.ViewGroup;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.util.ArrayList;
import java.util.List;

/**
 * Plays the game's intro above the game with Android's own video player.
 *
 * The game has the intro in nine sizes, all HEVC at 60 frames per second and stored one after the other in Unity's
 * sharedassets0.resource. Not every phone can decode every size, so this tries up to three: the best fit for the screen that
 * the decoder claims to support, then smaller ones. Touches pass through to the game, which decides whether they skip the intro.
 */
final class IntroVideo implements SurfaceHolder.Callback {
    private static final String TAG = "CcrReUnited";
    private static final String FILE = "bin/Data/sharedassets0.resource";
    private static final int START_TIMEOUT_MS = 4000;
    private static final int TOTAL_TIMEOUT_MS = 20000;   // the game waits for us, so never keep it longer than this

    private static final class Clip {
        long offset, size;
        int width, height;
        double shape() { return (double) width / height; }
    }

    private final Activity act;
    private final Runnable done;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final Runnable timeout = () -> next("did not start in time");
    private final Runnable giveUp = () -> {
        Log.w(TAG, "intro: gave up waiting");
        finish();
    };
    private final SurfaceView view;
    private List<Clip> clips = new ArrayList<>();
    private int current = 0;
    private int resumeAt = 0;
    private boolean surfaceReady, clipsReady, closed, finished;
    private MediaPlayer player;

    IntroVideo(Activity act, Runnable done) {
        this.act = act;
        this.done = done;
        ui.postDelayed(giveUp, TOTAL_TIMEOUT_MS);
        view = new SurfaceView(act);
        view.setZOrderMediaOverlay(true);
        view.getHolder().addCallback(this);
        act.addContentView(view, new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        int w = act.getWindow().getDecorView().getWidth(), h = act.getWindow().getDecorView().getHeight();
        final int width = Math.max(w, h), height = Math.max(1, Math.min(w, h));
        new Thread(() -> {
            List<Clip> found = new ArrayList<>();
            try {
                found = choose(readClips(), width, height);
            } catch (Exception e) {
                Log.w(TAG, "intro: cannot read the clips: " + e);
            }
            final List<Clip> list = found;
            ui.post(() -> {
                clips = list;
                clipsReady = true;
                if (clips.isEmpty()) finish();
                else play();
            });
        }, "IntroClips").start();
    }

    /** Remove the picture. Safe to call twice. */
    void close() {
        if (closed) return;
        closed = true;
        ui.removeCallbacks(giveUp);
        release();
        ViewGroup parent = (ViewGroup) view.getParent();
        if (parent != null) parent.removeView(view);
    }

    /** Tell the game to go on. The last frame stays up until the game calls close(). */
    private void finish() {
        if (finished || closed) return;
        finished = true;
        ui.removeCallbacks(giveUp);
        ui.removeCallbacks(timeout);
        done.run();
    }

    private void release() {
        ui.removeCallbacks(timeout);
        if (player != null) player.release();
        player = null;
    }

    private void next(String why) {
        if (finished || closed) return;
        Clip c = clips.get(current);
        Log.w(TAG, "intro: " + c.width + "x" + c.height + " " + why);
        release();
        resumeAt = 0;
        if (++current < clips.size()) play();
        else finish();
    }

    private void play() {
        if (!surfaceReady || !clipsReady || finished || closed || player != null) return;
        final Clip c = clips.get(current);
        final MediaPlayer p = new MediaPlayer();
        player = p;
        ui.postDelayed(timeout, START_TIMEOUT_MS);
        p.setOnErrorListener((mp, what, extra) -> {
            if (mp == player) next("failed (" + what + ", " + extra + ")");
            return true;
        });
        p.setOnInfoListener((mp, what, extra) -> {
            if (mp == player && what == MediaPlayer.MEDIA_INFO_VIDEO_RENDERING_START) {
                ui.removeCallbacks(timeout);
                Log.i(TAG, "intro: playing " + c.width + "x" + c.height);
            }
            return false;
        });
        p.setOnCompletionListener(mp -> {
            if (mp == player) finish();
        });
        p.setOnPreparedListener(mp -> {
            if (mp != player) return;
            if (resumeAt > 0) mp.seekTo(resumeAt);
            mp.start();
        });
        try (AssetFileDescriptor fd = act.getAssets().openFd(FILE)) {
            p.setDataSource(fd.getFileDescriptor(), fd.getStartOffset() + c.offset, c.size);
            p.setDisplay(view.getHolder());
            p.prepareAsync();
        } catch (IOException | RuntimeException e) {
            next("cannot be opened: " + e);
        }
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        surfaceReady = true;
        play();
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
    }

    /** The app went to the background: continue from here when it returns. */
    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        surfaceReady = false;
        if (player != null) {
            try {
                resumeAt = player.getCurrentPosition();
            } catch (IllegalStateException ignored) {
            }
        }
        release();
    }

    /** The file is a row of MP4 files. Each starts with an "ftyp" box. */
    private List<Clip> readClips() throws IOException {
        List<Clip> out = new ArrayList<>();
        try (AssetFileDescriptor fd = act.getAssets().openFd(FILE)) {
            FileChannel ch = new FileInputStream(fd.getFileDescriptor()).getChannel();   // closed with fd, which owns the file
            long start = fd.getStartOffset(), total = fd.getLength(), pos = 0;
            ByteBuffer head = ByteBuffer.allocate(16);
            Clip clip = null;
            while (pos + 16 <= total) {
                head.clear();
                if (ch.read(head, start + pos) < 16) break;
                long size = head.getInt(0) & 0xffffffffL;
                int type = head.getInt(4);
                if (size == 1) size = head.getLong(8);
                if (size < 8 || size > total - pos) break;
                if (type == 0x66747970) {
                    clip = new Clip();
                    clip.offset = pos;
                    out.add(clip);
                }
                if (clip == null) break;
                pos += size;
                clip.size = pos - clip.offset;
            }
            for (Clip c : out) {
                MediaExtractor ex = new MediaExtractor();
                try {
                    ex.setDataSource(fd.getFileDescriptor(), start + c.offset, c.size);
                    for (int i = 0; i < ex.getTrackCount(); i++) {
                        MediaFormat f = ex.getTrackFormat(i);
                        String mime = f.getString(MediaFormat.KEY_MIME);
                        if (mime == null || !mime.startsWith("video/")) continue;
                        c.width = f.getInteger(MediaFormat.KEY_WIDTH);
                        c.height = f.getInteger(MediaFormat.KEY_HEIGHT);
                    }
                } finally {
                    ex.release();
                }
            }
        }
        out.removeIf(c -> c.width <= 0 || c.height <= 0);
        return out;
    }

    private static boolean better(Clip a, Clip b, double shape, int width) {
        long da = Math.round(Math.abs(a.shape() - shape) * 10), db = Math.round(Math.abs(b.shape() - shape) * 10);
        if (da != db) return da < db;
        return Math.abs(a.width - width) < Math.abs(b.width - width);
    }

    private static Clip best(List<Clip> all, double shape, int width, int widest, MediaCodecInfo.VideoCapabilities caps) {
        Clip r = null;
        for (Clip c : all) {
            if (c.width > widest) continue;
            if (caps != null && !caps.areSizeAndRateSupported(c.width, c.height, 60)) continue;
            if (r == null || better(c, r, shape, width)) r = c;
        }
        return r;
    }

    private static List<Clip> choose(List<Clip> all, int width, int height) {
        MediaCodecInfo.VideoCapabilities caps = null;
        for (MediaCodecInfo info : new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos()) {
            if (info.isEncoder()) continue;
            for (String type : info.getSupportedTypes()) {
                if (caps == null && type.equalsIgnoreCase(MediaFormat.MIMETYPE_VIDEO_HEVC)) {
                    caps = info.getCapabilitiesForType(type).getVideoCapabilities();
                }
            }
        }
        double shape = (double) width / height;
        Clip smallest = null;
        for (Clip c : all) if (smallest == null || c.width < smallest.width) smallest = c;
        List<Clip> out = new ArrayList<>();
        for (Clip c : new Clip[] {best(all, shape, width, Integer.MAX_VALUE, caps), best(all, shape, width, 1920, null), smallest}) {
            if (c != null && !out.contains(c)) out.add(c);
        }
        return out;
    }
}
