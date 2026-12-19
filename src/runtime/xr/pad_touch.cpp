// SPDX-License-Identifier: GPL-3.0-or-later
#include "xr/pad_touch.h"

#include "xr/math.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace venture::xr::pad_touch {
namespace {
using gamepads::Button;
constexpr float kStickRest = 0.15f, kStickUsed = 0.3f, kTriggerUsed = 0.3f;

bool down(const gamepads::State& pad, Button button) { return pad.buttons & (1u << button); }
float trigger(const gamepads::State& pad, int hand) {
  return std::clamp(float(pad.axes[std::size_t(4 + hand)]) / 32767.f, 0.f, 1.f);
}
XrVector2f stick(const gamepads::State& pad, int hand) {
  // Android and SDL count down as +y, OpenXR up.
  XrVector2f v{float(pad.axes[std::size_t(2 * hand)]) / 32767.f, -float(pad.axes[std::size_t(2 * hand + 1)]) / 32767.f};
  v = {std::clamp(v.x, -1.f, 1.f), std::clamp(v.y, -1.f, 1.f)};
  if (hand == 0 && (down(pad, Button::dpad_up) || down(pad, Button::dpad_down) || down(pad, Button::dpad_left) ||
                    down(pad, Button::dpad_right)))
    return {float(down(pad, Button::dpad_right)) - float(down(pad, Button::dpad_left)),
            float(down(pad, Button::dpad_up)) - float(down(pad, Button::dpad_down))};
  return std::hypot(v.x, v.y) < kStickRest ? XrVector2f{} : v;
}
// One of the pad's inputs (controls::kPadInputs) on a hand's side.
float value(const gamepads::State& pad, int hand, std::string_view input) {
  const bool left = hand == 0;
  if (input == "/input/x/click") return left && down(pad, Button::west);
  if (input == "/input/y/click") return left && down(pad, Button::north);
  if (input == "/input/a/click") return !left && down(pad, Button::south);
  if (input == "/input/b/click") return !left && down(pad, Button::east);
  if (input == "/input/menu/click") return left && down(pad, Button::start);
  if (input == "/input/view/click") return left && down(pad, Button::back);
  if (input == "/input/thumbstick/click") return down(pad, left ? Button::left_stick : Button::right_stick);
  if (input == "/input/shoulder/click") return down(pad, left ? Button::left_shoulder : Button::right_shoulder);
  if (input == "/input/trigger/value" || input == "/input/trigger") return trigger(pad, hand);
  return 0;
}
float row(const gamepads::State& pad, int hand, const controls::Inputs& inputs) {
  float most = 0;
  for (const auto& input : inputs) most = std::max(most, value(pad, hand, input));
  return most;
}

XrVector3f add(XrVector3f a, XrVector3f b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
XrVector3f sub(XrVector3f a, XrVector3f b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float dot(XrVector3f a, XrVector3f b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
// -Z along `way`, level with the floor.
XrQuaternionf look(XrVector3f way) {
  const float size = length(way);
  if (size < 1e-5f) return {0, 0, 0, 1};
  const float yaw = std::atan2(-way.x, -way.z), pitch = std::asin(std::clamp(way.y / size, -1.f, 1.f));
  return multiply({0, std::sin(yaw / 2), 0, std::cos(yaw / 2)}, {std::sin(pitch / 2), 0, 0, std::cos(pitch / 2)});
}
}  // namespace

Touch touch(const gamepads::State& pad, const controls::Resolved& controls) {
  using controls::Quest;
  Touch out;
  for (int hand = 0; hand < 2; ++hand) {
    const auto& rows = controls.rows[std::size_t(hand)];
    const auto of = [&](Quest q) { return row(pad, hand, rows[std::size_t(q)]); };
    auto& h = out[std::size_t(hand)];
    h.primary = of(Quest::primary);
    h.secondary = of(Quest::secondary);
    h.stick_click = of(Quest::stick_click);
    h.trigger = of(Quest::trigger);
    h.grip = of(Quest::grip);
    h.thumbrest = of(Quest::thumbrest);
    // The menu is the left controller's: its own row's inputs, else the pad's Menu button.
    if (hand == 0) h.menu = rows[std::size_t(Quest::menu)].empty() ? value(pad, 0, "/input/menu/click") : of(Quest::menu);
    for (const auto& input : rows[std::size_t(Quest::stick)])
      if (input == "/input/thumbstick") h.stick = stick(pad, hand);
    // The direction rows' buttons push the stick all the way.
    const float x = of(Quest::stick_right) - of(Quest::stick_left), y = of(Quest::stick_up) - of(Quest::stick_down);
    if (x != 0 || y != 0) h.stick = {std::clamp(h.stick.x + x, -1.f, 1.f), std::clamp(h.stick.y + y, -1.f, 1.f)};
  }
  return out;
}

bool in_use(const gamepads::State& pad) {
  if (pad.buttons) return true;
  for (int hand = 0; hand < 2; ++hand) {
    if (trigger(pad, hand) > kTriggerUsed) return true;
    const XrVector2f v{float(pad.axes[std::size_t(2 * hand)]) / 32767.f, float(pad.axes[std::size_t(2 * hand + 1)]) / 32767.f};
    if (std::hypot(v.x, v.y) > kStickUsed) return true;
  }
  return false;
}

float reach(XrVector3f from, XrVector3f way, std::span<const Panel> panels, float last) {
  float nearest = 0;
  for (const auto& panel : panels) {
    const auto& q = panel.pose.orientation;
    const auto out = rotate(q, {0, 0, 1});
    const float slope = dot(way, out);
    if (std::abs(slope) < 0.1f) continue;
    const float distance = dot(sub(panel.pose.position, from), out) / slope;
    if (distance < 0.2f || distance > 20 || (nearest > 0 && distance >= nearest)) continue;
    const auto at = sub(add(from, {way.x * distance, way.y * distance, way.z * distance}), panel.pose.position);
    // A little beyond the edge too: the next look may be back on it.
    if (std::abs(dot(at, rotate(q, {1, 0, 0}))) > panel.size.width * 0.6f ||
        std::abs(dot(at, rotate(q, {0, 1, 0}))) > panel.size.height * 0.6f)
      continue;
    nearest = distance;
  }
  return nearest > 0 ? nearest : last;
}

XrVector3f rest(const XrPosef& head, bool left) {
  const auto ahead = rotate(head.orientation, {0, 0, -1});
  const float yaw = std::atan2(-ahead.x, -ahead.z);
  const XrQuaternionf turn{0, std::sin(yaw / 2), 0, std::cos(yaw / 2)};
  return add(head.position, rotate(turn, {left ? -0.14f : 0.14f, -0.28f, -0.34f}));
}

Poses poses(XrVector3f at, XrVector3f target, bool left) {
  const XrPosef aim{look(sub(target, at)), at};
  // Meta's plugin draws its ray a little inward of a Touch controller's aim: the
  // left 2.3 cm and 6.3 degrees, the right 3 cm and 4.5 degrees.
  const float half = (left ? 0.11f : -0.0785f) / 2;
  const XrQuaternionf turn{0, std::sin(half), 0, std::cos(half)};
  const auto straight = compose(aim, {turn, rotate(turn, {left ? -0.023f : 0.03f, 0, 0})});
  // A Touch controller's grip: 4 cm behind and 3 cm below its aim, pitched up 60 degrees.
  return {aim, compose(straight, {{0.5f, 0, 0, 0.8660254f}, {0, -0.03f, 0.04f}})};
}
}  // namespace venture::xr::pad_touch
