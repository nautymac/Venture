#include "gfx/window_picture.h"

#include <atomic>
#include <mutex>
#include <stdexcept>

#include "gfx/gpu_device.h"
#include "gfx/shared_image.h"
#include "gfx/shared_texture.h"
#include "gfx/xr_images.h"
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <vulkan/vulkan_win32.h>
#else
#include <unistd.h>
#endif

namespace venture::gfx {
namespace {
using ExportImage = EGLBoolean (*)(EGLDisplay, EGLImageKHR, void*, void*);
using TransferTextures = void (*)(GLuint, const GLuint*, GLenum*);
using AcquireTextures = void (*)(GLuint, const GLuint*, const GLenum*);
#ifdef _WIN32
constexpr auto export_handle_type = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
#else
constexpr auto export_handle_type = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
#endif
// One stays with the window's latest frame and one may be in the consumer's
// copy; with all taken, that frame goes through system memory.
constexpr std::size_t max_exports = 4;

PFN_vkVoidFunction device_proc(const char* name) {
  auto& gpu = gpu_device();
  static const auto get = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
      gpu.get_instance_proc_addr(gpu.instance, "vkGetDeviceProcAddr"));
  return get ? get(gpu.device, name) : nullptr;
}
template <class T> T vk(const char* name) { return reinterpret_cast<T>(device_proc(name)); }
bool failed(std::string* error, const char* what, VkResult result) {
  if (error) *error = std::string(what) + " failed: VkResult=" + std::to_string(int(result));
  return false;
}
}  // namespace

// Held by the pool, and by each frame made from it until its consumer is done.
struct WindowPictures::Export {
  VkImage image = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  VkCommandPool pool = VK_NULL_HANDLE;
  VkCommandBuffer command = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  SharedImage shared;
  std::shared_ptr<const void> allocation = std::make_shared<int>(0);  // shared.allocation expires with it

  Export() = default;
  Export(const Export&) = delete;
  ~Export() {
    allocation.reset();
#ifdef _WIN32
    if (shared.handle != -1 && shared.handle) CloseHandle(reinterpret_cast<HANDLE>(shared.handle));
#else
    if (shared.handle >= 0) ::close(int(shared.handle));
#endif
    auto device = gpu_device().device;
    if (fence) vk<PFN_vkDestroyFence>("vkDestroyFence")(device, fence, nullptr);
    if (pool) vk<PFN_vkDestroyCommandPool>("vkDestroyCommandPool")(device, pool, nullptr);
    if (image) vk<PFN_vkDestroyImage>("vkDestroyImage")(device, image, nullptr);
    if (memory) vk<PFN_vkFreeMemory>("vkFreeMemory")(device, memory, nullptr);
  }
  bool create(std::uint32_t width, std::uint32_t height, const HostGpu& host) {
    auto& gpu = gpu_device();
    VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, nullptr,
                                             VkExternalMemoryHandleTypeFlags(export_handle_type)};
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &external};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = VK_FORMAT_R8G8B8A8_UNORM;
    info.extent = {width, height, 1};
    info.mipLevels = info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vk<PFN_vkCreateImage>("vkCreateImage")(gpu.device, &info, nullptr, &image) != VK_SUCCESS) return false;
    VkMemoryRequirements requirements{};
    vk<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(gpu.device, image, &requirements);
    VkPhysicalDeviceMemoryProperties properties{};
    reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
        gpu.get_instance_proc_addr(gpu.instance, "vkGetPhysicalDeviceMemoryProperties"))(gpu.physical_device,
                                                                                         &properties);
    std::uint32_t type = 0;
    while (type < properties.memoryTypeCount &&
           !((requirements.memoryTypeBits & (1u << type)) &&
             (properties.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)))
      ++type;
    if (type == properties.memoryTypeCount) return false;
    VkExportMemoryAllocateInfo exported{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, nullptr,
                                        VkExternalMemoryHandleTypeFlags(export_handle_type)};
    VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, &exported, image,
                                            VK_NULL_HANDLE};
    VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &dedicated, requirements.size, type};
    if (vk<PFN_vkAllocateMemory>("vkAllocateMemory")(gpu.device, &allocate, nullptr, &memory) != VK_SUCCESS ||
        vk<PFN_vkBindImageMemory>("vkBindImageMemory")(gpu.device, image, memory, 0) != VK_SUCCESS)
      return false;
