// pose.h
//
// Phase 17 M1: character-space pose maths (spec 6.1, 6.4, 6.7).
#pragma once

#include "dance/mat4.h"
#include "dance/quat.h"
#include "dance/rig.h"
#include <vector>

namespace dance {

struct JointPose { Vec3 t; Quat r; Vec3 s; };
struct Pose { std::vector<JointPose> local; };            // one per RigModel joint

Pose RestPose(const RigModel& rig);

// One parent-first sweep. rotDelta / transH are per model joint (nullptr = none; identity / zero = none).
// correction: per model joint (nullptr = identity). globalsOut (optional) receives G_j for every joint.
void ApplyCharacterDeltas(const RigModel& rig, const std::vector<int>& order,
                          const Quat* rotDelta, const Vec3* transH, const Quat* correction,
                          Pose* pose, std::vector<Mat4>* globalsOut);

void ComputeGlobals(const RigModel& rig, const std::vector<int>& order, const Pose& pose, std::vector<Mat4>* out);

struct LimitsDeg { float lo[3]; float hi[3]; };            // x, y, z in character-space Euler (6.3)
Quat LimitRelativeRotation(const Quat& relative, const LimitsDeg& lim);   // ToEulerDeg, clamp, FromEulerDeg
Vec3 ClampAccentDeg(const Vec3& eulerDeg, float weight, float maxDeg);    // each component (v*weight) clamped to +-maxDeg

} // namespace dance
