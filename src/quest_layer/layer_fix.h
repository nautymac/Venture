// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// A game's composition layers as PICO's compositor needs them. The changes are
// made in the game's own structures for the length of the runtime's xrEndFrame
// and undone after it. Each new arrangement of layers is recorded (records.h).
#include <openxr/openxr.h>

#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace venture::quest_layer {
class LayerFix {
public:
  void apply(const XrFrameEndInfo* info);
  void undo();

  // How large a swapchain's pictures are: PICO refuses a frame whose picture is
  // said to be larger, where a Quest shows it, and shows no other afterwards.
  void size(XrSwapchain chain, std::uint32_t width, std::uint32_t height);
  void forget(XrSwapchain chain);

private:
  void record(const XrFrameEndInfo& info);
  // `fov`: what an eye's picture covers, cut as the picture is.
  void picture(const XrSwapchainSubImage& image, const XrFovf* fov = nullptr);

  std::mutex mutex_;
  std::map<XrSwapchain, XrExtent2Di> sizes_;
  std::set<std::string> seen_;
  struct Change {
    XrRect2Di* at;
    XrRect2Di was;
  };
  std::vector<Change> changes_;
  struct FovChange {
    XrFovf* at;
    XrFovf was;
  };
  std::vector<FovChange> fov_changes_;
};
}  // namespace venture::quest_layer
