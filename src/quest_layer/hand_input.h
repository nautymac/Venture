// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Free hands, and the eyes, as the Touch controllers a Quest game asks for: on a
// headset that has both and no controllers (PICO). The hand's side of the game's
// actions, their spaces and its interaction profile are answered here while the
// hand is tracked; with a controller in the hand everything is the runtime's.
// Which pinch reaches which button is the player's (controls::kHandsProfilePath).
// A gamepad paired with the headset takes over with its first press, also in a
// game with hands of its own. A single pad points with the eyes or head.
// Each Joy-Con uses its own hand and gyroscope (controls::kPadProfilePath).
#include "common/controls.h"

#ifndef XR_USE_GRAPHICS_API_VULKAN  // xr/api.h
#define XR_USE_GRAPHICS_API_VULKAN
#endif
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace venture::xr {
// xr/hands.h, which needs more of OpenXR's platform than this header's users have.
XrPosef point_from_shoulder(const XrPosef& head, const XrVector3f& hand, bool left);
}  // namespace venture::xr

namespace venture::quest_layer {
// Relative orientation from one Joy-Con's gyroscope. No position is inferred from it.
struct JoyMotion {
  XrTime last = 0;
  XrQuaternionf rotation{0, 0, 0, 1};
  void update(XrTime time, XrVector3f rate);
};
void joy_gyro(int side, XrTime time, XrVector3f rate);

// Grip position in the hand tracker's reference space, independent of aim.
bool palm_center(const XrHandJointLocationsEXT& joints, XrVector3f& center);

// The optical reference is in LOCAL. Only bridge brief gaps with gyro deltas.
struct JoyAim {
  static XrVector3f forward(const XrHandJointLocationsEXT& joints);
  XrQuaternionf point(XrTime time, XrVector3f finger, const JoyMotion& gyro, XrVector3f fallback, bool recenter);

 private:
  XrTime anchored_ = 0;
  XrQuaternionf origin_{0, 0, 0, 1}, orientation_{0, 0, 0, 1};
};

struct PadState {
  bool connected = false;
  unsigned joycons = 0;  // bit 0 left, bit 1 right, zero for a regular gamepad
  std::uint32_t keys = 0;  // Pad.java's bits
  std::array<XrVector2f, 2> sticks{};
  std::array<float, 2> triggers{};
  std::array<JoyMotion, 2> motion{};
};
void set_pad(const PadState& state);

using xr::point_from_shoulder;  // xr/hands.h

// A projection has no known panel distance. Keep the ray on the eyes' line
// until the game sees an index pinch, then drag that ray with the same tracker.
struct GazeDrag {
  XrPosef point(XrTime time, const XrPosef& gaze, XrVector3f at, bool pinched);

 private:
  XrPosef start_{}, ray_{};
  XrVector3f began_{};
  XrTime last_ = 0;
  bool held_ = false, released_ = false;
};

// The headset's own index pinch (XR_EXT_hand_interaction), as its menus see it:
// pressed near the end of its travel, let go well before the fingers part.
struct NativePinch {
  bool held = false;
  bool update(float strength) { return held = strength >= (held ? 0.6f : 0.9f); }
};

class HandInput {
 public:
  // `eyes`: what the player looks at is what the hands point at. Without
  // `stand_in` the game has hands of its own: it keeps its controllers and its
  // hands as they are, and only asks where a hand points (aim). `native`: the
  // runtime's own hand ray and pinch (XR_EXT_hand_interaction) are read beside
  // the joints and used where it has them.
  HandInput(XrInstance instance, PFN_xrGetInstanceProcAddr next, const controls::Resolved& controls,
            const controls::Resolved& pad_controls, bool eyes, bool data_source, bool stand_in,
            bool chzzk, bool gaze_pointer, bool native = false);
  // Whether the game's controllers are answered here now.
  bool stands_in() const { return stand_in_ || padded_.load(std::memory_order_relaxed); }
  // A game with hands of its own: where the hand points, its menu gesture and,
  // where the runtime has it, the runtime's index pinch.
  bool aim(bool left, XrSpace base, XrTime time, XrHandTrackingAimStateFB& state);

