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
// Where the eyes' ray and the hand's meet: about the distance of a game's panels.
constexpr float kReach = 2.0f;
// How much farther what is held moves than the hand, at that distance.
constexpr float kGain = 2.5f;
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
XrPosef held(const XrPosef& pointing) {
  return xr::compose(pointing, {{0.5f, 0, 0, 0.8660254f}, {0, -0.03f, 0.04f}});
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
}  // namespace

XrPosef point_from_shoulder(const XrPosef& head, const XrVector3f& hand, bool left) {
  // The head's turn about the vertical, the shoulders below and behind it.
  const float yaw = yaw_of(head);
  const XrQuaternionf turn{0, std::sin(yaw / 2), 0, std::cos(yaw / 2)};
  const auto shoulder = add(head.position, xr::rotate(turn, {left ? -0.16f : 0.16f, -0.2f, 0.08f}));
  return {look(sub(hand, shoulder)), hand};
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

HandInput::HandInput(XrInstance instance, PFN_xrGetInstanceProcAddr next, const controls::Resolved& controls, bool eyes,
                     bool data_source, bool stand_in)
    : instance_(instance),
      next_(next),
      controls_(controls),
      eyes_(eyes),
      data_source_(data_source),
      stand_in_(stand_in) {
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
  hands_[0].user = path("/user/hand/left");
  hands_[1].user = path("/user/hand/right");
  if (!eyes_) return;
  PFN_xrCreateActionSet create_set = nullptr;
  PFN_xrCreateAction create_action = nullptr;
  PFN_xrSuggestInteractionProfileBindings suggest = nullptr;
  find(create_set, "xrCreateActionSet");
  find(create_action, "xrCreateAction");
  find(suggest, "xrSuggestInteractionProfileBindings");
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

void HandInput::suggested(const XrInteractionProfileSuggestedBinding& info) {
  if (!stand_in_) return;
  auto text = [&](XrPath id) -> std::string {
    char buffer[XR_MAX_PATH_LENGTH];
    std::uint32_t size = 0;
    return path_to_string_ && XR_SUCCEEDED(path_to_string_(instance_, id, sizeof buffer, &size, buffer)) && size
               ? std::string(buffer, size - 1)
               : std::string();
  };
  const auto name = text(info.interactionProfile);
  if (!controls::is_touch(name) || !info.suggestedBindings) return;
  static constexpr std::array<std::string_view, parts> kParts{
      "/input/index_pinch/click",  "/input/middle_pinch/click", "/input/ring_pinch/click",
      "/input/little_pinch/click", "/input/palm_index/click",   "/input/palm_middle/click"};
  const auto& profile = *controls::find_profile(controls::kHandsProfilePath);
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
      auto& list = action.sources[side];
      if (std::ranges::none_of(list, [&](const Source& s) { return s.kind == source.kind && s.part == source.part; }))
        list.push_back(source);
    }
  }
}

void HandInput::action_created(XrAction action, const XrActionCreateInfo&) {
  std::lock_guard lock(mutex_);
  actions_[action] = {};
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
  std::string line = stand_in_ ? "hands: free hands are the controllers; hand tracking "
                               : "hands: the game has hands of its own; hand tracking ";
  line += told && tracking.supportsHandTracking && hands_[0].tracker && hands_[1].tracker ? "ready" : "missing";
  if (eyes_) line += told && eyes.supportsEyeGazeInteraction && eye_ ? ", eyes ready" : ", eyes missing";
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
  spaces_.clear();
  session_ = XR_NULL_HANDLE;
  eye_attached_ = gaze_known_ = false;
}

