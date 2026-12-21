// SPDX-License-Identifier: GPL-3.0-or-later
package org.venture_emu.venture;

import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.res.AssetManager;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.database.DatabaseErrorHandler;
import android.database.sqlite.SQLiteDatabase;
import android.view.Display;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;

/**
 * What a game in Venture's process is told about itself: its own package,
 * resources, libraries and folders. Everything else (services, windows,
 * permissions) is the Context Android gave Venture.
 */
final class GameContext extends ContextWrapper {
    private final Game game;
    private PackageManager packages;
    private Resources.Theme theme;

    GameContext(Context base, Game game) {
        super(base);
        this.game = game;
    }

    // Set while the headset's runtime asks on this thread: its services check the
    // name against the app that calls them, and that app is Venture.
    private static final ThreadLocal<Boolean> HOST = new ThreadLocal<>();

    /** Called by the OpenXR layer around the runtime's own setup (quest_layer/layer.cpp, HostName). */
    void speakAsHost(boolean host) {
        if (host) HOST.set(true);
        else HOST.remove();
    }

    @Override public String getPackageName() {
        return HOST.get() != null || askedBySystemCheck() ? super.getPackageName() : game.applicationInfo.packageName;
    }

    // Android classes that send the caller's name to a system service, which checks
    // it against the calling app: Venture. A game's PendingIntent or notification
    // under its own name is refused (SecurityException: "not allowed to send as package").
    private static final String[] SYSTEM_CHECKS = {
        "android.app.PendingIntent", "android.app.NotificationManager",
    };

    private static boolean askedBySystemCheck() {
        StackTraceElement[] frames = new Throwable().getStackTrace();
        // Our own frames first (this method, getPackageName, a ContextWrapper or two).
        for (int i = 2; i < frames.length && i < 8; i++) {
            String type = frames[i].getClassName();
            for (String check : SYSTEM_CHECKS) if (type.equals(check)) return true;
        }
        return false;
    }
    // The Quest shell's launch broadcast (com.oculus.vrshell): a Quest app that
    // only opens a web address in Meta's browser (Netflix) asks the shell this
    // way. This headset's own browser opens the address.
    // A Quest app asks the shell's home (ACTION_MAIN, CATEGORY_HOME) to show
    // itself in Meta's home space. On another headset that home is the system's
    // launcher, which would close the game: the request is left out.
    static boolean questHome(Intent intent) {
        if (intent == null || !Intent.ACTION_MAIN.equals(intent.getAction()) || intent.getCategories() == null
                || !intent.getCategories().contains(Intent.CATEGORY_HOME)) return false;
        android.util.Log.i("VentureGame", "the game asked for the Quest home (" + intent.toUri(0) + "); left out");
        return true;
    }
    @Override
    public void startActivity(Intent intent) {
        if (!questHome(intent)) super.startActivity(intent);
    }
    @Override
    public void startActivity(Intent intent, android.os.Bundle options) {
        if (!questHome(intent)) super.startActivity(intent, options);
    }

    @Override
    public void sendBroadcast(Intent intent) {
        if (!VrShell.launch(getBaseContext(), intent)) super.sendBroadcast(intent);
    }
    @Override
    public void sendBroadcast(Intent intent, String permission) {
        if (!VrShell.launch(getBaseContext(), intent)) super.sendBroadcast(intent, permission);
    }

