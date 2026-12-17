// SPDX-License-Identifier: GPL-3.0-or-later
#include "quest_layer/parallel_eyes.h"

#include "xr/math.h"

#include <algorithm>
#include <cmath>

namespace venture::quest_layer {
namespace {
// Of the display's height, how far out to the sides the new view keeps all of it:
// the outermost corners lie behind the lens's round edge.
constexpr float kCorner = 0.6f;

XrFovf turned(const XrFovf& fov, const XrQuaternionf& by) {
  const float left = std::tan(fov.angleLeft), right = std::tan(fov.angleRight), up = std::tan(fov.angleUp),
              down = std::tan(fov.angleDown);
  const auto seen = [&](float x, float y) {
    const auto v = xr::rotate(by, {x, y, -1});
    const float depth = std::max(-v.z, 0.1f);
    return XrVector2f{v.x / depth, v.y / depth};
  };
  return {std::atan(std::min(seen(left, up * kCorner).x, seen(left, down * kCorner).x)),
          std::atan(std::max(seen(right, up * kCorner).x, seen(right, down * kCorner).x)),
          std::atan(std::max(seen(left * kCorner, up).y, seen(right * kCorner, up).y)),
          std::atan(std::min(seen(left * kCorner, down).y, seen(right * kCorner, down).y))};
}
}  // namespace

bool parallel_eyes(XrView (&views)[2]) {
  const auto& a = views[0].pose.orientation;
  const auto& b = views[1].pose.orientation;
  const float same = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
  // Half a degree apart is a calibration, not a design.
  if (!(std::abs(same) < std::cos(0.0044f))) return false;
  const float sign = same < 0 ? -1.f : 1.f;
  XrQuaternionf middle{a.x + sign * b.x, a.y + sign * b.y, a.z + sign * b.z, a.w + sign * b.w};
  const float size = std::sqrt(middle.x * middle.x + middle.y * middle.y + middle.z * middle.z + middle.w * middle.w);
  // Displays at right angles are something else than this.
  if (!(size > 1.8f)) return false;
  middle = {middle.x / size, middle.y / size, middle.z / size, middle.w / size};
  const XrQuaternionf back{-middle.x, -middle.y, -middle.z, middle.w};
  for (auto& view : views) {
    view.fov = turned(view.fov, xr::multiply(back, view.pose.orientation));
    view.pose.orientation = middle;
  }
  return true;
}
}  // namespace venture::quest_layer
