// SPDX-License-Identifier: GPL-3.0-or-later
package org.venture_emu.venture;

import android.app.ActivityManager;
import android.content.ClipboardManager;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Choreographer;
import android.view.InputDevice;
import android.view.MotionEvent;

import java.io.File;
import java.lang.ref.WeakReference;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;

import org.libsdl.app.SDLActivity;

/**
 * Venture on an Android headset: the launcher's ImGui interface on SDL3's
 * Android backend, shown by the headset as a 2D panel. Everything above the
 * window is the shared C++ launcher in libventure.so.
 */
public class VentureActivity extends SDLActivity {
    // Headset shells can deliver either raw sticks or pointer scroll events
    // with a non-mouse tool type. Route both through the launcher's SDL wheel.
    private float scrollRate;
    private long lastScrollFrame;
    private final Choreographer.FrameCallback scrollFrame = new Choreographer.FrameCallback() {
        @Override public void doFrame(long now) {
            if (scrollRate == 0) return;
            float seconds = lastScrollFrame == 0 ? 1f / 90 : Math.min(.05f, (now - lastScrollFrame) * 1e-9f);
            lastScrollFrame = now;
            onNativeMouse(0, MotionEvent.ACTION_SCROLL, 0, seconds * scrollRate, false);
            Choreographer.getInstance().postFrameCallback(this);
        }
    };

    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static WeakReference<VentureActivity> shown = new WeakReference<>(null);

    /**
     * Once a game is shown from this app's own process beside it, the launcher's
     * panel goes away. PICO kept it behind the game, gave it what the player pinched
     * and then the keys: a gamepad moved through the library instead of playing.
     * Android lets no app come back by itself: the player opens Venture again.
     */
    static void stepAside() {
        MAIN.removeCallbacks(ASIDE);
        asideUntil = SystemClock.uptimeMillis() + 30000;
        MAIN.postDelayed(ASIDE, 1000);
    }

    private static long asideUntil;
    private static final Runnable ASIDE = new Runnable() {
        @Override public void run() {
            VentureActivity activity = shown.get();
            if (activity == null || activity.isDestroyed()) return;
            List<ActivityManager.RunningAppProcessInfo> running =
                    activity.getSystemService(ActivityManager.class).getRunningAppProcesses();
            if (running != null)
                for (ActivityManager.RunningAppProcessInfo process : running)
                    if (process.processName.equals(activity.getPackageName() + GameHost.PROCESS)
                            && process.importance == ActivityManager.RunningAppProcessInfo.IMPORTANCE_FOREGROUND) {
                        activity.moveTaskToBack(true);
                        return;
                    }
            if (SystemClock.uptimeMillis() < asideUntil) MAIN.postDelayed(this, 500);
        }
    };

    private void setScrollRate(float rate) {
        if (rate == 0) {
            Choreographer.getInstance().removeFrameCallback(scrollFrame);
            lastScrollFrame = 0;
        } else if (scrollRate == 0) {
            Choreographer.getInstance().postFrameCallback(scrollFrame);
        }
        scrollRate = rate;
    }

    @Override public void onPause() {
        setScrollRate(0);
        super.onPause();
        // SDL asks its video driver's name when anything is copied anywhere, and
        // has none while a game runs: it crashed, and took the game's passthrough
        // with it (3.2.28, SDL_SendClipboardUpdate).
        Object clipboard = mClipboardHandler;
        if (clipboard instanceof ClipboardManager.OnPrimaryClipChangedListener)
            getSystemService(ClipboardManager.class)
                    .removePrimaryClipChangedListener((ClipboardManager.OnPrimaryClipChangedListener) clipboard);
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        if (!focused) setScrollRate(0);
        super.onWindowFocusChanged(focused);
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        int action = event.getActionMasked();
        // A controller ray can hover with tool type FINGER or UNKNOWN.
        // SDL's generic-motion listener only emits mouse moves for a mouse.
        if ((action == MotionEvent.ACTION_HOVER_ENTER || action == MotionEvent.ACTION_HOVER_MOVE)
                && event.isFromSource(InputDevice.SOURCE_CLASS_POINTER)) {
            onNativeMouse(0, MotionEvent.ACTION_HOVER_MOVE, event.getX(), event.getY(), false);
            return true;
        }
        if (action == MotionEvent.ACTION_SCROLL) {
            float y = event.getAxisValue(MotionEvent.AXIS_VSCROLL);
            if (y == 0) y = event.getAxisValue(MotionEvent.AXIS_SCROLL);
            if (y != 0) {
                if (event.isFromSource(InputDevice.SOURCE_CLASS_POINTER))
                    onNativeMouse(0, MotionEvent.ACTION_HOVER_MOVE, event.getX(), event.getY(), false);
                onNativeMouse(0, action, event.getAxisValue(MotionEvent.AXIS_HSCROLL), y, false);
                return true;
            }
        }
        if (event.isFromSource(InputDevice.SOURCE_CLASS_JOYSTICK)) {
            if (action == MotionEvent.ACTION_CANCEL) setScrollRate(0);
            if (action == MotionEvent.ACTION_MOVE) {
                float axis = event.getAxisValue(MotionEvent.AXIS_Y);
                float right = event.getAxisValue(MotionEvent.AXIS_RZ);
                float ry = event.getAxisValue(MotionEvent.AXIS_RY);
                if (Math.abs(right) > Math.abs(axis)) axis = right;
                if (Math.abs(ry) > Math.abs(axis)) axis = ry;
                float amount = Math.max(0, (Math.min(1, Math.abs(axis)) - .18f) / .82f);
                setScrollRate(-Math.copySign(12f * amount, axis));
                return true;
            }
        }
        return super.dispatchGenericMotionEvent(event);
    }

    @Override
    protected String[] getLibraries() {
        // SDL3 is linked into libventure.so.
        return new String[] {"venture"};
    }

    @Override
    protected String getMainSharedObject() {
        // Native libraries stay in the APK (extractNativeLibs="false"): the
        // already-loaded library is found by its name.
        return "libventure.so";
    }

    /** adb's shell user (AID_SHELL). */
    private static final int SHELL_UID = 2000;

    /**
     * The launcher's command line (its smoke options, as on the desktop) comes
     * from /data/local/tmp/venture-args, one argument per line, when adb's
     * shell user owns it. Only that user (and root) can write there, so
     * development tools (tools/android/headset_play_test.py) can drive the
     * launcher this way. Without the file, the launcher has no arguments.
     */
    @Override
    protected String[] getArguments() {
        File file = new File("/data/local/tmp/venture-args");
        try {
            if (!file.isFile() || android.system.Os.stat(file.getPath()).st_uid != SHELL_UID) return new String[0];
            List<String> out = new ArrayList<>();
            for (String line : Files.readAllLines(file.toPath(), StandardCharsets.UTF_8))
                if (!line.isEmpty()) out.add(line);
            return out.toArray(new String[0]);
        } catch (Exception e) {
            return new String[0];
        }
    }

    @Override
    public void loadLibraries() {
        super.loadLibraries();
        Native.init(this);
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        shown = new WeakReference<>(this);
        SignIn.deliverIntent(getIntent());
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        SignIn.deliverIntent(intent);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (!SignIn.onResult(requestCode, resultCode, data) && !Documents.onResult(requestCode, resultCode, data))
            super.onActivityResult(requestCode, resultCode, data);
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        // Venture's own requests (Permissions); everything else is SDL's.
        if (!Permissions.onResult(requestCode, grantResults))
            super.onRequestPermissionsResult(requestCode, permissions, grantResults);
    }
}
