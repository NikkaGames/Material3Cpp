package dev.m3cpp.gallery;

import android.content.ContentResolver;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.ColorSpace;
import android.graphics.ImageDecoder;
import android.graphics.Matrix;
import android.net.Uri;
import android.os.Build;
import android.provider.OpenableColumns;
import android.util.Log;
import androidx.exifinterface.media.ExifInterface;
import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;

final class M3Pick {
    private static final int SIDE = 768;
    private static final int SHOT = 1600;

    private M3Pick() {}

    static String title(ContentResolver reader, Uri uri, String fallback) {
        try (Cursor rows = reader.query(uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (rows != null && rows.moveToFirst()) {
                String title = rows.getString(0);
                if (title != null && !title.isEmpty()) return title;
            }
        } catch (RuntimeException error) {
            Log.w("m3cpp", "Could not read media title", error);
        }
        return fallback;
    }

    static Bitmap photo(ContentResolver reader, Uri uri) throws IOException {
        if (Build.VERSION.SDK_INT >= 28) return Api28.photo(reader, uri, SIDE);
        return legacy(() -> reader.openInputStream(uri), SIDE);
    }

    static Bitmap jpeg(byte[] bytes) throws IOException {
        if (Build.VERSION.SDK_INT >= 28) return Api28.jpeg(bytes, SHOT);
        return legacy(() -> new ByteArrayInputStream(bytes), SHOT);
    }

    private interface Stream { InputStream open() throws IOException; }

    private static Bitmap legacy(Stream source, int side) throws IOException {
        BitmapFactory.Options size = new BitmapFactory.Options();
        size.inJustDecodeBounds = true;
        try (InputStream in = source.open()) {
            BitmapFactory.decodeStream(in, null, size);
        }
        int edge = Math.max(size.outWidth, size.outHeight);
        if (edge < 1) throw new IOException("Invalid image bounds");
        BitmapFactory.Options opt = new BitmapFactory.Options();
        opt.inPreferredConfig = Bitmap.Config.ARGB_8888;
        opt.inSampleSize = 1;
        while (edge / opt.inSampleSize >= 2 * side) opt.inSampleSize *= 2;
        Bitmap pic;
        try (InputStream in = source.open()) {
            pic = BitmapFactory.decodeStream(in, null, opt);
        }
        if (pic == null) throw new IOException("Image could not be decoded");
        try (InputStream in = source.open()) {
            if (in != null) {
                int pose = new ExifInterface(in).getAttributeInt(
                    ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL);
                Bitmap upright = orient(pic, pose);
                if (upright != pic) pic.recycle();
                pic = upright;
            }
        } catch (IOException error) {
            Log.w("m3cpp", "Could not read photo orientation", error);
        }
        int w = pic.getWidth(), h = pic.getHeight();
        edge = Math.max(w, h);
        if (edge <= side) return pic;
        Bitmap scaled = Bitmap.createScaledBitmap(pic, span(w, edge, side), span(h, edge, side), true);
        pic.recycle();
        return scaled;
    }

    private static int span(int size, int edge, int side) {
        return Math.max(1, (int) Math.round(size * (double) side / edge));
    }

    private static Bitmap orient(Bitmap pic, int pose) {
        Matrix map = new Matrix();
        switch (pose) {
            case ExifInterface.ORIENTATION_FLIP_HORIZONTAL: map.setScale(-1, 1); break;
            case ExifInterface.ORIENTATION_ROTATE_180: map.setRotate(180); break;
            case ExifInterface.ORIENTATION_FLIP_VERTICAL: map.setScale(1, -1); break;
            case ExifInterface.ORIENTATION_TRANSPOSE: map.setRotate(90); map.postScale(-1, 1); break;
            case ExifInterface.ORIENTATION_ROTATE_90: map.setRotate(90); break;
            case ExifInterface.ORIENTATION_TRANSVERSE: map.setRotate(-90); map.postScale(-1, 1); break;
            case ExifInterface.ORIENTATION_ROTATE_270: map.setRotate(-90); break;
            default: return pic;
        }
        return Bitmap.createBitmap(pic, 0, 0, pic.getWidth(), pic.getHeight(), map, true);
    }

    private static final class Api28 {
        static Bitmap photo(ContentResolver reader, Uri uri, int side) throws IOException {
            return decode(ImageDecoder.createSource(reader, uri), side);
        }

        static Bitmap jpeg(byte[] bytes, int side) throws IOException {
            return decode(ImageDecoder.createSource(ByteBuffer.wrap(bytes)), side);
        }

        private static Bitmap decode(ImageDecoder.Source source, int side) throws IOException {
            return ImageDecoder.decodeBitmap(source, (decode, info, src) -> {
                int w = info.getSize().getWidth(), h = info.getSize().getHeight();
                int edge = Math.max(w, h);
                if (edge > side) decode.setTargetSize(span(w, edge, side), span(h, edge, side));
                decode.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
                decode.setTargetColorSpace(ColorSpace.get(ColorSpace.Named.SRGB));
            });
        }
    }
}
