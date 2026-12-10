package dev.m3cpp.gallery;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.ImageFormat;
import android.graphics.Rect;
import android.graphics.SurfaceTexture;
import android.hardware.camera2.CameraAccessException;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CaptureFailure;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.MeteringRectangle;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.media.Image;
import android.media.ImageReader;
import android.media.MediaMetadataRetriever;
import android.media.MediaRecorder;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.util.Log;
import android.util.Size;
import android.view.Surface;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.util.Arrays;

final class M3Cam {
    static final int ACCESS = 709, MIC = 710;
    private static final int WAITING = 0, OPEN = 1, READY = 2, DENIED = 3, FAILED = 4, RECORD = 5;

    private static native void onFrame(long tag);
    private static native void onState(long tag, int phase, int w, int h, int turn, boolean mirror,
                                       int flash, float zoom);
    private static native void onShot(long tag, long shot, int w, int h, int[] pixels, String issue);
    private static native boolean onVideo(long tag, long shot, String uri, String path, int w, int h, int[] pixels);

    private final M3Gallery app;
    private final Handler main = new Handler(Looper.getMainLooper());
    private HandlerThread thread;
    private Handler worker;
    private boolean visible, asked, closed;
    private Spec wanted;
    private volatile Spec active;
    private long micTag, micShot;
    // Camera2 devices and sessions are owned by the camera thread.
    private Spec target;
    private Spec nextRec;
    private long nextShot;
    private Run run;
    private boolean ending;

    M3Cam(M3Gallery app) { this.app = app; }

    private static final class Spec {
        final long tag;
        final SurfaceTexture tex;
        final boolean front;
        final int angle;

        Spec(long tag, SurfaceTexture tex, boolean front, int angle) {
            this.tag = tag;
            this.tex = tex;
            this.front = front;
            this.angle = angle;
        }
    }

    void open(long tag, SurfaceTexture tex, boolean front) {
        main.post(() -> {
            if (closed) return;
            wanted = new Spec(tag, tex, front, rotation());
            sync(true);
        });
    }

    void close(long tag) {
        main.post(() -> {
            if (wanted == null || tag != wanted.tag) return;
            if (micTag == tag) cancelMic(null);
            wanted = null;
            sync(false);
        });
    }

    void front(boolean visible) {
        this.visible = visible;
        sync(false);
        if (!visible && wanted != null) state(wanted.tag, WAITING);
    }

    void permission(int request) {
        if (request == ACCESS) asked = false;
        else if (micShot != 0 && !granted(Manifest.permission.RECORD_AUDIO))
            cancelMic("Allow microphone access to record video.");
        sync(false);
    }

    void rotate() {
        int angle = rotation();
        if (wanted == null || angle == wanted.angle) return;
        wanted = new Spec(wanted.tag, wanted.tex, wanted.front, angle);
        active = null;
        state(wanted.tag, WAITING);
        sync(false);
    }

    void destroy() {
        closed = true;
        cancelMic(null);
        wanted = active = null;
        if (worker != null) worker.post(() -> {
            ending = true;
            apply(null);
        });
    }

    void lamp(long tag, int mode) { post(tag, run -> run.lamp(mode)); }
    void zoom(long tag, float ratio) { post(tag, run -> run.zoom(ratio)); }
    void focus(long tag, float x, float y) { post(tag, run -> run.focus(x, y)); }

    private interface Work { void run(Run camera); }

    private void post(long tag, Work work) {
        main.post(() -> {
            if (active == null || active.tag != tag) return;
            worker.post(() -> { if (run != null && run.spec.tag == tag && run.current()) work.run(run); });
        });
    }

    void photo(long tag, long shot) {
        main.post(() -> {
            if (active == null || active.tag != tag) {
                onShot(tag, shot, 0, 0, null, null);
                return;
            }
            worker.post(() -> {
                if (run != null && run.spec.tag == tag && run.current()) run.photo(shot);
                else onShot(tag, shot, 0, 0, null, null);
            });
        });
    }

    void record(long tag, long shot) {
        main.post(() -> {
            if (wanted == null || wanted.tag != tag || micShot != 0) {
                onShot(tag, shot, 0, 0, null, null);
                return;
            }
            micTag = tag;
            micShot = shot;
            if (!granted(Manifest.permission.RECORD_AUDIO)) {
                app.requestPermissions(new String[]{Manifest.permission.RECORD_AUDIO}, MIC);
            } else sync(false);
        });
    }

