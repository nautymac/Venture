package org.venture_emu.venture;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;
import android.view.View;
import android.view.WindowManager;

/**
 * A window for a game activity that waits in onCreate for its XR session.
 *
 * Meta's Spatial SDK (Disney+) holds the main thread in onCreate until the
 * session runs. A Quest starts the session without the app's window; PICO
 * gives the session READY only to the focused window, and the activity's
 * window appears only after onCreate returns. For a Spatial SDK activity at
 * once, for another one that has not resumed a moment after its creation, this adds a plain window under the
 * activity's token from a thread of its own, so PICO can focus the app, and
 * removes it once the activity resumes.
 */
final class WindowStandIn {
    private static final String TAG = "VentureGame";
    private static final long WAIT_MS = 1500, LIMIT_MS = 30000;
    private static HandlerThread thread;
    private static Handler handler;
    private static Activity waiting;
    private static View shown;

    private WindowStandIn() {}

    static synchronized void watch(final Activity activity) {
        if (thread == null) {
            thread = new HandlerThread("VentureWindowStandIn");
            thread.start();
            handler = new Handler(thread.getLooper());
        }
        waiting = activity;
        // A Spatial SDK activity creates its session in onCreate: PICO gives READY
        // only to a session created while the app's window has the focus.
        handler.postDelayed(new Runnable() { @Override public void run() { show(activity); } },
                spatialSdk(activity) ? 0 : WAIT_MS);
        handler.postDelayed(new Runnable() { @Override public void run() { hide(activity); } }, LIMIT_MS);
    }

    private static boolean spatialSdk(Activity activity) {
        for (Class<?> type = activity.getClass(); type != null; type = type.getSuperclass())
            if (type.getName().startsWith("com.meta.spatial.")) return true;
        return false;
    }

    static synchronized void resumed(final Activity activity) {
        if (waiting != activity) return;
        waiting = null;
        if (handler != null) handler.post(new Runnable() { @Override public void run() { hide(activity); } });
    }

    // On the stand-in's own thread.
    private static void show(Activity activity) {
        synchronized (WindowStandIn.class) {
            if (waiting != activity || shown != null) return;
        }
        try {
            View view = new View(activity);
            view.setBackgroundColor(Color.BLACK);
            WindowManager.LayoutParams params = new WindowManager.LayoutParams(
                    WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT,
                    WindowManager.LayoutParams.TYPE_APPLICATION,
                    WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE, PixelFormat.OPAQUE);
            params.setTitle("Venture stand-in");
            activity.getWindowManager().addView(view, params);
            synchronized (WindowStandIn.class) { shown = view; }
            Log.i(TAG, "stand-in window: " + activity.getClass().getName() + " waits in onCreate; its window is shown");
        } catch (RuntimeException e) {
            Log.w(TAG, "stand-in window failed", e);
        }
    }

    // On the stand-in's own thread, which added the view.
    private static void hide(Activity activity) {
        View view;
        synchronized (WindowStandIn.class) {
            view = shown;
            shown = null;
            if (waiting == activity) waiting = null;
        }
        if (view == null) return;
        try {
            activity.getWindowManager().removeViewImmediate(view);
            Log.i(TAG, "stand-in window removed");
        } catch (RuntimeException e) {
            Log.w(TAG, "stand-in window removal failed", e);
        }
    }
}
