// SPDX-License-Identifier: GPL-3.0-or-later
// Apart from the rest of the layer: src/runtime, which that includes from, has
// an android/ folder of its own in the way of the NDK's.
#include "quest_layer/surface_turn.h"

#include <android/native_window.h>
#include <android/native_window_jni.h>

namespace venture::quest_layer {
ANativeWindow* window_of(JNIEnv* env, jobject surface) { return ANativeWindow_fromSurface(env, surface); }
void release_window(ANativeWindow* window) { ANativeWindow_release(window); }
void turn_window(ANativeWindow* window) {
  ANativeWindow_setBuffersTransform(window, ANATIVEWINDOW_TRANSFORM_MIRROR_VERTICAL);
}
}  // namespace venture::quest_layer