    void end(long tag, boolean keep) {
        main.post(() -> {
            if (micTag == tag) {
                cancelMic(null);
            } else if (active != null && active.tag == tag) {
                worker.post(() -> {
                    if (nextRec != null && nextRec.tag == tag) clearRec();
                    if (run != null && run.spec.tag == tag && run.current()) run.finish(keep);
                });
            }
        });
    }

    private void cancelMic(String issue) {
        if (micShot != 0) onShot(micTag, micShot, 0, 0, null, issue);
        micTag = micShot = 0;
    }

    private boolean granted(String permission) {
        return Build.VERSION.SDK_INT < 23 || app.checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED;
    }

    private int rotation() { return 90 * app.getWindowManager().getDefaultDisplay().getRotation(); }

    private void sync(boolean prompt) {
        if (closed) return;
        boolean access = granted(Manifest.permission.CAMERA);
        Spec next = wanted != null && visible && access ? wanted : null;
        if (next != active) {
            if (worker == null) {
                thread = new HandlerThread("M3 camera");
                thread.start();
                worker = new Handler(thread.getLooper());
            }
            active = next;
            worker.post(() -> apply(next));
        }
        if (next != null && micShot != 0 && micTag == next.tag && granted(Manifest.permission.RECORD_AUDIO)) {
            long shot = micShot;
            micTag = micShot = 0;
            worker.post(() -> {
                if (target != next || active != next) onShot(next.tag, shot, 0, 0, null, null);
                else if (run != null && run.spec == next && run.current()) run.record(shot);
                else {
                    nextRec = next;
                    nextShot = shot;
                }
            });
        }
        if (wanted == null || !visible || access) return;
        if (prompt && !asked) {
            asked = true;
            app.requestPermissions(new String[]{Manifest.permission.CAMERA}, ACCESS);
        } else if (!asked) state(wanted.tag, DENIED);
    }

    private void apply(Spec spec) {
        if (nextRec != null && nextRec != spec) clearRec();
        target = spec;
        advance();
    }

    private void clearRec() {
        onShot(nextRec.tag, nextShot, 0, 0, null, null);
        nextRec = null;
        nextShot = 0;
    }

    private void advance() {
        if (run != null) {
            if (run.spec != target) run.close();
            return;
        }
        if (ending) thread.quitSafely();
        else if (target != null && target == active) {
            run = new Run(target);
            if (nextRec == target) {
                run.queued = nextShot;
                nextRec = null;
                nextShot = 0;
            }
            run.open();
        }
    }

    private static void state(long tag, int phase) {
        onState(tag, phase, 0, 0, 0, false, 0, 1);
    }

    private static Size size(Size[] sizes, int target, double aspect, int side) {
        Size best = null;
        double cost = Double.POSITIVE_INFINITY;
        if (sizes != null) for (Size item : sizes) {
            int w = item.getWidth(), h = item.getHeight();
            if (w < 1 || h < 1 || Math.max(w, h) > side) continue;
            double delta = Math.abs(Math.log((double) w / h / aspect)) * 4 +
                    Math.abs(Math.log((double) w * h / target));
            if (delta < cost) { best = item; cost = delta; }
        }
        return best;
    }

    private static boolean has(int[] options, int choice) {
        if (options != null) for (int item : options) if (item == choice) return true;
        return false;
    }

    private static void badShot(long tag, long shot, Exception error) {
        if (error != null) Log.w("m3cpp", "Camera still failed", error);
        onShot(tag, shot, 0, 0, null, "Could not take a photo.");
    }

    private void deliver(Spec spec, long shot, byte[] bytes) {
        try {
            if (active != spec) { onShot(spec.tag, shot, 0, 0, null, null); return; }
            Bitmap pic = M3Pick.jpeg(bytes);
            try {
                int w = pic.getWidth(), h = pic.getHeight();
                int[] pixels = new int[w * h];
                pic.getPixels(pixels, 0, w, 0, 0, w, h);
                if (active == spec) onShot(spec.tag, shot, w, h, pixels, null);
                else onShot(spec.tag, shot, 0, 0, null, null);
            } finally {
                pic.recycle();
            }
        } catch (IOException | RuntimeException error) {
            badShot(spec.tag, shot, error);
        }
    }

