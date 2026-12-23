// SPDX-License-Identifier: GPL-3.0-or-later
#include "quest_layer/hand_input.h"

#include "quest_layer/records.h"
#include "xr/hands.h"
#include "xr/math.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

namespace venture::quest_layer {
namespace {
constexpr XrSpaceLocationFlags kPlaced = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
constexpr XrSpaceLocationFlags kTracked =
    kPlaced | XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
// A hand out of the cameras' sight stays a controller this long, where it was.
constexpr XrTime kKept = 400'000'000;
constexpr XrTime kGazeKept = 500'000'000;
// How much farther what is held moves than the hand, at each metre's distance.
constexpr float kGain = 1.25f;
constexpr float kDragTravel = 0.07f;  // metres of the hand for the whole stick

XrVector3f add(XrVector3f a, XrVector3f b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
XrVector3f sub(XrVector3f a, XrVector3f b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
XrVector3f scale(XrVector3f v, float s) { return {v.x * s, v.y * s, v.z * s}; }
float dot(XrVector3f a, XrVector3f b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
XrVector3f unit(XrVector3f v) {
  const float size = xr::length(v);
  return size > 1e-5f ? scale(v, 1 / size) : XrVector3f{0, 0, -1};
}
XrVector3f ahead(const XrPosef& pose) { return xr::rotate(pose.orientation, {0, 0, -1}); }
float yaw_of(const XrPosef& pose) {
  const auto way = ahead(pose);
  return std::atan2(-way.x, -way.z);
}
// -Z along `way`, level with the floor.
XrQuaternionf look(XrVector3f way) {
  way = unit(way);
  const float yaw = std::atan2(-way.x, -way.z), pitch = std::asin(std::clamp(way.y, -1.f, 1.f));
  return xr::multiply({0, std::sin(yaw / 2), 0, std::cos(yaw / 2)}, {std::sin(pitch / 2), 0, 0, std::cos(pitch / 2)});
}
// Where a Touch controller is held when it points as `pointing` does: 4 cm
// behind and 3 cm below, pitched up 60 degrees (runtime/hle/vrapi/input.cpp).
// Meta's plugin points a little inward of that (measured with Photon's cursor:
// the left 2.3 cm and 6.3 degrees, the right 3 cm and 4.5 degrees), which is
// taken out beforehand.
XrPosef held(const XrPosef& pointing, bool left) {
  const float half = (left ? 0.11f : -0.0785f) / 2;
  const XrQuaternionf turn{0, std::sin(half), 0, std::cos(half)};
  const auto straight = xr::compose(pointing, {turn, xr::rotate(turn, {left ? -0.023f : 0.03f, 0, 0})});
  return xr::compose(straight, {{0.5f, 0, 0, 0.8660254f}, {0, -0.03f, 0.04f}});
}
// Retain the game's expected grip rotation, but don't translate a measured
// palm by the synthetic Touch grip offset as the pointer turns.
XrPosef held_at_palm(const XrPosef& pointing, bool left, XrVector3f palm) {
  return {held(pointing, left).orientation, palm};
}
bool positioned(const XrHandJointLocationsEXT& joints, XrHandJointEXT joint) {
  return joints.isActive && joints.jointLocations && std::uint32_t(joint) < joints.jointCount &&
         (joints.jointLocations[joint].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT);
}
XrPosef turned(const controls::Offset& offset, const XrPosef& pose) {
  if (offset.zero()) return pose;
  const auto q = controls::orientation(offset);
  return xr::compose(pose, {{q[0], q[1], q[2], q[3]},
                            {offset.position[0] / 1000, offset.position[1] / 1000, offset.position[2] / 1000}});
}
bool any_of(const auto& list) {
  return std::ranges::any_of(list, [](bool b) { return b; });
}
float larger(float a, float b) { return std::abs(b) > std::abs(a) ? b : a; }

// How far the eyes leave what a held button took before it follows them.
constexpr float kStray = 0.07f;
// A pinch takes over from a gamepad left alone this long.
constexpr XrTime kPadKept = 5'000'000'000;
// Pad.java's bits, the left hand's and the right's.
constexpr std::uint32_t kPrimary[]{1u << 2, 1u << 0}, kSecondary[]{1u << 3, 1u << 1}, kShoulder[]{1u << 4, 1u << 5},
    kStickClick[]{1u << 6, 1u << 7}, kMenu[]{1u << 8, 0}, kView[]{1u << 9, 0}, kTrigger[]{1u << 14, 1u << 15};
constexpr std::uint32_t kUp = 1u << 10, kDown = 1u << 11, kLeft = 1u << 12, kRight = 1u << 13;

std::mutex pad_mutex;
PadState pad_state;
PadState current_pad() {
  std::lock_guard lock(pad_mutex);
  return pad_state;
}
}  // namespace

XrPosef GazeDrag::point(XrTime time, const XrPosef& gaze, XrVector3f at, bool pinched) {
  if (time - last_ > kKept) held_ = false;
  // Keep the last dragged point on button-up, including repeated reads this frame.
  if (!pinched) {
    released_ = held_ || (released_ && time == last_);
    held_ = false;
    last_ = time;
    return released_ ? ray_ : gaze;
  }
  last_ = time;
  if (!held_) {
    start_ = ray_ = gaze;
    began_ = at;
    held_ = true;
    return ray_;
  }
  // Transverse hand travel changes angle, independently of panel distance.
  const auto way = ahead(start_);
  const auto moved = sub(at, began_);
  const auto across = sub(moved, scale(way, dot(moved, way)));
  ray_ = {look(add(way, scale(across, kGain))), start_.position};
  return ray_;
}

void JoyMotion::update(XrTime time, XrVector3f rate) {
  // hid-nintendo reports both halves as X toward the triggers, Y left, Z up.
  // In OpenXR local coordinates these are -Z, -X, +Y respectively.
  const auto elapsed = time - last;
  if (elapsed <= 0 || !std::isfinite(dot(rate, rate))) return;
  if (!std::exchange(last, time) || elapsed > 100'000'000) return;
  const float dt = float(elapsed) * 1e-9f;
  const float angle = xr::length(rate);
  if (angle < 0.04f) return;
  const XrVector3f velocity{-rate.y, rate.z, -rate.x};
  const float half = angle * dt * 0.5f;
  const auto axis = scale(velocity, std::sin(half) / angle);
  const auto q = xr::multiply(rotation, {axis.x, axis.y, axis.z, std::cos(half)});
  const float length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  rotation = {q.x / length, q.y / length, q.z / length, q.w / length};
}

bool palm_center(const XrHandJointLocationsEXT& joints, XrVector3f& center) {
  if (positioned(joints, XR_HAND_JOINT_PALM_EXT)) {
    center = joints.jointLocations[XR_HAND_JOINT_PALM_EXT].pose.position;
    return true;
  }
  // The middle knuckle and wrist straddle the palm if the palm joint drops out.
  if (positioned(joints, XR_HAND_JOINT_WRIST_EXT)) {
    for (auto joint : {XR_HAND_JOINT_MIDDLE_PROXIMAL_EXT, XR_HAND_JOINT_INDEX_PROXIMAL_EXT}) {
      if (!positioned(joints, joint)) continue;
      center = scale(add(joints.jointLocations[XR_HAND_JOINT_WRIST_EXT].pose.position,
                         joints.jointLocations[joint].pose.position), 0.5f);
      return true;
    }
  }
  return false;
}

XrVector3f JoyAim::forward(const XrHandJointLocationsEXT& joints) {
  const auto valid = [&](XrHandJointEXT joint) { return positioned(joints, joint); };
  const auto position = [&](XrHandJointEXT joint) { return joints.jointLocations[joint].pose.position; };
  constexpr auto wrist = XR_HAND_JOINT_WRIST_EXT, base = XR_HAND_JOINT_INDEX_PROXIMAL_EXT,
                 tip = XR_HAND_JOINT_INDEX_TIP_EXT, middle = XR_HAND_JOINT_MIDDLE_PROXIMAL_EXT;
  // Gripping the rail curls the fingertip back toward the palm. The knuckles
  // still give an absolute forward direction, independently for each hand.
  XrVector3f way{};
  if (valid(wrist) && (valid(base) || valid(middle))) {
    auto knuckle = position(valid(base) ? base : middle);
    if (valid(base) && valid(middle)) knuckle = scale(add(knuckle, position(middle)), 0.5f);
    const auto axis = sub(knuckle, position(wrist));
    if (xr::length(axis) > 0.035f) way = unit(axis);
  }
  if (valid(base) && valid(tip)) {
    const auto finger = sub(position(tip), position(base));
    if (xr::length(finger) > 0.045f) {
      const auto straight = unit(finger);
      if (xr::length(way) == 0) return straight;
      const float extend = std::clamp((dot(straight, way) - 0.45f) / 0.35f, 0.f, 1.f);
      return unit(add(scale(way, 1 - extend), scale(straight, extend)));
    }
  }
  return way;
}

XrQuaternionf JoyAim::point(XrTime time, XrVector3f finger, const JoyMotion& gyro, XrVector3f fallback, bool recenter) {
  if (xr::length(finger) > 0.5f || !anchored_ || recenter) {
    const auto direction = xr::length(finger) > 0.5f ? finger : fallback;
    orientation_ = look(direction);
    origin_ = xr::multiply(orientation_, xr::inverse(gyro.rotation));
    anchored_ = time;
  } else if (time - anchored_ <= kKept && gyro.last) {
    // Remove roll and reject a flipped estimate. Never integrate indefinitely
    // when a controller is on the table or the hand leaves the camera view.
    const auto relative = xr::multiply(origin_, gyro.rotation);
    const auto way = xr::rotate(relative, {0, 0, -1});
    if (dot(way, xr::rotate(orientation_, {0, 0, -1})) > 0) orientation_ = look(way);
  }
  return orientation_;
}

void joy_gyro(int side, XrTime time, XrVector3f rate) {
  if (side < 0 || side > 1) return;
  std::lock_guard lock(pad_mutex);
  if (pad_state.joycons & (1u << side)) pad_state.motion[side].update(time, rate);
}

void set_pad(const PadState& state) {
  std::lock_guard lock(pad_mutex);
  const auto keep = pad_state.joycons & state.joycons;
  const auto motion = pad_state.motion;
  pad_state = state;
  for (int side = 0; side < 2; ++side)
    if (keep & (1u << side)) pad_state.motion[side] = motion[side];
}

template <class F>
void HandInput::find(F& function, const char* name) {
  PFN_xrVoidFunction found = nullptr;
  function = XR_SUCCEEDED(next_(instance_, name, &found)) ? reinterpret_cast<F>(found) : nullptr;
}
XrPath HandInput::path(const char* text) {
  XrPath out = XR_NULL_PATH;
  return string_to_path_ && XR_SUCCEEDED(string_to_path_(instance_, text, &out)) ? out : XR_NULL_PATH;
}

HandInput::HandInput(XrInstance instance, PFN_xrGetInstanceProcAddr next, const controls::Resolved& controls,
                     const controls::Resolved& pad_controls, bool eyes, bool data_source, bool stand_in,
                     bool chzzk, bool gaze_pointer, bool native)
    : instance_(instance),
      next_(next),
      controls_(controls),
      pad_controls_(pad_controls),
      eyes_(eyes),
      data_source_(data_source),
      stand_in_(stand_in),
      chzzk_(chzzk),
      gaze_pointer_(gaze_pointer),
      native_(native) {
  find(string_to_path_, "xrStringToPath");
  find(path_to_string_, "xrPathToString");
  find(locate_, "xrLocateSpace");
  find(create_reference_space_, "xrCreateReferenceSpace");
  find(create_action_space_, "xrCreateActionSpace");
  find(create_tracker_, "xrCreateHandTrackerEXT");
  find(destroy_tracker_, "xrDestroyHandTrackerEXT");
  find(locate_joints_, "xrLocateHandJointsEXT");
  find(attach_, "xrAttachSessionActionSets");
  find(sync_, "xrSyncActions");
  find(system_properties_, "xrGetSystemProperties");
  find(get_float_, "xrGetActionStateFloat");
  hands_[0].user = path("/user/hand/left");
  hands_[1].user = path("/user/hand/right");
  PFN_xrCreateActionSet create_set = nullptr;
  PFN_xrDestroyActionSet destroy_set = nullptr;
  PFN_xrCreateAction create_action = nullptr;
  PFN_xrSuggestInteractionProfileBindings suggest = nullptr;
  find(create_set, "xrCreateActionSet");
  find(destroy_set, "xrDestroyActionSet");
  find(create_action, "xrCreateAction");
  find(suggest, "xrSuggestInteractionProfileBindings");
  if (native_) {
    // The ray and pinch PICO's own menus use, read as the game reads its own
    // actions. The joints stay the hands' shape; these say where and when.
    hand_profile_ = path("/interaction_profiles/ext/hand_interaction_ext");
    XrActionSetCreateInfo set{XR_TYPE_ACTION_SET_CREATE_INFO};
    std::strcpy(set.actionSetName, "venture_hands");
    std::strcpy(set.localizedActionSetName, "Venture hands");
    const std::array<XrPath, 2> users{hands_[0].user, hands_[1].user};
    const auto make = [&](const char* name, const char* shown, XrActionType type, XrAction& out) {
      XrActionCreateInfo action{XR_TYPE_ACTION_CREATE_INFO};
      std::strcpy(action.actionName, name);
      std::strcpy(action.localizedActionName, shown);
      action.actionType = type;
      action.countSubactionPaths = std::uint32_t(users.size());
      action.subactionPaths = users.data();
      return XR_SUCCEEDED(create_action(hand_set_, &action, &out));
    };
    std::vector<XrActionSuggestedBinding> list;
    bool ready = create_set && create_action && suggest && hand_profile_ && users[0] && users[1] &&
                 XR_SUCCEEDED(create_set(instance_, &set, &hand_set_)) &&
                 make("venture_hand_aim", "Venture hand aim", XR_ACTION_TYPE_POSE_INPUT, native_aim_) &&
                 make("venture_hand_pinch", "Venture hand pinch", XR_ACTION_TYPE_FLOAT_INPUT, native_pinch_) &&
                 make("venture_hand_select", "Venture hand select", XR_ACTION_TYPE_FLOAT_INPUT, native_activate_) &&
                 own_bindings(hand_profile_, list);
    if (ready) {
      XrInteractionProfileSuggestedBinding bindings{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
      bindings.interactionProfile = hand_profile_;
      bindings.countSuggestedBindings = std::uint32_t(list.size());
      bindings.suggestedBindings = list.data();
      ready = XR_SUCCEEDED(suggest(instance_, &bindings));
    }
    if (!ready) {
      if (hand_set_ && destroy_set) destroy_set(hand_set_);
      hand_set_ = XR_NULL_HANDLE;
      native_aim_ = native_pinch_ = native_activate_ = XR_NULL_HANDLE;
      records::write("hands: the runtime has no hand ray or pinch of its own, Venture works them out");
    }
  }
  if (!eyes_) return;
  XrActionSetCreateInfo set{XR_TYPE_ACTION_SET_CREATE_INFO};
  std::strcpy(set.actionSetName, "venture_eyes");
  std::strcpy(set.localizedActionSetName, "Venture eyes");
  XrActionCreateInfo action{XR_TYPE_ACTION_CREATE_INFO};
  std::strcpy(action.actionName, "venture_gaze");
  std::strcpy(action.localizedActionName, "Venture gaze");
  action.actionType = XR_ACTION_TYPE_POSE_INPUT;
  bool ready = create_set && create_action && suggest && XR_SUCCEEDED(create_set(instance_, &set, &eye_set_)) &&
               XR_SUCCEEDED(create_action(eye_set_, &action, &eye_action_));
  if (ready) {
    const XrActionSuggestedBinding binding{eye_action_, path("/user/eyes_ext/input/gaze_ext/pose")};
    XrInteractionProfileSuggestedBinding bindings{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    bindings.interactionProfile = path("/interaction_profiles/ext/eye_gaze_interaction");
    bindings.countSuggestedBindings = 1;
    bindings.suggestedBindings = &binding;
    ready = XR_SUCCEEDED(suggest(instance_, &bindings));
  }
  if (!ready) {
    eye_action_ = XR_NULL_HANDLE;
    records::write("hands: the runtime takes no eye input, the hands point");
  }
}

bool HandInput::own_bindings(XrPath profile, std::vector<XrActionSuggestedBinding>& out) {
  const auto before = out.size();
  if (eye_action_ && profile == path("/interaction_profiles/ext/eye_gaze_interaction"))
    out.push_back({eye_action_, path("/user/eyes_ext/input/gaze_ext/pose")});
  if (native_aim_ && profile != XR_NULL_PATH && profile == hand_profile_)
    for (const std::string root : {"/user/hand/left", "/user/hand/right"}) {
      out.push_back({native_aim_, path((root + "/input/aim/pose").c_str())});
      out.push_back({native_pinch_, path((root + "/input/pinch_ext/value").c_str())});
      out.push_back({native_activate_, path((root + "/input/aim_activate_ext/value").c_str())});
    }
  return out.size() > before;
}

bool HandInput::hides(XrPath profile) {
  std::lock_guard lock(mutex_);
  return hand_set_ && profile != XR_NULL_PATH && profile == hand_profile_ && !game_hands_;
}

void HandInput::suggested(const XrInteractionProfileSuggestedBinding& info) {
  auto text = [&](XrPath id) -> std::string {
    char buffer[XR_MAX_PATH_LENGTH];
    std::uint32_t size = 0;
    return path_to_string_ && XR_SUCCEEDED(path_to_string_(instance_, id, sizeof buffer, &size, buffer)) && size
               ? std::string(buffer, size - 1)
               : std::string();
  };
  const auto name = text(info.interactionProfile);
  if (info.interactionProfile != XR_NULL_PATH && info.interactionProfile == hand_profile_) {
    std::lock_guard lock(mutex_);
    game_hands_ = true;
  }
  if (chzzk_ && info.suggestedBindings) {
    std::lock_guard lock(mutex_);
    records::write("hands: bindings " + name + " (" + std::to_string(info.countSuggestedBindings) + ")");
    for (std::uint32_t i = 0; i < info.countSuggestedBindings; ++i) {
      const auto& binding = info.suggestedBindings[i];
      const auto path = text(binding.binding);
      if (name == "/interaction_profiles/ext/hand_interaction_ext" || path.ends_with("/pose") ||
          path.find("/input/trigger") != std::string::npos)
        records::write("hands: " + actions_[binding.action].name + " = " + path);
    }
  }
  if (!controls::is_touch(name) || !info.suggestedBindings) return;
  static constexpr std::array<std::string_view, parts> kParts{
      "/input/index_pinch/click",  "/input/middle_pinch/click", "/input/ring_pinch/click",
      "/input/little_pinch/click", "/input/palm_index/click",   "/input/palm_middle/click"};
  static constexpr std::array<std::string_view, 2> kPrimaryPaths{"/input/x/click", "/input/a/click"},
      kSecondaryPaths{"/input/y/click", "/input/b/click"};
  static constexpr std::array<std::string_view, pad_parts> kPadPaths{
      "", "", "/input/menu/click", "/input/view/click", "/input/thumbstick/click", "/input/trigger/value",
      "/input/shoulder/click"};
  const auto& profile = *controls::find_profile(controls::kHandsProfilePath);
  const auto& pad_profile = *controls::find_profile(controls::kPadProfilePath);
  const auto add = [](std::vector<Source>& list, const Source& source) {
    if (std::ranges::find(list, source) == list.end()) list.push_back(source);
  };
  std::lock_guard lock(mutex_);
  if (touch_ == XR_NULL_PATH || name == controls::kTouchProfilePath) touch_ = info.interactionProfile;
  for (std::uint32_t i = 0; i < info.countSuggestedBindings; ++i) {
    const auto guest = text(info.suggestedBindings[i].binding);
    const int side = guest.starts_with(controls::hand_root(0)) ? 0 : guest.starts_with(controls::hand_root(1)) ? 1 : -1;
    if (side < 0) continue;
    auto& action = actions_[info.suggestedBindings[i].action];
    const auto component = std::string_view(guest).substr(controls::hand_root(side).size());
    if (component.starts_with("/input/aim")) {
      action.aim[side] = true;
      continue;
    }
    if (component.starts_with("/input/grip") || component.starts_with("/input/palm")) {
      action.grip[side] = true;
      continue;
    }
    for (const auto& host : controls::host_bindings(guest, profile, controls_, false)) {
      const auto part = std::string_view(host).substr(controls::hand_root(side).size());
      Source source;
      if (part == "/input/ring_drag") source.kind = Source::Kind::drag;
      else if (part == "/input/ring_drag/x") source.kind = Source::Kind::drag_x;
      else if (part == "/input/ring_drag/y") source.kind = Source::Kind::drag_y;
      else if (const auto at = std::ranges::find(kParts, part); at != kParts.end()) source.part = int(at - kParts.begin());
      else continue;
      add(action.sources[side], source);
    }
    for (const auto& host : controls::host_bindings(guest, pad_profile, pad_controls_, false)) {
      // A row may name an input of the other hand's side of the pad.
      const int from = host.starts_with(controls::hand_root(1)) ? 1 : 0;
      const auto part = std::string_view(host).substr(controls::hand_root(from).size());
      Source source{Source::Kind::pad, 0, from};
      if (part == "/input/thumbstick") source.kind = Source::Kind::stick;
      else if (part == "/input/thumbstick/x") source.kind = Source::Kind::stick_x;
      else if (part == "/input/thumbstick/y") source.kind = Source::Kind::stick_y;
      else if (part == kPrimaryPaths[from]) source.part = pad_primary;
      else if (part == kSecondaryPaths[from]) source.part = pad_secondary;
      else if (part == "/input/trigger") source.part = pad_trigger;
      else if (const auto at = std::ranges::find(kPadPaths, part); at != kPadPaths.end()) source.part = int(at - kPadPaths.begin());
      else continue;
      add(action.sources[side], source);
    }
  }
}

void HandInput::Action::trace(const char* kind, bool is_active, XrPath user, bool pressed) {
  if (!read || (!active && is_active)) {
    records::write(std::string("hands: read ") + kind + " " + name + (is_active ? " active" : " inactive"));
    read = true;
    active = is_active;
  }
  if (name == "trigger" || name == "triggerpressed" || name == "hand_trigger_value") {
    static std::atomic<unsigned> written = 0;
    if (std::exchange(down[user], pressed) != pressed && written++ < 180)
      records::write("hands: delivered " + name + " user " + std::to_string(user) + (pressed ? " down" : " up"));
  }
}

void HandInput::action_created(XrAction action, const XrActionCreateInfo& info) {
  std::lock_guard lock(mutex_);
  auto& entry = actions_[action];
  entry = {};
  if (chzzk_) entry.name = info.actionName;
}
void HandInput::space_created(XrSpace space, const XrActionSpaceCreateInfo& info) {
  std::lock_guard lock(mutex_);
  spaces_[space] = {info.action, info.subactionPath, info.poseInActionSpace};
}
void HandInput::space_destroyed(XrSpace space) {
  std::lock_guard lock(mutex_);
  spaces_.erase(space);
}

void HandInput::begin(XrSession session, XrSystemId system) {
  std::lock_guard lock(mutex_);
  session_ = session;
  XrSystemEyeGazeInteractionPropertiesEXT eyes{XR_TYPE_SYSTEM_EYE_GAZE_INTERACTION_PROPERTIES_EXT};
  XrSystemHandTrackingPropertiesEXT tracking{XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT,
                                             eye_action_ ? &eyes : nullptr};
  XrSystemProperties properties{XR_TYPE_SYSTEM_PROPERTIES, &tracking};
  const bool told = system_properties_ && XR_SUCCEEDED(system_properties_(instance_, system, &properties));
  XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
  space.poseInReferenceSpace.orientation.w = 1;
  space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
  if (!create_reference_space_ || XR_FAILED(create_reference_space_(session, &space, &local_))) local_ = XR_NULL_HANDLE;
  space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
  if (!create_reference_space_ || XR_FAILED(create_reference_space_(session, &space, &head_))) head_ = XR_NULL_HANDLE;
  for (int side = 0; side < 2 && create_tracker_; ++side) {
    XrHandTrackingDataSourceEXT source = XR_HAND_TRACKING_DATA_SOURCE_UNOBSTRUCTED_EXT;
    XrHandTrackingDataSourceInfoEXT sources{XR_TYPE_HAND_TRACKING_DATA_SOURCE_INFO_EXT, nullptr, 1, &source};
    XrHandTrackerCreateInfoEXT info{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT, data_source_ ? &sources : nullptr};
    info.hand = side ? XR_HAND_RIGHT_EXT : XR_HAND_LEFT_EXT;
    info.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
    if (XR_FAILED(create_tracker_(session, &info, &hands_[side].tracker))) hands_[side].tracker = XR_NULL_HANDLE;
  }
  if (eye_action_ && create_action_space_) {
    XrActionSpaceCreateInfo info{XR_TYPE_ACTION_SPACE_CREATE_INFO};
    info.action = eye_action_;
    info.poseInActionSpace.orientation.w = 1;
    if (XR_FAILED(create_action_space_(session, &info, &eye_))) eye_ = XR_NULL_HANDLE;
  }
  for (int side = 0; side < 2 && native_aim_ && create_action_space_; ++side) {
    XrActionSpaceCreateInfo info{XR_TYPE_ACTION_SPACE_CREATE_INFO};
    info.action = native_aim_;
    info.subactionPath = hands_[side].user;
    info.poseInActionSpace.orientation.w = 1;
    if (XR_FAILED(create_action_space_(session, &info, &native_spaces_[side]))) native_spaces_[side] = XR_NULL_HANDLE;
  }
  std::string line = stand_in_ ? "hands: free hands are the controllers; hand tracking "
                               : "hands: the game has hands of its own; hand tracking ";
  line += told && tracking.supportsHandTracking && hands_[0].tracker && hands_[1].tracker ? "ready" : "missing";
  if (eyes_) line += told && eyes.supportsEyeGazeInteraction && eye_ ? ", eyes ready" : ", eyes missing";
  if (native_)
    line += native_spaces_[0] && native_spaces_[1] ? ", the runtime's hand ray and pinch" : ", no runtime hand ray";
  if (chzzk_) line += gaze_pointer_ ? ", CHZZK gaze pointer" : ", CHZZK hand pointer";
  records::write(line);
}
void HandInput::end() {
  std::lock_guard lock(mutex_);
  for (auto& hand : hands_) {
    if (hand.tracker && destroy_tracker_) destroy_tracker_(hand.tracker);
    const auto user = hand.user;
    hand = {};
    hand.user = user;
  }
  // The spaces go with the session.
  local_ = head_ = eye_ = XR_NULL_HANDLE;
  native_spaces_ = {};
  spaces_.clear();
  session_ = XR_NULL_HANDLE;
  eye_attached_ = hand_attached_ = gaze_known_ = false;
  padded_.store(false, std::memory_order_relaxed);
  joycons_ = 0;
  pad_used_ = last_ = 0;
}

XrResult HandInput::attach(XrSession session, const XrSessionActionSetsAttachInfo& info) {
  if (!attach_) return XR_ERROR_FUNCTION_UNSUPPORTED;
  const bool eyes = eye_set_ && eye_action_, hands = hand_set_ != XR_NULL_HANDLE;
  if ((eyes || hands) && info.actionSets && info.countActionSets) {
    // With the hands' set first; should the runtime refuse it, the eyes alone.
    for (const bool with_hands : {true, false}) {
      if (with_hands ? !hands : !eyes) continue;
      std::vector<XrActionSet> sets(info.actionSets, info.actionSets + info.countActionSets);
      if (eyes) sets.push_back(eye_set_);
      if (with_hands) sets.push_back(hand_set_);
      auto both = info;
      both.countActionSets = std::uint32_t(sets.size());
      both.actionSets = sets.data();
      if (const auto result = attach_(session, &both); XR_SUCCEEDED(result)) {
        std::lock_guard lock(mutex_);
        eye_attached_ = eyes;
        hand_attached_ = with_hands;
        if (hands && !with_hands) records::write("hands: the runtime would not attach its hand ray and pinch");
        return result;
      }
    }
  }
  return attach_(session, &info);
}
XrResult HandInput::sync(XrSession session, const XrActionsSyncInfo& info, XrTime time) {
  if (!sync_) return XR_ERROR_FUNCTION_UNSUPPORTED;
  XrResult result;
  if ((eye_attached_ || hand_attached_) && (info.activeActionSets || !info.countActiveActionSets)) {
    std::vector<XrActiveActionSet> sets(info.activeActionSets, info.activeActionSets + info.countActiveActionSets);
    if (eye_attached_) sets.push_back({eye_set_, XR_NULL_PATH});
    if (hand_attached_) sets.push_back({hand_set_, XR_NULL_PATH});
    auto both = info;
    both.countActiveActionSets = std::uint32_t(sets.size());
    both.activeActionSets = sets.data();
    result = sync_(session, &both);
  } else {
    result = sync_(session, &info);
  }
  if (result == XR_SUCCESS && time > 0) {
    std::lock_guard lock(mutex_);
    if (session == session_) sample(time);
  }
  return result;
}

bool HandInput::place(XrSpace space, XrTime time, XrPosef& out) {
  XrSpaceLocation at{XR_TYPE_SPACE_LOCATION};
  if (!space || !local_ || !locate_ || XR_FAILED(locate_(space, local_, time, &at)) ||
      (at.locationFlags & kPlaced) != kPlaced)
    return false;
  out = at.pose;
  return true;
}

void HandInput::frame(const XrFrameEndInfo& info) {
  std::lock_guard lock(mutex_);
  panels_.clear();
  for (std::uint32_t i = 0; info.layers && i < info.layerCount && panels_.size() < 8; ++i) {
    if (!info.layers[i] || info.layers[i]->type != XR_TYPE_COMPOSITION_LAYER_QUAD) continue;
    const auto& quad = *reinterpret_cast<const XrCompositionLayerQuad*>(info.layers[i]);
    XrPosef space;
    // The right eye's picture is where the left eye's is; a cursor is no panel.
    if (quad.eyeVisibility == XR_EYE_VISIBILITY_RIGHT || quad.size.width < 0.15f || quad.size.height < 0.1f ||
        !place(quad.space, info.displayTime, space))
      continue;
    panels_.push_back({xr::compose(space, quad.pose), quad.size});
  }
}

XrVector3f HandInput::target_of(const XrPosef& from) {
  const auto way = ahead(from);
  float nearest = 0;
  for (const auto& panel : panels_) {
    const auto& q = panel.pose.orientation;
    const auto out = xr::rotate(q, {0, 0, 1});
    const float slope = dot(way, out);
    if (std::abs(slope) < 0.1f) continue;
    const float distance = dot(sub(panel.pose.position, from.position), out) / slope;
    if (distance < 0.2f || distance > 20 || (nearest > 0 && distance >= nearest)) continue;
    const auto at = sub(add(from.position, scale(way, distance)), panel.pose.position);
    // A little beyond the edge too: the next look may be back on it.
    if (std::abs(dot(at, xr::rotate(q, {1, 0, 0}))) > panel.size.width * 0.6f ||
        std::abs(dot(at, xr::rotate(q, {0, 1, 0}))) > panel.size.height * 0.6f)
      continue;
    nearest = distance;
  }
  if (nearest > 0) reach_ = nearest;
  return add(from.position, scale(way, reach_));
}

void HandInput::sample(XrTime time) {
  XrPosef head{{0, 0, 0, 1}, {}}, eye{{0, 0, 0, 1}, {}};
  const bool seen = place(head_, time, head);
  if (eye_attached_ && seen && place(eye_, time, eye)) {
    const auto way = unit(ahead(eye));
    // Still while the eyes rest on something, at once when they leave it.
    const float apart = std::acos(std::clamp(dot(way, gaze_), -1.f, 1.f));
    const float follow = !gaze_known_ || apart > 0.05f ? 1.f : 0.08f + 12.f * apart;
    gaze_ = unit(add(gaze_, scale(sub(way, gaze_), follow)));
    VENTURE_QUEST_RECORD_ONCE(std::string("hands: the eyes point"));
    gaze_known_ = true;
    gaze_seen_ = time;
  } else if (time - gaze_seen_ > kGazeKept) {
    gaze_known_ = false;
  }
  // From between the eyes, so that it meets what is looked at however far it is.
  const XrPosef gaze{look(gaze_), head.position};
  const auto pad = current_pad();
  const auto away = [](const XrVector2f& stick) { return std::hypot(stick.x, stick.y) > 0.3f; };
  const bool used = pad.connected && (pad.keys || away(pad.sticks[0]) || away(pad.sticks[1]) || pad.triggers[0] > 0.3f ||
                                      pad.triggers[1] > 0.3f);
  if (used) pad_used_ = time;
  bool padded = padded_.load(std::memory_order_relaxed);
  if (pad.joycons != joycons_) {
    for (int side = 0; side < 2; ++side) {
      if (!((joycons_ ^ pad.joycons) & (1u << side))) continue;
      auto& hand = hands_[side];
      hand.joy = {};
      hand.seen = 0;
      hand.palm_delta = {};
      hand.active = hand.holding = hand.pad_holding = hand.latched = false;
      hand.open = false;
      hand.finger = -1;
      hand.pinching = {};
      hand.drag = {};
    }
    padded = false;
    joycons_ = pad.joycons;
  }
  if ((used || pad.joycons) && seen && !padded) {
    padded = true;
    static int written = 0;
    if (pad.joycons) records::write("hands: independent Joy-Con controllers, mask " + std::to_string(pad.joycons));
    else if (written++ < 6) records::write(std::string("hands: a gamepad is the controllers, ") + (gaze_known_ ? "the eyes point" : "the head points"));
  }
  const bool hand_gaze = gaze_known_ && (!chzzk_ || gaze_pointer_);
  for (int side = 0; side < 2; ++side) {
    read_native(hands_[side], side, time);
    sample_hand(hands_[side], side, time, head, seen, hand_gaze ? &gaze : nullptr, pad.joycons != 0);
  }
  // A hand raised to pinch, not one at the pad in the lap.
  const bool raised = std::ranges::any_of(hands_, [&](const Hand& hand) {
    return hand.active && hand.seen == time && hand.finger >= 0 && hand.at.y > head.position.y - 0.45f;
  });
  if (padded && (!pad.connected || (!pad.joycons && raised && time - pad_used_ > kPadKept))) {
    padded = false;
    for (auto& hand : hands_) hand.now = {}, hand.holding = hand.pad_holding = hand.latched = false;
  }
  padded_.store(padded, std::memory_order_relaxed);
  if (padded && seen)
    for (int side = 0; side < 2; ++side) sample_pad(hands_[side], side, time, pad, head, gaze_known_ ? &gaze : nullptr);
  last_ = time;
}

void HandInput::read_native(Hand& hand, int side, XrTime time) {
  hand.native_strength = -1;
  hand.native_ray = false;
  if (!hand_attached_ || !session_) return;
  if (get_float_) {
    // Its select gesture, or the pinch itself where that is all it has.
    for (const XrAction action : {native_activate_, native_pinch_}) {
      const XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO, nullptr, action, hand.user};
      XrActionStateFloat value{XR_TYPE_ACTION_STATE_FLOAT};
      if (XR_SUCCEEDED(get_float_(session_, &get, &value)) && value.isActive)
        hand.native_strength = std::max(hand.native_strength, std::clamp(value.currentState, 0.f, 1.f));
    }
  }
  if (XrPosef ray; native_spaces_[side] && place(native_spaces_[side], time, ray)) {
    hand.native_ray = true;
    hand.native_way = ray.orientation;
  }
}

void HandInput::sample_hand(Hand& hand, int side, XrTime time, const XrPosef& head, bool seen, const XrPosef* gaze,
                            bool joy) {
  hand.before = hand.now;
  if (joy) hand.now = {};
  hand.forward = {};
  std::array<XrHandJointLocationEXT, XR_HAND_JOINT_COUNT_EXT> list{};
  XrHandJointLocationsEXT joints{XR_TYPE_HAND_JOINT_LOCATIONS_EXT, nullptr, XR_FALSE, std::uint32_t(list.size()),
                                 list.data()};
  const XrHandJointsLocateInfoEXT info{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT, nullptr, local_, time};
  XrHandTrackingAimStateFB state{XR_TYPE_HAND_TRACKING_AIM_STATE_FB};
  const bool located = seen && hand.tracker && locate_joints_ &&
                       XR_SUCCEEDED(locate_joints_(hand.tracker, &info, &joints)) && joints.isActive;
  if (joy) {
    // The thumb and index tips are often occluded by the Joy-Con. They are
    // not prerequisites for tracking a controller's position or direction.
    if (!located) return;
    hand.forward = JoyAim::forward(joints);
    XrVector3f palm{};
    if (!palm_center(joints, palm)) return;
    state.aimPose.position = positioned(joints, XR_HAND_JOINT_INDEX_PROXIMAL_EXT)
                                 ? list[XR_HAND_JOINT_INDEX_PROXIMAL_EXT].pose.position : palm;
    hand.palm_delta = sub(palm, state.aimPose.position);
    state.status = XR_HAND_TRACKING_AIM_VALID_BIT_FB;
    if (side == 0) VENTURE_QUEST_RECORD_ONCE(std::string("hands: Joy-Con left palm grip"));
    if (side == 1) VENTURE_QUEST_RECORD_ONCE(std::string("hands: Joy-Con right palm grip"));
  } else if (located) {
    xr::hand_aim(joints, hand.pinching, state);
    if (hand.native_strength >= 0 && (state.status & XR_HAND_TRACKING_AIM_VALID_BIT_FB)) {
      // The headset's own pinch, as its menus see it, over the fingertips' gap.
      const float worked_out = state.pinchStrengthIndex;
      const bool was = hand.native_pinch.held, down = hand.native_pinch.update(hand.native_strength);
      state.pinchStrengthIndex = hand.native_strength;
      hand.pinching[0] = down;
      if (down) state.status |= XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB;
      else state.status &= ~XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB;
      VENTURE_QUEST_RECORD_ONCE(std::string("hands: the runtime's own pinch"));
      if (down != was) {
        static int written = 0;
        if (written++ < 40) {
          char line[160];
          std::snprintf(line, sizeof line, "hands: runtime %s %s at %.2f, the fingertips' %.2f", side ? "right" : "left",
                        down ? "pinches" : "lets go", hand.native_strength, worked_out);
          records::write(line);
        }
      }
    } else {
      hand.native_pinch = {};
    }
  }
  if (!(state.status & XR_HAND_TRACKING_AIM_VALID_BIT_FB)) {
    if (chzzk_) {
      hand.open = false;
      hand.finger = -1;
      hand.drag = {};
      hand.now = {};
    }
    if (hand.active && time - hand.seen > kKept && !padded_.load(std::memory_order_relaxed)) {
      hand.active = hand.holding = false;
      hand.pinching = {};
      hand.finger = -1;
      hand.open = true;
      hand.now = {};
      static int written = 0;
      if (written++ < 6) records::write(std::string("hands: ") + (side ? "right" : "left") + " out of sight");
    }
    return;
  }
  const auto at = state.aimPose.position;
  if (hand.active && hand.seen == last_ && time > last_ && time - last_ < 200'000'000)
    hand.speed = add(scale(hand.speed, 0.5f), scale(sub(at, hand.at), 0.5e9f / float(time - last_)));
  else
    hand.speed = {};
  hand.at = at;
  hand.seen = time;
  if (!hand.active) {
    hand.active = true;
    if (chzzk_) hand.open = false;
    static int written = 0;
    if (written++ < 6) records::write(std::string("hands: ") + (side ? "right" : "left") + " is a controller");
  }

  if (joy) return;
  // The headset's own ray where it has one, as its menus point; from the
  // shoulder through the hand otherwise. It starts where the hand is.
  const auto pointer = [&] {
    if (!hand.native_ray) return point_from_shoulder(head, at, side == 0);
    VENTURE_QUEST_RECORD_ONCE(std::string("hands: the runtime's own ray"));
    return XrPosef{hand.native_way, at};
  };
  if (chzzk_) {
    // A curled hand on acquisition (or holding a Joy-Con) is not a click.
    // Only a fresh index pinch can press the trigger. Looking never presses it.
    if (state.pinchStrengthIndex < 0.5f) hand.open = true;
    if (!hand.pinching[0]) hand.finger = -1;
    if (hand.open && hand.pinching[0]) hand.open = false, hand.finger = 0;
    const bool down = hand.finger == 0;
    hand.now = {};
    hand.now.pressed[index] = down;
    hand.pointing = gaze ? hand.drag.point(time, *gaze, at, down) : pointer();
    if (!gaze) hand.drag = {};
    hand.aim = turned(controls_.offsets[side], hand.pointing);
    XrVector3f palm = at;
    palm_center(joints, palm);
    hand.grip = turned(controls_.offsets[side], held_at_palm(hand.pointing, side == 0, palm));
    return;
  }

  // The fingers move together: the middle one comes along to the thumb when the
  // index finger pinches. One pinch is one finger, the index finger where it is
  // near, and the next begins with the hand open again.
  const std::array<float, 4> strengths{state.pinchStrengthIndex, state.pinchStrengthMiddle, state.pinchStrengthRing,
                                       state.pinchStrengthLittle};
  const float closing = *std::ranges::max_element(strengths);
  if (hand.finger >= 0 && !hand.pinching[std::size_t(hand.finger)]) hand.finger = -1;
  if (closing < 0.5f) hand.open = true;
  if (hand.finger < 0 && hand.open && any_of(hand.pinching)) {
    const auto strongest = int(std::ranges::max_element(strengths) - strengths.begin());
    const int finger = strengths[0] > 0.45f ? 0 : strongest;
    if (hand.pinching[std::size_t(finger)]) {
      hand.finger = finger;
      hand.open = false;
    }
  }

  // Which way the palm faces as a pinch begins decides what the pinch is.
  const bool any = hand.finger >= 0;
  if (!any && closing < 0.5f) {
    const auto& palm = list[XR_HAND_JOINT_PALM_EXT].pose;
    const auto out = xr::rotate(palm.orientation, {0, -1, 0});
    hand.palm = dot(out, unit(sub(head.position, palm.position))) > 0.7f;
  }

  // What is looked at as the fingers start to close is what the pinch takes: the
  // eyes move on before the fingers meet. The hand then moves it.
  const bool holding = any || (hand.open && closing > 0.5f);
  if (holding && !hand.holding) {
    hand.began = at;
    if (gaze) hand.target = target_of(*gaze);
  }
  hand.holding = holding;
  // Also as it lets go: what was dragged is dropped where the hand took it.
  const bool held_yet = holding || any_of(hand.now.pressed);
  XrPosef pointing = gaze ? XrPosef{} : pointer();
  if (gaze) {
    const auto target = held_yet ? add(hand.target, scale(sub(at, hand.began), kGain * reach_)) : target_of(*gaze);
    pointing = {look(sub(target, at)), at};
  }
  hand.pointing = pointing;
  // The aim stays with the grip, as a controller's: games work out one from the
  // other, and Photon's ray turned twice as far with the aim at the eyes.
  hand.aim = turned(controls_.offsets[side], pointing);
  hand.grip = turned(controls_.offsets[side], held(pointing, side == 0));

  Frame now;
  now.pressed[index] = hand.finger == 0 && !hand.palm;
  now.pressed[middle] = hand.finger == 1 && !hand.palm;
  now.pressed[ring] = hand.finger == 2;
  now.pressed[little] = hand.finger == 3;
  now.pressed[palm_index] = hand.finger == 0 && hand.palm;
  now.pressed[palm_middle] = hand.finger == 1 && hand.palm;
  if (now.pressed[ring]) {
    if (!hand.before.pressed[ring]) hand.drag_began = at;
    const float yaw = yaw_of(head);
    const auto moved = xr::rotate({0, -std::sin(yaw / 2), 0, std::cos(yaw / 2)}, sub(at, hand.drag_began));
    now.drag = {moved.x / kDragTravel, (moved.y - moved.z) / kDragTravel};
    if (const float size = std::hypot(now.drag.x, now.drag.y); size > 1) now.drag = {now.drag.x / size, now.drag.y / size};
  }
  if (now.pressed != hand.now.pressed) {
    static int written = 0;
    if (written++ < 40) {
      static constexpr const char* names[parts]{"index", "middle", "ring", "little", "palm index", "palm middle"};
      std::string line = std::string("hands: ") + (side ? "right" : "left");
      for (int i = 0; i < parts; ++i)
        if (now.pressed[i]) line += std::string(" ") + names[i];
      const auto way = ahead(hand.aim);
      char where[96];
      std::snprintf(where, sizeof where, ", %s toward %.2f %.2f %.2f", gaze ? "eyes" : "hand", way.x, way.y, way.z);
      records::write(line + (any_of(now.pressed) ? "" : " lets go") + where);
    }
  }
  hand.now = now;
}

void HandInput::sample_pad(Hand& hand, int side, XrTime time, const PadState& pad, const XrPosef& head,
                           const XrPosef* gaze) {
  if (pad.joycons && !(pad.joycons & (1u << side))) {
    hand.active = false;
    hand.now = {};
    return;
  }
  Frame now;
  const auto key = [&](std::uint32_t bit) { return pad.keys & bit ? 1.f : 0.f; };
  now.pad[pad_primary] = key(kPrimary[side]);
  now.pad[pad_secondary] = key(kSecondary[side]);
  now.pad[pad_menu] = key(kMenu[side]);
  now.pad[pad_view] = key(kView[side]);
  now.pad[pad_stick_click] = key(kStickClick[side]);
  now.pad[pad_trigger] = std::max(std::clamp(pad.triggers[std::size_t(side)], 0.f, 1.f), key(kTrigger[side]));
  now.pad[pad_shoulder] = key(kShoulder[side]);
  now.stick = pad.sticks[std::size_t(side)];
  if (std::hypot(now.stick.x, now.stick.y) < 0.15f) now.stick = {};
  // The directional pad is the left stick: a Touch controller has none.
  if (side == 0 && (pad.keys & (kUp | kDown | kLeft | kRight)))
    now.stick = {key(kRight) - key(kLeft), key(kUp) - key(kDown)};

  // At the hand where the cameras see it, in front of the chest where not.
  const float yaw = yaw_of(head);
  const XrQuaternionf turn{0, std::sin(yaw / 2), 0, std::cos(yaw / 2)};
  const auto rest = add(head.position, xr::rotate(turn, {side ? 0.14f : -0.14f, -0.28f, -0.34f}));
  // One pad in both hands lies in the lap, out of the way of what it points at.
  if (!hand.active || !pad.joycons) hand.at = rest, hand.speed = {};
  else if (hand.seen != time) {
    hand.speed = {};
    if (time - hand.seen > kKept) {
      hand.at = add(hand.at, scale(sub(rest, hand.at), 0.1f));
      hand.palm_delta = scale(hand.palm_delta, 0.9f);
    }
  }
  hand.active = true;

  if (pad.joycons) {
    const auto& imu = pad.motion[side];
    const bool center = now.pad[pad_shoulder] && now.pad[pad_stick_click] && !hand.before.pad[pad_stick_click];
    const bool anchored = xr::length(hand.forward) > 0.5f;
    if (anchored && side == 0) VENTURE_QUEST_RECORD_ONCE(std::string("hands: Joy-Con left finger reference"));
    if (anchored && side == 1) VENTURE_QUEST_RECORD_ONCE(std::string("hands: Joy-Con right finger reference"));
    hand.pointing = {hand.joy.point(time, hand.forward, imu, ahead(head), center), hand.at};
    hand.aim = turned(pad_controls_.offsets[side], hand.pointing);
    hand.grip = turned(pad_controls_.offsets[side],
                       held_at_palm(hand.pointing, side == 0, add(hand.at, hand.palm_delta)));
    hand.now = now;
    return;
  }

  // What was looked at as a button went down stays its target until it is let
  // go, or until the eyes clearly move on: a slider follows them.
  const XrPosef& from = gaze ? *gaze : head;
  const auto looked = target_of(from);
  const bool holding = now.pad[pad_trigger] > 0.2f || now.pad[pad_shoulder] > 0 || now.pad[pad_primary] > 0;
  if (holding && !hand.pad_holding) hand.pad_target = looked, hand.latched = true;
  if (!holding && !hand.pad_holding) hand.latched = false;
  if (hand.latched && std::acos(std::clamp(dot(ahead(from), unit(sub(hand.pad_target, from.position))), -1.f, 1.f)) > kStray)
    hand.latched = false;
  hand.pad_holding = holding;
  const auto target = hand.latched ? hand.pad_target : looked;
  hand.pointing = {look(sub(target, hand.at)), hand.at};
  hand.aim = turned(pad_controls_.offsets[std::size_t(side)], hand.pointing);
  hand.grip = turned(pad_controls_.offsets[std::size_t(side)], held(hand.pointing, side == 0));

  if (now.pad != hand.before.pad) {
    static int written = 0;
    if (written++ < 24) {
      static constexpr const char* names[pad_parts]{"primary", "secondary", "menu", "view", "stick click", "trigger", "bumper"};
      std::string line = std::string("hands: pad ") + (side ? "right" : "left");
      bool any = false;
      for (int i = 0; i < pad_parts; ++i)
        if (now.pad[std::size_t(i)] > 0.5f) line += std::string(" ") + names[i], any = true;
      const auto way = ahead(hand.aim);
      char where[96];
      std::snprintf(where, sizeof where, ", %s toward %.2f %.2f %.2f", gaze ? "eyes" : "head", way.x, way.y, way.z);
      records::write(line + (any ? "" : " lets go") + where);
    }
  }
  hand.now = now;
}

std::vector<int> HandInput::sides(const XrActionStateGetInfo& info) {
  std::vector<int> out;
  for (int side = 0; side < 2; ++side)
    if (stands_in() && hands_[side].active && (info.subactionPath == XR_NULL_PATH || info.subactionPath == hands_[side].user))
      out.push_back(side);
  return out;
}
float HandInput::read(const std::array<const Frame*, 2>& frames, int side, const std::vector<Source>& sources) {
  const Frame& frame = *frames[std::size_t(side)];
  float value = 0;
  for (const auto& source : sources)
    switch (source.kind) {
      case Source::Kind::button: value = larger(value, float(frame.pressed[source.part])); break;
      case Source::Kind::drag_x: value = larger(value, frame.drag.x); break;
      case Source::Kind::drag_y: value = larger(value, frame.drag.y); break;
      case Source::Kind::pad: value = larger(value, frames[std::size_t(source.from)]->pad[std::size_t(source.part)]); break;
      case Source::Kind::stick_x: value = larger(value, frames[std::size_t(source.from)]->stick.x); break;
      case Source::Kind::stick_y: value = larger(value, frames[std::size_t(source.from)]->stick.y); break;
      case Source::Kind::stick:
      case Source::Kind::drag: break;
    }
  return value;
}
XrVector2f HandInput::read_stick(const std::array<const Frame*, 2>& frames, int side, const std::vector<Source>& sources) {
  XrVector2f out{};
  const auto take = [&](const XrVector2f& stick) {
    if (std::hypot(stick.x, stick.y) > std::hypot(out.x, out.y)) out = stick;
  };
  for (const auto& source : sources) {
    if (source.kind == Source::Kind::drag) take(frames[std::size_t(side)]->drag);
    if (source.kind == Source::Kind::stick) take(frames[std::size_t(source.from)]->stick);
  }
  return out;
}

bool HandInput::boolean(const XrActionStateGetInfo& info, XrActionStateBoolean& state) {
  std::lock_guard lock(mutex_);
  const auto action = actions_.find(info.action);
  const auto of = sides(info);
  if (action == actions_.end()) return false;
  if (of.empty()) {
    if (chzzk_) action->second.trace("Boolean", state.isActive, info.subactionPath, state.currentState);
    return false;
  }
  bool now = false, before = false;
  const std::array<const Frame*, 2> nows{&hands_[0].now, &hands_[1].now}, befores{&hands_[0].before, &hands_[1].before};
  for (const int side : of) {
    now |= std::abs(read(nows, side, action->second.sources[side])) > 0.5f;
    before |= std::abs(read(befores, side, action->second.sources[side])) > 0.5f;
  }
  state.isActive = XR_TRUE;
  state.currentState = now;
  state.changedSinceLastSync = now != before;
  if (now != before) state.lastChangeTime = last_;
  if (chzzk_) action->second.trace("Boolean", true, info.subactionPath, now);
  return true;
}
bool HandInput::number(const XrActionStateGetInfo& info, XrActionStateFloat& state) {
  std::lock_guard lock(mutex_);
  const auto action = actions_.find(info.action);
  const auto of = sides(info);
  if (action == actions_.end()) return false;
  if (of.empty()) {
    if (chzzk_) action->second.trace("Float", state.isActive, info.subactionPath, state.currentState > 0.5f);
    return false;
  }
  float now = 0, before = 0;
  const std::array<const Frame*, 2> nows{&hands_[0].now, &hands_[1].now}, befores{&hands_[0].before, &hands_[1].before};
  for (const int side : of) {
    now = larger(now, read(nows, side, action->second.sources[side]));
    before = larger(before, read(befores, side, action->second.sources[side]));
  }
  state.isActive = XR_TRUE;
  state.currentState = now;
  state.changedSinceLastSync = now != before;
  if (now != before) state.lastChangeTime = last_;
  if (chzzk_) action->second.trace("Float", true, info.subactionPath, now > 0.5f);
  return true;
}
bool HandInput::vector(const XrActionStateGetInfo& info, XrActionStateVector2f& state) {
  std::lock_guard lock(mutex_);
  const auto action = actions_.find(info.action);
  const auto of = sides(info);
  if (action == actions_.end()) return false;
  if (of.empty()) {
    if (chzzk_) action->second.trace("Vector", state.isActive);
    return false;
  }
  const auto farther = [](XrVector2f a, XrVector2f b) { return std::hypot(b.x, b.y) > std::hypot(a.x, a.y) ? b : a; };
  XrVector2f now{}, before{};
  const std::array<const Frame*, 2> nows{&hands_[0].now, &hands_[1].now}, befores{&hands_[0].before, &hands_[1].before};
  for (const int side : of) {
    now = farther(now, read_stick(nows, side, action->second.sources[side]));
    before = farther(before, read_stick(befores, side, action->second.sources[side]));
  }
  state.isActive = XR_TRUE;
  state.currentState = now;
  state.changedSinceLastSync = now.x != before.x || now.y != before.y;
  if (state.changedSinceLastSync) state.lastChangeTime = last_;
  if (chzzk_) action->second.trace("Vector", true);
  return true;
}
bool HandInput::pose(const XrActionStateGetInfo& info, XrActionStatePose& state) {
  std::lock_guard lock(mutex_);
  const auto action = actions_.find(info.action);
  if (action == actions_.end()) return false;
  for (const int side : sides(info))
    if (action->second.aim[side] || action->second.grip[side]) {
      state.isActive = XR_TRUE;
      if (chzzk_) action->second.trace("Pose", true);
      return true;
    }
  if (chzzk_) action->second.trace("Pose", state.isActive);
  return false;
}

bool HandInput::locate(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation& out) {
  std::lock_guard lock(mutex_);
  const auto found = spaces_.find(space);
  if (chzzk_ && found != spaces_.end() && !found->second.located) {
    found->second.located = true;
    if (const auto action = actions_.find(found->second.action); action != actions_.end())
      records::write("hands: locate " + action->second.name + " user " +
                     std::to_string(found->second.user) + " runtime flags " + std::to_string(out.locationFlags));
  }
  if (!stands_in() || found == spaces_.end() || !local_ || !locate_) return false;
  const auto action = actions_.find(found->second.action);
  if (action == actions_.end()) return false;
  for (int side = 0; side < 2; ++side) {
    const auto& hand = hands_[side];
    const bool aim = action->second.aim[side];
    if (!hand.active || (!aim && !action->second.grip[side]) ||
        (found->second.user != XR_NULL_PATH && found->second.user != hand.user))
      continue;
    XrSpaceLocation origin{XR_TYPE_SPACE_LOCATION};
    if (XR_FAILED(locate_(local_, base, time, &origin))) return false;
    const bool known = (origin.locationFlags & kPlaced) == kPlaced;
    out.locationFlags = known ? kTracked : 0;
    if (known) out.pose = xr::compose(xr::compose(origin.pose, aim ? hand.aim : hand.grip), found->second.offset);
    if (known && aim && chzzk_) VENTURE_QUEST_RECORD_ONCE(std::string("hands: delivered Touch pointer"));
    auto* next = static_cast<XrBaseOutStructure*>(out.next);
    for (int depth = 0; next && depth < 16; ++depth, next = next->next)
      if (next->type == XR_TYPE_SPACE_VELOCITY) {
        auto& velocity = *reinterpret_cast<XrSpaceVelocity*>(next);
        velocity.velocityFlags =
            known ? XR_SPACE_VELOCITY_LINEAR_VALID_BIT | XR_SPACE_VELOCITY_ANGULAR_VALID_BIT : XrSpaceVelocityFlags{0};
        if (known) velocity.linearVelocity = xr::rotate(origin.pose.orientation, hand.speed);
        velocity.angularVelocity = {};
      }
    return true;
  }
  return false;
}

bool HandInput::profile(XrPath user, XrInteractionProfileState& state) {
  std::lock_guard lock(mutex_);
  for (const auto& hand : hands_)
    if (stands_in() && hand.user == user && hand.active && touch_ != XR_NULL_PATH) {
      state.interactionProfile = touch_;
      return true;
    }
  return false;
}
bool HandInput::profile_changed() {
  std::lock_guard lock(mutex_);
  bool changed = false;
  for (auto& hand : hands_) {
    const bool controller = hand.active && stands_in();
    changed |= std::exchange(hand.reported, controller) != controller;
  }
  return changed && session_;
}
bool HandInput::aim(bool left, XrSpace base, XrTime time, XrHandTrackingAimStateFB& state) {
  std::lock_guard lock(mutex_);
  const auto& hand = hands_[left ? 0 : 1];
  XrSpaceLocation origin{XR_TYPE_SPACE_LOCATION};
  if (!hand.active || !local_ || !locate_ || XR_FAILED(locate_(local_, base, time, &origin)) ||
      (origin.locationFlags & kPlaced) != kPlaced)
    return false;
  state.aimPose = xr::compose(origin.pose, hand.pointing);
  if (left && hand.now.pressed[palm_index]) state.status |= XR_HAND_TRACKING_AIM_MENU_PRESSED_BIT_FB;
  if (hand.native_strength >= 0 && hand.seen == last_) {
    state.pinchStrengthIndex = hand.native_strength;
    if (hand.native_pinch.held) state.status |= XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB;
    else state.status &= ~XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB;
  }
  return true;
}
}  // namespace venture::quest_layer
