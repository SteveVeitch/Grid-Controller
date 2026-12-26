package uk.steveveitch.gridcontroller;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.InputType;
import android.util.Log;
import android.view.Choreographer;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

// Story 49 (Epic 3 P4, D49-a): the production SurfaceView hosting the C++ shell
// (promoted from the story-41 host-spike view). Holds the BaseInputConnection
// for the soft keyboard, forwards pointer ids and event times, drives the
// Choreographer frame callback and the periodic poll Handler that runs the
// shared Root's posted work and timers.
public class GcSurfaceView extends SurfaceView implements SurfaceHolder.Callback
{
    private static final String TAG = "GridController";
    private static final long POLL_INTERVAL_MS = 8L;

    private boolean textWanted = false;
    private boolean framePending = false;
    private boolean pollScheduled = false;
    private String pendingComposing = "";

    private final Handler pollHandler = new Handler (Looper.getMainLooper());
    private final Runnable pollRunnable = new Runnable()
    {
        @Override public void run()
        {
            nativePoll();
            if (pollScheduled)
                pollHandler.postDelayed (this, POLL_INTERVAL_MS);
        }
    };

    private final Choreographer.FrameCallback frameCallback = new Choreographer.FrameCallback()
    {
        @Override public void doFrame (long frameTimeNanos)
        {
            framePending = false;
            nativeFrame (frameTimeNanos);
        }
    };

    public GcSurfaceView (Context context)
    {
        super (context);
        getHolder().addCallback (this);
        setFocusable (true);
        setFocusableInTouchMode (true);
    }

    @Override
    protected void onAttachedToWindow()
    {
        super.onAttachedToWindow();
        pollScheduled = true;
        pollHandler.removeCallbacks (pollRunnable);
        pollHandler.postDelayed (pollRunnable, POLL_INTERVAL_MS);
    }

    @Override
    protected void onDetachedFromWindow()
    {
        pollScheduled = false;
        pollHandler.removeCallbacks (pollRunnable);
        super.onDetachedFromWindow();
    }

    @Override
    public void surfaceCreated (SurfaceHolder holder)
    {
        nativeSurface (0, holder.getSurface(), getWidth(), getHeight(),
                       getResources().getDisplayMetrics().density);
    }

    @Override
    public void surfaceChanged (SurfaceHolder holder, int format, int width, int height)
    {
        nativeSurface (1, holder.getSurface(), width, height,
                       getResources().getDisplayMetrics().density);
    }

    @Override
    public void surfaceDestroyed (SurfaceHolder holder)
    {
        nativeSurface (2, null, 0, 0, getResources().getDisplayMetrics().density);
    }

