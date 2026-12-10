package dev.m3cpp.gallery;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.text.Editable;
import android.text.SpanWatcher;
import android.text.Spannable;
import android.text.Spanned;
import android.view.KeyEvent;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputConnectionWrapper;
import android.widget.EditText;

/** Reports changes made through Android's input connection. */
final class M3Editor extends EditText implements SpanWatcher {
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable report = () -> report(false);
    private long peer;
    private Spannable watched;
    private boolean batching, dirty, posted;
    private int emptyDeletes;

    private static native void onState(long peer, String text, int start, int end, int from, int to,
                                       boolean done, int deletes);

    M3Editor(Context context, long peer) {
        super(context);
        this.peer = peer;
        watch(getText());
    }

    void queueState() {
        if (peer == 0) return;
        dirty = true;
        if (!batching && !posted) posted = handler.post(report);
    }

    private void report(boolean done) {
        if (!done) posted = false;
        if (peer == 0 || (!done && (batching || !dirty))) return;
        dirty = false;
        final int deletes = emptyDeletes;
        emptyDeletes = 0;
        final Editable text = getText();
        onState(peer, text.toString(), getSelectionStart(), getSelectionEnd(),
                BaseInputConnection.getComposingSpanStart(text), BaseInputConnection.getComposingSpanEnd(text), done, deletes);
    }

    private boolean emptyDelete() {
        if (peer == 0 || length() != 0) return false;
        if (emptyDeletes < 32) ++emptyDeletes;
        queueState();
        return true;
    }

    @Override public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
        final InputConnection connection = super.onCreateInputConnection(outAttrs);
        if (connection == null) return null;
        return new InputConnectionWrapper(connection, false) {
            @Override public boolean deleteSurroundingText(int before, int after) {
                return (before > 0 && after == 0 && emptyDelete()) || super.deleteSurroundingText(before, after);
            }

            @Override public boolean deleteSurroundingTextInCodePoints(int before, int after) {
                return (before > 0 && after == 0 && emptyDelete()) || super.deleteSurroundingTextInCodePoints(before, after);
            }
        };
    }

    @Override public boolean onKeyDown(int keyCode, KeyEvent event) {
        return (keyCode == KeyEvent.KEYCODE_DEL && emptyDelete()) || super.onKeyDown(keyCode, event);
    }

    @Override public void onEditorAction(int action) {
        if ((action == EditorInfo.IME_ACTION_DONE || action == EditorInfo.IME_ACTION_SEARCH) &&
                (getImeOptions() & EditorInfo.IME_MASK_ACTION) == action)
            report(true);
        super.onEditorAction(action);
    }

    void disconnect() {
        peer = 0;
        handler.removeCallbacks(report);
        if (watched != null) watched.removeSpan(this);
        watched = null;
    }

    private void watch(Spannable text) {
        if (watched == text) return;
        if (watched != null) watched.removeSpan(this);
        watched = text;
        text.setSpan(this, 0, text.length(), Spanned.SPAN_INCLUSIVE_INCLUSIVE);
    }

    @Override protected void onTextChanged(CharSequence text, int start, int before, int count) {
        super.onTextChanged(text, start, before, count);
        if (peer != 0 && text instanceof Spannable) watch((Spannable)text);
        queueState();
    }

    @Override protected void onSelectionChanged(int start, int end) {
        super.onSelectionChanged(start, end);
        queueState();
    }

    @Override public void onBeginBatchEdit() {
        super.onBeginBatchEdit();
        batching = true;
    }

    @Override public void onEndBatchEdit() {
        super.onEndBatchEdit();
        batching = false;
        if (dirty) queueState();
    }

    @Override public void onSpanAdded(Spannable text, Object span, int start, int end) {
        if (span != this) queueState();
    }

    @Override public void onSpanRemoved(Spannable text, Object span, int start, int end) {
        if (span != this) queueState();
    }

    @Override public void onSpanChanged(Spannable text, Object span, int start, int end, int next, int last) {
        if (span != this) queueState();
    }
}
