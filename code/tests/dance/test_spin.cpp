// test_spin.cpp
//
// AIST spike branch: a full turn on the Hips must stay a monotonic full turn when the layer's weight * intensity is
// below 1 (soft timing mode: intensity x0.8, spec 10.4). A slerp from neutral toward the target takes the short way,
// so a delta past 180 degrees would be mirrored and the figure would snap back toward its start facing.

#include "../mini_test.h"
#include "dance/bind.h"
#include "dance/compose.h"
#include "dance/content_json.h"
#include "dance/motion.h"
#include "figure/figure_model.h"
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace dance;
namespace fs = std::filesystem;

namespace {

bool LoadSpinRig(RigModel* rig)
{
    fs::path p = fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path()
                 / "content" / "models" / "skeleton" / "skeleton-30k-slim.glb";
    FigureModel m; std::string err;
    if (!LoadFigureFile(p.wstring(), &m, &err)) return false;
    MakeRigModel(m, rig);
    return true;
}

Key SK(float c, float x, float y, float z) { Key k; k.count = c; k.value = Vec3{ x, y, z }; return k; }

// one full turn in 4 counts, a key every 90 degrees (cubic), plus a small tilt so the swing part is exercised too
Motion SpinMotion()
{
    Motion m; m.id = "spin.hips"; m.kind = "tracks"; m.category = "groove"; m.durationCounts = 4; m.loop = true;
    m.intensityMin = 1.f; m.intensityMax = 1.f; m.clipBpm = 0; m.rateMin = 0.8f; m.rateMax = 1.25f; m.inPlace = false;
    Track t; t.joint = Joint::Hips; t.property = "rotationDeg"; t.interpolation = "cubic";
    t.keyframes = { SK(0, 5, 0, 0), SK(1, 5, 90, 0), SK(2, 5, 180, 0), SK(3, 5, -90, 0), SK(4, 5, 0, 0) };
    m.tracks.push_back(t);
    m.requiredJoints.push_back(Joint::Hips);
    return m;
}

struct SpinResult { double total, maxStep; int reversals; };

// facing yaw of the Hips relative to neutral, sampled at 1/144 s for one cycle at 120 BPM
SpinResult RunSpin(float weight, float intensityFactor)
{
    SpinResult r{ 0, 0, 0 };
    RigModel rig;
    if (!LoadSpinRig(&rig)) return r;
    Registry reg;
    reg.motions.push_back(SpinMotion());
    BoundCharacter bc;
    BindCharacter(rig, MixamoDescriptor(rig), reg, &bc);
    const int hips = bc.modelJoint[(int)Joint::Hips];
    const int n = (int)rig.joints.size();
    std::vector<Mat4> g(n, Mat4Identity());
    Tuning tun; tun.smoothingSec = 0; tun.maxJointSpeedDegPerSec = 3600;
    PoseComposer pc;
    pc.Bind(rig, bc, tun);
    pc.ResetFilter();
    const double dt = 1.0 / 144.0, cps = 120.0 / 60.0;
    Pose out;
    double prev = 0, sign = 0;
    bool have = false;
    for (int f = 0; f * dt * cps <= 4.0 + 1e-9; f++) {
        ActiveLayer a;
        a.motion = 0; a.accent = false; a.weight = weight; a.regionMask = kAllRegions; a.count = f * dt * cps;
        a.clip = nullptr; a.span = 4.f; a.stretch = false;
        pc.Compose(reg, &a, 1, 1.f, intensityFactor, (float)dt, &out);
        ComputeGlobals(rig, bc.order, out, &g);
        const int par = rig.joints[hips].parent;
        const Mat4& gp = par >= 0 ? g[par] : rig.rootAncestors;
        const Quat own = Mul(Mat4Rotation(g[hips]), Conjugate(Mul(Mat4Rotation(gp), bc.neutral.local[hips].r)));
        const Vec3 fwd = Rotate(own, Vec3{ 0, 0, 1 });
        const double y = std::atan2((double)fwd.x, (double)fwd.z) * 180.0 / 3.14159265358979323846;
        if (have) {
            const double d = std::fmod(y - prev + 540.0, 360.0) - 180.0;
            r.total += d;
            if (std::fabs(d) > r.maxStep) r.maxStep = std::fabs(d);
            if (std::fabs(d) > 1e-3) {
                if (sign != 0 && (d > 0) != (sign > 0)) r.reversals++;
                sign = d;
            }
        }
        prev = y; have = true;
    }
    return r;
}

}  // namespace

TEST(TestSpin_FullTurnAtFullWeight)
{
    const SpinResult r = RunSpin(1.f, 1.f);
    printf("  spin w 1.0 i 1.0: total %.1f deg, max step %.2f deg, reversals %d\n", r.total, r.maxStep, r.reversals);
    CHECK(std::fabs(r.total - 360.0) < 2.0);
    CHECK(r.maxStep < 5.0);
    CHECK(r.reversals == 0);
}

TEST(TestSpin_FullTurnAtSoftIntensity)
{
    const SpinResult r = RunSpin(1.f, 0.8f);   // soft timing mode
    printf("  spin w 1.0 i 0.8: total %.1f deg, max step %.2f deg, reversals %d\n", r.total, r.maxStep, r.reversals);
    CHECK(std::fabs(r.total - 360.0) < 2.0);
    CHECK(r.maxStep < 5.0);
    CHECK(r.reversals == 0);
}

TEST(TestSpin_FullTurnAtHalfWeight)
{
    const SpinResult r = RunSpin(0.5f, 1.f);
    printf("  spin w 0.5 i 1.0: total %.1f deg, max step %.2f deg, reversals %d\n", r.total, r.maxStep, r.reversals);
    CHECK(std::fabs(r.total - 360.0) < 2.0);
    CHECK(r.maxStep < 5.0);
    CHECK(r.reversals == 0);
}
