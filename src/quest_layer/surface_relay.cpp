// SPDX-License-Identifier: GPL-3.0-or-later
#include "quest_layer/surface_relay.h"

#include <android/hardware_buffer.h>
#include <android/native_window_jni.h>
#include <media/NdkImageReader.h>
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr_platform.h>

#include <algorithm>
#include <cstring>
#include <format>
#include <mutex>
#include <type_traits>
#include <utility>
#include <vector>

#include "quest_layer/records.h"

namespace venture::quest_layer {
namespace {
// One copy under way, one picture waiting, one the reader hands over while it
// drops the last, and what the game draws into meanwhile.
constexpr int kImages = 5;
// A queue of buffers goes round; more than this many different ones means the
// game changed their size, and the old ones are let go.
constexpr std::size_t kImported = 12;
}  // namespace

struct SurfaceRelay::State {
  XrGraphicsBindingVulkanKHR vk{XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};
  VkQueue queue{};
  std::uint32_t width{}, height{};

  XrSwapchain chain{};
  std::vector<XrSwapchainImageVulkanKHR> images;
  PFN_xrDestroySwapchain destroy_chain{};
  PFN_xrAcquireSwapchainImage acquire{};
  PFN_xrWaitSwapchainImage wait{};
  PFN_xrReleaseSwapchainImage release{};
  bool shown = false, broken = false;

  AImageReader* reader{};
  jobject surface{};
  std::mutex mutex;
  AImage* waiting{};    // newest, not copied yet
  AImage* copying{};    // the game's thread only
  std::uint64_t arrived = 0, copied = 0;

  struct Imported {
    AHardwareBuffer* buffer{};
    VkImage image{};
    VkDeviceMemory memory{};
  };
  std::vector<Imported> imported;
  VkCommandPool pool{};
  VkCommandBuffer commands{};
  VkFence fence{};
  bool submitted = false;
  PFN_vkGetAndroidHardwareBufferPropertiesANDROID properties{};

  // The reader's thread. Waits there until the game's drawing is finished.
  static void received(void* context, AImageReader* from) {
    auto& self = *static_cast<State*>(context);
    AImage* image = nullptr;
    if (AImageReader_acquireLatestImage(from, &image) != AMEDIA_OK || !image) return;
    AImage* old;
    {
      std::lock_guard lock(self.mutex);
      old = std::exchange(self.waiting, image);
      ++self.arrived;
    }
    if (old) AImage_delete(old);
  }

