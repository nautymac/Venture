package org.venture_emu.venture;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.os.IBinder;
import android.util.Log;

import java.lang.reflect.Method;

/**
 * The game activity's Instrumentation, through which its activity starts go
 * (Activity.startActivityForResult, requestPermissions). Two starts are
 * answered here instead:
 * - the Quest shell home (ACTION_MAIN + CATEGORY_HOME): a Quest app asks Meta's
 *   home to show it; on PICO the launcher would close the game;
 * - a permission request while the game is in VR: PICO cannot show the
 *   question there and keeps trying, the game waits (SKYBOX asks for Quest's
 *   eye, face and body tracking). Each permission is answered as it stands;
 *   the launcher asked before the game started (Installer.askForGamePermissions).
 * Everything else goes to Android's own Instrumentation. The two methods are
 * Android's execStartActivity (hidden; greylisted, the same as plugin hosts use).
 */
final class GameInstrumentation extends Instrumentation {
    private static final String TAG = "VentureGame";
    private static final String REQUEST_PERMISSIONS = "android.content.pm.action.REQUEST_PERMISSIONS",
            PERMISSION_NAMES = "android.content.pm.extra.REQUEST_PERMISSIONS_NAMES",
            PERMISSION_RESULTS = "android.content.pm.extra.REQUEST_PERMISSIONS_RESULTS";

    private final Instrumentation base;
    private final Context host;

    GameInstrumentation(Instrumentation base, Context host) {
        this.base = base;
        this.host = host;
        if ((host.getApplicationInfo().flags & android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0)
            for (Method m : Instrumentation.class.getDeclaredMethods())
                if (m.getName().equals("execStartActivity"))
                    Log.i(TAG, "instrumentation: " + java.util.Arrays.toString(m.getParameterTypes()));
    }

    private ActivityResult answered(Intent intent) {
        if ((host.getApplicationInfo().flags & android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0)
            Log.i(TAG, "the game starts " + (intent == null ? "nothing" : intent.toUri(0)));
        if (GameContext.questHome(intent)) return new ActivityResult(Activity.RESULT_CANCELED, null);
        if (intent == null || !REQUEST_PERMISSIONS.equals(intent.getAction())) return null;
        String[] names = intent.getStringArrayExtra(PERMISSION_NAMES);
        if (names == null) names = new String[0];
        int[] results = new int[names.length];
        for (int i = 0; i < names.length; i++) results[i] = host.checkSelfPermission(names[i]);
        Log.i(TAG, "the game asks for " + java.util.Arrays.toString(names) + " in VR; answered "
                + java.util.Arrays.toString(results) + " without a dialog");
        return new ActivityResult(Activity.RESULT_OK,
                new Intent(REQUEST_PERMISSIONS).putExtra(PERMISSION_NAMES, names).putExtra(PERMISSION_RESULTS, results));
    }

    private ActivityResult forward(Class<?> targetType, Object[] args) {
        try {
            Method start = Instrumentation.class.getDeclaredMethod("execStartActivity", Context.class, IBinder.class,
                    IBinder.class, targetType, Intent.class, int.class, Bundle.class);
            start.setAccessible(true);
            return (ActivityResult) start.invoke(base, args);
        } catch (java.lang.reflect.InvocationTargetException e) {
            Throwable cause = e.getCause();
            if (cause instanceof RuntimeException) throw (RuntimeException) cause;
            if (cause instanceof Error) throw (Error) cause;
            throw new RuntimeException(cause);
        } catch (ReflectiveOperationException e) {
            throw new RuntimeException("Android's execStartActivity is not reachable", e);
        }
    }

    // Activity.startActivityForResult(Intent, int, Bundle).
    public ActivityResult execStartActivity(Context who, IBinder contextThread, IBinder token, Activity target,
                                            Intent intent, int requestCode, Bundle options) {
        ActivityResult result = answered(intent);
        return result != null ? result
                : forward(Activity.class, new Object[] {who, contextThread, token, target, intent, requestCode, options});
    }

    // Activity.startActivityForResult(String who, ...): requestPermissions and fragments.
    public ActivityResult execStartActivity(Context who, IBinder contextThread, IBinder token, String target,
                                            Intent intent, int requestCode, Bundle options) {
        ActivityResult result = answered(intent);
        return result != null ? result
                : forward(String.class, new Object[] {who, contextThread, token, target, intent, requestCode, options});
    }
}