    @Override
    public boolean onTouchEvent (MotionEvent ev)
    {
        if (ev == null)
            return false;

        final int action = ev.getActionMasked();
        final long dispatchLagMs = Math.max (0L, SystemClock.uptimeMillis() - ev.getEventTime());

        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN)
        {
            final int index = ev.getActionIndex();
            nativeTouch (ev.getPointerId (index), 0, index,
                         ev.getX (index), ev.getY (index),
                         ev.getEventTime(), dispatchLagMs, ev.getPointerCount());
        }
        else if (action == MotionEvent.ACTION_MOVE)
        {
            for (int i = 0; i < ev.getPointerCount(); ++i)
                nativeTouch (ev.getPointerId (i), 1, i,
                             ev.getX (i), ev.getY (i),
                             ev.getEventTime(), dispatchLagMs, ev.getPointerCount());
        }
        else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP)
        {
            final int index = ev.getActionIndex();
            nativeTouch (ev.getPointerId (index), 2, index,
                         ev.getX (index), ev.getY (index),
                         ev.getEventTime(), dispatchLagMs, ev.getPointerCount());
        }
        else if (action == MotionEvent.ACTION_CANCEL)
        {
            for (int i = 0; i < ev.getPointerCount(); ++i)
                nativeTouch (ev.getPointerId (i), 2, i,
                             ev.getX (i), ev.getY (i),
                             ev.getEventTime(), dispatchLagMs, ev.getPointerCount());
        }
        return true;
    }

    @Override
    public boolean onCheckIsTextEditor()
    {
        return textWanted;
    }

    @Override
    public boolean dispatchKeyEvent (KeyEvent event)
    {
        if (event == null)
            return false;

        if (! textWanted)
            return super.dispatchKeyEvent (event);

        final int action = event.getAction();
        final int keyCode = event.getKeyCode();
        if (action == KeyEvent.ACTION_DOWN || action == KeyEvent.ACTION_MULTIPLE)
        {
            switch (keyCode)
            {
                case KeyEvent.KEYCODE_DEL: nativeKey (0); return true;
                case KeyEvent.KEYCODE_FORWARD_DEL: nativeKey (1); return true;
                case KeyEvent.KEYCODE_DPAD_LEFT: nativeKey (2); return true;
                case KeyEvent.KEYCODE_DPAD_RIGHT: nativeKey (3); return true;
                case KeyEvent.KEYCODE_MOVE_HOME: nativeKey (4); return true;
                case KeyEvent.KEYCODE_MOVE_END: nativeKey (5); return true;
                case KeyEvent.KEYCODE_ENTER: nativeKey (6); return true;
                case KeyEvent.KEYCODE_ESCAPE: nativeKey (7); return true;
                case KeyEvent.KEYCODE_TAB: nativeKey (8); return true;
                default: break;
            }

            final int unicode = event.getUnicodeChar();
            if (unicode >= 0x20 && unicode != 0x7F)
            {
                final int[] codePoints = { unicode };
                nativeText (new String (codePoints, 0, 1));
                return true;
            }
        }
        else if (action == KeyEvent.ACTION_UP)
        {
            if ((keyCode >= KeyEvent.KEYCODE_A && keyCode <= KeyEvent.KEYCODE_Z)
                || (keyCode >= KeyEvent.KEYCODE_0 && keyCode <= KeyEvent.KEYCODE_9))
                return true;
        }
        return super.dispatchKeyEvent (event);
    }

    @Override
    public InputConnection onCreateInputConnection (EditorInfo outAttrs)
    {
        if (! textWanted)
            return null;

        outAttrs.inputType = InputType.TYPE_CLASS_TEXT;
        outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI;

        return new BaseInputConnection (this, false)
        {
            @Override
            public boolean commitText (CharSequence text, int newCursorPosition)
            {
                pendingComposing = "";
                if (text != null && text.length() > 0)
                    nativeText (text.toString());
                return true;
            }

            @Override
            public boolean setComposingText (CharSequence text, int newCursorPosition)
            {
                pendingComposing = text != null ? text.toString() : "";
                return true;
            }

            @Override
            public boolean finishComposingText()
            {
                if (pendingComposing != null && ! pendingComposing.isEmpty())
                {
                    final String pending = pendingComposing;
                    pendingComposing = "";
                    nativeText (pending);
                }
                return true;
            }

            @Override
            public boolean deleteSurroundingText (int beforeLength, int afterLength)
            {
                for (int i = 0; i < beforeLength; ++i)
                    nativeKey (0);
                for (int i = 0; i < afterLength; ++i)
                    nativeKey (1);
                return true;
            }

            @Override
            public boolean deleteSurroundingTextInCodePoints (int beforeLength, int afterLength)
            {
                for (int i = 0; i < beforeLength; ++i)
                    nativeKey (0);
                for (int i = 0; i < afterLength; ++i)
                    nativeKey (1);
                return true;
            }
        };
    }

    /** Called from native when a Text field gains or loses focus. */
    @SuppressWarnings ("unused")
    public void setKeyboardWanted (boolean wanted)
    {
        textWanted = wanted;
        final InputMethodManager imm = (InputMethodManager) getContext()
                                            .getSystemService (Context.INPUT_METHOD_SERVICE);
        if (wanted)
        {
            requestFocus();
            if (imm != null)
            {
                imm.restartInput (this);
                imm.showSoftInput (this, InputMethodManager.SHOW_IMPLICIT);
            }
            Log.i (TAG, "ime show");
        }
        else
        {
            if (imm != null)
                imm.hideSoftInputFromWindow (getWindowToken(), 0);
            clearFocus();
            Log.i (TAG, "ime hide");
        }
    }

    /** Called from native Root::Backend::requestFrame on the UI thread. */
    @SuppressWarnings ("unused")
    public void requestFrame()
    {
        if (framePending)
            return;
        framePending = true;
        Choreographer.getInstance().postFrameCallback (frameCallback);
    }

    /** Called from native Root::post to run posted work and timers. */
    @SuppressWarnings ("unused")
    public void postPoll()
    {
        pollHandler.removeCallbacks (pollRunnable);
        pollHandler.post (pollRunnable);
    }

    private native void nativeSurface (int what, Surface surface, int width, int height, float density);
    private native void nativeTouch (int pointerId, int action, int actionIndex,
                                     float x, float y, long eventTimeMs, long dispatchLagMs,
                                     int pointerCount);
    private native void nativeFrame (long frameTimeNanos);
    private native void nativePoll();
    private native void nativeText (String text);
    private native void nativeKey (int code);
}
