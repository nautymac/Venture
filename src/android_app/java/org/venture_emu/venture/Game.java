// SPDX-License-Identifier: GPL-3.0-or-later
package org.venture_emu.venture;

import android.app.Activity;
import android.app.Application;
import android.app.Instrumentation;
import android.content.ComponentName;
import android.content.ContentProvider;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.content.res.Resources;
import android.content.res.loader.ResourcesLoader;
import android.content.res.loader.ResourcesProvider;
import android.os.Build;
import android.os.ParcelFileDescriptor;
import android.util.Log;
import android.view.ContextThemeWrapper;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.lang.reflect.Field;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

import dalvik.system.PathClassLoader;

/**
 * The game running in this process. Its APK is the store's own file, neither
 * changed nor installed: the game's code is loaded from it into Venture's game
 * process (GameHost), beside Venture's stand-ins for the libraries a Meta
 * headset provides, as Venture on a PC loads a game.
 *
 * The launcher prepared the folder (headset_play.cpp, play_here):
 *   base.apk   the game's APK (a hard link or a copy, read-only)
 *   lib/       the game's native libraries, Meta's replaced by Venture's
 *   dex/       Venture's Java classes for the game
 *   extra/     assets/ beside the game's own (the OpenXR layer's manifest)
 *   obb/       expansion files, plan.json, venture-settings.json, the logs
 *   data/      everything the game writes
 */
final class Game {
    static final String TAG = "VentureGame";
    static final String EXTRA_ROOT = "org.venture_emu.venture.ROOT";
    static final String EXTRA_ACTIVITY = "org.venture_emu.venture.ACTIVITY";

    private static Game current;

    final File root, apk, libraries, data, obb;
    final String activity;
    final ClassLoader loader;

    // Set by start(), on the main thread before any of the game's own code runs.
    PackageInfo info;
    ApplicationInfo applicationInfo;
    Resources resources;
    Application application;

    private Game(File root, String activity) {
        this.root = root;
        this.activity = activity;
        apk = new File(root, "base.apk");
        libraries = new File(root, "lib");
        data = new File(root, "data");
        obb = new File(root, "obb");
        StringBuilder dex = new StringBuilder(apk.getPath());
        File[] ours = new File(root, "dex").listFiles();
        if (ours != null) {
            Arrays.sort(ours);
            for (File file : ours) dex.append(File.pathSeparator).append(file.getPath());
        }
        // The parent is Android's own loader: the game never sees the launcher's classes.
        loader = new PathClassLoader(dex.toString(), libraries.getPath(), Context.class.getClassLoader());
    }

    /** The game of this process, loaded on the first call. */
    static synchronized Game open(Intent intent) {
        String root = intent.getStringExtra(EXTRA_ROOT), activity = intent.getStringExtra(EXTRA_ACTIVITY);
        if (current == null) {
            if (root == null || activity == null) throw new IllegalArgumentException("Venture did not start this game");
            current = new Game(new File(root), activity);
            Log.i(TAG, "loading " + root + " " + activity);
        }
        return current;
    }

    Activity newActivity() throws ReflectiveOperationException {
        return (Activity) loader.loadClass(activity).getDeclaredConstructor().newInstance();
    }

