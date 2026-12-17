// SPDX-License-Identifier: GPL-3.0-or-later
#include "quest_layer/layer_fix.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <format>

#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

#include "quest_layer/records.h"

namespace venture::quest_layer {
namespace {
// The one swapchain of a layer that shows a picture rather than the game's eyes.
XrSwapchain swapchain_of(const XrCompositionLayerBaseHeader& layer) {
  switch (layer.type) {
    case XR_TYPE_COMPOSITION_LAYER_QUAD: return reinterpret_cast<const XrCompositionLayerQuad&>(layer).subImage.swapchain;
    case XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR:
      return reinterpret_cast<const XrCompositionLayerCylinderKHR&>(layer).subImage.swapchain;
    case XR_TYPE_COMPOSITION_LAYER_EQUIRECT_KHR:
      return reinterpret_cast<const XrCompositionLayerEquirectKHR&>(layer).subImage.swapchain;
    case XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR:
      return reinterpret_cast<const XrCompositionLayerEquirect2KHR&>(layer).subImage.swapchain;
    default: return XR_NULL_HANDLE;
  }
}

std::string describe(const XrCompositionLayerBaseHeader& layer) {
  std::string text = std::format("type {} flags {:#x}", int(layer.type), std::uint64_t(layer.layerFlags));
  if (layer.type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
    const auto& quad = reinterpret_cast<const XrCompositionLayerQuad&>(layer);
    text = std::format("quad flags {:#x} eye {} index {} rot {:.3f},{:.3f},{:.3f},{:.3f} rect {}x{}+{}+{} size {:.2f}x{:.2f} z {:.2f}", std::uint64_t(layer.layerFlags),
                       int(quad.eyeVisibility), quad.subImage.imageArrayIndex, quad.pose.orientation.x, quad.pose.orientation.y, quad.pose.orientation.z, quad.pose.orientation.w, quad.subImage.imageRect.extent.width,
                       quad.subImage.imageRect.extent.height, quad.subImage.imageRect.offset.x,
                       quad.subImage.imageRect.offset.y, quad.size.width, quad.size.height, quad.pose.position.z);
  } else if (layer.type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
    text = std::format("projection flags {:#x}", std::uint64_t(layer.layerFlags));
  }
  int depth = 0;
  for (auto* next = static_cast<const XrBaseInStructure*>(layer.next); next && depth < 8; next = next->next, ++depth) {
    switch (int(next->type)) {
      case XR_TYPE_COMPOSITION_LAYER_IMAGE_LAYOUT_FB:
        text += std::format(" +layout {:#x}", std::uint64_t(reinterpret_cast<const XrCompositionLayerImageLayoutFB*>(next)->flags));
        break;
      case XR_TYPE_COMPOSITION_LAYER_ALPHA_BLEND_FB: {
        const auto* blend = reinterpret_cast<const XrCompositionLayerAlphaBlendFB*>(next);
        text += std::format(" +blend {}/{} {}/{}", int(blend->srcFactorColor), int(blend->dstFactorColor),
                            int(blend->srcFactorAlpha), int(blend->dstFactorAlpha));
        break;
      }
      case XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB:
        text += std::format(" +settings {:#x}", std::uint64_t(reinterpret_cast<const XrCompositionLayerSettingsFB*>(next)->layerFlags));
        break;
      case XR_TYPE_COMPOSITION_LAYER_DEPTH_TEST_FB: {
        const auto* test = reinterpret_cast<const XrCompositionLayerDepthTestFB*>(next);
        text += std::format(" +depth test write {} op {}", int(test->depthMask), int(test->compareOp));
        break;
      }
      case XR_TYPE_COMPOSITION_LAYER_COLOR_SCALE_BIAS_KHR: {
        const auto* scale = reinterpret_cast<const XrCompositionLayerColorScaleBiasKHR*>(next);
        text += std::format(" +scale {:.2f},{:.2f},{:.2f},{:.2f} bias {:.2f},{:.2f},{:.2f},{:.2f}", scale->colorScale.r,
                            scale->colorScale.g, scale->colorScale.b, scale->colorScale.a, scale->colorBias.r,
                            scale->colorBias.g, scale->colorBias.b, scale->colorBias.a);
        break;
      }
      default:
        text += std::format(" +{}", int(next->type));
    }
  }
  return text;
}
}  // namespace

void LayerFix::record(const XrFrameEndInfo& info) {
  std::string shape = std::format("{} blend {}", info.layerCount, int(info.environmentBlendMode));
  for (std::uint32_t i = 0; i < info.layerCount; ++i)
    if (const auto* layer = info.layers[i]) {
      shape += std::format(",{}:{:#x}", int(layer->type), std::uint64_t(layer->layerFlags));
      int depth = 0;
      for (auto* next = static_cast<const XrBaseInStructure*>(layer->next); next && depth < 8; next = next->next, ++depth)
        shape += std::format("+{}", int(next->type));
    }
  if (seen_.size() >= 24 || !seen_.insert(shape).second) return;
  std::string line = std::format("layers #{}: {} layers, blend mode {}", seen_.size(), info.layerCount, int(info.environmentBlendMode));
  for (std::uint32_t i = 0; i < info.layerCount; ++i)
    line += std::format("; [{}] {}", i, info.layers[i] ? describe(*info.layers[i]) : std::string("null"));
  records::write(line);
}

void LayerFix::unlink(const XrCompositionLayerBaseHeader& layer, XrStructureType type) {
  const void** at = const_cast<const void**>(&layer.next);
  for (int depth = 0; *at && depth < 16; ++depth) {
    auto* node = static_cast<const XrBaseInStructure*>(*at);
    if (node->type == type) {
      links_.push_back({at, *at});
      *at = node->next;
      continue;
    }
    at = const_cast<const void**>(reinterpret_cast<const void* const*>(&node->next));
  }
}
void LayerFix::flags(const XrCompositionLayerBaseHeader& layer, XrCompositionLayerFlags value) {
  if (layer.layerFlags == value) return;
  auto* at = const_cast<XrCompositionLayerFlags*>(&layer.layerFlags);
  flags_.push_back({at, *at});
  *at = value;
}

const XrFrameEndInfo* LayerFix::apply(const XrFrameEndInfo* info) {
  if (!info || !info->layerCount || !info->layers) return info;
#ifdef __ANDROID__
  if (frames_++ % 45 == 0) {
    char value[PROP_VALUE_MAX]{};
    const auto wanted = __system_property_get("debug.venture.layers", value) > 0
                            ? std::uint32_t(std::strtoul(value, nullptr, 0))
                            : standard_;
    if (wanted != changes_) records::write(std::format("layers: changes {:#x}", wanted));
    changes_ = wanted;
  }
#endif
  record(*info);
  {
    std::lock_guard lock(mutex_);
    if (!changes_ && external_.empty() && sizes_.empty()) return info;
  }
  const auto has = [&](Change change) { return (changes_ & change) != 0; };
  layers_.clear();
  const XrCompositionLayerBaseHeader* projection = nullptr;
  std::vector<const XrCompositionLayerBaseHeader*> last;
  for (std::uint32_t i = 0; i < info->layerCount; ++i) {
    const auto* layer = info->layers[i];
    if (!layer) {
      layers_.push_back(layer);
      continue;
    }
    const bool main = layer->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    if (main) {
      const auto& eyes = reinterpret_cast<const XrCompositionLayerProjection&>(*layer);
      for (std::uint32_t eye = 0; eyes.views && eye < eyes.viewCount; ++eye) fit(eyes.views[eye].subImage);
    } else if (layer->type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
      fit(reinterpret_cast<const XrCompositionLayerQuad&>(*layer).subImage);
    }
    if (main && has(kNoProjection)) continue;
    if (layer->type == XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB && has(kNoPassthrough)) continue;
    bool video = false;
    if (const auto chain = swapchain_of(*layer)) {
      std::lock_guard lock(mutex_);
      if (const auto found = external_.find(chain); found != external_.end()) {
        if (!found->second) continue;
        video = true;
      }
    }
    if (layer->type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
      const auto& quad = reinterpret_cast<const XrCompositionLayerQuad&>(*layer);
      if (has(video ? kNoVideo : kNoOthers)) continue;
      const auto look = [&](XrEyeVisibility eye) {
        auto* at = const_cast<XrEyeVisibility*>(&quad.eyeVisibility);
        eyes_.push_back({at, *at});
        *at = eye;
      };
      const bool panel = quad.eyeVisibility == XR_EYE_VISIBILITY_BOTH;
      if (!panel && has(kQuadsBoth)) look(XR_EYE_VISIBILITY_BOTH);
      if (has(kNoChromatic)) flags(*layer, layer->layerFlags & ~XR_COMPOSITION_LAYER_CORRECT_CHROMATIC_ABERRATION_BIT);
      if (panel && has(kPanelLeft)) look(XR_EYE_VISIBILITY_LEFT);
      if (panel && has(kPanelChromatic))
        flags(*layer, layer->layerFlags | XR_COMPOSITION_LAYER_CORRECT_CHROMATIC_ABERRATION_BIT);
      if (panel && has(kPanelFirst)) {
        layers_.insert(layers_.begin(), layer);
        continue;
      }
      if (video && has(kVideoBoth)) {
        if (quad.eyeVisibility == XR_EYE_VISIBILITY_RIGHT) continue;
        auto* at = const_cast<XrEyeVisibility*>(&quad.eyeVisibility);
        eyes_.push_back({at, *at});
        *at = XR_EYE_VISIBILITY_BOTH;
      }
    }
    if (video && has(kVideoPlain)) {
      flags(*layer, 0);
      const void** at = const_cast<const void**>(&layer->next);
      links_.push_back({at, *at});
      *at = nullptr;
    }
    if (has(kNoSettings)) unlink(*layer, XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB);
    if (has(kNoDepthTest)) unlink(*layer, XR_TYPE_COMPOSITION_LAYER_DEPTH_TEST_FB);
    if (has(kNoBlend)) unlink(*layer, XR_TYPE_COMPOSITION_LAYER_ALPHA_BLEND_FB);
    if (has(kNoColorScale)) unlink(*layer, XR_TYPE_COMPOSITION_LAYER_COLOR_SCALE_BIAS_KHR);
    if (has(kNoLayout)) unlink(*layer, XR_TYPE_COMPOSITION_LAYER_IMAGE_LAYOUT_FB);
    if (video && has(kVideoLast)) {
      last.push_back(layer);
      continue;
    }
    auto value = layer->layerFlags;
    if (main && has(kUnpremultiplied)) value |= XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
    if (has(kNoUnpremultiplied)) value &= ~XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
    if (!main && !projection && has(kQuadsOpaque) && layer->type == XR_TYPE_COMPOSITION_LAYER_QUAD)
      value &= ~(XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT | XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT);
    flags(*layer, value);
    if (main && !projection) projection = layer;
    if (main && has(kProjectionFirst)) {
      layers_.insert(layers_.begin(), layer);
      continue;
    }
    layers_.push_back(layer);
  }
  layers_.insert(layers_.end(), last.begin(), last.end());
  if (changes_ >> 21 & 31) {
    const XrCompositionLayerQuad *panel = nullptr, *other = nullptr, *first = nullptr;
    const auto quad = [](const XrCompositionLayerBaseHeader* layer) {
      return layer && layer->type == XR_TYPE_COMPOSITION_LAYER_QUAD ? reinterpret_cast<const XrCompositionLayerQuad*>(layer)
                                                                    : nullptr;
    };
    for (const auto* layer : layers_)
      if (const auto* one = quad(layer)) {
        (one->eyeVisibility == XR_EYE_VISIBILITY_BOTH ? panel : other) = one;
        if (!first && one->eyeVisibility != XR_EYE_VISIBILITY_BOTH) first = one;
      }
    if (panel && other) {
      made_.clear();
      made_.reserve(layers_.size());
      for (auto& layer : layers_) {
        const auto* one = quad(layer);
        if (!one) continue;
        auto copy = *one;
        if (one != panel && has(kPanelPicture)) copy.subImage = panel->subImage;
        if (one != panel && has(kPanelChain)) copy.subImage.swapchain = panel->subImage.swapchain;
        if (one == panel && has(kOthersPicture)) copy.subImage = first->subImage, copy.size = {0.8f, 0.45f}, copy.pose.position.y = -0.1f;
        if (one == panel && has(kPanelPlace)) copy.space = other->space, copy.pose = other->pose, copy.size = other->size;
        if (one != panel && has(kOthersPlace)) {
          copy.space = panel->space;
          copy.pose = panel->pose;
          copy.pose.position.y = -0.1f;
          copy.size = {0.8f, 0.45f};
        }
        made_.push_back(copy);
        layer = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&made_.back());
      }
    }
  }
  info_ = *info;
  info_.layerCount = std::uint32_t(layers_.size());
  info_.layers = layers_.data();
  return &info_;
}

