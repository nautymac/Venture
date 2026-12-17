// SPDX-License-Identifier: GPL-3.0-or-later
package org.venture_emu.game;

import android.app.Activity;

/** Tells Venture's OpenXR layer the game's activity (quest_layer/layer.h, use_activity). */
public final class XrActivity {
    private XrActivity() {}

    /** False for a game that runs without the layer. */
    public static boolean use(Activity activity) {
        try {
            System.loadLibrary("venture_quest_layer");
            nativeUse(activity);
            Pad.listen(activity);
            return true;
        } catch (UnsatisfiedLinkError none) {
            return false;
        }
    }

    private static native void nativeUse(Activity activity);
}
