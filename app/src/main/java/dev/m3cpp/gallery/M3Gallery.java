package dev.m3cpp.gallery;

import android.app.NativeActivity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.net.Uri;
import android.os.Build;
import android.util.Log;
import java.io.IOException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class M3Gallery extends NativeActivity {
    private static final int PICK = 708;
    private static final int PHOTO = 0, VIDEO = 1, AUDIO = 2;

    static { System.loadLibrary("m3demo"); }

    private static native void onPick(long tag, String uri, String title, int w, int h, int[] argb, String issue);
    private final ExecutorService files = Executors.newSingleThreadExecutor();
    final M3Play clips = new M3Play(this);
    final M3Cam camera = new M3Cam(this);
    private long pickTag;
    private int pickKind;

    void pickMedia(long tag, int kind) {
        runOnUiThread(() -> startPick(tag, kind));
    }

    void decode(Runnable task) { files.execute(task); }

    private void startPick(long tag, int kind) {
        if (isFinishing() || isDestroyed() || pickTag != 0) {
            onPick(tag, null, null, 0, 0, null, "A media picker is already open.");
            return;
        }
        final String mime = kind == PHOTO ? "image/*" : kind == VIDEO ? "video/*" : "audio/*";
        pickTag = tag;
        pickKind = kind;
        if (Build.VERSION.SDK_INT >= 33 && kind != AUDIO) {
            try {
                startActivityForResult(new Intent("android.provider.action.PICK_IMAGES").setType(mime), PICK);
                return;
            } catch (ActivityNotFoundException error) {
                Log.i("m3cpp", "Using the document picker");
            }
        }
        try {
            startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                .setType(mime).addCategory(Intent.CATEGORY_OPENABLE), PICK);
        } catch (ActivityNotFoundException | SecurityException error) {
            pickTag = 0;
            Log.w("m3cpp", "Could not open the media picker", error);
            onPick(tag, null, null, 0, 0, null, "Could not open the media picker.");
        }
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK || pickTag == 0) return;
        long tag = pickTag;
        int kind = pickKind;
        pickTag = 0;
        Uri uri = result == RESULT_OK && data != null ? data.getData() : null;
        if (uri == null) {
            onPick(tag, null, null, 0, 0, null, null);
            return;
        }
        files.execute(() -> readPick(tag, kind, uri));
    }

    private void readPick(long tag, int kind, Uri uri) {
        try {
            if (kind != PHOTO) {
                String title = M3Pick.title(getContentResolver(), uri, kind == VIDEO ? "Video" : "Audio");
                onPick(tag, uri.toString(), title, 0, 0, null, null);
                return;
            }
            final Bitmap pic = M3Pick.photo(getContentResolver(), uri);
            try {
                int w = pic.getWidth(), h = pic.getHeight();
                int[] argb = new int[w * h];
                pic.getPixels(argb, 0, w, 0, 0, w, h);
                onPick(tag, null, null, w, h, argb, null);
            } finally {
                pic.recycle();
            }
        } catch (IOException | RuntimeException error) {
            Log.w("m3cpp", "Could not open selected media", error);
            onPick(tag, null, null, 0, 0, null, "Could not open the selected file.");
        }
    }

    @Override protected void onDestroy() {
        camera.destroy();
        clips.destroy();
        files.shutdown();
        super.onDestroy();
    }

    @Override protected void onResume() {
        super.onResume();
        clips.front(true);
        camera.front(true);
    }

    @Override protected void onPause() {
        camera.front(false);
        clips.front(false);
        super.onPause();
    }

    @Override public void onConfigurationChanged(Configuration config) {
        super.onConfigurationChanged(config);
        camera.rotate();
    }

    @Override public void onRequestPermissionsResult(int request, String[] names, int[] grants) {
        super.onRequestPermissionsResult(request, names, grants);
        if (request == M3Cam.ACCESS || request == M3Cam.MIC) camera.permission(request);
    }
}
