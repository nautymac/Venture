// A gamepad as the Touch controllers (xr/pad_touch.h), the eyes made parallel
// (xr/parallel_eyes.h) and a hand's aim from its shoulder (xr/hands.h): the
// arithmetic, without a runtime.
#include "xr/hands.h"
#include "xr/math.h"
#include "xr/pad_touch.h"
#include "xr/parallel_eyes.h"
#include <doctest/doctest.h>
#include <cmath>

namespace pad = venture::xr::pad_touch;
namespace gp = venture::xr::gamepads;
using venture::controls::find_profile;
using venture::controls::kPadProfilePath;
using venture::controls::resolve;

namespace {
gp::State with(std::initializer_list<gp::Button> buttons) {
  gp::State s;
  for (const auto b : buttons) s.buttons |= 1u << b;
  return s;
}
// Where a pose's -Z ray is `distance` along it.
XrVector3f along(const XrPosef& pose, float distance) {
  const auto way = venture::xr::rotate(pose.orientation, {0, 0, -1});
  return {pose.position.x + way.x * distance, pose.position.y + way.y * distance, pose.position.z + way.z * distance};
}
}  // namespace

TEST_CASE("A gamepad's buttons are the Touch controllers' of their side") {
  const auto controls = resolve(*find_profile(kPadProfilePath), nullptr);
  auto t = pad::touch(with({gp::south, gp::west, gp::start, gp::left_shoulder}), controls);
  CHECK(t[1].primary == 1);    // A
  CHECK(t[0].primary == 1);    // X
  CHECK(t[0].menu == 1);       // Menu is the left controller's
  CHECK(t[1].menu == 0);
  CHECK(t[0].grip == 1);       // the left bumper
  CHECK(t[1].grip == 0);
  CHECK(t[0].secondary == 0);
  gp::State s;
  s.axes[5] = 32767;  // right trigger
  s.axes[0] = 16384;  // left stick half right
  s.axes[1] = -32767; // and all the way up (Android counts down)
  t = pad::touch(s, controls);
  CHECK(t[1].trigger == doctest::Approx(1));
  CHECK(t[0].trigger == 0);
  CHECK(t[0].stick.x == doctest::Approx(0.5).epsilon(0.01));
  CHECK(t[0].stick.y == doctest::Approx(1));
  // The directional pad is the left stick.
  t = pad::touch(with({gp::dpad_left, gp::dpad_up}), controls);
  CHECK(t[0].stick.x == -1);
  CHECK(t[0].stick.y == 1);
  CHECK(t[1].stick.x == 0);
  CHECK_FALSE(pad::in_use({}));
  CHECK(pad::in_use(with({gp::east})));
  CHECK(pad::in_use(s));
  gp::State drift;
  drift.axes[2] = 3000;  // a stick that does not quite return
  CHECK_FALSE(pad::in_use(drift));
}

TEST_CASE("A pad's ray reaches to the panel looked at, and meets its target") {
  const pad::Panel near_panel{{{0, 0, 0, 1}, {0, 0, -1}}, {1.2f, 0.7f}}, far_panel{{{0, 0, 0, 1}, {0, 0, -3}}, {4, 3}};
  const std::array panels{far_panel, near_panel};
  CHECK(pad::reach({0, 0, 0}, {0, 0, -1}, panels, 1.5f) == doctest::Approx(1));
  // Past the near panel's edge: the far one.
  const XrVector3f aside{0.6f, 0, -0.8f};
  CHECK(pad::reach({0, 0, 0}, aside, panels, 1.5f) == doctest::Approx(3 / 0.8f));
  // At nothing: as far as before.
  CHECK(pad::reach({0, 0, 0}, {0, 1, 0}, panels, 1.5f) == doctest::Approx(1.5f));
  const XrPosef head{{0, 0, 0, 1}, {0, 1.6f, 0}};
  const XrVector3f target{0.3f, 1.4f, -1};
  for (const bool left : {true, false}) {
    const auto at = pad::rest(head, left);
    CHECK((at.x < 0) == left);
    CHECK(at.y < head.position.y);
    const auto poses = pad::poses(at, target, left);
    const XrVector3f to{target.x - at.x, target.y - at.y, target.z - at.z};
    const auto hit = along(poses.aim, venture::xr::length(to));
    CHECK(hit.x == doctest::Approx(target.x).epsilon(0.001));
    CHECK(hit.y == doctest::Approx(target.y).epsilon(0.001));
    CHECK(hit.z == doctest::Approx(target.z).epsilon(0.001));
    // The grip is a hand's width from the aim, not at it.
    const XrVector3f apart{poses.grip.position.x - at.x, poses.grip.position.y - at.y, poses.grip.position.z - at.z};
    CHECK(venture::xr::length(apart) > 0.02f);
    CHECK(venture::xr::length(apart) < 0.09f);
  }
}

TEST_CASE("Displays that turn apart give the game parallel eyes with the whole view") {
  const float half = 0.0436f;  // five degrees each
  XrView views[2]{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
  views[0].pose = {{0, std::sin(half), 0, std::cos(half)}, {-0.032f, 0, 0}};
  views[1].pose = {{0, -std::sin(half), 0, std::cos(half)}, {0.032f, 0, 0}};
  for (auto& view : views) view.fov = {-std::atan(1.091f), std::atan(1.091f), std::atan(0.932f), -std::atan(0.932f)};
  REQUIRE(venture::xr::parallel_eyes(views));
  for (int i = 0; i < 4; ++i)
    CHECK((&views[0].pose.orientation.x)[i] == doctest::Approx((&views[1].pose.orientation.x)[i]));
  CHECK(views[0].pose.orientation.w == doctest::Approx(1).epsilon(0.001));
  // Each eye's outer side is wider by the turn, its inner side narrower, mirrored.
  CHECK(views[0].fov.angleLeft * 57.29578f == doctest::Approx(-52.5).epsilon(0.01));
  CHECK(views[0].fov.angleRight * 57.29578f == doctest::Approx(42.5).epsilon(0.01));
  CHECK(views[1].fov.angleLeft == doctest::Approx(-views[0].fov.angleRight));
  CHECK(views[1].fov.angleRight == doctest::Approx(-views[0].fov.angleLeft));
  CHECK(views[0].pose.position.x == doctest::Approx(-0.032f));
  // Already parallel: left as they are.
  const auto fov = views[0].fov;
  CHECK_FALSE(venture::xr::parallel_eyes(views));
  CHECK(views[0].fov.angleLeft == fov.angleLeft);
}

TEST_CASE("A hand's aim comes from its shoulder") {
  const XrPosef head{{0, 0, 0, 1}, {0, 1.6f, 0}};
  // Straight ahead of the right shoulder: the ray goes straight ahead.
  const auto ahead = venture::xr::point_from_shoulder(head, {0.16f, 1.4f, -0.4f}, false);
  const auto way = venture::xr::rotate(ahead.orientation, {0, 0, -1});
  CHECK(way.x == doctest::Approx(0).epsilon(0.001));
  CHECK(way.y == doctest::Approx(0).epsilon(0.001));
  CHECK(way.z == doctest::Approx(-1).epsilon(0.001));
  CHECK(ahead.position.z == doctest::Approx(-0.4f));
  // The same hand of the left arm points to the right, across the body.
  const auto across = venture::xr::rotate(venture::xr::point_from_shoulder(head, {0.16f, 1.4f, -0.4f}, true).orientation, {0, 0, -1});
  CHECK(across.x > 0.4f);
}
