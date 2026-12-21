// SPDX-License-Identifier: GPL-3.0-or-later
package org.venture_emu.game;

import android.app.Activity;
import android.content.Context;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.hardware.input.InputManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.util.SparseArray;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Window;

import java.util.Arrays;

import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;

/**
 * The gamepads paired with the headset (an Xbox controller, Joy-Cons), read
 * ahead of the game's activity for the OpenXR layer, which makes Touch
 * controllers of them (quest_layer/hand_input.h). A Quest game does not know them.
 */
final class Pad implements InvocationHandler, InputManager.InputDeviceListener {
    // quest_layer/hand_input.h, PadState.
    private static final int A = 1, B = 1 << 1, X = 1 << 2, Y = 1 << 3, L1 = 1 << 4, R1 = 1 << 5, THUMBL = 1 << 6,
            THUMBR = 1 << 7, START = 1 << 8, SELECT = 1 << 9, UP = 1 << 10, DOWN = 1 << 11, LEFT = 1 << 12,
            RIGHT = 1 << 13, L2 = 1 << 14, R2 = 1 << 15;

    /** One device: two Joy-Cons are two of them. */
    private static final class One implements SensorEventListener {
        final int side; // 0 left, 1 right, -1 ordinary gamepad
        SensorManager sensors;
        boolean listening;
        boolean first = true;
        One(InputDevice device) {
            int id = device != null && device.getVendorId() == 0x057e ? device.getProductId() : 0;
            side = id == 0x2006 ? 0 : id == 0x2007 ? 1 : -1;
            if (side >= 0 && Build.VERSION.SDK_INT >= 31) {
                try {
                    sensors = device.getSensorManager();
                } catch (RuntimeException ignored) {
                    // Some input devices expose buttons only.
                }
            }
        }

        void listen(boolean enabled) {
            if (sensors == null || enabled == listening) return;
            try {
                if (!enabled) {
                    listening = false;
                    sensors.unregisterListener(this);
                    return;
                }
                Sensor gyro = sensors.getDefaultSensor(Sensor.TYPE_GYROSCOPE);
                first = true;
                listening = gyro != null && sensors.registerListener(this, gyro, 10000);
                android.util.Log.i("VenturePad", "Joy-Con " + side + " gyro registered=" + listening);
            } catch (RuntimeException e) {
                android.util.Log.w("VenturePad", "Joy-Con motion unavailable", e);
            }
        }

        @Override public void onSensorChanged(SensorEvent event) {
            if (!listening || event.values.length < 3) return;
            if (first) {
                android.util.Log.i("VenturePad", "Joy-Con " + side + " gyro streaming");
                first = false;
            }
            nativeGyro(side, event.timestamp, event.values[0], event.values[1], event.values[2]);
        }
        @Override public void onAccuracyChanged(Sensor sensor, int accuracy) {}

        int keys;
        // Left stick, right stick, the triggers, the directional pad.
        final float[] axes = new float[8];
    }

    private final Window.Callback game;
    private final SparseArray<One> pads = new SparseArray<>();

    private boolean focused = true;
    private boolean joyCons;

    private Pad(Window.Callback game) { this.game = game; }

    static void listen(Activity activity) {
        Window window = activity.getWindow();
        if (window == null || window.getCallback() == null) return;
        Pad pad = new Pad(window.getCallback());
        window.setCallback((Window.Callback) Proxy.newProxyInstance(Pad.class.getClassLoader(),
                new Class<?>[] {Window.Callback.class}, pad));
        InputManager input = (InputManager) activity.getSystemService(Context.INPUT_SERVICE);
        if (input != null) {
            input.registerInputDeviceListener(pad, new Handler(Looper.getMainLooper()));
            for (int id : input.getInputDeviceIds()) pad.onInputDeviceAdded(id);
        }
    }

