// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Free hands, and the eyes, as the Touch controllers a Quest game asks for: on a
// headset that has both and no controllers (PICO). The hand's side of the game's
// actions, their spaces and its interaction profile are answered here while the
// hand is tracked; with a controller in the hand everything is the runtime's.
// Which pinch reaches which button is the player's (controls::kHandsProfilePath).
#include "common/controls.h"

#ifndef XR_USE_GRAPHICS_API_VULKAN  // xr/api.h
#define XR_USE_GRAPHICS_API_VULKAN
#endif
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>

#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace venture::quest_layer {
// A pose at the hand whose -Z points away from that side's shoulder, which
// steadies it as a Quest's own aim is.
XrPosef point_from_shoulder(const XrPosef& head, const XrVector3f& hand, bool left);

class HandInput {
 public:
  // `eyes`: what the player looks at is what the hands point at. Without
  // `stand_in` the game has hands of its own: it keeps its controllers and its
  // hands as they are, and only asks where a hand points (aim).
  HandInput(XrInstance instance, PFN_xrGetInstanceProcAddr next, const controls::Resolved& controls, bool eyes,
            bool data_source, bool stand_in);
  bool stands_in() const { return stand_in_; }
  // From the hand to what it points at, in `base`; `menu` is the left hand's pinch
  // with its palm toward the face, a Quest's menu button without controllers.
  bool aim(bool left, XrSpace base, XrTime time, XrPosef& out, bool& menu);

  // The game's own bindings for a Touch controller, as it suggested them.
  void suggested(const XrInteractionProfileSuggestedBinding& info);
  void action_created(XrAction action, const XrActionCreateInfo& info);
  void space_created(XrSpace space, const XrActionSpaceCreateInfo& info);
  void space_destroyed(XrSpace space);

  void begin(XrSession session, XrSystemId system);
  void end();
  // The game's action sets and sync, with the eyes' own beside them.
  XrResult attach(XrSession session, const XrSessionActionSetsAttachInfo& info);
  XrResult sync(XrSession session, const XrActionsSyncInfo& info, XrTime time);

  // False where the runtime's answer stands.
  bool boolean(const XrActionStateGetInfo& info, XrActionStateBoolean& state);
  bool number(const XrActionStateGetInfo& info, XrActionStateFloat& state);
  bool vector(const XrActionStateGetInfo& info, XrActionStateVector2f& state);
  bool pose(const XrActionStateGetInfo& info, XrActionStatePose& state);
  bool locate(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation& out);
  bool profile(XrPath user, XrInteractionProfileState& state);
  // Whether a hand became, or stopped being, a controller since the last call.
  bool profile_changed();

 private:
  enum Part { index, middle, ring, little, palm_index, palm_middle, parts };
  struct Frame {
    std::array<bool, parts> pressed{};
    XrVector2f drag{};
  };
  struct Hand {
    XrHandTrackerEXT tracker = XR_NULL_HANDLE;
    XrPath user = XR_NULL_PATH;
    bool active = false, reported = false;
    XrTime seen = 0;
    std::array<bool, 4> pinching{};
    // The finger that pinches, -1 for none: one at a time, until the hand opens.
    int finger = -1;
    bool open = true;
    bool palm = false;                                      // the pinch began with the palm toward the face
    XrPosef aim{{0, 0, 0, 1}, {}}, grip{{0, 0, 0, 1}, {}}, pointing{{0, 0, 0, 1}, {}};  // in local_
    XrVector3f at{}, speed{};
    // Where the hand was, and what was looked at, as a pinch began.
    XrVector3f began{}, drag_began{}, target{};
    bool holding = false;
    Frame now, before;
  };
  // One thing of a hand that an action reads.
  struct Source {
    enum class Kind { button, drag, drag_x, drag_y } kind = Kind::button;
    int part = 0;
  };
  struct Action {
    std::array<std::vector<Source>, 2> sources;
    std::array<bool, 2> aim{}, grip{};
  };
  struct Space {
    XrAction action = XR_NULL_HANDLE;
    XrPath user = XR_NULL_PATH;
    XrPosef offset{};
  };

  template <class F>
  void find(F& function, const char* name);
  XrPath path(const char* text);
  bool place(XrSpace space, XrTime time, XrPosef& out);
  void sample(XrTime time);
  void sample_hand(Hand& hand, int side, XrTime time, const XrPosef& head, bool seen, const XrPosef* gaze);
  // The hands an action's query is for that are controllers now.
  std::vector<int> sides(const XrActionStateGetInfo& info);
  static float read(const Frame& frame, const std::vector<Source>& sources);
  static XrVector2f read_drag(const Frame& frame, const std::vector<Source>& sources);

  XrInstance instance_;
  PFN_xrGetInstanceProcAddr next_;
  controls::Resolved controls_;
  bool eyes_, data_source_, stand_in_;
  std::mutex mutex_;
  XrSession session_ = XR_NULL_HANDLE;
  std::array<Hand, 2> hands_{};
  XrSpace local_ = XR_NULL_HANDLE, head_ = XR_NULL_HANDLE, eye_ = XR_NULL_HANDLE;
  XrActionSet eye_set_ = XR_NULL_HANDLE;
  XrAction eye_action_ = XR_NULL_HANDLE;
  bool eye_attached_ = false, gaze_known_ = false;
  XrVector3f gaze_{0, 0, -1};  // smoothed, in local_
  XrTime gaze_seen_ = 0, last_ = 0;
  XrPath touch_ = XR_NULL_PATH;  // the Touch profile the game binds
  std::map<XrAction, Action> actions_;
  std::map<XrSpace, Space> spaces_;

  PFN_xrStringToPath string_to_path_ = nullptr;
  PFN_xrPathToString path_to_string_ = nullptr;
  PFN_xrLocateSpace locate_ = nullptr;
  PFN_xrCreateReferenceSpace create_reference_space_ = nullptr;
  PFN_xrCreateActionSpace create_action_space_ = nullptr;
  PFN_xrCreateHandTrackerEXT create_tracker_ = nullptr;
  PFN_xrDestroyHandTrackerEXT destroy_tracker_ = nullptr;
  PFN_xrLocateHandJointsEXT locate_joints_ = nullptr;
  PFN_xrAttachSessionActionSets attach_ = nullptr;
  PFN_xrSyncActions sync_ = nullptr;
  PFN_xrGetSystemProperties system_properties_ = nullptr;
};
}  // namespace venture::quest_layer
