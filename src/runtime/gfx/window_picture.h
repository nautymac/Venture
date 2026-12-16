// Finished frames of GLES window surfaces as SharedImage pictures
// (gfx/shared_image.h): ANGLE runs on Venture's host device, so the default
// framebuffer is copied on the GPU into an exported image, top row first. The
// other direction is gfx/shared_texture.h. No pixels pass through system memory.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "gfx/angle.h"

namespace venture::gfx {
struct SharedImage;

// One window surface's copies. Used with the surface current, on its thread.
class WindowPictures {
 public:
  WindowPictures() = default;
  WindowPictures(const WindowPictures&) = delete;
  WindowPictures& operator=(const WindowPictures&) = delete;
  ~WindowPictures();
  // The read surface's back buffer, complete on the GPU, or null with `error`
  // set: the caller then reads the pixels back. Needs a GLES 3 context. GL
  // state is preserved, except that pending GL errors must be saved before.
  std::shared_ptr<const SharedImage> take(GLsizei width, GLsizei height, std::string* error);

 private:
  struct Export;
  bool prepare(GLsizei width, GLsizei height, std::string* error);
  void discard();
  std::shared_ptr<Export> free_export();
  // A texture ANGLE and Vulkan both address, with a framebuffer to blit into.
  EGLContext context_ = EGL_NO_CONTEXT;
  GLuint texture_ = 0, framebuffer_ = 0;
  EGLImageKHR image_ = EGL_NO_IMAGE_KHR;
  std::uintptr_t vulkan_image_ = 0;
  GLsizei width_ = 0, height_ = 0;
  std::vector<std::shared_ptr<Export>> exports_;
};

}  // namespace venture::gfx