    @Override
    public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
        String name = method.getName();
        if (name.equals("dispatchKeyEvent") && key((KeyEvent) args[0])) return true;
        if (name.equals("dispatchGenericMotionEvent") && motion((MotionEvent) args[0])) return true;
        if (name.equals("onWindowFocusChanged")) {
            focused = Boolean.TRUE.equals(args[0]);
            // What is released elsewhere is not told here.
            for (int i = 0; i < pads.size(); ++i) {
                One one = pads.valueAt(i);
                one.listen(focused);
                one.keys = 0;
                Arrays.fill(one.axes, 0);
            }
            tell();
        }
        try {
            return method.invoke(game, args);
        } catch (InvocationTargetException thrown) {
            throw thrown.getCause();
        }
    }

    private One of(int device) {
        One one = pads.get(device);
        if (one == null) {
            one = new One(InputDevice.getDevice(device));
            pads.put(device, one);
            one.listen(focused);
        }
        return one;
    }

    private static int bit(int key) {
        switch (key) {
            case KeyEvent.KEYCODE_BUTTON_A: return A;
            case KeyEvent.KEYCODE_BUTTON_B: return B;
            case KeyEvent.KEYCODE_BUTTON_X: return X;
            case KeyEvent.KEYCODE_BUTTON_Y: return Y;
            case KeyEvent.KEYCODE_BUTTON_L1: return L1;
            case KeyEvent.KEYCODE_BUTTON_R1: return R1;
            case KeyEvent.KEYCODE_BUTTON_L2: return L2;
            case KeyEvent.KEYCODE_BUTTON_R2: return R2;
            case KeyEvent.KEYCODE_BUTTON_THUMBL: return THUMBL;
            case KeyEvent.KEYCODE_BUTTON_THUMBR: return THUMBR;
            case KeyEvent.KEYCODE_BUTTON_START: return START;
            case KeyEvent.KEYCODE_BUTTON_SELECT: return SELECT;
            case KeyEvent.KEYCODE_DPAD_UP: return UP;
            case KeyEvent.KEYCODE_DPAD_DOWN: return DOWN;
            case KeyEvent.KEYCODE_DPAD_LEFT: return LEFT;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return RIGHT;
            default: return 0;
        }
    }

    private boolean key(KeyEvent event) {
        if (!event.isFromSource(InputDevice.SOURCE_GAMEPAD) && !event.isFromSource(InputDevice.SOURCE_JOYSTICK)) return false;
        One one = of(event.getDeviceId());
        int bit = bit(event.getKeyCode());
        // The rail buttons also report shoulder codes, sometimes for the opposite side.
        if (one.side == 0) {
            int scan = event.getScanCode();
            if (scan == 544 || scan == 547 || bit == UP || bit == RIGHT) bit = Y;
            else if (scan == 545 || scan == 546 || bit == DOWN || bit == LEFT) bit = X;
            else if (bit == R1 || bit == R2) bit = 0;
            else if (bit == SELECT) bit = START;
        } else if (one.side == 1) {
            if (bit == L1 || bit == L2) bit = 0;
            else if (bit == X) bit = A;
            else if (bit == Y) bit = B;
            else if (bit == START) bit = SELECT;
        }
        if (bit == 0) return false;
        if (event.getAction() == KeyEvent.ACTION_DOWN) joyCons = one.side >= 0;
        int was = one.keys;
        if (event.getAction() == KeyEvent.ACTION_DOWN) one.keys |= bit;
        else if (event.getAction() == KeyEvent.ACTION_UP) one.keys &= ~bit;
        if (one.keys != was) tell();
        return true;
    }

    private static float larger(float a, float b) { return Math.abs(b) > Math.abs(a) ? b : a; }

    private boolean motion(MotionEvent event) {
        if (!event.isFromSource(InputDevice.SOURCE_JOYSTICK) || event.getAction() != MotionEvent.ACTION_MOVE) return false;
        InputDevice device = event.getDevice();
        // The right stick is Z and RZ, or RX and RY where a pad has no Z.
        boolean z = device == null || device.getMotionRange(MotionEvent.AXIS_Z, InputDevice.SOURCE_JOYSTICK) != null;
        One one = of(event.getDeviceId());
        float[] axes = one.axes;
        axes[0] = event.getAxisValue(MotionEvent.AXIS_X);
        axes[1] = event.getAxisValue(MotionEvent.AXIS_Y);
        axes[2] = event.getAxisValue(z ? MotionEvent.AXIS_Z : MotionEvent.AXIS_RX);
        axes[3] = event.getAxisValue(z ? MotionEvent.AXIS_RZ : MotionEvent.AXIS_RY);
        axes[4] = larger(event.getAxisValue(MotionEvent.AXIS_LTRIGGER), event.getAxisValue(MotionEvent.AXIS_BRAKE));
        axes[5] = larger(event.getAxisValue(MotionEvent.AXIS_RTRIGGER), event.getAxisValue(MotionEvent.AXIS_GAS));
        axes[6] = event.getAxisValue(MotionEvent.AXIS_HAT_X);
        axes[7] = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
        for (float axis : axes) {
            if (Math.abs(axis) > 0.3f) joyCons = one.side >= 0;
        }
        tell();
        return true;
    }

    /** Keep each half on its own Touch side, even with another gamepad paired. */
    private void tell() {
        int keys = 0;
        int sides = 0;
        boolean connected = false;
        float[] axes = new float[8];
        for (int i = 0; i < pads.size(); ++i) {
            One one = pads.valueAt(i);
            if (joyCons != (one.side >= 0)) continue;
            connected = true;
            keys |= one.keys;
            if (one.side >= 0) {
                int slot = one.side * 2;
                sides |= 1 << one.side;
                axes[slot] = larger(one.axes[0], one.axes[2]);
                axes[slot + 1] = larger(one.axes[1], one.axes[3]);
                axes[4 + one.side] = larger(one.axes[4], one.axes[5]);
                continue;
            }
            for (int k = 0; k < axes.length; ++k) axes[k] = larger(axes[k], one.axes[k]);
        }
        if (axes[6] < -0.5f) keys |= LEFT;
        if (axes[6] > 0.5f) keys |= RIGHT;
        if (axes[7] < -0.5f) keys |= UP;
        if (axes[7] > 0.5f) keys |= DOWN;
        // Up is +Y in OpenXR and -Y in Android.
        nativePad(connected, sides, keys, axes[0], -axes[1], axes[2], -axes[3], axes[4], axes[5]);
    }

    @Override public void onInputDeviceAdded(int device) {
        InputDevice d = InputDevice.getDevice(device);
        if (d != null && d.getVendorId() == 0x057e && d.supportsSource(InputDevice.SOURCE_GAMEPAD)
                && (d.getProductId() == 0x2006 || d.getProductId() == 0x2007)) {
            of(device);
            tell();
        }
    }
    @Override public void onInputDeviceChanged(int device) {
        if (pads.get(device) == null) onInputDeviceAdded(device);
    }
    @Override public void onInputDeviceRemoved(int device) {
        if (pads.get(device) == null) return;
        pads.get(device).listen(false);
        pads.remove(device);
        tell();
    }

    private static native void nativeGyro(int side, long time, float x, float y, float z);
    private static native void nativePad(boolean connected, int sides, int keys, float leftX, float leftY, float rightX,
                                         float rightY, float leftTrigger, float rightTrigger);
}