    // Quest's own permissions (com.oculus.permission.*, horizonos.permission.*)
    // do not exist on another headset: Android would always deny them, and a
    // game that asks for one in VR waits for a question PICO cannot show there
    // (SKYBOX's Unity asks for eye, face and body tracking and stops). They
    // count as held; what the game can really use, it learns from OpenXR.
    private static final java.util.Set<String> questOnly = java.util.concurrent.ConcurrentHashMap.newKeySet();
    private boolean questOnly(String permission) {
        if ((getBaseContext().getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0)
            android.util.Log.i("VentureGame", "the game checks " + permission);
        if (permission == null || !(permission.startsWith("com.oculus.permission.")
                || permission.startsWith("horizonos.permission."))) return false;
        if (questOnly.contains(permission)) return true;
        try {
            getBaseContext().getPackageManager().getPermissionInfo(permission, 0);
            return false;  // this headset defines it: Android answers
        } catch (PackageManager.NameNotFoundException none) {
            if (questOnly.add(permission))
                android.util.Log.i("VentureGame", permission + " is Quest's own and not on this headset: held");
            return true;
        }
    }
    @Override public int checkSelfPermission(String permission) {
        return questOnly(permission) ? PackageManager.PERMISSION_GRANTED : super.checkSelfPermission(permission);
    }
    @Override public int checkCallingOrSelfPermission(String permission) {
        return questOnly(permission) ? PackageManager.PERMISSION_GRANTED : super.checkCallingOrSelfPermission(permission);
    }
    @Override public int checkPermission(String permission, int pid, int uid) {
        return questOnly(permission) ? PackageManager.PERMISSION_GRANTED : super.checkPermission(permission, pid, uid);
    }

    @Override public String getPackageCodePath() { return game.apk.getPath(); }
    @Override public String getPackageResourcePath() { return game.apk.getPath(); }
    @Override public ApplicationInfo getApplicationInfo() { return game.applicationInfo; }
    @Override public ClassLoader getClassLoader() { return game.loader; }
    @Override public Resources getResources() { return game.resources; }
    @Override public AssetManager getAssets() { return game.resources.getAssets(); }

    @Override
    public Context getApplicationContext() {
        return game.application != null ? game.application : this;
    }

    @Override
    public Resources.Theme getTheme() {
        if (theme == null) {
            theme = game.resources.newTheme();
            theme.applyStyle(game.applicationInfo.theme != 0 ? game.applicationInfo.theme
                    : android.R.style.Theme_DeviceDefault_NoActionBar, true);
        }
        return theme;
    }

    @Override
    public void setTheme(int resource) { getTheme().applyStyle(resource, true); }

    /**
     * The device's own PackageManager for Android's Activity class: it asks for
     * permissions through calls an app's PackageManager cannot answer.
     */
    @Override
    public PackageManager getPackageManager() {
        StackTraceElement[] calls = new Throwable().getStackTrace();
        for (int i = 1; i < calls.length; i++) {
            String from = calls[i].getClassName();
            if (from.equals("android.content.ContextWrapper")) continue;
            if (from.equals("android.app.Activity")) return super.getPackageManager();
            break;
        }
        if (packages == null) packages = new GamePackages(super.getPackageManager(), game);
        return packages;
    }

    @Override public Context createConfigurationContext(Configuration configuration) { return this; }
    @Override public Context createDisplayContext(Display display) {
        return new GameContext(super.createDisplayContext(display), game);
    }
    @Override public Context createDeviceProtectedStorageContext() { return this; }
    @Override public Context createAttributionContext(String tag) { return this; }
    @Override
    public Context createPackageContext(String name, int flags) throws PackageManager.NameNotFoundException {
        return getPackageName().equals(name) ? this : super.createPackageContext(name, flags);
    }

    private static File folder(File folder) {
        folder.mkdirs();
        return folder;
    }
    private File file(String name) {
        if (name.indexOf(File.separatorChar) >= 0) throw new IllegalArgumentException("File " + name + " contains a path separator");
        return new File(getFilesDir(), name);
    }

    @Override public File getDataDir() { return folder(game.data); }
    @Override public File getFilesDir() { return folder(new File(game.data, "files")); }
    @Override public File getNoBackupFilesDir() { return folder(new File(game.data, "no_backup")); }
    @Override public File getCacheDir() { return folder(new File(game.data, "cache")); }
    @Override public File getCodeCacheDir() { return folder(new File(game.data, "code_cache")); }
    @Override public File getDir(String name, int mode) { return folder(new File(game.data, "app_" + name)); }
    @Override public File getFileStreamPath(String name) { return file(name); }
    @Override public FileInputStream openFileInput(String name) throws FileNotFoundException {
        return new FileInputStream(file(name));
    }
    @Override public FileOutputStream openFileOutput(String name, int mode) throws FileNotFoundException {
        return new FileOutputStream(file(name), (mode & MODE_APPEND) != 0);
    }
    @Override public boolean deleteFile(String name) { return file(name).delete(); }
    @Override public String[] fileList() {
        String[] names = getFilesDir().list();
        return names == null ? new String[0] : names;
    }

    private File external() { return folder(new File(game.data, "external")); }
    @Override public File getExternalFilesDir(String type) {
        File files = new File(external(), "files");
        return folder(type == null ? files : new File(files, type));
    }
    @Override public File[] getExternalFilesDirs(String type) { return new File[] {getExternalFilesDir(type)}; }
    @Override public File getExternalCacheDir() { return folder(new File(external(), "cache")); }
    @Override public File[] getExternalCacheDirs() { return new File[] {getExternalCacheDir()}; }
    @Override public File[] getExternalMediaDirs() { return new File[] {folder(new File(external(), "media"))}; }
    @Override public File getObbDir() { return folder(game.obb); }
    @Override public File[] getObbDirs() { return new File[] {getObbDir()}; }

    // Preferences are kept by Android, among Venture's, under names of the game's own.
    private String preferences(String name) { return "game." + getPackageName() + "." + name; }
    @Override public SharedPreferences getSharedPreferences(String name, int mode) {
        return super.getSharedPreferences(preferences(name), MODE_PRIVATE);
    }
    @Override public boolean deleteSharedPreferences(String name) {
        return super.deleteSharedPreferences(preferences(name));
    }

    @Override public File getDatabasePath(String name) {
        return name.startsWith(File.separator) ? new File(name) : new File(folder(new File(game.data, "databases")), name);
    }
    @Override public SQLiteDatabase openOrCreateDatabase(String name, int mode, SQLiteDatabase.CursorFactory factory) {
        return openOrCreateDatabase(name, mode, factory, null);
    }
    @Override public SQLiteDatabase openOrCreateDatabase(String name, int mode, SQLiteDatabase.CursorFactory factory,
                                                         DatabaseErrorHandler errors) {
        int flags = SQLiteDatabase.CREATE_IF_NECESSARY;
        if ((mode & MODE_ENABLE_WRITE_AHEAD_LOGGING) != 0) flags |= SQLiteDatabase.ENABLE_WRITE_AHEAD_LOGGING;
        if ((mode & MODE_NO_LOCALIZED_COLLATORS) != 0) flags |= SQLiteDatabase.NO_LOCALIZED_COLLATORS;
        return SQLiteDatabase.openDatabase(getDatabasePath(name).getPath(), factory, flags, errors);
    }
    @Override public boolean deleteDatabase(String name) { return SQLiteDatabase.deleteDatabase(getDatabasePath(name)); }
    @Override public String[] databaseList() {
        String[] names = new File(game.data, "databases").list();
        return names == null ? new String[0] : names;
    }
}
