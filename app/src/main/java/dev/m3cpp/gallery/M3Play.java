package dev.m3cpp.gallery;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.SurfaceTexture;
import android.media.AudioAttributes;
import android.media.MediaMetadataRetriever;
import android.media.MediaPlayer;
import android.media.PlaybackParams;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Surface;
import java.io.IOException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;

final class M3Play {
    private static final int READY = 1, FAILED = 2, THUMBS = 6;
    private static native void onFrame(long tag);
    private static native void onState(long tag, int phase, int length, int pos, int rate,
                                       boolean playing, int w, int h);
    private static native void onThumb(long tag, int slot, int w, int h, int[] pixels);

    private final Context context;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService files = Executors.newSingleThreadExecutor();
    private final Runnable timer = this::tick;
    private MediaPlayer player;
    private Surface surface;
    private SurfaceTexture texture;
    private Future<?> thumbs;
    private long tag;
    private int ms, w, h, rate = 100, first, last;
    private boolean ready, playing, foreground, closed;
    private long notifyAt;

    M3Play(Context context) { this.context = context; }

    void open(long next, String value, SurfaceTexture target, int pos, int speed, boolean strip) {
        main.post(() -> {
            if (closed) return;
            release();
            tag = next;
            rate = speed;
            Uri uri = Uri.parse(value);
            try {
                player = new MediaPlayer();
                player.setAudioAttributes(new AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build());
                player.setDataSource(context, uri);
                if (target != null) {
                    texture = target;
                    target.setOnFrameAvailableListener(frame -> onFrame(next), main);
                    surface = new Surface(target);
                    player.setSurface(surface);
                    player.setOnVideoSizeChangedListener((media, wide, high) -> {
                        if (media != player) return;
                        w = wide;
                        h = high;
                        if (ready) report();
                    });
                }
                player.setOnPreparedListener(media -> {
                    if (media != player) return;
                    try {
                        ms = Math.max(0, media.getDuration());
                        if (ms == 0) throw new IllegalStateException("Missing media duration");
                        last = ms;
                        ready = true;
                        move(Math.min(pos, ms));
                        report();
                        if (target != null && strip) {
                            int len = ms;
                            thumbs = files.submit(() -> readStrip(next, uri, len));
                        }
                    } catch (RuntimeException error) { fail(error); }
                });
                player.setOnSeekCompleteListener(media -> {
                    if (media == player) reportSafe();
                });
                player.setOnCompletionListener(media -> {
                    if (media != player) return;
                    playing = false;
                    main.removeCallbacks(timer);
                    reportSafe();
                });
                player.setOnErrorListener((media, code, detail) -> {
                    if (media == player) fail(new IOException("MediaPlayer " + code + "/" + detail));
                    return true;
                });
                player.prepareAsync();
            } catch (IOException | RuntimeException error) { fail(error); }
        });
    }

    void play(long id, boolean run, int from, int to) {
        main.post(() -> {
            if (id != tag || !ready) return;
            try {
                first = Math.max(0, Math.min(from, ms));
                last = Math.max(first, Math.min(to, ms));
                if (!run || !foreground || first == last) {
                    pause();
                    return;
                }
                int pos = player.getCurrentPosition();
                if (pos < first || pos >= last - 25) move(first);
                if (Build.VERSION.SDK_INT >= 23) applyRate();
                player.start();
                playing = true;
                notifyAt = 0;
                main.removeCallbacks(timer);
                main.postDelayed(timer, 32);
                report();
            } catch (RuntimeException error) { fail(error); }
        });
    }

    void seek(long id, int pos) {
        main.post(() -> {
            if (id != tag || !ready) return;
            try { move(Math.max(0, Math.min(pos, ms))); }
            catch (RuntimeException error) { fail(error); }
        });
    }

    void speed(long id, int percent) {
        main.post(() -> {
            if (id != tag || !ready || Build.VERSION.SDK_INT < 23) return;
            try {
                rate = Math.max(50, Math.min(percent, 300));
                if (playing) applyRate();
                report();
            } catch (RuntimeException error) { fail(error); }
        });
    }

