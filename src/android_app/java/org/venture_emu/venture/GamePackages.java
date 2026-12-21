// SPDX-License-Identifier: GPL-3.0-or-later
package org.venture_emu.venture;

import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.content.res.Resources;

/**
 * The PackageManager a game in Venture's process sees: the device's, except
 * that the game finds itself in it. Android does not know the game's package,
 * so questions about it are answered from its APK.
 */
final class GamePackages extends GamePackagesBase {
    private final Game game;

    GamePackages(PackageManager base, Game game) {
        super(base);
        this.game = game;
    }

    private boolean self(String name) { return game.applicationInfo.packageName.equals(name); }

    @Override
    public PackageInfo getPackageInfo(String name, int flags) throws NameNotFoundException {
        if (!self(name)) return base.getPackageInfo(name, flags);
        PackageInfo info = base.getPackageArchiveInfo(game.apk.getPath(), flags);
        if (info == null) throw new NameNotFoundException(name);
        if (info.applicationInfo != null) info.applicationInfo = game.locate(info.applicationInfo);
        if (info.requestedPermissions != null) {
            info.requestedPermissionsFlags = new int[info.requestedPermissions.length];
            for (int i = 0; i < info.requestedPermissions.length; i++)
                if (checkPermission(info.requestedPermissions[i], name) == PERMISSION_GRANTED)
                    info.requestedPermissionsFlags[i] = PackageInfo.REQUESTED_PERMISSION_GRANTED;
        }
        return info;
    }

    @Override
    public PackageInfo getPackageInfo(String name, PackageInfoFlags flags) throws NameNotFoundException {
        return self(name) ? getPackageInfo(name, (int) flags.getValue()) : base.getPackageInfo(name, flags);
    }

    @Override
    public ApplicationInfo getApplicationInfo(String name, int flags) throws NameNotFoundException {
        return self(name) ? new ApplicationInfo(game.applicationInfo) : base.getApplicationInfo(name, flags);
    }

    @Override
    public ApplicationInfo getApplicationInfo(String name, ApplicationInfoFlags flags) throws NameNotFoundException {
        return self(name) ? new ApplicationInfo(game.applicationInfo) : base.getApplicationInfo(name, flags);
    }

    @Override
    public ActivityInfo getActivityInfo(ComponentName component, int flags) throws NameNotFoundException {
        if (!self(component.getPackageName())) return base.getActivityInfo(component, flags);
        ActivityInfo info = game.activityInfo(component.getClassName());
        if (info == null) throw new NameNotFoundException(component.toString());
        return info;
    }

    @Override
    public ActivityInfo getActivityInfo(ComponentName component, ComponentInfoFlags flags)
            throws NameNotFoundException {
        return self(component.getPackageName()) ? getActivityInfo(component, 0) : base.getActivityInfo(component, flags);
    }

    // The game is not installed: its providers are known from its APK only.
    @Override
    public ProviderInfo getProviderInfo(ComponentName component, int flags) throws NameNotFoundException {
        if (!self(component.getPackageName())) return base.getProviderInfo(component, flags);
        ProviderInfo info = game.providerInfo(component.getClassName(), null);
        if (info == null) throw new NameNotFoundException(component.toString());
        return info;
    }

    @Override
    public ProviderInfo getProviderInfo(ComponentName component, ComponentInfoFlags flags)
            throws NameNotFoundException {
        return self(component.getPackageName()) ? getProviderInfo(component, 0) : base.getProviderInfo(component, flags);
    }

    @Override
    public ProviderInfo resolveContentProvider(String authority, int flags) {
        ProviderInfo info = game.providerInfo(null, authority);
        return info != null ? info : base.resolveContentProvider(authority, flags);
    }

    @Override
    public ProviderInfo resolveContentProvider(String authority, ComponentInfoFlags flags) {
        ProviderInfo info = game.providerInfo(null, authority);
        return info != null ? info : base.resolveContentProvider(authority, flags);
    }

    @Override
    public int checkPermission(String permission, String name) {
        return base.checkPermission(permission, self(name) ? GameHost.packageName() : name);
    }

    @Override
    public Intent getLaunchIntentForPackage(String name) {
        if (!self(name)) return base.getLaunchIntentForPackage(name);
        return new Intent(Intent.ACTION_MAIN).setComponent(new ComponentName(name, game.activity));
    }

    @Override
    public Resources getResourcesForApplication(String name) throws NameNotFoundException {
        return self(name) ? game.resources : base.getResourcesForApplication(name);
    }

    @Override
    public Resources getResourcesForApplication(ApplicationInfo info) throws NameNotFoundException {
        return self(info.packageName) ? game.resources : base.getResourcesForApplication(info);
    }

    @Override
    public CharSequence getApplicationLabel(ApplicationInfo info) {
        if (!self(info.packageName)) return base.getApplicationLabel(info);
        if (info.nonLocalizedLabel != null) return info.nonLocalizedLabel;
        return info.labelRes != 0 ? game.resources.getText(info.labelRes) : info.packageName;
    }

    @Override
    public int getPackageUid(String name, int flags) throws NameNotFoundException {
        return self(name) ? android.os.Process.myUid() : base.getPackageUid(name, flags);
    }

    @Override
    public String getInstallerPackageName(String name) {
        return self(name) ? GameHost.packageName() : base.getInstallerPackageName(name);
    }

    // Methods Android keeps out of the SDK, which GamePackagesBase therefore
    // cannot forward: PackageManager's own versions throw "Not implemented"
    // or are abstract. Android's permission request (Activity.requestPermissions,
    // also from a Fragment) asks the first; Android 16 then kills the game's
    // main thread (SKYBOX: Unity asks for a permission in VR and waits for good).
    private Object hidden(String name, Class<?>[] types, Object... args) {
        try {
            return PackageManager.class.getMethod(name, types).invoke(base, args);
        } catch (java.lang.reflect.InvocationTargetException e) {
            Throwable cause = e.getCause();
            if (cause instanceof RuntimeException) throw (RuntimeException) cause;
            if (cause instanceof Error) throw (Error) cause;
            throw new RuntimeException(cause);
        } catch (ReflectiveOperationException | RuntimeException e) {
            android.util.Log.w("VentureGame", "PackageManager." + name + " is out of reach", e);
            return null;
        }
    }

    // Android's permission screen: the system's, through the device's PackageManager.
    public String getPermissionControllerPackageName() {
        Object name = hidden("getPermissionControllerPackageName", new Class<?>[0]);
        if (name instanceof String) return (String) name;
        android.content.pm.ResolveInfo screen = base.resolveActivity(
                new Intent("android.content.pm.action.REQUEST_PERMISSIONS"), MATCH_SYSTEM_ONLY);
        return screen != null && screen.activityInfo != null ? screen.activityInfo.packageName
                : "com.android.permissioncontroller";
    }

    public boolean shouldShowRequestPermissionRationale(String permission) {
        Object show = hidden("shouldShowRequestPermissionRationale", new Class<?>[] {String.class}, permission);
        return show instanceof Boolean && (Boolean) show;
    }
}
