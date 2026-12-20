package org.venture_emu.venture;

import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.util.Log;

/**
 * The Quest shell's launch broadcast, com.oculus.vrshell.intent.action.LAUNCH:
 * "intent_data" names what to open, systemux://browser for Meta's browser with
 * the address in "uri". The browser request opens the address in this
 * headset's browser; other shell requests are left to Android (nobody hears them).
 */
final class VrShell {
    static final String LAUNCH = "com.oculus.vrshell.intent.action.LAUNCH";
    private static final String TAG = "VentureGame";

    private VrShell() {}

    /** Whether the broadcast was the shell's and was handled here. */
    static boolean launch(Context context, Intent intent) {
        if (intent == null || !LAUNCH.equals(intent.getAction())) return false;
        String target = text(intent, "intent_data");
        String address = text(intent, "uri");
        if (target == null || !target.startsWith("systemux://browser") || address == null
                || !(address.startsWith("https://") || address.startsWith("http://"))) {
            Log.i(TAG, "Quest shell request left alone: " + target);
            return false;
        }
        try {
            context.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(address))
                    .addCategory(Intent.CATEGORY_BROWSABLE)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            Log.i(TAG, "Quest shell asked Meta's browser for " + address + "; opened in this headset's browser");
        } catch (ActivityNotFoundException e) {
            Log.w(TAG, "no browser for " + address, e);
        }
        return true;
    }

    private static String text(Intent intent, String key) {
        Object value = intent.getExtras() != null ? intent.getExtras().get(key) : null;
        return value == null ? null : value.toString();
    }
}