#ifdef _WIN32
    auto get_handle = vk<PFN_vkGetMemoryWin32HandleKHR>("vkGetMemoryWin32HandleKHR");
    VkMemoryGetWin32HandleInfoKHR get{VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR, nullptr, memory,
                                      export_handle_type};
    HANDLE handle{};
    if (!get_handle || get_handle(gpu.device, &get, &handle) != VK_SUCCESS || !handle) return false;
    shared.handle = reinterpret_cast<std::intptr_t>(handle);
#else
    auto get_fd = vk<PFN_vkGetMemoryFdKHR>("vkGetMemoryFdKHR");
    VkMemoryGetFdInfoKHR get{VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR, nullptr, memory, export_handle_type};
    int fd = -1;
    if (!get_fd || get_fd(gpu.device, &get, &fd) != VK_SUCCESS || fd < 0) return false;
    shared.handle = fd;
#endif
    VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_info.queueFamilyIndex = gpu.queue_family;
    if (vk<PFN_vkCreateCommandPool>("vkCreateCommandPool")(gpu.device, &pool_info, nullptr, &pool) != VK_SUCCESS)
      return false;
    VkCommandBufferAllocateInfo command_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool,
                                             VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    if (vk<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")(gpu.device, &command_info, &command) !=
        VK_SUCCESS)
      return false;
    VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (vk<PFN_vkCreateFence>("vkCreateFence")(gpu.device, &fence_info, nullptr, &fence) != VK_SUCCESS) return false;
    shared.id = next_shared_image_id.fetch_add(1);
    shared.width = width;
    shared.height = height;
    shared.format = info.format;
    shared.usage = info.usage;
    shared.handle_type = export_handle_type;
    shared.allocation_size = requirements.size;
    shared.memory_type = type;
    shared.device_uuid = host.device_uuid;
    shared.driver_uuid = host.driver_uuid;
    shared.allocation = allocation;
    return true;
  }
  // Copies `source`, whose layout goes from `from` to `to`, and hands the
  // export over in GENERAL, released to VK_QUEUE_FAMILY_EXTERNAL. Waits for the GPU.
  bool copy(VkImage source, VkImageLayout from, VkImageLayout to, std::string* error) {
    auto& gpu = gpu_device();
    auto result = vk<PFN_vkResetCommandBuffer>("vkResetCommandBuffer")(command, 0);
    if (result != VK_SUCCESS) return failed(error, "vkResetCommandBuffer", result);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    result = vk<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(command, &begin);
    if (result != VK_SUCCESS) return failed(error, "vkBeginCommandBuffer", result);
    auto barrier = vk<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    VkImageMemoryBarrier barriers[2]{{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER},
                                     {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}};
    for (auto& b : barriers) {
      b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    }
    barriers[0].srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    barriers[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barriers[0].oldLayout = from;
    barriers[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barriers[0].image = source;
    barriers[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barriers[1].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;  // overwritten whole
    barriers[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barriers[1].image = image;
    barrier(command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2,
            barriers);
    VkImageCopy region{};
    region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.extent = {shared.width, shared.height, 1};
    vk<PFN_vkCmdCopyImage>("vkCmdCopyImage")(command, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
                                             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    barriers[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barriers[0].dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    barriers[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barriers[0].newLayout = to;
    barriers[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barriers[1].dstAccessMask = 0;
    barriers[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barriers[1].newLayout = VK_IMAGE_LAYOUT_GENERAL;
    barriers[1].srcQueueFamilyIndex = gpu.queue_family;
    barriers[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
    barrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 2,
            barriers);
    result = vk<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(command);
    if (result != VK_SUCCESS) return failed(error, "vkEndCommandBuffer", result);
    result = vk<PFN_vkResetFences>("vkResetFences")(gpu.device, 1, &fence);
    if (result != VK_SUCCESS) return failed(error, "vkResetFences", result);
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &command;
    {
      // ANGLE submits to this queue too (gfx/gpu_device.h).
      std::lock_guard queue(gpu.queue_lock);
      if (!lock_angle_queue()) {
        if (error) *error = "ANGLE queue lock unavailable";
        return false;
      }
      result = vk<PFN_vkQueueSubmit>("vkQueueSubmit")(gpu.queue, 1, &submit, fence);
      unlock_angle_queue();
    }
    if (result != VK_SUCCESS) return failed(error, "vkQueueSubmit", result);
    result = vk<PFN_vkWaitForFences>("vkWaitForFences")(gpu.device, 1, &fence, VK_TRUE, UINT64_MAX);
    return result == VK_SUCCESS || failed(error, "vkWaitForFences", result);
  }
};

WindowPictures::~WindowPictures() {
  // The texture and framebuffer go with their context, which need not be current here.
  if (image_ != EGL_NO_IMAGE_KHR)
    angle_function<PFNEGLDESTROYIMAGEKHRPROC, "eglDestroyImageKHR">()(angle_display(), image_);
}
// In the context that made them, or after it is gone.
void WindowPictures::discard() {
  if (image_ != EGL_NO_IMAGE_KHR)
    angle_function<PFNEGLDESTROYIMAGEKHRPROC, "eglDestroyImageKHR">()(angle_display(), image_);
  if (context_ != EGL_NO_CONTEXT &&
      context_ == angle_function<PFNEGLGETCURRENTCONTEXTPROC, "eglGetCurrentContext">()()) {
    if (framebuffer_) angle_function<PFNGLDELETEFRAMEBUFFERSPROC, "glDeleteFramebuffers">()(1, &framebuffer_);
    if (texture_) angle_function<PFNGLDELETETEXTURESPROC, "glDeleteTextures">()(1, &texture_);
  }
  image_ = EGL_NO_IMAGE_KHR;
  context_ = EGL_NO_CONTEXT;
  texture_ = framebuffer_ = 0;
  vulkan_image_ = 0;
  width_ = height_ = 0;
}
bool WindowPictures::prepare(GLsizei width, GLsizei height, std::string* error) {
  const auto context = angle_function<PFNEGLGETCURRENTCONTEXTPROC, "eglGetCurrentContext">()();
  if (context_ == context && context != EGL_NO_CONTEXT && width_ == width && height_ == height) return true;
  discard();
  exports_.clear();  // frames still in use keep theirs
  if (context == EGL_NO_CONTEXT) {
    if (error) *error = "no current GL context";
    return false;
  }
  context_ = context;
  auto get = angle_function<PFNGLGETINTEGERVPROC, "glGetIntegerv">();
  auto bind_texture = angle_function<PFNGLBINDTEXTUREPROC, "glBindTexture">();
  auto bind_framebuffer = angle_function<PFNGLBINDFRAMEBUFFERPROC, "glBindFramebuffer">();
  GLint texture = 0, framebuffer = 0;
  get(GL_TEXTURE_BINDING_2D, &texture);
  get(GL_DRAW_FRAMEBUFFER_BINDING, &framebuffer);
  angle_function<PFNGLGENTEXTURESPROC, "glGenTextures">()(1, &texture_);
  bind_texture(GL_TEXTURE_2D, texture_);
  angle_function<PFNGLTEXSTORAGE2DPROC, "glTexStorage2D">()(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
  bind_texture(GL_TEXTURE_2D, GLuint(texture));
  angle_function<PFNGLGENFRAMEBUFFERSPROC, "glGenFramebuffers">()(1, &framebuffer_);
  bind_framebuffer(GL_DRAW_FRAMEBUFFER, framebuffer_);
  angle_function<PFNGLFRAMEBUFFERTEXTURE2DPROC, "glFramebufferTexture2D">()(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                                                           GL_TEXTURE_2D, texture_, 0);
  const bool complete = angle_function<PFNGLCHECKFRAMEBUFFERSTATUSPROC, "glCheckFramebufferStatus">()(
                            GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  bind_framebuffer(GL_DRAW_FRAMEBUFFER, GLuint(framebuffer));
  const EGLint attributes[]{EGL_GL_TEXTURE_LEVEL_KHR, 0, EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
  if (complete)
    image_ = angle_function<PFNEGLCREATEIMAGEKHRPROC, "eglCreateImageKHR">()(
        angle_display(), context, EGL_GL_TEXTURE_2D_KHR, reinterpret_cast<EGLClientBuffer>(std::uintptr_t(texture_)),
        attributes);
  VkImage target = VK_NULL_HANDLE;
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  if (image_ == EGL_NO_IMAGE_KHR ||
      !angle_function<ExportImage, "eglExportVkImageANGLE">()(angle_display(), image_, &target, &info) || !target ||
      info.format != VK_FORMAT_R8G8B8A8_UNORM || info.extent.width != std::uint32_t(width) ||
      info.extent.height != std::uint32_t(height) || !(info.usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) {
    discard();
    if (error) *error = "ANGLE texture export is incompatible";
    return false;
  }
  vulkan_image_ = reinterpret_cast<std::uintptr_t>(target);
  width_ = width;
  height_ = height;
  return true;
}
std::shared_ptr<WindowPictures::Export> WindowPictures::free_export() {
  for (auto& e : exports_)
    if (e.use_count() == 1) {
      std::atomic_thread_fence(std::memory_order_acquire);  // after the consumer's last use
      return e;
    }
  const auto host = host_gpu();
  if (exports_.size() >= max_exports || !host) return nullptr;
  auto made = std::make_shared<Export>();
  if (!made->create(std::uint32_t(width_), std::uint32_t(height_), *host)) return nullptr;
  exports_.push_back(made);
  return made;
}
std::shared_ptr<const SharedImage> WindowPictures::take(GLsizei width, GLsizei height, std::string* error) {
  if (!gl_imports_shared_images() || !angle_proc("glBlitFramebuffer")) {
    if (error) *error = "ANGLE does not share the host device";
    return nullptr;
  }
  if (!prepare(width, height, error)) return nullptr;
  auto target = free_export();
  if (!target) {
    if (error) *error = "no free exported image";
    return nullptr;
  }
  auto get = angle_function<PFNGLGETINTEGERVPROC, "glGetIntegerv">();
  auto bind = angle_function<PFNGLBINDFRAMEBUFFERPROC, "glBindFramebuffer">();
  auto read_buffer = angle_function<PFNGLREADBUFFERPROC, "glReadBuffer">();
  auto scissor_enabled = angle_function<PFNGLISENABLEDPROC, "glIsEnabled">()(GL_SCISSOR_TEST);
  GLint draw = 0, read = 0, buffer = 0, samples = 0, encoding = GL_LINEAR;
  get(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
  get(GL_READ_FRAMEBUFFER_BINDING, &read);
  bind(GL_READ_FRAMEBUFFER, 0);
  bind(GL_DRAW_FRAMEBUFFER, 0);
  get(GL_READ_BUFFER, &buffer);
  get(GL_SAMPLES, &samples);
  angle_function<PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVPROC, "glGetFramebufferAttachmentParameteriv">()(
      GL_READ_FRAMEBUFFER, GL_BACK, GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING, &encoding);
  // A multisampled blit cannot mirror, and an sRGB one would decode the bytes.
  const bool plain = samples == 0 && encoding == GL_LINEAR;
  if (plain) {
    read_buffer(GL_BACK);
    bind(GL_DRAW_FRAMEBUFFER, framebuffer_);
    if (scissor_enabled) angle_function<PFNGLDISABLEPROC, "glDisable">()(GL_SCISSOR_TEST);
    // GL's first row is the bottom one; Android's buffers start at the top.
    angle_function<PFNGLBLITFRAMEBUFFERPROC, "glBlitFramebuffer">()(0, 0, width, height, 0, height, width, 0,
                                                                   GL_COLOR_BUFFER_BIT, GL_NEAREST);
    if (scissor_enabled) angle_function<PFNGLENABLEPROC, "glEnable">()(GL_SCISSOR_TEST);
    read_buffer(GLenum(buffer));
  }
  bind(GL_READ_FRAMEBUFFER, GLuint(read));
  bind(GL_DRAW_FRAMEBUFFER, GLuint(draw));
  auto get_error = angle_function<PFNGLGETERRORPROC, "glGetError">();
  if (const auto gl = get_error(); !plain || gl != GL_NO_ERROR) {
    while (get_error() != GL_NO_ERROR) {}
    if (error) *error = plain ? "blit failed: GL error " + std::to_string(gl) : "multisampled or sRGB surface";
    return nullptr;
  }
  // Vulkan owns the texture between release and acquire (ANGLE_vulkan_image).
  GLenum released = GL_NONE;
  angle_function<TransferTextures, "glReleaseTexturesANGLE">()(1, &texture_, &released);
  bool copied = false;
  GLenum layout = released;
  try {
    const auto from = xr_released_layout(released);
    copied = target->copy(reinterpret_cast<VkImage>(vulkan_image_), from, from, error);
  } catch (const std::exception& e) {
    if (error) *error = e.what();
  }
  angle_function<AcquireTextures, "glAcquireTexturesANGLE">()(1, &texture_, &layout);
  if (!copied) {
    discard();  // its contents and layout are unknown now
    return nullptr;
  }
  return {target, &target->shared};
}

}  // namespace venture::gfx