    /** Everything Android does for an installed app before its first activity. */
    void start(Application host) throws Exception {
        if (application != null) return;
        PackageManager packages = host.getPackageManager();
        info = packages.getPackageArchiveInfo(apk.getPath(), PackageManager.GET_ACTIVITIES | PackageManager.GET_PROVIDERS
                | PackageManager.GET_META_DATA | PackageManager.GET_CONFIGURATIONS | PackageManager.GET_PERMISSIONS);
        if (info == null || info.applicationInfo == null) throw new IllegalStateException("The game's APK is damaged.");
        applicationInfo = locate(info.applicationInfo);
        resources = packages.getResourcesForApplication(applicationInfo);
        // As an archive: Android opens the files of a folder added this way but
        // lists none, and the OpenXR loader finds its layers by listing.
        File extra = new File(root, "extra"), archive = new File(root, "extra.zip");
        if (Build.VERSION.SDK_INT >= 30 && pack(extra, archive)) {
            ResourcesLoader more = new ResourcesLoader();
            try (ParcelFileDescriptor file = ParcelFileDescriptor.open(archive, ParcelFileDescriptor.MODE_READ_ONLY)) {
                more.addProvider(ResourcesProvider.loadFromApk(file));
            }
            resources.addLoaders(more);
        }
        Thread.currentThread().setContextClassLoader(loader);

        Class<?> type = Application.class;
        if (applicationInfo.className != null) type = loader.loadClass(applicationInfo.className);
        GameContext context = new GameContext(host, this);
        application = Instrumentation.newApplication(type, context);

        watchForStackRequests(host);
        flags = host.getApplicationInfo().flags;
        blockQuestHome();
        // Venture's own start-up code, then the game's providers, highest initOrder first.
        startProvider("org.venture_emu.game.PlatformInit", null);
        if (info.providers != null) {
            List<ProviderInfo> providers = new ArrayList<>(Arrays.asList(info.providers));
            providers.sort(new Comparator<ProviderInfo>() {
                @Override public int compare(ProviderInfo a, ProviderInfo b) {
                    return Integer.compare(b.initOrder, a.initOrder);
                }
            });
            for (ProviderInfo provider : providers)
                if (provider.enabled) startProvider(provider.name, provider);
        }
        application.onCreate();
        application.registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
            @Override public void onActivityCreated(Activity a, android.os.Bundle b) { WindowStandIn.watch(a); }
            @Override public void onActivityStarted(Activity a) {}
            @Override public void onActivityResumed(Activity a) { WindowStandIn.resumed(a); }
            @Override public void onActivityPaused(Activity a) {}
            @Override public void onActivityStopped(Activity a) {}
            @Override public void onActivitySaveInstanceState(Activity a, android.os.Bundle b) {}
            @Override public void onActivityDestroyed(Activity a) { WindowStandIn.resumed(a); }
        });
        if ((host.getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0)
            application.registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
                private void note(String step, Activity a) { Log.i(TAG, "lifecycle: " + step + " " + a.getClass().getName()); }
                @Override public void onActivityPreCreated(Activity a, android.os.Bundle b) { note("creating", a); }
                @Override public void onActivityCreated(Activity a, android.os.Bundle b) { note("created", a); }
                @Override public void onActivityStarted(Activity a) { note("started", a); }
                @Override public void onActivityPreResumed(Activity a) { note("resuming", a); }
                @Override public void onActivityResumed(Activity a) { note("resumed", a); }
                @Override public void onActivityPostResumed(Activity a) { note("resumed, after the game's code", a); }
                @Override public void onActivityPaused(Activity a) { note("paused", a); }
                @Override public void onActivityStopped(Activity a) { note("stopped", a); }
                @Override public void onActivitySaveInstanceState(Activity a, android.os.Bundle b) {}
                @Override public void onActivityDestroyed(Activity a) { note("destroyed", a); }
            });
    }

    /** Writes the files under `folder` into `archive`; false when there are none. */
    private static boolean pack(File folder, File archive) throws IOException {
        if (!folder.isDirectory()) return false;
        archive.delete();
        try (ZipOutputStream out = new ZipOutputStream(new FileOutputStream(archive))) {
            return pack(folder, "", out);
        }
    }
    private static boolean pack(File folder, String prefix, ZipOutputStream out) throws IOException {
        File[] files = folder.listFiles();
        boolean any = false;
        if (files != null)
            for (File file : files) {
                if (file.isDirectory()) {
                    any |= pack(file, prefix + file.getName() + "/", out);
                    continue;
                }
                out.putNextEntry(new ZipEntry(prefix + file.getName()));
                out.write(java.nio.file.Files.readAllBytes(file.toPath()));
                out.closeEntry();
                any = true;
            }
        return any;
    }

    private void startProvider(String name, ProviderInfo info) {
        if (info == null) {
            info = new ProviderInfo();
            info.name = name;
            info.packageName = applicationInfo.packageName;
            info.authority = applicationInfo.packageName + ".venture";
        }
        info.applicationInfo = applicationInfo;
        try {
            ((ContentProvider) loader.loadClass(name).getDeclaredConstructor().newInstance())
                    .attachInfo(application, info);
        } catch (ClassNotFoundException missing) {
            Log.i(TAG, name + " is not part of this game");
        } catch (Throwable failed) {
            Log.w(TAG, name + " did not start", failed);
        }
    }

    /** `from` with the places this game's files are in. */
    ApplicationInfo locate(ApplicationInfo from) {
        ApplicationInfo at = new ApplicationInfo(from);
        at.sourceDir = at.publicSourceDir = apk.getPath();
        at.nativeLibraryDir = libraries.getPath();
        at.dataDir = data.getPath();
        at.deviceProtectedDataDir = data.getPath();
        at.uid = android.os.Process.myUid();
        at.processName = at.packageName;
        at.flags |= ApplicationInfo.FLAG_INSTALLED;
        return at;
    }

    /** The game's own provider by class name or authority, with its metadata (androidx.startup reads it). */
    ProviderInfo providerInfo(String name, String authority) {
        if (info.providers != null)
            for (ProviderInfo one : info.providers) {
                boolean match = name != null ? one.name.equals(name)
                        : one.authority != null && java.util.Arrays.asList(one.authority.split(";")).contains(authority);
                if (match) {
                    ProviderInfo at = new ProviderInfo(one);
                    at.applicationInfo = applicationInfo;
                    return at;
                }
            }
        return null;
    }

    ActivityInfo activityInfo(String name) {
        if (info.activities != null)
            for (ActivityInfo one : info.activities)
                if (one.name.equals(name)) {
                    ActivityInfo at = new ActivityInfo(one);
                    at.applicationInfo = applicationInfo;
                    return at;
                }
        return null;
    }

    /**
     * Between Activity.attach and onCreate: the activity Android made for
     * Venture's GameActivity entry becomes the game's. The fields are the ones
     * Android keeps open to apps (greylisted for every target).
     */
    void adopt(Activity target) throws ReflectiveOperationException {
        Context real = target.getBaseContext();
        if (real instanceof GameContext) return;
        set(ContextWrapper.class, "mBase", target, new GameContext(real, this));
        set(ContextThemeWrapper.class, "mResources", target, null);
        set(ContextThemeWrapper.class, "mTheme", target, null);
        set(Activity.class, "mApplication", target, application);
        ActivityInfo about = activityInfo(activity);
        int theme = about == null ? 0 : about.getThemeResource();
        if (theme != 0) target.setTheme(theme);
        // What the game reads about its own start: its own component, as on a Quest.
        Intent start = new Intent(Intent.ACTION_MAIN)
                .setComponent(new ComponentName(applicationInfo.packageName, activity))
                .addCategory("com.oculus.intent.category.VR");
        start.setFlags(target.getIntent().getFlags());
        target.setIntent(start);
        try {
            loader.loadClass("org.venture_emu.game.XrActivity").getMethod("use", Activity.class).invoke(null, target);
        } catch (ClassNotFoundException none) {
            Log.i(TAG, "this game needs no OpenXR layer");
        }
    }

    private static void set(Class<?> type, String name, Object target, Object value)
            throws ReflectiveOperationException {
        Field field = type.getDeclaredField(name);
        field.setAccessible(true);
        field.set(target, value);
    }

    /**
     * A development build only: while /data/local/tmp/venture-stacks exists
     * (adb's shell can make it), every thread's stack goes to logcat
     * (tag VentureStacks) once for each change of the file. Without root a
     * game that waits forever shows no other way where it waits.
     */
    private static void watchForStackRequests(Context host) {
        if ((host.getApplicationInfo().flags & android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) == 0) return;
        Thread watcher = new Thread(new Runnable() { @Override public void run() {
            java.io.File request = new java.io.File("/data/local/tmp/venture-stacks");
            long seen = 0;
            while (true) {
                try { Thread.sleep(1000); } catch (InterruptedException e) { return; }
                long stamp = request.exists() ? request.lastModified() : 0;
                if (stamp == 0 || stamp == seen) continue;
                seen = stamp;
                for (java.util.Map.Entry<Thread, StackTraceElement[]> entry : Thread.getAllStackTraces().entrySet()) {
                    StringBuilder text = new StringBuilder("\"" + entry.getKey().getName() + "\" " + entry.getKey().getState());
                    for (StackTraceElement frame : entry.getValue()) text.append("\n    at ").append(frame);
                    Log.w("VentureStacks", text.toString());
                }
            }
        } }, "VentureStacks");
        watcher.setDaemon(true);
        watcher.start();
    }

    /**
     * A Quest app asks Meta's shell home to show it (Disney+ right after its
     * session starts). Here that home is the system launcher, which closes the
     * game, so this process's activity starts to the home are blocked
     * (Instrumentation.ActivityMonitor, which blocks a matching start).
     */
    private static int flags;
    private static int getApplicationInfoFlags() { return flags; }

    private static void blockQuestHome() {
        try {
            Class<?> thread = Class.forName("android.app.ActivityThread");
            Object current = thread.getMethod("currentActivityThread").invoke(null);
            Instrumentation instrumentation = (Instrumentation) thread.getMethod("getInstrumentation").invoke(current);
            // The monitor made without a filter sees every start (onStartActivity).
            instrumentation.addMonitor(new Instrumentation.ActivityMonitor() {
                @Override public Instrumentation.ActivityResult onStartActivity(Intent intent) {
                    if (GameContext.questHome(intent))
                        return new Instrumentation.ActivityResult(Activity.RESULT_CANCELED, null);
                    if ((getApplicationInfoFlags() & android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0)
                        Log.i(TAG, "the game starts " + intent.toUri(0));
                    return null;
                }
            });
        } catch (ReflectiveOperationException | RuntimeException e) {
            Log.w(TAG, "the Quest home cannot be blocked", e);
        }
    }
}
