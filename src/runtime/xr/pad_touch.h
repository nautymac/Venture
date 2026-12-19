// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// A gamepad as the two Touch controllers of a Quest game, pointing where the
// player looks. For a headset whose own controllers are not at hand (a PICO
// with none, tracked hands that a game takes badly): the pad's buttons are the
// controllers' under the player's controls (controls::kPadProfilePath), and each
// controller's ray meets what the eyes, or the head, look at. Nothing here
// touches a runtime: hle/openxr/controller_layer.cpp feeds and uses it.
#include "common/controls.h"
#include "xr/api.h"
#include "xr/gamepads.h"

#include <array>
#include <span>

namespace venture::xr::pad_touch {
// One controller's inputs, by Quest row.
struct Hand {
  float primary = 0, secondary = 0, menu = 0, stick_click = 0, trigger = 0, grip = 0, thumbrest = 0;
  XrVector2f stick{};  // +y up, as OpenXR's
};
using Touch = std::array<Hand, 2>;
// Each Quest row from the pad's side of that hand: the left stick, trigger,
// bumper, X, Y, Menu and View are the left controller's, the rest the right's.
// The directional pad is the left stick, which a Touch controller has in its place.
Touch touch(const gamepads::State& pad, const controls::Resolved& controls);
// The player is at the pad: a button down, a trigger pulled or a stick away from rest.
bool in_use(const gamepads::State& pad);

// A flat picture the game shows (a quad layer: its menus), in the poses' space.
struct Panel {
  XrPosef pose;
  XrExtent2Df size;
};
// How far away `way` from `from` looks: to the nearest panel its ray meets,
// else `last`. A ray from the lap meets what is looked at only at its distance.
float reach(XrVector3f from, XrVector3f way, std::span<const Panel> panels, float last);
// Where a controller is while the pad lies in the lap, out of the way of what it points at.
XrVector3f rest(const XrPosef& head, bool left);
struct Poses {
  XrPosef aim, grip;
};
// A controller at `at` whose ray meets `target`. The grip is where a Touch
// controller is held when it points so, less the inward turn Meta's plugin gives
// the ray it draws from it (measured with Photon's cursor).
Poses poses(XrVector3f at, XrVector3f target, bool left);
}  // namespace venture::xr::pad_touch
