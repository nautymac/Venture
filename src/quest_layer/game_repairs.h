// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <jni.h>

// What some games do that a Quest forgives and another headset does not, put
// right in the game's own process. Their files stay as they are.
namespace venture::quest_layer {
// A thread that Java code runs on is not detached from the VM: Meta's Unity
// plugin detaches Unity's main thread when the game is paused, which ends the
// whole process here.
void keep_java_threads(JavaVM* vm);
// Photon's player library takes a reference to each picture of its video and
// never gives one back. A Quest draws them into the same few buffers; PICO's
// hardware canvas allocates every picture anew, 2 MB each, until the headset is
// out of memory a minute and a half later. Its oldest references are given back.
// Cheap to call often: it looks only when a library was loaded since. True when
// a library was put right by this call.
bool release_kept_pictures();
}  // namespace venture::quest_layer