XrResult HandInput::attach(XrSession session, const XrSessionActionSetsAttachInfo& info) {
  if (!attach_) return XR_ERROR_FUNCTION_UNSUPPORTED;
  if (eye_set_ && eye_action_ && info.actionSets && info.countActionSets) {
    std::vector<XrActionSet> sets(info.actionSets, info.actionSets + info.countActionSets);
    sets.push_back(eye_set_);
    auto both = info;
    both.countActionSets = std::uint32_t(sets.size());
    both.actionSets = sets.data();
    if (const auto result = attach_(session, &both); XR_SUCCEEDED(result)) {
      std::lock_guard lock(mutex_);
      eye_attached_ = true;
      return result;
    }
  }
  return attach_(session, &info);
}
XrResult HandInput::sync(XrSession session, const XrActionsSyncInfo& info, XrTime time) {
  if (!sync_) return XR_ERROR_FUNCTION_UNSUPPORTED;
  XrResult result;
  if (eye_attached_ && (info.activeActionSets || !info.countActiveActionSets)) {
    std::vector<XrActiveActionSet> sets(info.activeActionSets, info.activeActionSets + info.countActiveActionSets);
    sets.push_back({eye_set_, XR_NULL_PATH});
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
  for (int side = 0; side < 2; ++side) sample_hand(hands_[side], side, time, head, seen, gaze_known_ ? &gaze : nullptr);
  last_ = time;
}

void HandInput::sample_hand(Hand& hand, int side, XrTime time, const XrPosef& head, bool seen, const XrPosef* gaze) {
  hand.before = hand.now;
  std::array<XrHandJointLocationEXT, XR_HAND_JOINT_COUNT_EXT> list{};
  XrHandJointLocationsEXT joints{XR_TYPE_HAND_JOINT_LOCATIONS_EXT, nullptr, XR_FALSE, std::uint32_t(list.size()),
                                 list.data()};
  const XrHandJointsLocateInfoEXT info{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT, nullptr, local_, time};
  XrHandTrackingAimStateFB state{XR_TYPE_HAND_TRACKING_AIM_STATE_FB};
  if (seen && hand.tracker && locate_joints_ && XR_SUCCEEDED(locate_joints_(hand.tracker, &info, &joints)) &&
      joints.isActive)
    xr::hand_aim(joints, hand.pinching, state);
  if (!(state.status & XR_HAND_TRACKING_AIM_VALID_BIT_FB)) {
    if (hand.active && time - hand.seen > kKept) {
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
  if (hand.active && time > last_ && time - last_ < 200'000'000)
    hand.speed = add(scale(hand.speed, 0.5f), scale(sub(at, hand.at), 0.5e9f / float(time - last_)));
  else
    hand.speed = {};
  hand.at = at;
  hand.seen = time;
  if (!hand.active) {
    hand.active = true;
    static int written = 0;
    if (written++ < 6) records::write(std::string("hands: ") + (side ? "right" : "left") + " is a controller");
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
  const auto target_of = [](const XrPosef& from) { return add(from.position, scale(ahead(from), kReach)); };
  if (holding && !hand.holding) {
    hand.began = at;
    if (gaze) hand.target = target_of(*gaze);
  }
  hand.holding = holding;
  // Also as it lets go: what was dragged is dropped where the hand took it.
  const bool held_yet = holding || any_of(hand.now.pressed);
  XrPosef pointing = point_from_shoulder(head, at, side == 0);
  hand.aim = pointing;
  if (gaze) {
    const auto target = held_yet ? add(hand.target, scale(sub(at, hand.began), kGain)) : target_of(*gaze);
    hand.aim = {look(sub(target, head.position)), head.position};
    pointing = {look(sub(target, at)), at};
  }
  hand.pointing = pointing;
  hand.aim = turned(controls_.offsets[side], hand.aim);
  hand.grip = turned(controls_.offsets[side], held(pointing));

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

std::vector<int> HandInput::sides(const XrActionStateGetInfo& info) {
  std::vector<int> out;
  for (int side = 0; side < 2; ++side)
    if (stand_in_ && hands_[side].active && (info.subactionPath == XR_NULL_PATH || info.subactionPath == hands_[side].user))
      out.push_back(side);
  return out;
}
float HandInput::read(const Frame& frame, const std::vector<Source>& sources) {
  float value = 0;
  for (const auto& source : sources)
    switch (source.kind) {
      case Source::Kind::button: value = larger(value, float(frame.pressed[source.part])); break;
      case Source::Kind::drag_x: value = larger(value, frame.drag.x); break;
      case Source::Kind::drag_y: value = larger(value, frame.drag.y); break;
      case Source::Kind::drag: break;
    }
  return value;
}
XrVector2f HandInput::read_drag(const Frame& frame, const std::vector<Source>& sources) {
  for (const auto& source : sources)
    if (source.kind == Source::Kind::drag) return frame.drag;
  return {};
}

bool HandInput::boolean(const XrActionStateGetInfo& info, XrActionStateBoolean& state) {
  std::lock_guard lock(mutex_);
  const auto action = actions_.find(info.action);
  const auto of = sides(info);
  if (action == actions_.end() || of.empty()) return false;
  bool now = false, before = false;
  for (const int side : of) {
    now |= std::abs(read(hands_[side].now, action->second.sources[side])) > 0.5f;
    before |= std::abs(read(hands_[side].before, action->second.sources[side])) > 0.5f;
  }
  state.isActive = XR_TRUE;
  state.currentState = now;
  state.changedSinceLastSync = now != before;
  if (now != before) state.lastChangeTime = last_;
  return true;
}
bool HandInput::number(const XrActionStateGetInfo& info, XrActionStateFloat& state) {
  std::lock_guard lock(mutex_);
  const auto action = actions_.find(info.action);
  const auto of = sides(info);
  if (action == actions_.end() || of.empty()) return false;
  float now = 0, before = 0;
  for (const int side : of) {
    now = larger(now, read(hands_[side].now, action->second.sources[side]));
    before = larger(before, read(hands_[side].before, action->second.sources[side]));
  }
  state.isActive = XR_TRUE;
  state.currentState = now;
  state.changedSinceLastSync = now != before;
  if (now != before) state.lastChangeTime = last_;
  return true;
}
bool HandInput::vector(const XrActionStateGetInfo& info, XrActionStateVector2f& state) {
  std::lock_guard lock(mutex_);
  const auto action = actions_.find(info.action);
  const auto of = sides(info);
  if (action == actions_.end() || of.empty()) return false;
  const auto farther = [](XrVector2f a, XrVector2f b) { return std::hypot(b.x, b.y) > std::hypot(a.x, a.y) ? b : a; };
  XrVector2f now{}, before{};
  for (const int side : of) {
    now = farther(now, read_drag(hands_[side].now, action->second.sources[side]));
    before = farther(before, read_drag(hands_[side].before, action->second.sources[side]));
  }
  state.isActive = XR_TRUE;
  state.currentState = now;
  state.changedSinceLastSync = now.x != before.x || now.y != before.y;
  if (state.changedSinceLastSync) state.lastChangeTime = last_;
  return true;
}
bool HandInput::pose(const XrActionStateGetInfo& info, XrActionStatePose& state) {
  std::lock_guard lock(mutex_);
  const auto action = actions_.find(info.action);
  if (action == actions_.end()) return false;
  for (const int side : sides(info))
    if (action->second.aim[side] || action->second.grip[side]) {
      state.isActive = XR_TRUE;
      return true;
    }
  return false;
}

bool HandInput::locate(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation& out) {
  std::lock_guard lock(mutex_);
  const auto found = spaces_.find(space);
  if (!stand_in_ || found == spaces_.end() || !local_ || !locate_) return false;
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
    if (stand_in_ && hand.user == user && hand.active && touch_ != XR_NULL_PATH) {
      state.interactionProfile = touch_;
      return true;
    }
  return false;
}
bool HandInput::profile_changed() {
  std::lock_guard lock(mutex_);
  bool changed = false;
  for (auto& hand : hands_) changed |= std::exchange(hand.reported, hand.active) != hand.active;
  return changed && session_ && stand_in_;
}
bool HandInput::aim(bool left, XrSpace base, XrTime time, XrPosef& out, bool& menu) {
  std::lock_guard lock(mutex_);
  const auto& hand = hands_[left ? 0 : 1];
  XrSpaceLocation origin{XR_TYPE_SPACE_LOCATION};
  if (!hand.active || !local_ || !locate_ || XR_FAILED(locate_(local_, base, time, &origin)) ||
      (origin.locationFlags & kPlaced) != kPlaced)
    return false;
  out = xr::compose(origin.pose, hand.pointing);
  menu = left && hand.now.pressed[palm_index];
  return true;
}
}  // namespace venture::quest_layer