    private void video(Spec spec, long shot, File file) {
        boolean keep = false;
        MediaMetadataRetriever meta = null;
        try {
            if (active != spec) {
                onShot(spec.tag, shot, 0, 0, null, null);
                return;
            }
            meta = new MediaMetadataRetriever();
            meta.setDataSource(file.getAbsolutePath());
            Bitmap pic = meta.getFrameAtTime(0, MediaMetadataRetriever.OPTION_CLOSEST_SYNC);
            if (pic == null) throw new IOException("Missing video preview");
            try {
                int w = pic.getWidth(), h = pic.getHeight();
                int side = Math.max(w, h);
                if (side > 768) {
                    Bitmap small = Bitmap.createScaledBitmap(pic, Math.max(1, w * 768 / side),
                        Math.max(1, h * 768 / side), true);
                    pic.recycle();
                    pic = small;
                    w = pic.getWidth();
                    h = pic.getHeight();
                }
                int[] pixels = new int[w * h];
                pic.getPixels(pixels, 0, w, 0, 0, w, h);
                if (active == spec) keep = onVideo(spec.tag, shot, Uri.fromFile(file).toString(),
                    file.getAbsolutePath(), w, h, pixels);
                else onShot(spec.tag, shot, 0, 0, null, null);
            } finally {
                pic.recycle();
            }
        } catch (IOException | RuntimeException error) {
            Log.w("m3cpp", "Could not read the recording", error);
            onShot(spec.tag, shot, 0, 0, null, "Could not read the recording.");
        } finally {
            if (meta != null) try { meta.release(); }
            catch (Exception error) { Log.w("m3cpp", "Could not release the video reader", error); }
            if (!keep) file.delete();
        }
    }

    private final class Run extends CameraDevice.StateCallback {
        final Spec spec;
        CameraDevice device;
        CameraCaptureSession session;
        CaptureRequest.Builder repeat;
        ImageReader images;
        Surface view;
        Size display, clip;
        MediaRecorder movie;
        File file;
        Rect sensor;
        int turn, mode, afMode, aeZones, afZones, seq;
        float zoom = 1, maxZoom = 1;
        boolean front, flash, autoFlash, opening, dead, writing;
        long taking, stamp, filming, queued;

        Run(Spec spec) { this.spec = spec; }

        boolean current() { return !dead && spec == active; }

        @SuppressWarnings("MissingPermission")
        void open() {
            try {
                CameraManager mgr = (CameraManager) app.getSystemService(Context.CAMERA_SERVICE);
                if (mgr == null) throw new IllegalStateException("Missing camera service");
                String chosen = null;
                CameraCharacteristics info = null;
                int face = spec.front ? CameraCharacteristics.LENS_FACING_FRONT : CameraCharacteristics.LENS_FACING_BACK;
                for (String id : mgr.getCameraIdList()) {
                    CameraCharacteristics candidate = mgr.getCameraCharacteristics(id);
                    Integer facing = candidate.get(CameraCharacteristics.LENS_FACING);
                    if (facing == null || facing == CameraCharacteristics.LENS_FACING_EXTERNAL) continue;
                    if (chosen == null || facing == face) { chosen = id; info = candidate; }
                    if (facing == face) break;
                }
                if (info == null) throw new IllegalStateException("No camera lens");
                StreamConfigurationMap map = info.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
                if (map == null) throw new IllegalStateException("Missing camera stream configuration");
                display = size(map.getOutputSizes(SurfaceTexture.class), 1280 * 720, 16.0 / 9, 1920);
                Size jpeg = size(map.getOutputSizes(ImageFormat.JPEG), 2560 * 1440, 16.0 / 9, 4096);
                clip = size(map.getOutputSizes(MediaRecorder.class), 1280 * 720, 16.0 / 9, 1920);
                if (display == null || jpeg == null) throw new IllegalStateException("No preview or JPEG size");

                sensor = info.get(CameraCharacteristics.SENSOR_INFO_ACTIVE_ARRAY_SIZE);
                front = CameraCharacteristics.LENS_FACING_FRONT == info.get(CameraCharacteristics.LENS_FACING);
                Integer angle = info.get(CameraCharacteristics.SENSOR_ORIENTATION);
                turn = ((angle == null ? 0 : angle) + (front ? spec.angle : -spec.angle) + 360) % 360;
                flash = Boolean.TRUE.equals(info.get(CameraCharacteristics.FLASH_INFO_AVAILABLE));
                autoFlash = flash && has(info.get(CameraCharacteristics.CONTROL_AE_AVAILABLE_MODES),
                    CaptureRequest.CONTROL_AE_MODE_ON_AUTO_FLASH);
                Float max = info.get(CameraCharacteristics.SCALER_AVAILABLE_MAX_DIGITAL_ZOOM);
                if (max != null) maxZoom = Math.max(1, max);
                Integer af = info.get(CameraCharacteristics.CONTROL_MAX_REGIONS_AF);
                Integer ae = info.get(CameraCharacteristics.CONTROL_MAX_REGIONS_AE);
                afZones = af == null ? 0 : af;
                aeZones = ae == null ? 0 : ae;
                int[] modes = info.get(CameraCharacteristics.CONTROL_AF_AVAILABLE_MODES);
                int aim = CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_PICTURE;
                afMode = has(modes, aim) ? aim : has(modes, CaptureRequest.CONTROL_AF_MODE_AUTO)
                    ? CaptureRequest.CONTROL_AF_MODE_AUTO : CaptureRequest.CONTROL_AF_MODE_OFF;

                spec.tex.setDefaultBufferSize(display.getWidth(), display.getHeight());
                spec.tex.setOnFrameAvailableListener(tex -> { if (current()) onFrame(spec.tag); }, worker);
                view = new Surface(spec.tex);
                images = ImageReader.newInstance(jpeg.getWidth(), jpeg.getHeight(), ImageFormat.JPEG, 2);
                images.setOnImageAvailableListener(this::image, worker);
                report(OPEN);
                opening = true;
                mgr.openCamera(chosen, this, worker);
            } catch (CameraAccessException | RuntimeException error) {
                opening = false;
                fail(error);
            }
        }

