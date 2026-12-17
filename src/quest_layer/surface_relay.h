// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// An Android Surface swapchain for a runtime that shows none. PICO's runtime
// makes one and takes its pictures, but the layers that use it stay empty. The
// game's Surface is an image reader of Venture's instead, and each picture that
// arrives is copied on the GPU into an ordinary swapchain, whose handle the game
// uses in its layers. For sessions on Vulkan.
#include <jni.h>
#include <openxr/openxr.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace venture::quest_layer {
class SurfaceRelay {
 public:
  // The Vulkan binding in a session's create info, to keep for create(); empty without one.
  static std::vector<std::byte> binding(const XrSessionCreateInfo& info);
  // A swapchain and Surface of this size (xrCreateSwapchainAndroidSurfaceKHR), or null.
  static std::unique_ptr<SurfaceRelay> create(JNIEnv* env, XrInstance instance, PFN_xrGetInstanceProcAddr next,
                                              XrSession session, const std::vector<std::byte>& vulkan,
                                              std::uint32_t width, std::uint32_t height);
  ~SurfaceRelay();

  XrSwapchain swapchain() const;
  // A global reference, the game's to keep.
  jobject surface() const;
  // On the thread that ends the game's frames, which is the one that may use its
  // queue: copies the newest picture.
  void update();
  // Whether there has been a picture. Until then no layer may use the swapchain.
  bool shown() const;

 private:
  struct State;
  explicit SurfaceRelay(std::unique_ptr<State> state);
  std::unique_ptr<State> state_;
};
}  // namespace venture::quest_layer
