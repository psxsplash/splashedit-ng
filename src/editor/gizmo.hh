// Headless maths behind the viewport's rotate and scale gizmos: quaternion
// helpers the IR does not have, mouse-angle tracking, snapping and the scale
// clamp. No ImGui, so editor_tests can check it.
#pragma once

#include "unitymath.hh"

namespace editor {

// Quaternion.AngleAxis: `radians` about `axis` (need not be unit length).
// Identity for a zero axis.
splash::Quat quatAxisAngle(splash::Vec3 axis, float radians);
// Hamilton product, Unity's a * b: applies b, then a.
splash::Quat quatMul(splash::Quat a, splash::Quat b);
// Unit length; identity when degenerate.
splash::Quat quatNormalize(splash::Quat q);

constexpr float kPi = 3.14159265358979f;

// Angle of (x, y) around (cx, cy) in screen space (y down), radians in (-pi, pi].
float screenAngle(float cx, float cy, float x, float y);
// The step from angle `prev` to angle `now`, both from screenAngle, taken the
// short way round, so summing steps tracks a drag past +-180 degrees.
float angleStep(float prev, float now);

// Rounds `v` to the nearest multiple of `step` (step <= 0 leaves v alone).
float snapTo(float v, float step);

// What the gizmos' drags snap to: moves to multiples of `move` metres in the
// world, turns to `turn` degrees, scales to `scale`. Any of them 0 or less
// snaps nothing.
struct SnapSteps {
    float move = 0.25f, turn = 15, scale = 0.1f;
    bool operator==(const SnapSteps&) const = default;
};
// Each step held to what its field takes; one that is not a number becomes the usual one.
SnapSteps clampSnapSteps(SnapSteps s);
constexpr float kMinMoveSnap = 0.01f, kMaxMoveSnap = 100, kMinTurnSnap = 0.1f, kMaxTurnSnap = 180,
                kMinScaleSnap = 0.01f, kMaxScaleSnap = 10;
// Smallest scale magnitude the gizmo produces: a scale never reaches zero.
constexpr float kMinScale = 0.01f;

// The rotate gizmo's angle in degrees for an accumulated drag of `radians`,
// snapped to multiples of `step` degrees (0: not snapped).
float rotateDragDegrees(float radians, float step);

// Keeps a scale component away from zero: its magnitude is at least
// kMinScale and its sign is that of `reference` (the value before the drag),
// so dragging never collapses or mirrors an object. A zero reference counts
// as positive.
float clampScale(float v, float reference);

// One scale component after an axis drag: `start` times `factor`, snapped to
// multiples of `step` (0: not snapped), then clamped (see clampScale).
float scaleAxis(float start, float factor, float step);

// Every component times `factor` (the uniform centre handle). The factor, not
// the components, is snapped to `step`, so the proportions survive. Clamped
// per component.
splash::Vec3 scaleUniform(splash::Vec3 start, float factor, float step);

// A plane handle: components `a` and `b` scaled together as scaleUniform
// scales all three (the factor snapped, each clamped); the third is left
// as it was.
splash::Vec3 scalePlane(splash::Vec3 start, int a, int b, float factor, float step);

// The inspector's Scale field with its lock on: component `axis` was given
// `value`, and every component is multiplied by the same factor,
// value / start[axis], so the proportions of `start` (the scale when the
// edit began) are kept, sign included. A zero start component has no
// proportion to keep: when all three are zero they all take `value`,
// otherwise that component alone changes. Not clamped: the field takes
// zero and negative scales typed by hand.
splash::Vec3 lockedScale(splash::Vec3 start, int axis, float value);

}  // namespace editor
