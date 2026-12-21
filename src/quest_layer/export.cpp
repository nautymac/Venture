// The layer library's exports: the loader's negotiation entry point, and the
// report the headset check and the tests read.
#include "quest_layer/layer.h"
#ifdef __ANDROID__
#include "quest_layer/hand_input.h"
#endif

#include <algorithm>
#include <cstring>
#include <string>

#ifdef __ANDROID__
#include <jni.h>
#endif

#if defined(_WIN32)
#define VENTURE_LAYER_EXPORT __declspec(dllexport)
#else
#define VENTURE_LAYER_EXPORT __attribute__((visibility("default")))
#endif

extern "C" VENTURE_LAYER_EXPORT XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(
    const XrNegotiateLoaderInfo* loader, const char* layer_name, XrNegotiateApiLayerRequest* request) {
  return venture::quest_layer::negotiate(loader, layer_name, request);
}

#ifdef __ANDROID__
// org.venture_emu.game.XrActivity: the game's activity, for instances the game
// creates without naming one.
extern "C" JNIEXPORT void JNICALL Java_org_venture_1emu_game_XrActivity_nativeUse(JNIEnv* env, jclass,
                                                                                jobject activity) {
  JavaVM* vm = nullptr;
  if (env->GetJavaVM(&vm) == JNI_OK) venture::quest_layer::use_activity(vm, env->NewGlobalRef(activity));
}
// Android reports per-input-device angular velocities in radians per second.
extern "C" JNIEXPORT void JNICALL Java_org_venture_1emu_game_Pad_nativeGyro(
    JNIEnv*, jclass, jint side, jlong time, jfloat x, jfloat y, jfloat z) {
  venture::quest_layer::joy_gyro(side, time, {x, y, z});
}

extern "C" JNIEXPORT void JNICALL Java_org_venture_1emu_game_Pad_nativePad(JNIEnv*, jclass, jboolean connected, jint sides, jint keys,
                                                                         jfloat left_x, jfloat left_y, jfloat right_x,
                                                                         jfloat right_y, jfloat left_trigger,
                                                                         jfloat right_trigger) {
  venture::quest_layer::set_pad({connected == JNI_TRUE, unsigned(sides), std::uint32_t(keys), {{{left_x, left_y}, {right_x, right_y}}},
                                 {{left_trigger, right_trigger}}});
}
#endif

// Writes the newest instance's report as "lowered=0|1;emulated=a,b;refresh_fallbacks=N"
// into buffer (NUL-terminated, truncated to size). Returns the full length.
extern "C" VENTURE_LAYER_EXPORT std::size_t ventureQuestLayerReport(char* buffer, std::size_t size) {
  const auto report = venture::quest_layer::report();
  const auto text = "lowered=" + std::string(report.lowered ? "1" : "0") + ";emulated=" + report.emulated +
                    ";refresh_fallbacks=" + std::to_string(report.refresh_fallbacks);
  if (buffer && size) {
    const auto n = std::min(size - 1, text.size());
    std::memcpy(buffer, text.data(), n);
    buffer[n] = 0;
  }
  return text.size();
}
