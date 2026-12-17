// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Records the average colour in the middle of swapchain images
// (debug.venture.peek=1), to tell a picture that never arrived from one the
// runtime does not show. Vulkan only, for looking into faults.
#include <openxr/openxr.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace venture::quest_layer {
void peek(XrInstance instance, PFN_xrGetInstanceProcAddr next, const std::vector<std::byte>& vulkan, XrSwapchain chain,
          std::uint32_t width, std::uint32_t height, const char* name);
}  // namespace venture::quest_layer