  // A game's suggestion for the eyes' or the hands' profile replaces the one
  // made here: these bindings go beside its own, when `profile` is one of them.
  bool own_bindings(XrPath profile, std::vector<XrActionSuggestedBinding>& out);
  // The runtime reports the hand profile read here, which the game never asked for.
  bool hides(XrPath profile);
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
  // The frame's flat pictures, a game's menus among them: how far away the
  // player looks, where the eyes' ray meets one.
  void frame(const XrFrameEndInfo& info);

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
  enum PadPart { pad_primary, pad_secondary, pad_menu, pad_view, pad_stick_click, pad_trigger, pad_shoulder, pad_parts };
  struct Frame {
    std::array<bool, parts> pressed{};
    XrVector2f drag{};
    std::array<float, pad_parts> pad{};
    XrVector2f stick{};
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
    // The gamepad's own: a hand seen beside it goes on being read.
    XrVector3f pad_target{};
    bool pad_holding = false, latched = false;
    GazeDrag drag;
    XrVector3f forward{}, palm_delta{};
    JoyAim joy;
    Frame now, before;
    // The runtime's own: -1 where it has no pinch for the hand this frame.
    float native_strength = -1;
    bool native_ray = false;
    XrQuaternionf native_way{0, 0, 0, 1};  // in local_
    NativePinch native_pinch;
  };
  // One thing of a hand that an action reads.
  struct Source {
    enum class Kind { button, drag, drag_x, drag_y, pad, stick, stick_x, stick_y } kind = Kind::button;
    int part = 0;
    int from = 0;  // the gamepad's side
    bool operator==(const Source&) const = default;
  };
  struct Action {
    std::string name;  // for tracing the game's hand bindings and first reads
    bool read = false, active = false;
    std::map<XrPath, bool> down;
    void trace(const char* kind, bool is_active, XrPath user = XR_NULL_PATH, bool pressed = false);
    std::array<std::vector<Source>, 2> sources;
    std::array<bool, 2> aim{}, grip{};
  };
  struct Space {
    XrAction action = XR_NULL_HANDLE;
    XrPath user = XR_NULL_PATH;
    XrPosef offset{};
    bool located = false;
  };

  template <class F>
  void find(F& function, const char* name);
  XrPath path(const char* text);
  bool place(XrSpace space, XrTime time, XrPosef& out);
  void sample(XrTime time);
  void read_native(Hand& hand, int side, XrTime time);
  // What `from` points at.
  XrVector3f target_of(const XrPosef& from);
  void sample_hand(Hand& hand, int side, XrTime time, const XrPosef& head, bool seen, const XrPosef* gaze, bool joy);
  void sample_pad(Hand& hand, int side, XrTime time, const PadState& pad, const XrPosef& head, const XrPosef* gaze);
  // The hands an action's query is for that are controllers now.
  std::vector<int> sides(const XrActionStateGetInfo& info);
  static float read(const std::array<const Frame*, 2>& frames, int side, const std::vector<Source>& sources);
  static XrVector2f read_stick(const std::array<const Frame*, 2>& frames, int side, const std::vector<Source>& sources);

  XrInstance instance_;
  PFN_xrGetInstanceProcAddr next_;
  controls::Resolved controls_, pad_controls_;
  bool eyes_, data_source_, stand_in_, chzzk_, gaze_pointer_, native_;
  std::atomic<bool> padded_{false};  // the gamepad is in charge
  XrTime pad_used_ = 0;
  unsigned joycons_ = 0;
  std::mutex mutex_;
  XrSession session_ = XR_NULL_HANDLE;
  std::array<Hand, 2> hands_{};
  XrSpace local_ = XR_NULL_HANDLE, head_ = XR_NULL_HANDLE, eye_ = XR_NULL_HANDLE;
  XrActionSet eye_set_ = XR_NULL_HANDLE;
  XrAction eye_action_ = XR_NULL_HANDLE;
  bool eye_attached_ = false, gaze_known_ = false;
  // The runtime's own hand ray and pinch, in an action set of Venture's.
  XrActionSet hand_set_ = XR_NULL_HANDLE;
  XrAction native_aim_ = XR_NULL_HANDLE, native_pinch_ = XR_NULL_HANDLE, native_activate_ = XR_NULL_HANDLE;
  std::array<XrSpace, 2> native_spaces_{};
  XrPath hand_profile_ = XR_NULL_PATH;
  bool hand_attached_ = false, game_hands_ = false;
  XrVector3f gaze_{0, 0, -1};  // smoothed, in local_
  XrTime gaze_seen_ = 0, last_ = 0;
  struct Panel {
    XrPosef pose;  // in local_
    XrExtent2Df size;
  };
  std::vector<Panel> panels_;
  float reach_ = 1.5f;  // of the last panel looked at; metres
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
  PFN_xrGetActionStateFloat get_float_ = nullptr;
  PFN_xrGetSystemProperties system_properties_ = nullptr;
};
}  // namespace venture::quest_layer
