// Meshes that face the camera (MeshComponent::facing, splashpack GameObject
// flag bits 18 and 19). psxsplash (src/render/facing.hh) draws such a mesh with the
// object's heading, its turn about world Y, replaced by the camera's; tilt,
// roll and scale stay, and the object's own rotation is left alone. The front
// is local +Z, what Lua's Entity.GetForward returns.
//
// The turn follows the direction the camera looks, not the point it stands at.
// A flat mesh is then at one depth all over (Full, or Upright under a level
// camera), and the console's affine texture mapping does not warp it.
#pragma once

#include <vector>

#include "scene.hh"
#include "unitymath.hh"

namespace splash {

// How the object's mesh faces the camera on the console: its own setting, or
// None where it cannot (facingProblem).
Facing facingOf(const Object& o);
// Why an object with Facing set does not turn ("a skinned mesh"), or empty.
std::string facingProblem(const Object& o);

// The rotation whose right, up and forward these are (unit, Unity space).
Quat axesRotation(Vec3 right, Vec3 up, Vec3 forward);

// `rotation` without its heading: where the front points on the ground, or
// where the top does when the front points straight up or down.
Quat withoutHeading(Quat rotation);

// The object as it is drawn under a camera of world rotation `camera` (+Z the
// way it looks, +Y up on screen): unchanged unless it faces the camera.
FlatObject facedObject(const FlatObject& fo, Quat camera);

// The object at eight headings round the circle, or empty unless it faces the
// camera: what baked light and occlusion average over, since the mesh has no
// heading of its own to be lit at.
std::vector<FlatObject> facingTurns(const FlatObject& fo);

// World bounds of these mesh-space points under every camera there can be.
// `facing` must not be None and `count` not 0.
Bounds facingBounds(Facing facing, const Mat34& localToWorld, const Vec3* points, size_t count);

}  // namespace splash