void LayerFix::external(XrSwapchain chain, bool ready) {
  std::lock_guard lock(mutex_);
  external_[chain] = ready;
}
void LayerFix::forget(XrSwapchain chain) {
  std::lock_guard lock(mutex_);
  external_.erase(chain);
  sizes_.erase(chain);
}
void LayerFix::size(XrSwapchain chain, std::uint32_t width, std::uint32_t height) {
  std::lock_guard lock(mutex_);
  sizes_[chain] = {std::int32_t(width), std::int32_t(height)};
}

std::pair<std::uint32_t, std::uint32_t> LayerFix::size_of(XrSwapchain chain, const XrRect2Di& shown) {
  std::lock_guard lock(mutex_);
  const auto found = sizes_.find(chain);
  const auto size = found == sizes_.end() ? shown.extent : found->second;
  return {std::uint32_t(size.width), std::uint32_t(size.height)};
}

void LayerFix::fit(const XrSwapchainSubImage& image) {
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
  rects_.push_back({at, *at});
  *at = rect;
}

void LayerFix::undo() {
  for (auto it = links_.rbegin(); it != links_.rend(); ++it) *it->at = it->was;
  for (auto it = flags_.rbegin(); it != flags_.rend(); ++it) *it->at = it->was;
  for (auto it = eyes_.rbegin(); it != eyes_.rend(); ++it) *it->at = it->was;
  eyes_.clear();
  for (auto it = rects_.rbegin(); it != rects_.rend(); ++it) *it->at = it->was;
  rects_.clear();
  links_.clear();
  flags_.clear();
}
}  // namespace venture::quest_layer
