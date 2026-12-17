// SPDX-License-Identifier: GPL-3.0-or-later
#include "quest_layer/layer_fix.h"

#include <algorithm>
#include <cstring>
#include <format>

#include "quest_layer/records.h"

namespace venture::quest_layer {
namespace {
// The picture of a layer that shows one rather than the game's eyes.
const XrSwapchainSubImage* picture_of(const XrCompositionLayerBaseHeader& layer) {
  switch (layer.type) {
    case XR_TYPE_COMPOSITION_LAYER_QUAD: return &reinterpret_cast<const XrCompositionLayerQuad&>(layer).subImage;
    case XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR:
      return &reinterpret_cast<const XrCompositionLayerCylinderKHR&>(layer).subImage;
    case XR_TYPE_COMPOSITION_LAYER_EQUIRECT_KHR:
      return &reinterpret_cast<const XrCompositionLayerEquirectKHR&>(layer).subImage;
    case XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR:
      return &reinterpret_cast<const XrCompositionLayerEquirect2KHR&>(layer).subImage;
    default: return nullptr;
  }
}

std::string describe(const XrCompositionLayerBaseHeader& layer) {
  std::string text = std::format("{} flags {:#x}",
                                 layer.type == XR_TYPE_COMPOSITION_LAYER_PROJECTION ? "projection"
                                 : layer.type == XR_TYPE_COMPOSITION_LAYER_QUAD     ? "quad"
                                                                                    : std::to_string(int(layer.type)),
                                 std::uint64_t(layer.layerFlags));
  if (const auto* image = picture_of(layer))
    text += std::format(" picture {}x{}+{}+{}", image->imageRect.extent.width, image->imageRect.extent.height,
                        image->imageRect.offset.x, image->imageRect.offset.y);
  if (layer.type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
    const auto& quad = reinterpret_cast<const XrCompositionLayerQuad&>(layer);
    text += std::format(" eye {} size {:.2f}x{:.2f}", int(quad.eyeVisibility), quad.size.width, quad.size.height);
  }
  int depth = 0;
  for (auto* next = static_cast<const XrBaseInStructure*>(layer.next); next && depth < 8; next = next->next, ++depth)
    text += std::format(" +{}", int(next->type));
  return text;
}
}  // namespace

void LayerFix::record(const XrFrameEndInfo& info) {
  if (seen_.size() >= 16) return;
  std::string shape = std::to_string(int(info.environmentBlendMode));
  for (std::uint32_t i = 0; i < info.layerCount; ++i)
    if (const auto* layer = info.layers[i]) shape += std::format(",{}:{}", int(layer->type), std::uint64_t(layer->layerFlags));
  if (!seen_.insert(shape).second) return;
  std::string line = std::format("layers #{}: blend mode {}", seen_.size(), int(info.environmentBlendMode));
  for (std::uint32_t i = 0; i < info.layerCount; ++i)
    line += std::format("; [{}] {}", i, info.layers[i] ? describe(*info.layers[i]) : std::string("null"));
  records::write(line);
}

void LayerFix::picture(const XrSwapchainSubImage& image) {
  XrExtent2Di size;
  {
    std::lock_guard lock(mutex_);
    const auto found = sizes_.find(image.swapchain);
    if (found == sizes_.end()) return;
    size = found->second;
  }
  auto rect = image.imageRect;
  rect.offset.x = std::clamp(rect.offset.x, 0, size.width - 1);
  rect.offset.y = std::clamp(rect.offset.y, 0, size.height - 1);
  rect.extent.width = std::min(rect.extent.width, size.width - rect.offset.x);
  rect.extent.height = std::min(rect.extent.height, size.height - rect.offset.y);
  if (std::memcmp(&rect, &image.imageRect, sizeof(rect)) == 0) return;
  VENTURE_QUEST_RECORD_ONCE(std::format("layers: a picture of {}x{} was said to be {}x{}", size.width, size.height,
                                        image.imageRect.extent.width, image.imageRect.extent.height));
  auto* at = const_cast<XrRect2Di*>(&image.imageRect);
  changes_.push_back({at, *at});
  *at = rect;
}

void LayerFix::apply(const XrFrameEndInfo* info) {
  if (!info || !info->layerCount || !info->layers) return;
  record(*info);
  for (std::uint32_t i = 0; i < info->layerCount; ++i) {
    const auto* layer = info->layers[i];
    if (!layer) continue;
    if (layer->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
      const auto& eyes = reinterpret_cast<const XrCompositionLayerProjection&>(*layer);
      for (std::uint32_t eye = 0; eyes.views && eye < eyes.viewCount; ++eye) picture(eyes.views[eye].subImage);
    } else if (const auto* image = picture_of(*layer)) {
      picture(*image);
    }
  }
}

void LayerFix::undo() {
  for (auto it = changes_.rbegin(); it != changes_.rend(); ++it) *it->at = it->was;
  changes_.clear();
}

void LayerFix::size(XrSwapchain chain, std::uint32_t width, std::uint32_t height) {
  std::lock_guard lock(mutex_);
  if (width && height) sizes_[chain] = {std::int32_t(width), std::int32_t(height)};
}
void LayerFix::forget(XrSwapchain chain) {
  std::lock_guard lock(mutex_);
  sizes_.erase(chain);
}
}  // namespace venture::quest_layer
