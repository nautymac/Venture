// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The composition layers of a frame as PICO's compositor shows them right:
// small changes to what the game submits, made in place for the length of the
// runtime's xrEndFrame and undone after it. The property debug.venture.layers
// (a number, the Change bits below) replaces them while looking for a fault.
// Each new arrangement of layers is recorded (records.h).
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
  enum Change : std::uint32_t {
    kNoSettings = 1,        // without XrCompositionLayerSettingsFB (sharpening, super sampling)
    kNoDepthTest = 2,       // without XrCompositionLayerDepthTestFB
    kNoBlend = 4,           // without XrCompositionLayerAlphaBlendFB
    kNoColorScale = 8,      // without XrCompositionLayerColorScaleBiasKHR
    kNoLayout = 16,         // without XrCompositionLayerImageLayoutFB
    kNoProjection = 32,     // the projection layer left out
    kNoPassthrough = 64,    // the passthrough layers left out
    kQuadsOpaque = 128,     // the layers under the projection without source alpha
    kUnpremultiplied = 256, // the projection's alpha as unpremultiplied
    kProjectionFirst = 512, // the projection under the other layers
    kNoUnpremultiplied = 1024,  // no layer unpremultiplied
    // "Video" is a quad whose pictures come through an Android Surface.
    kNoVideo = 2048,        // the video left out
    kNoOthers = 4096,       // the other quads left out
    kVideoLast = 8192,      // the video over everything
    kVideoPlain = 16384,    // the video without flags and without a chain
    kVideoBoth = 32768,     // the left eye's video for both eyes
    kQuadsBoth = 1 << 16,   // every one-eye quad for both eyes
    kNoChromatic = 1 << 17, // no quad with chromatic aberration correction
    kPanelLeft = 1 << 18,   // quads for both eyes only for the left
    kPanelChromatic = 1 << 19,  // quads for both eyes with the correction
    kPanelFirst = 1 << 20,  // quads for both eyes under everything
    kPanelPicture = 1 << 21,  // the panel's picture in the one-eye quads
    kPanelPlace = 1 << 22,    // the panel where the first one-eye quad is
    kOthersPlace = 1 << 23,   // the one-eye quads in view space, in front
    kPanelChain = 1 << 24,    // only the panel's swapchain in the one-eye quads
    kOthersPicture = 1 << 25, // the first one-eye quad's picture in the panel
  };
  explicit LayerFix(std::uint32_t standard) : standard_(standard), changes_(standard) {}

  const XrFrameEndInfo* apply(const XrFrameEndInfo* info);
  void undo();
  // A swapchain the game fills through an Android Surface. Layers that use it are
  // left out until it is ready.
  void external(XrSwapchain chain, bool ready);
  void forget(XrSwapchain chain);
  // How large a swapchain's pictures are: PICO refuses a frame whose picture is
  // said to be larger, where a Quest shows it.
  void size(XrSwapchain chain, std::uint32_t width, std::uint32_t height);
  std::pair<std::uint32_t, std::uint32_t> size_of(XrSwapchain chain, const XrRect2Di& shown);

private:
  void record(const XrFrameEndInfo& info);
  void unlink(const XrCompositionLayerBaseHeader& layer, XrStructureType type);
  void flags(const XrCompositionLayerBaseHeader& layer, XrCompositionLayerFlags value);

  std::uint32_t standard_, changes_;
  std::uint32_t frames_ = 0;
  std::set<std::string> seen_;
  std::mutex mutex_;
  std::map<XrSwapchain, bool> external_;  // ready
  std::map<XrSwapchain, XrExtent2Di> sizes_;
  XrFrameEndInfo info_{};
  std::vector<const XrCompositionLayerBaseHeader*> layers_;
  struct Link {
    const void** at;
    const void* was;
  };
  std::vector<Link> links_;
  struct Flags {
    XrCompositionLayerFlags* at;
    XrCompositionLayerFlags was;
  };
  std::vector<Flags> flags_;
  struct Eye {
    XrEyeVisibility* at;
    XrEyeVisibility was;
  };
  std::vector<Eye> eyes_;
  struct Rect {
    XrRect2Di* at;
    XrRect2Di was;
  };
  std::vector<Rect> rects_;
  std::vector<XrCompositionLayerQuad> made_;
  void fit(const XrSwapchainSubImage& image);
};
}  // namespace venture::quest_layer
