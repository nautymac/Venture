// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <jni.h>

struct ANativeWindow;

namespace venture::quest_layer {
// The window behind a Surface, one object for everyone in the process. The
// caller's to release; null when there is none.
ANativeWindow* window_of(JNIEnv* env, jobject surface);
void release_window(ANativeWindow* window);
// Has what is drawn into the window arrive upside down, until its next producer
// connects: that starts afresh.
void turn_window(ANativeWindow* window);
}  // namespace venture::quest_layer