        private void report(int phase) {
            if (current()) onState(spec.tag, phase, display.getWidth(), display.getHeight(), turn, front,
                autoFlash ? 2 : flash ? 1 : 0, maxZoom);
        }

        @Override public void onOpened(CameraDevice camera) {
            device = camera;
            opening = false;
            if (!current()) {
                if (dead) camera.close();
                else close();
                return;
            }
            setupRun(false);
        }

        private void setupRun(boolean video) {
            final int config = ++seq;
            if (session != null) {
                session.close();
                session = null;
            }
            repeat = null;
            try {
                final Surface output = video ? movie.getSurface() : images.getSurface();
                device.createCaptureSession(Arrays.asList(view, output),
                        new CameraCaptureSession.StateCallback() {
                    @Override public void onConfigured(CameraCaptureSession ready) {
                        if (!current() || seq != config) { ready.close(); return; }
                        session = ready;
                        try {
                            repeat = device.createCaptureRequest(video
                                ? CameraDevice.TEMPLATE_RECORD : CameraDevice.TEMPLATE_PREVIEW);
                            repeat.addTarget(view);
                            if (video) repeat.addTarget(output);
                            repeat();
                            if (video) {
                                movie.start();
                                writing = true;
                                report(RECORD);
                                worker.postDelayed(() -> {
                                    if (current() && seq == config && writing) finish(true);
                                }, 60000);
                            } else {
                                report(READY);
                                if (queued != 0) {
                                    long shot = queued;
                                    queued = 0;
                                    record(shot);
                                }
                            }
                        } catch (CameraAccessException | RuntimeException error) { fault(video, error); }
                    }

                    @Override public void onConfigureFailed(CameraCaptureSession failed) {
                        failed.close();
                        if (current() && seq == config)
                            fault(video, new IllegalStateException("Camera session configuration failed"));
                    }
                }, worker);
            } catch (CameraAccessException | RuntimeException error) { fault(video, error); }
        }

        private void fault(boolean video, Exception error) {
            if (video) {
                Log.w("m3cpp", "Camera recording failed", error);
                finish(false, "Could not record video.");
            } else fail(error);
        }

        @Override public void onDisconnected(CameraDevice camera) { lost(camera, "Camera disconnected"); }
        @Override public void onError(CameraDevice camera, int code) { lost(camera, "Camera error " + code); }
        @Override public void onClosed(CameraDevice camera) { released(); }

        private void lost(CameraDevice camera, String reason) {
            device = camera;
            opening = false;
            if (dead) camera.close();
            else fail(new IllegalStateException(reason));
        }

        private Rect crop() {
            if (sensor == null || zoom <= 1) return sensor;
            int x = Math.round((sensor.width() - sensor.width() / zoom) / 2);
            int y = Math.round((sensor.height() - sensor.height() / zoom) / 2);
            return new Rect(sensor.left + x, sensor.top + y, sensor.right - x, sensor.bottom - y);
        }

