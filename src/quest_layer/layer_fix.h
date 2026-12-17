// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The composition layers of a frame as PICO's compositor shows them right:
// small changes to what the game submits, made in place for the length of the
// runtime's xrEndFrame and undone after it. The property debug.venture.layers
// (a number, the Change bits below) replaces them while looking for a fault.
// Each new arrangement of layers is recorded (records.h).
#include <openxr/openxr.h>

#include <cstdint>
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
  };
  explicit LayerFix(std::uint32_t standard) : standard_(standard), changes_(standard) {}

  const XrFrameEndInfo* apply(const XrFrameEndInfo* info);
  void undo();

private:
  void record(const XrFrameEndInfo& info);
  void unlink(const XrCompositionLayerBaseHeader& layer, XrStructureType type);
  void flags(const XrCompositionLayerBaseHeader& layer, XrCompositionLayerFlags value);

  std::uint32_t standard_, changes_;
  std::uint32_t frames_ = 0;
  std::set<std::string> seen_;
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
};
}  // namespace venture::quest_layer