  bool open_vulkan() {
    vkGetDeviceQueue(vk.device, vk.queueFamilyIndex, vk.queueIndex, &queue);
    properties = reinterpret_cast<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(
        vkGetDeviceProcAddr(vk.device, "vkGetAndroidHardwareBufferPropertiesANDROID"));
    if (!queue || !properties) return false;
    VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cp.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cp.queueFamilyIndex = vk.queueFamilyIndex;
    if (vkCreateCommandPool(vk.device, &cp, nullptr, &pool) != VK_SUCCESS) return false;
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool = pool;
    alloc.commandBufferCount = 1;
    const VkFenceCreateInfo f{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    return vkAllocateCommandBuffers(vk.device, &alloc, &commands) == VK_SUCCESS &&
           vkCreateFence(vk.device, &f, nullptr, &fence) == VK_SUCCESS;
  }

  void drop(Imported& one) {
    if (one.image) vkDestroyImage(vk.device, one.image, nullptr);
    if (one.memory) vkFreeMemory(vk.device, one.memory, nullptr);
    if (one.buffer) AHardwareBuffer_release(one.buffer);
    one = {};
  }

  VkImage import(AHardwareBuffer* buffer) {
    for (const auto& one : imported)
      if (one.buffer == buffer) return one.image;
    if (imported.size() >= kImported) {  // nothing is being copied here
      for (auto& one : imported) drop(one);
      imported.clear();
    }
    AHardwareBuffer_Desc desc{};
    AHardwareBuffer_describe(buffer, &desc);
    VkAndroidHardwareBufferPropertiesANDROID about{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID};
    if (desc.width < width || desc.height < height || properties(vk.device, buffer, &about) != VK_SUCCESS)
      return VK_NULL_HANDLE;
    Imported one;
    VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
    VkImageCreateInfo create{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &external};
    create.imageType = VK_IMAGE_TYPE_2D;
    create.format = VK_FORMAT_R8G8B8A8_UNORM;
    create.extent = {desc.width, desc.height, 1};
    create.mipLevels = create.arrayLayers = 1;
    create.samples = VK_SAMPLE_COUNT_1_BIT;
    create.tiling = VK_IMAGE_TILING_OPTIMAL;
    create.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (vkCreateImage(vk.device, &create, nullptr, &one.image) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
    dedicated.image = one.image;
    VkImportAndroidHardwareBufferInfoANDROID bring{VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID,
                                                   &dedicated, buffer};
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &bring};
    allocation.allocationSize = about.allocationSize;
    while (allocation.memoryTypeIndex < 31 && !(about.memoryTypeBits & (1u << allocation.memoryTypeIndex)))
      ++allocation.memoryTypeIndex;
    if (vkAllocateMemory(vk.device, &allocation, nullptr, &one.memory) != VK_SUCCESS ||
        vkBindImageMemory(vk.device, one.image, one.memory, 0) != VK_SUCCESS) {
      drop(one);
      return VK_NULL_HANDLE;
    }
    AHardwareBuffer_acquire(buffer);
    one.buffer = buffer;
    imported.push_back(one);
    return one.image;
  }

  bool copy(VkImage from, VkImage to) {
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                         VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    if (vkBeginCommandBuffer(commands, &begin) != VK_SUCCESS) return false;
    const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageMemoryBarrier barriers[2]{{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}, {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}};
    // The game's OpenGL wrote the picture.
    barriers[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barriers[0].oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    barriers[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barriers[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
    barriers[0].dstQueueFamilyIndex = vk.queueFamilyIndex;
    barriers[0].image = from;
    barriers[0].subresourceRange = all;
    barriers[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barriers[1].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barriers[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barriers[1].srcQueueFamilyIndex = barriers[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barriers[1].image = to;
    barriers[1].subresourceRange = all;
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                         nullptr, 2, barriers);
    VkImageCopy region{};
    region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.extent = {width, height, 1};
    vkCmdCopyImage(commands, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                   &region);
    std::swap(barriers[0].srcQueueFamilyIndex, barriers[0].dstQueueFamilyIndex);
    barriers[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barriers[0].dstAccessMask = 0;
    barriers[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barriers[0].newLayout = VK_IMAGE_LAYOUT_GENERAL;
    barriers[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barriers[1].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
    barriers[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barriers[1].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;  // what the runtime takes back
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
                         nullptr, 0, nullptr, 2, barriers);
    if (vkEndCommandBuffer(commands) != VK_SUCCESS) return false;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    if (vkResetFences(vk.device, 1, &fence) != VK_SUCCESS) return false;
    submitted = vkQueueSubmit(queue, 1, &submit, fence) == VK_SUCCESS;
    return submitted;
  }

  void fail(const char* why) {
    if (!std::exchange(broken, true)) records::write(std::string("surface relay: stopped, ") + why);
  }

  void update() {
    if (broken) return;
    if (submitted) {
      if (vkGetFenceStatus(vk.device, fence) != VK_SUCCESS) return;  // next frame
      submitted = false;
    }
    if (copying) AImage_delete(std::exchange(copying, nullptr));
    {
      std::lock_guard lock(mutex);
      copying = std::exchange(waiting, nullptr);
    }
    if (!copying) return;
    AHardwareBuffer* buffer = nullptr;
    if (AImage_getHardwareBuffer(copying, &buffer) != AMEDIA_OK || !buffer) return fail("a picture has no buffer");
    const auto from = import(buffer);
    if (!from) return fail("a picture cannot be used on the game's device");
    std::uint32_t index = 0;
    const XrSwapchainImageAcquireInfo take{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (XR_FAILED(acquire(chain, &take, &index))) return fail("no swapchain image");
    const XrSwapchainImageWaitInfo pending{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO, nullptr, XR_INFINITE_DURATION};
    if (XR_FAILED(wait(chain, &pending)) || index >= images.size()) return fail("the swapchain image is not ready");
    const bool drawn = copy(from, images[index].image);
    const XrSwapchainImageReleaseInfo give{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    if (XR_FAILED(release(chain, &give)) || !drawn) return fail("the copy failed");
    if (!std::exchange(shown, true)) records::write("surface relay: first picture shown");
    if (++copied == 300) {
      std::lock_guard lock(mutex);
      records::write(std::format("surface relay: 300 pictures shown of {} that arrived", arrived));
    }
  }

  ~State() {
    if (reader) AImageReader_setImageListener(reader, nullptr);
    if (submitted) vkWaitForFences(vk.device, 1, &fence, VK_TRUE, UINT64_MAX);
    for (auto& one : imported) drop(one);
    if (copying) AImage_delete(copying);
    if (waiting) AImage_delete(waiting);
    if (reader) AImageReader_delete(reader);
    if (fence) vkDestroyFence(vk.device, fence, nullptr);
    if (pool) vkDestroyCommandPool(vk.device, pool, nullptr);
    if (chain) destroy_chain(chain);
  }
};

std::vector<std::byte> SurfaceRelay::binding(const XrSessionCreateInfo& info) {
  for (auto* next = static_cast<const XrBaseInStructure*>(info.next); next; next = next->next)
    if (next->type == XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR) {
      const auto* bytes = reinterpret_cast<const std::byte*>(next);
      return {bytes, bytes + sizeof(XrGraphicsBindingVulkanKHR)};
    }
  return {};
}

std::unique_ptr<SurfaceRelay> SurfaceRelay::create(JNIEnv* env, XrInstance instance, PFN_xrGetInstanceProcAddr next,
                                                   XrSession session, const std::vector<std::byte>& vulkan,
                                                   std::uint32_t width, std::uint32_t height) {
  if (vulkan.size() != sizeof(XrGraphicsBindingVulkanKHR)) return nullptr;
  auto state = std::make_unique<State>();
  std::memcpy(&state->vk, vulkan.data(), vulkan.size());
  state->vk.next = nullptr;
  state->width = width;
  state->height = height;
  const auto refused = [](const char* why) {
    records::write(std::string("surface relay: not used, ") + why);
    return nullptr;
  };
  const auto resolve = [&](const char* name, auto& function) {
    PFN_xrVoidFunction proc{};
    if (XR_FAILED(next(instance, name, &proc)) || !proc) return false;
    function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(proc);
    return true;
  };
  PFN_xrCreateSwapchain create_chain{};
  PFN_xrEnumerateSwapchainImages enumerate{};
  if (!resolve("xrCreateSwapchain", create_chain) || !resolve("xrDestroySwapchain", state->destroy_chain) ||
      !resolve("xrEnumerateSwapchainImages", enumerate) || !resolve("xrAcquireSwapchainImage", state->acquire) ||
      !resolve("xrWaitSwapchainImage", state->wait) || !resolve("xrReleaseSwapchainImage", state->release))
    return refused("the runtime lacks a function");
  if (!state->open_vulkan()) return refused("the game's device cannot share pictures");
  XrSwapchainCreateInfo desc{XR_TYPE_SWAPCHAIN_CREATE_INFO};
  desc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT |
                    XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
  // What is drawn into a Surface is for a screen as it is: sRGB.
  desc.format = VK_FORMAT_R8G8B8A8_SRGB;
  desc.width = width;
  desc.height = height;
  desc.sampleCount = desc.faceCount = desc.arraySize = desc.mipCount = 1;
  if (XR_FAILED(create_chain(session, &desc, &state->chain))) {
    state->chain = XR_NULL_HANDLE;
    return refused("the runtime refuses a swapchain of this size");
  }
  std::uint32_t count = 0;
  if (XR_FAILED(enumerate(state->chain, 0, &count, nullptr)) || !count) return refused("the swapchain has no images");
  state->images.resize(count, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR});
  if (XR_FAILED(enumerate(state->chain, count, &count, reinterpret_cast<XrSwapchainImageBaseHeader*>(state->images.data()))))
    return refused("the swapchain's images are not given");
  ANativeWindow* window = nullptr;
  if (AImageReader_newWithUsage(int(width), int(height), AIMAGE_FORMAT_RGBA_8888,
                                AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, kImages, &state->reader) != AMEDIA_OK ||
      AImageReader_getWindow(state->reader, &window) != AMEDIA_OK)
    return refused("no image reader of this size");
  AImageReader_ImageListener listener{state.get(), &State::received};
  if (AImageReader_setImageListener(state->reader, &listener) != AMEDIA_OK) return refused("the reader reports nothing");
  const auto local = ANativeWindow_toSurface(env, window);
  if (!local) return refused("no Surface");
  state->surface = env->NewGlobalRef(local);
  env->DeleteLocalRef(local);
  records::write(std::format("surface relay: {}x{}, the game draws into Venture's reader", width, height));
  return std::unique_ptr<SurfaceRelay>(new SurfaceRelay(std::move(state)));
}
SurfaceRelay::SurfaceRelay(std::unique_ptr<State> state) : state_(std::move(state)) {}
SurfaceRelay::~SurfaceRelay() = default;
XrSwapchain SurfaceRelay::swapchain() const { return state_->chain; }
jobject SurfaceRelay::surface() const { return state_->surface; }
void SurfaceRelay::update() { state_->update(); }
bool SurfaceRelay::shown() const { return state_->shown; }
}  // namespace venture::quest_layer