        private void setup(CaptureRequest.Builder request, boolean still) {
            request.set(CaptureRequest.CONTROL_MODE, CaptureRequest.CONTROL_MODE_AUTO);
            request.set(CaptureRequest.CONTROL_AF_MODE, afMode);
            request.set(CaptureRequest.CONTROL_AE_MODE, still && mode == 1 && autoFlash
                ? CaptureRequest.CONTROL_AE_MODE_ON_AUTO_FLASH : CaptureRequest.CONTROL_AE_MODE_ON);
            request.set(CaptureRequest.FLASH_MODE, !flash || mode != 2 ? CaptureRequest.FLASH_MODE_OFF
                : still ? CaptureRequest.FLASH_MODE_SINGLE : CaptureRequest.FLASH_MODE_TORCH);
            Rect area = crop();
            if (area != null) request.set(CaptureRequest.SCALER_CROP_REGION, area);
        }

        private void repeat() throws CameraAccessException {
            setup(repeat, false);
            session.setRepeatingRequest(repeat.build(), null, worker);
        }

        private void update() {
            if (!current() || repeat == null || session == null) return;
            try { repeat(); }
            catch (CameraAccessException | RuntimeException error) { fail(error); }
        }

        void lamp(int mode) {
            this.mode = mode;
            update();
        }

        void zoom(float ratio) {
            if (!Float.isNaN(ratio)) zoom = Math.max(1, Math.min(ratio, maxZoom));
            update();
        }

        void focus(float x, float y) {
            if (!current() || session == null || repeat == null || afZones + aeZones == 0) return;
            Rect region = crop();
            if (region == null) return;
            if (front) x = 1 - x;
            float u = turn == 90 ? y : turn == 180 ? 1 - x : turn == 270 ? 1 - y : x;
            float v = turn == 90 ? 1 - x : turn == 180 ? 1 - y : turn == 270 ? x : y;
            int edge = Math.max(1, Math.min(region.width(), region.height()) / 6);
            int left = Math.max(region.left, Math.min(region.right - edge, region.left + Math.round(u * region.width()) - edge / 2));
            int top = Math.max(region.top, Math.min(region.bottom - edge, region.top + Math.round(v * region.height()) - edge / 2));
            MeteringRectangle[] area = {new MeteringRectangle(left, top, edge, edge, MeteringRectangle.METERING_WEIGHT_MAX)};
            try {
                if (afZones > 0) repeat.set(CaptureRequest.CONTROL_AF_REGIONS, area);
                if (aeZones > 0) repeat.set(CaptureRequest.CONTROL_AE_REGIONS, area);
                if (afZones > 0 && afMode != CaptureRequest.CONTROL_AF_MODE_OFF) {
                    repeat.set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_AUTO);
                    repeat.set(CaptureRequest.CONTROL_AF_TRIGGER, CaptureRequest.CONTROL_AF_TRIGGER_START);
                    session.capture(repeat.build(), null, worker);
                    repeat.set(CaptureRequest.CONTROL_AF_TRIGGER, CaptureRequest.CONTROL_AF_TRIGGER_IDLE);
                }
                repeat();
            } catch (CameraAccessException | RuntimeException error) { fail(error); }
        }

        void photo(long shot) {
            if (!current() || session == null || taking != 0 || filming != 0) {
                badShot(spec.tag, shot, null);
                return;
            }
            taking = shot;
            stamp = 0;
            try {
                CaptureRequest.Builder request = device.createCaptureRequest(CameraDevice.TEMPLATE_STILL_CAPTURE);
                request.addTarget(images.getSurface());
                setup(request, true);
                request.set(CaptureRequest.JPEG_ORIENTATION, turn);
                session.capture(request.build(), new CameraCaptureSession.CaptureCallback() {
                    @Override public void onCaptureStarted(CameraCaptureSession s, CaptureRequest req, long time, long frame) {
                        if (taking == shot) stamp = time;
                    }

                    @Override public void onCaptureFailed(CameraCaptureSession s, CaptureRequest req, CaptureFailure error) {
                        miss(shot, new IOException("Capture failure " + error.getReason()));
                    }
                }, worker);
                worker.postDelayed(() -> miss(shot, new IOException("JPEG capture timed out")), 5000);
            } catch (CameraAccessException | RuntimeException error) { miss(shot, error); }
        }

        private void miss(long shot, Exception error) {
            if (taking != shot || !current()) return;
            taking = 0;
            badShot(spec.tag, shot, error);
        }