    private void applyRate() {
        player.setPlaybackParams(new PlaybackParams().allowDefaults().setSpeed(rate / 100f).setPitch(1f));
    }

    private void move(int pos) {
        if (Build.VERSION.SDK_INT >= 26) player.seekTo(pos, MediaPlayer.SEEK_CLOSEST);
        else player.seekTo(pos);
    }

    private void tick() {
        if (!playing) return;
        try {
            int pos = player.getCurrentPosition();
            if (pos >= last) {
                pause();
                if (last < ms) move(last);
                return;
            }
            long now = android.os.SystemClock.uptimeMillis();
            if (now >= notifyAt) {
                report();
                notifyAt = now + 160;
            }
            int until = (int)((last - pos) * 100L / rate);
            main.postDelayed(timer, Math.max(12, Math.min(64, until)));
        } catch (RuntimeException error) { fail(error); }
    }

    private void pause() {
        main.removeCallbacks(timer);
        if (!playing) return;
        player.pause();
        playing = false;
        report();
    }

    private void report() {
        onState(tag, READY, ms, player.getCurrentPosition(), rate, playing, w, h);
    }

    private void reportSafe() {
        try { report(); }
        catch (RuntimeException error) { fail(error); }
    }

    private void fail(Exception error) {
        Log.w("m3cpp", "Media playback failed", error);
        if (tag != 0) onState(tag, FAILED, ms, 0, rate, false, 0, 0);
        release();
    }

    void front(boolean visible) {
        foreground = visible;
        if (!visible) {
            try { pause(); }
            catch (RuntimeException error) { fail(error); }
        }
    }

    void close(long id) { main.post(() -> { if (id == tag) release(); }); }

    void destroy() {
        closed = true;
        release();
        files.shutdownNow();
    }

    private void release() {
        main.removeCallbacks(timer);
        if (thumbs != null) thumbs.cancel(true);
        thumbs = null;
        if (player != null) player.release();
        if (surface != null) surface.release();
        if (texture != null) texture.setOnFrameAvailableListener(null);
        player = null;
        surface = null;
        texture = null;
        ready = playing = false;
        tag = 0;
        ms = w = h = first = last = 0;
    }

    private void readStrip(long id, Uri uri, int length) {
        MediaMetadataRetriever meta = new MediaMetadataRetriever();
        try {
            meta.setDataSource(context, uri);
            for (int i = 0; i < THUMBS && !Thread.currentThread().isInterrupted(); ++i) {
                long stamp = (2L * i + 1) * length * 1000 / (2L * THUMBS);
                final int mode = MediaMetadataRetriever.OPTION_CLOSEST_SYNC;
                Bitmap frame = Build.VERSION.SDK_INT >= 27 ? meta.getScaledFrameAtTime(stamp, mode, 96, 96)
                    : meta.getFrameAtTime(stamp, mode);
                if (frame == null) continue;
                try {
                    int w = frame.getWidth(), h = frame.getHeight();
                    int edge = Math.max(w, h);
                    if (edge > 96) {
                        Bitmap scaled = Bitmap.createScaledBitmap(frame, Math.max(1, w * 96 / edge),
                            Math.max(1, h * 96 / edge), true);
                        frame.recycle();
                        frame = scaled;
                        w = frame.getWidth();
                        h = frame.getHeight();
                    }
                    int[] pixels = new int[w * h];
                    frame.getPixels(pixels, 0, w, 0, 0, w, h);
                    onThumb(id, i, w, h, pixels);
                } finally {
                    frame.recycle();
                }
            }
        } catch (RuntimeException error) {
            Log.w("m3cpp", "Could not decode video thumbnails", error);
        } finally {
            try { meta.release(); }
            catch (Exception error) { Log.w("m3cpp", "Could not release the thumbnail decoder", error); }
        }
    }
}
