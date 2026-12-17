// SPDX-License-Identifier: GPL-3.0-or-later
package org.venture_emu.venture;

import android.app.Activity;
import android.app.AppComponentFactory;
import android.app.Application;
import android.content.Intent;
import android.os.Bundle;
import android.util.Log;

/**
 * Makes the app's components (android:appComponentFactory). Only GameActivity
 * is special: it has no class of its own. Android starts it in the game process
 * with the VR launch markers the manifest gives it, and the game's own activity
 * class, loaded from the game's APK, takes its place (Game).
 */
public final class GameHost extends AppComponentFactory {
    static final String ACTIVITY = "org.venture_emu.venture.GameActivity";
    static final String PROCESS = ":game";

    private static Application application;

    /** The package Android knows this process by. */
    static String packageName() { return application.getPackageName(); }

    @Override
    public Application instantiateApplication(ClassLoader loader, String name)
            throws InstantiationException, IllegalAccessException, ClassNotFoundException {
        application = super.instantiateApplication(loader, name);
        return application;
    }

    @Override
    public Activity instantiateActivity(ClassLoader loader, String name, Intent intent)
            throws InstantiationException, IllegalAccessException, ClassNotFoundException {
        if (!ACTIVITY.equals(name)) return super.instantiateActivity(loader, name, intent);
        try {
            final Game game = Game.open(intent);
            game.start(application);
            final Activity activity = game.newActivity();
            application.registerActivityLifecycleCallbacks(new Adopt(game, activity));
            return activity;
        } catch (Throwable failed) {
            Log.e(Game.TAG, "The game could not be loaded", failed);
            throw new IllegalStateException("The game could not be loaded: " + failed, failed);
        }
    }

    /** Hands the activity to the game before its onCreate. */
    private static final class Adopt implements Application.ActivityLifecycleCallbacks {
        private final Game game;
        private final Activity expected;

        Adopt(Game game, Activity expected) {
            this.game = game;
            this.expected = expected;
        }

        @Override
        public void onActivityPreCreated(Activity activity, Bundle state) {
            if (activity != expected) return;
            try {
                game.adopt(activity);
            } catch (ReflectiveOperationException e) {
                throw new IllegalStateException("The game's activity could not be prepared", e);
            }
        }

        @Override public void onActivityCreated(Activity activity, Bundle state) {}
        @Override public void onActivityStarted(Activity activity) {}
        @Override public void onActivityResumed(Activity activity) {}
        @Override public void onActivityPaused(Activity activity) {}
        @Override public void onActivityStopped(Activity activity) {}
        @Override public void onActivitySaveInstanceState(Activity activity, Bundle state) {}
        @Override public void onActivityDestroyed(Activity activity) {}
    }
}