        private void image(ImageReader reader) {
            long shot = 0;
            byte[] jpeg;
            try (Image frame = reader.acquireNextImage()) {
                if (!current() || taking == 0 || frame == null) return;
                long time = frame.getTimestamp();
                if (stamp != 0 && time != 0 && stamp != time) return;
                shot = taking;
                taking = 0;
                ByteBuffer bytes = frame.getPlanes()[0].getBuffer();
                jpeg = new byte[bytes.remaining()];
                bytes.get(jpeg);
            } catch (RuntimeException error) {
                if (shot == 0 && taking != 0) miss(taking, error);
                else if (shot != 0) badShot(spec.tag, shot, error);
                return;
            }
            final long id = shot;
            try { app.decode(() -> deliver(spec, id, jpeg)); }
            catch (RuntimeException error) { badShot(spec.tag, id, error); }
        }

        void record(long shot) {
            if (!current() || clip == null || filming != 0 || taking != 0) {
                onShot(spec.tag, shot, 0, 0, null, "Could not start recording.");
                return;
            }
            if (session == null) { queued = shot; return; }
            filming = shot;
            try {
                file = File.createTempFile("record-", ".mp4", app.getCacheDir());
                movie = new MediaRecorder();
                movie.setAudioSource(MediaRecorder.AudioSource.CAMCORDER);
                movie.setVideoSource(MediaRecorder.VideoSource.SURFACE);
                movie.setOutputFormat(MediaRecorder.OutputFormat.MPEG_4);
                movie.setVideoEncoder(MediaRecorder.VideoEncoder.H264);
                movie.setAudioEncoder(MediaRecorder.AudioEncoder.AAC);
                movie.setVideoEncodingBitRate(6000000);
                movie.setAudioEncodingBitRate(96000);
                movie.setVideoFrameRate(30);
                movie.setVideoSize(clip.getWidth(), clip.getHeight());
                movie.setOrientationHint(turn);
                movie.setOutputFile(file.getAbsolutePath());
                movie.setMaxDuration(61500);
                movie.setOnErrorListener((rec, reason, extra) -> {
                    if (movie == rec) fault(true, new IOException("MediaRecorder error " + reason));
                });
                movie.setOnInfoListener((rec, kind, extra) -> {
                    if (movie == rec && kind == MediaRecorder.MEDIA_RECORDER_INFO_MAX_DURATION_REACHED)
                        finish(true);
                });
                movie.prepare();
                setupRun(true);
            } catch (IOException | RuntimeException error) { fault(true, error); }
        }

        void finish(boolean keep) { finish(keep, null); }

        private void finish(boolean keep, String issue) {
            if (queued != 0) {
                onShot(spec.tag, queued, 0, 0, null, null);
                queued = 0;
            }
            long shot = filming;
            if (shot == 0) return;
            filming = 0;
            ++seq;
            boolean saved = false;
            if (writing) {
                if (session != null) try { session.stopRepeating(); }
                catch (CameraAccessException | RuntimeException error) {
                    Log.w("m3cpp", "Could not stop the recording session", error);
                }
                try {
                    movie.stop();
                    saved = keep && file != null && file.length() > 0;
                } catch (RuntimeException error) { Log.w("m3cpp", "Could not finish the recording", error); }
            }
            writing = false;
            if (session != null) { session.close(); session = null; }
            if (movie != null) { movie.release(); movie = null; }
            File output = file;
            file = null;
            if (current() && device != null) {
                report(OPEN);
                setupRun(false);
            }
            if (saved) {
                try { app.decode(() -> video(spec, shot, output)); }
                catch (RuntimeException error) {
                    output.delete();
                    onShot(spec.tag, shot, 0, 0, null, "Could not read the recording.");
                }
            } else {
                if (output != null) output.delete();
                onShot(spec.tag, shot, 0, 0, null, issue != null ? issue : keep ? "Could not finish recording." : null);
            }
        }

        private void fail(Exception error) {
            Log.w("m3cpp", "Camera session failed", error);
            if (target == spec) target = null;
            if (current()) state(spec.tag, FAILED);
            close();
        }

        void close() {
            if (dead) return;
            dead = true;
            ++seq;
            if (taking != 0) {
                onShot(spec.tag, taking, 0, 0, null, null);
                taking = 0;
            }
            finish(false);
            spec.tex.setOnFrameAvailableListener(null);
            if (session != null) session.close();
            if (device != null) device.close();
            if (images != null) images.close();
            if (view != null) view.release();
            if (device == null && !opening) released();
        }

        private void released() {
            device = null;
            if (run == this) {
                run = null;
                advance();
            }
        }
    }
}
