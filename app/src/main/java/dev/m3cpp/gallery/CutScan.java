package dev.m3cpp.gallery;

import android.content.Context;
import android.graphics.Bitmap;
import android.os.Build;
import android.os.SystemClock;
import android.util.Log;
import com.google.android.gms.common.ConnectionResult;
import com.google.android.gms.common.GoogleApiAvailabilityLight;
import com.google.android.gms.tasks.Task;
import com.google.mlkit.common.MlKitException;
import com.google.mlkit.vision.common.InputImage;
import com.google.mlkit.vision.segmentation.subject.Subject;
import com.google.mlkit.vision.segmentation.subject.SubjectSegmentation;
import com.google.mlkit.vision.segmentation.subject.SubjectSegmentationResult;
import com.google.mlkit.vision.segmentation.subject.SubjectSegmenter;
import com.google.mlkit.vision.segmentation.subject.SubjectSegmenterOptions;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;

final class CutScan {
    private final SubjectSegmenter client;
    private final InputImage input;
    private Task<SubjectSegmentationResult> task;
    private long retry;

    private CutScan(Bitmap image) {
        input = InputImage.fromBitmap(image, 0);
        client = SubjectSegmentation.getClient(new SubjectSegmenterOptions.Builder()
            .enableMultipleSubjects(new SubjectSegmenterOptions.SubjectResultOptions.Builder()
                .enableConfidenceMask().build()).build());
    }

    static CutScan open(Context context, ByteBuffer rgba, int w, int h) {
        if (Build.VERSION.SDK_INT < 24 || GoogleApiAvailabilityLight.getInstance()
                .isGooglePlayServicesAvailable(context) != ConnectionResult.SUCCESS) return null;
        int[] argb = new int[w * h];
        rgba.order(ByteOrder.BIG_ENDIAN).asIntBuffer().get(argb);
        for (int i = 0; i < argb.length; i++) argb[i] = Integer.rotateRight(argb[i], 8);
        return new CutScan(Bitmap.createBitmap(argb, w, h, Bitmap.Config.ARGB_8888));
    }

    // The media worker polls so cancellation also interrupts a first-use model download.
    int count() {
        if (task == null) {
            if (SystemClock.elapsedRealtime() < retry) return -1;
            task = client.process(input);
        }
        if (!task.isComplete()) return -1;
        if (task.isSuccessful()) return task.getResult().getSubjects().size();
        Exception error = task.getException();
        if (error instanceof MlKitException && ((MlKitException) error).getErrorCode() == MlKitException.UNAVAILABLE) {
            retry = SystemClock.elapsedRealtime() + 2000;
            task = null;
            return -1;
        }
        Log.w("m3cpp", "Subject segmentation failed", error);
        throw new IllegalStateException("cut_unavailable", error);
    }

    static final class Mask {
        final int x, y, w, h;
        final byte[] alpha;

        Mask(Subject part) {
            x = part.getStartX();
            y = part.getStartY();
            w = part.getWidth();
            h = part.getHeight();
            FloatBuffer cover = part.getConfidenceMask();
            if (w <= 0 || h <= 0 || w > 768 || h > 768 || cover == null || cover.remaining() != w * h)
                throw new IllegalStateException("cut_mask");
            alpha = new byte[w * h];
            for (int i = 0; i < alpha.length; i++)
                alpha[i] = (byte)Math.round(255f * Math.max(0f, Math.min(1f, cover.get())));
        }
    }

    Mask mask(int index) { return new Mask(task.getResult().getSubjects().get(index)); }

    void close() { client.close(); }
}
