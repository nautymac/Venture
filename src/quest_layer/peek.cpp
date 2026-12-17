// SPDX-License-Identifier: GPL-3.0-or-later
#include "quest_layer/peek.h"

#include <jni.h>
#include <vulkan/vulkan.h>
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr_platform.h>

#include <algorithm>
#include <cstring>
#include <format>

#include "quest_layer/records.h"

namespace venture::quest_layer {
void peek(XrInstance instance, PFN_xrGetInstanceProcAddr next, const std::vector<std::byte>& vulkan, XrSwapchain chain,
          std::uint32_t width, std::uint32_t height, const char* name) {
  XrGraphicsBindingVulkanKHR vk{XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};
  if (vulkan.size() != sizeof(vk)) return;
  std::memcpy(&vk, vulkan.data(), sizeof(vk));
  PFN_xrVoidFunction proc{};
  if (XR_FAILED(next(instance, "xrEnumerateSwapchainImages", &proc)) || !proc) return;
  const auto enumerate = reinterpret_cast<PFN_xrEnumerateSwapchainImages>(proc);
  std::uint32_t count = 0;
  if (XR_FAILED(enumerate(chain, 0, &count, nullptr)) || !count) return;
  std::vector<XrSwapchainImageVulkanKHR> images(count, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR});
  if (XR_FAILED(enumerate(chain, count, &count, reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())))) return;
  VkQueue queue{};
  vkGetDeviceQueue(vk.device, vk.queueFamilyIndex, vk.queueIndex, &queue);
  const std::uint32_t w = std::min(width, 256u), h = std::min(height, 256u);
  const VkDeviceSize bytes = VkDeviceSize(w) * h * 4 * count;
  VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bc.size = bytes;
  bc.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  VkBuffer buffer{};
  VkDeviceMemory memory{};
  VkCommandPool pool{};
  VkFence fence{};
  void* mapped{};
  vkCreateBuffer(vk.device, &bc, nullptr, &buffer);
  VkMemoryRequirements need{};
  vkGetBufferMemoryRequirements(vk.device, buffer, &need);
  VkPhysicalDeviceMemoryProperties props{};
  vkGetPhysicalDeviceMemoryProperties(vk.physicalDevice, &props);
  VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ma.allocationSize = need.size;
  constexpr auto mask = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  while (ma.memoryTypeIndex < props.memoryTypeCount && !((need.memoryTypeBits & (1u << ma.memoryTypeIndex)) &&
                                                         (props.memoryTypes[ma.memoryTypeIndex].propertyFlags & mask) == mask))
    ++ma.memoryTypeIndex;
  vkAllocateMemory(vk.device, &ma, nullptr, &memory);
  vkBindBufferMemory(vk.device, buffer, memory, 0);
  vkMapMemory(vk.device, memory, 0, bytes, 0, &mapped);
  VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  cp.queueFamilyIndex = vk.queueFamilyIndex;
  vkCreateCommandPool(vk.device, &cp, nullptr, &pool);
  VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  ca.commandPool = pool;
  ca.commandBufferCount = 1;
  VkCommandBuffer commands{};
  vkAllocateCommandBuffers(vk.device, &ca, &commands);
  const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  vkBeginCommandBuffer(commands, &begin);
  for (std::uint32_t i = 0; i < count; ++i) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.image = images[i].image;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &barrier);
    VkBufferImageCopy region{};
    region.bufferOffset = VkDeviceSize(w) * h * 4 * i;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageOffset = {std::int32_t(width / 4 - w / 4), std::int32_t(height / 2 - h / 2), 0};
    region.imageExtent = {w, h, 1};
    vkCmdCopyImageToBuffer(commands, images[i].image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
    std::swap(barrier.oldLayout, barrier.newLayout);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &barrier);
  }
  vkEndCommandBuffer(commands);
  const VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  vkCreateFence(vk.device, &fc, nullptr, &fence);
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &commands;
  if (vkQueueSubmit(queue, 1, &submit, fence) == VK_SUCCESS &&
      vkWaitForFences(vk.device, 1, &fence, VK_TRUE, 1'000'000'000) == VK_SUCCESS && mapped) {
    std::string line = std::format("peek: {} {}x{}", name, width, height);
    const auto* pixel = static_cast<const std::uint8_t*>(mapped);
    for (std::uint32_t i = 0; i < count; ++i) {
      std::uint64_t sum[4]{};
      for (std::uint32_t p = 0; p < w * h; ++p, pixel += 4)
        for (int c = 0; c < 4; ++c) sum[c] += pixel[c];
      line += std::format(" [{}] {},{},{},{}", i, sum[0] / (w * h), sum[1] / (w * h), sum[2] / (w * h), sum[3] / (w * h));
    }
    records::write(line);
  }
  vkDestroyFence(vk.device, fence, nullptr);
  vkDestroyCommandPool(vk.device, pool, nullptr);
  vkDestroyBuffer(vk.device, buffer, nullptr);
  vkFreeMemory(vk.device, memory, nullptr);
}
}  // namespace venture::quest_layer
