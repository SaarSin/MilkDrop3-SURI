// test_compose.cpp
//
// Phase 17 M3a Task 4: layer composition, joint limits, speed limit and smoothing
// (dance/compose.*; spec 6.7, 7.3-7.6, 9.3, 10.4, 13.1). Runs on the shipped model with the Mixamo descriptor.
// Phase 17 M4 Task 2: the composer split (ComposeLayers, BlendPoses, PostProcess, LayerRegionMask; spec 7.1, 7.4,
// 7.6, 8.5), partly on the shipped library (content/dance).
// Phase 17 layer blend: outgoing layers are composed first (spec 7.5 rule 8).

#include "../mini_test.h"
#include "dance/bind.h"
#include "dance/compose.h"
#include "dance/content_json.h"
#include "dance/motion.h"
#include "figure/figure_model.h"
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

using namespace dance;
namespace fs = std::filesystem;

namespace {

bool Near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

bool LoadShippedRig(RigModel* rig)
{
    fs::path p = fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path()
                 / "content" / "models" / "skeleton" / "skeleton-30k-slim.glb";
    FigureModel m; std::string err;
    if (!LoadFigureFile(p.wstring(), &m, &err)) return false;
    MakeRigModel(m, rig);
    return true;
}

Key K(float c, float x, float y, float z) { Key k; k.count = c; k.value = Vec3{ x, y, z }; return k; }

Track MakeTrack(Joint j, const char* prop, const char* interp, std::vector<Key> keys)
{
    Track t; t.joint = j; t.property = prop; t.interpolation = interp; t.keyframes = keys;
    return t;
}

Motion TracksMotion(const char* id, float dur)
{
    Motion m; m.id = id; m.kind = "tracks"; m.category = "groove"; m.durationCounts = dur; m.loop = true;
    m.intensityMin = 0.3f; m.intensityMax = 1.0f; m.clipBpm = 0; m.rateMin = 0.8f; m.rateMax = 1.25f; m.inPlace = false;
    return m;
}

// a constant rotation on one joint (linear keys, equal ends)
Motion ConstRot(const char* id, Joint j, float x, float y, float z)
{
    Motion m = TracksMotion(id, 1);
    m.tracks.push_back(MakeTrack(j, "rotationDeg", "linear", { K(0, x, y, z), K(1, x, y, z) }));
    m.requiredJoints.push_back(j);
    return m;
}

Motion ClipMotion(const char* id, const char* clip, bool inPlace)
{
    Motion m; m.id = id; m.kind = "clip"; m.category = "groove"; m.durationCounts = 0; m.loop = true;
    m.intensityMin = 0.3f; m.intensityMax = 1.0f; m.clip = clip; m.clipBpm = 0; m.rateMin = 0.8f; m.rateMax = 1.25f;
    m.inPlace = inPlace;
    m.requiredJoints.push_back(Joint::Hips);
    return m;
}

struct Fx {
    RigModel rig;
    Character desc;
    Registry reg;
    BoundCharacter bc;
    bool ok = false;
    int n = 0;
    std::vector<Mat4> g, gN;

    bool Load() {
        ok = LoadShippedRig(&rig) && !rig.joints.empty();
        if (ok) desc = MixamoDescriptor(rig);
        return ok;
    }
    void Bind() {
        BindCharacter(rig, desc, reg, &bc);
        n = (int)rig.joints.size();
        g.assign(n, Mat4Identity());
        gN.assign(n, Mat4Identity());
        ComputeGlobals(rig, bc.order, bc.neutral, &gN);
    }
    int J(Joint j) const { return bc.modelJoint[(int)j]; }
    void Globals(const Pose& p) { ComputeGlobals(rig, bc.order, p, &g); }
    Vec3 Pos(const std::vector<Mat4>& m, int k) const { return Vec3{ m[k].m[12], m[k].m[13], m[k].m[14] }; }
    // the joint's own rotation relative to its neutral local, in character space (planning ruling for 6.7)
    Quat OwnDelta(const Pose& p, int k) {
        Globals(p);
        const int par = rig.joints[k].parent;
        const Mat4& gp = par >= 0 ? g[par] : rig.rootAncestors;
        return Mul(Mat4Rotation(g[k]), Conjugate(Mul(Mat4Rotation(gp), bc.neutral.local[k].r)));
    }
};

ActiveLayer L(int motion, bool accent, float weight, unsigned mask, double count = 0, ClipPlayer* clip = nullptr)
{
    ActiveLayer a;
    a.motion = motion; a.accent = accent; a.weight = weight; a.regionMask = mask; a.count = count; a.clip = clip;
    a.span = 8.f; a.stretch = false;
    return a;
}

Tuning NoSmoothing() { Tuning t; t.smoothingSec = 0; return t; }

bool SameJoint(const JointPose& a, const JointPose& b)
{
    return a.t.x == b.t.x && a.t.y == b.t.y && a.t.z == b.t.z && a.r.x == b.r.x && a.r.y == b.r.y && a.r.z == b.r.z &&
           a.r.w == b.r.w && a.s.x == b.s.x && a.s.y == b.s.y && a.s.z == b.s.z;
}

bool Finite(const JointPose& a)
{
    const float v[10] = { a.t.x, a.t.y, a.t.z, a.r.x, a.r.y, a.r.z, a.r.w, a.s.x, a.s.y, a.s.z };
    for (float f : v) if (!std::isfinite(f)) return false;
    return true;
}

int ClipIndex(const RigModel& rig, const char* name)
{
    for (size_t i = 0; i < rig.clips.size(); i++) if (rig.clips[i].name == name) return (int)i;
    return -1;
}

}  // namespace

TEST(TestCompose_SpecL2)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    Motion acc = TracksMotion("acc", 1);
    acc.tracks.push_back(MakeTrack(Joint::Spine, "rotationDeg", "linear", { K(0, 40, 0, 0), K(1, 40, 0, 0) }));
    acc.tracks.push_back(MakeTrack(Joint::Hips, "translationH", "linear", { K(0, 0, 0.1f, 0), K(1, 0, 0.1f, 0) }));
    acc.requiredJoints = { Joint::Spine, Joint::Hips };
    f.reg.motions.push_back(acc);
    f.Bind();

    PoseComposer pc;
    pc.Bind(f.rig, f.bc, NoSmoothing());
    pc.ResetFilter();
    const ActiveLayer layer = L(0, true, 0.5f, kAllRegions, 0.25);
    Pose out;
    pc.Compose(f.reg, &layer, 1, 1.f, 1.f, 1.f / 60.f, &out);
    CHECK((int)out.local.size() == f.n);
    if ((int)out.local.size() != f.n) return;

    const int spine = f.J(Joint::Spine), hips = f.J(Joint::Hips);
    const Quat d = f.OwnDelta(out, spine);
    const Vec3 e = ToEulerDeg(d);
    CHECK(Near(e.x, 15.f, 0.01f));
    CHECK(Near(e.y, 0.f, 0.01f) && Near(e.z, 0.f, 0.01f));
    CHECK(Near(AngleBetweenDeg(out.local[spine].r, f.bc.neutral.local[spine].r), 15.f, 0.01f));

    f.Globals(out);
    const Vec3 p = f.Pos(f.g, hips), pN = f.Pos(f.gN, hips);
    const float H = f.rig.height;
    CHECK(Near((p.y - pN.y) / H, (float)Tuning().accentMaxH, 1e-4f));
    CHECK(Near(p.x, pN.x, 1e-5f) && Near(p.z, pN.z, 1e-5f));
}

TEST(TestCompose_SpecL3)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    f.reg.motions.push_back(ConstRot("a", Joint::Spine, 90, 0, 0));
    f.reg.motions.push_back(ConstRot("b", Joint::Spine, -90, 0, 0));
    f.Bind();
    const int spine = f.J(Joint::Spine);
    const ActiveLayer la = L(0, false, 1.f, kAllRegions), lb = L(1, false, 1.f, kAllRegions);

    for (int smooth = 0; smooth < 2; smooth++) {
        Tuning t;
        if (!smooth) t.smoothingSec = 0;
        CHECK(Near((float)t.maxJointSpeedDegPerSec, 720.f, 1e-3f));
        PoseComposer pc;
        pc.Bind(f.rig, f.bc, t);
        Pose a, b;
        pc.ResetFilter();
        pc.Compose(f.reg, &la, 1, 1.f, 1.f, 1.f / 60.f, &a);
        if ((int)a.local.size() != f.n) { CHECK(false); return; }
        pc.Compose(f.reg, &lb, 1, 1.f, 1.f, 1.f / 60.f, &b);
        const float moved = AngleBetweenDeg(a.local[spine].r, b.local[spine].r);
        CHECK(moved <= 12.f + 1e-3f);
        if (!smooth) CHECK(moved > 11.9f);   // the speed limit, not something else, holds it back
        else CHECK(moved > 0.1f);
        for (int k = 0; k < f.n; k++) CHECK(AngleBetweenDeg(a.local[k].r, b.local[k].r) <= 12.f + 1e-3f);
    }
}

TEST(TestCompose_SpecL4)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    Motion p = TracksMotion("prim", 2);
    p.tracks.push_back(MakeTrack(Joint::Spine, "rotationDeg", "cubic", { K(0, 10, 5, 0), K(1, -8, 0, 3), K(2, 10, 5, 0) }));
    p.tracks.push_back(MakeTrack(Joint::LeftUpperArm, "rotationDeg", "cubic", { K(0, 0, 0, 30), K(1, 20, 0, 10), K(2, 0, 0, 30) }));
    p.tracks.push_back(MakeTrack(Joint::Hips, "translationH", "linear", { K(0, 0, -0.02f, 0), K(1, 0, 0, 0), K(2, 0, -0.02f, 0) }));
    p.requiredJoints = { Joint::Spine, Joint::LeftUpperArm, Joint::Hips };
    f.reg.motions.push_back(p);
    Motion a = TracksMotion("acc", 1);
    a.tracks.push_back(MakeTrack(Joint::Chest, "rotationDeg", "linear", { K(0, 0, 20, 0), K(1, 0, 20, 0) }));
    a.tracks.push_back(MakeTrack(Joint::Head, "rotationDeg", "linear", { K(0, 12, 0, 0), K(1, 12, 0, 0) }));
    a.requiredJoints = { Joint::Chest, Joint::Head };
    f.reg.motions.push_back(a);
    Motion c = ClipMotion("walk", "Walking", true);
    c.regions = { Region::RightArm, Region::RightLeg };
    f.reg.motions.push_back(c);
    f.Bind();

    Tuning t;
    PoseComposer x, y;
    x.Bind(f.rig, f.bc, t);
    y.Bind(f.rig, f.bc, t);
    ClipPlayer cpx, cpy;
    cpx.Start(); cpy.Start();
    const unsigned core = RegionBit(Region::Core), head = RegionBit(Region::Head), la = RegionBit(Region::LeftArm);
    const unsigned right = RegionBit(Region::RightArm) | RegionBit(Region::RightLeg);
    Pose ox, oy;
    bool allSame = true;
    for (int fr = 0; fr < 90; fr++) {
        const double cnt = fr * 0.05;
        cpx.Advance(1.f / 60.f, 0, 0, 0.8f, 1.25f, 1.f);
        cpy.Advance(1.f / 60.f, 0, 0, 0.8f, 1.25f, 1.f);
        const ActiveLayer fwd[3] = { L(0, false, 0.8f, core | la, cnt), L(1, true, 0.6f, core | head, cnt),
                                     L(2, false, 1.f, right, cnt, &cpx) };
        const ActiveLayer rev[3] = { L(2, false, 1.f, right, cnt, &cpy), L(1, true, 0.6f, core | head, cnt),
                                     L(0, false, 0.8f, core | la, cnt) };
        x.Compose(f.reg, fwd, 3, 0.7f, 0.9f, 1.f / 60.f, &ox);
        y.Compose(f.reg, rev, 3, 0.7f, 0.9f, 1.f / 60.f, &oy);
        if (ox.local.size() != oy.local.size() || (int)ox.local.size() != f.n) { allSame = false; break; }
        for (int k = 0; k < f.n; k++) if (!SameJoint(ox.local[k], oy.local[k])) allSame = false;
    }
    CHECK(allSame);
    bool moved = false;
    for (int k = 0; k < f.n && k < (int)ox.local.size(); k++)
        if (AngleBetweenDeg(ox.local[k].r, f.bc.neutral.local[k].r) > 1.f) moved = true;
    CHECK(moved);
}

TEST(TestCompose_SpecK3)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    f.reg.motions.push_back(ClipMotion("walk", "Walking", true));
    f.Bind();
    CHECK(f.bc.motionUsable.size() == 1 && f.bc.motionUsable[0]);
    PoseComposer pc;
    pc.Bind(f.rig, f.bc, Tuning());
    pc.ResetFilter();
    ClipPlayer cp;
    cp.Start();
    const float dur = f.rig.clips[ClipIndex(f.rig, "Walking")].duration;
    Pose out;
    bool outsideSame = true, headMoved = false;
    for (int fr = 0; fr < 60; fr++) {
        cp.Advance(1.f / 60.f, 0, 0, 0.8f, 1.25f, dur);
        const ActiveLayer layer = L(0, false, 1.f, RegionBit(Region::Head), 0, &cp);
        pc.Compose(f.reg, &layer, 1, 1.f, 1.f, 1.f / 60.f, &out);
        if ((int)out.local.size() != f.n) { CHECK(false); return; }
        for (int k = 0; k < f.n; k++) {
            if (f.bc.modelRegion[k] == Region::Head) {
                if (AngleBetweenDeg(out.local[k].r, f.bc.neutral.local[k].r) > 0.5f) headMoved = true;
            } else if (!SameJoint(out.local[k], f.bc.neutral.local[k])) {
                outsideSame = false;
            }
        }
    }
    CHECK(outsideSame);
    CHECK(headMoved);
    // the fingers belong to the arms (5.1), not to the head or the core
    bool fingerChecked = false;
    for (int k = 0; k < f.n; k++)
        if (f.rig.joints[k].name.find("LeftHandIndex") != std::string::npos) {
            CHECK(f.bc.modelRegion[k] == Region::LeftArm);
            fingerChecked = true;
        }
    CHECK(fingerChecked);
}

TEST(TestCompose_SpecK4)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    f.reg.motions.push_back(ClipMotion("walk", "Walking", true));
    f.Bind();
    PoseComposer pc;
    pc.Bind(f.rig, f.bc, Tuning());
    pc.ResetFilter();
    ClipPlayer cp;
    cp.Start();
    const float dur = f.rig.clips[ClipIndex(f.rig, "Walking")].duration;
    const int hips = f.J(Joint::Hips);
    const Vec3 pN = f.Pos(f.gN, hips);
    const float H = f.rig.height;
    float yMin = 1e9f, yMax = -1e9f, xzErr = 0;
    Pose out;
    for (int fr = 0; fr < 120; fr++) {
        cp.Advance(1.f / 60.f, 0, 0, 0.8f, 1.25f, dur);
        const ActiveLayer layer = L(0, false, 1.f, kAllRegions, 0, &cp);
        pc.Compose(f.reg, &layer, 1, 1.f, 1.f, 1.f / 60.f, &out);
        if ((int)out.local.size() != f.n) { CHECK(false); return; }
        f.Globals(out);
        const Vec3 p = f.Pos(f.g, hips);
        xzErr = std::fmax(xzErr, std::fmax(std::fabs(p.x - pN.x), std::fabs(p.z - pN.z)));
        yMin = std::fmin(yMin, p.y);
        yMax = std::fmax(yMax, p.y);
    }
    CHECK(xzErr <= 1e-4f * H);
    CHECK(yMax - yMin > 0.005f * H);
}

TEST(TestCompose_LimitsOwnRotation)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    JointEntry& neck = f.desc.joints[(int)Joint::Neck];
    neck.hasLimits = true;
    neck.limits.lo[0] = -10; neck.limits.hi[0] = 10;
    neck.limits.lo[1] = -180; neck.limits.hi[1] = 180;
    neck.limits.lo[2] = -180; neck.limits.hi[2] = 180;
    f.reg.motions.push_back(ConstRot("chest", Joint::Chest, 30, 0, 0));
    f.reg.motions.push_back(ConstRot("neck", Joint::Neck, 30, 0, 0));
    f.Bind();
    const int ineck = f.J(Joint::Neck), ihead = f.J(Joint::Head), ichest = f.J(Joint::Chest);
    CHECK(ineck >= 0 && ihead >= 0 && ichest >= 0 && f.bc.hasLimits[ineck]);

    PoseComposer pc;
    pc.Bind(f.rig, f.bc, NoSmoothing());
    Pose out;
    // a 30 degree chest bend: the neck's own delta stays 0, the head follows the chest (no counter-rotation)
    pc.ResetFilter();
    const ActiveLayer bend = L(0, false, 1.f, kAllRegions);
    pc.Compose(f.reg, &bend, 1, 1.f, 1.f, 1.f / 60.f, &out);
    if ((int)out.local.size() != f.n) { CHECK(false); return; }
    CHECK(AngleBetweenDeg(f.OwnDelta(out, ineck), QuatIdentity()) < 0.01f);
    CHECK(AngleBetweenDeg(f.OwnDelta(out, ihead), QuatIdentity()) < 0.01f);
    CHECK(AngleBetweenDeg(out.local[ineck].r, f.bc.neutral.local[ineck].r) < 0.01f);
    f.Globals(out);
    CHECK(Near(AngleBetweenDeg(Mat4Rotation(f.g[ihead]), Mat4Rotation(f.gN[ihead])), 30.f, 0.05f));
    CHECK(Near(AngleBetweenDeg(f.OwnDelta(out, ichest), QuatIdentity()), 30.f, 0.05f));

    // a 30 degree neck track is clamped to 10
    pc.ResetFilter();
    const ActiveLayer nod = L(1, false, 1.f, kAllRegions);
    pc.Compose(f.reg, &nod, 1, 1.f, 1.f, 1.f / 60.f, &out);
    const Vec3 e = ToEulerDeg(f.OwnDelta(out, ineck));
    CHECK(Near(e.x, 10.f, 0.02f));
    CHECK(Near(e.y, 0.f, 0.02f) && Near(e.z, 0.f, 0.02f));
}

TEST(TestCompose_Smoothing)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    f.reg.motions.push_back(ConstRot("step", Joint::Spine, 10, 0, 0));
    f.Bind();
    Tuning t;
    CHECK(Near((float)t.smoothingSec, 0.12f, 1e-6f));
    PoseComposer pc;
    pc.Bind(f.rig, f.bc, t);
    Pose out;
    pc.ResetFilter();
    pc.Compose(f.reg, nullptr, 0, 1.f, 1.f, 0.02f, &out);   // from rest (neutral)
    if ((int)out.local.size() != f.n) { CHECK(false); return; }
    const int spine = f.J(Joint::Spine);
    CHECK(SameJoint(out.local[spine], f.bc.neutral.local[spine]));
    const ActiveLayer layer = L(0, false, 1.f, kAllRegions);
    for (int fr = 0; fr < 6; fr++) pc.Compose(f.reg, &layer, 1, 1.f, 1.f, 0.02f, &out);   // 0.12 s
    const float frac = AngleBetweenDeg(out.local[spine].r, f.bc.neutral.local[spine].r) / 10.f;
    CHECK(Near(frac, 1.f - std::exp(-1.f), 0.02f));
    // dt 0 holds the pose; the next valid frame converges again
    const JointPose held = out.local[spine];
    pc.Compose(f.reg, &layer, 1, 1.f, 1.f, 0.f, &out);
    CHECK(SameJoint(out.local[spine], held));
    pc.Compose(f.reg, &layer, 1, 1.f, 1.f, std::numeric_limits<float>::quiet_NaN(), &out);
    CHECK(SameJoint(out.local[spine], held));
    for (int fr = 0; fr < 100; fr++) pc.Compose(f.reg, &layer, 1, 1.f, 1.f, 0.02f, &out);
    CHECK(Near(AngleBetweenDeg(out.local[spine].r, f.bc.neutral.local[spine].r), 10.f, 0.02f));
}

TEST(TestCompose_ActivityZeroStillMoves)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    f.reg.motions.push_back(ConstRot("knee", Joint::LeftLowerLeg, 25, 0, 0));
    f.Bind();
    CHECK(Near(f.reg.motions[0].intensityMin, 0.3f, 1e-6f) && Near(f.reg.motions[0].intensityMax, 1.f, 1e-6f));
    const int knee = f.J(Joint::LeftLowerLeg);
    PoseComposer pc;
    pc.Bind(f.rig, f.bc, Tuning());
    const ActiveLayer layer = L(0, false, 1.f, kAllRegions);
    Pose o1, o0;
    pc.ResetFilter();
    pc.Compose(f.reg, &layer, 1, 1.f, 1.f, 1.f / 60.f, &o1);
    pc.ResetFilter();
    pc.Compose(f.reg, &layer, 1, 0.f, 1.f, 1.f / 60.f, &o0);
    if ((int)o1.local.size() != f.n || (int)o0.local.size() != f.n) { CHECK(false); return; }
    const float a1 = AngleBetweenDeg(o1.local[knee].r, f.bc.neutral.local[knee].r);
    const float a0 = AngleBetweenDeg(o0.local[knee].r, f.bc.neutral.local[knee].r);
    CHECK(Near(a1, 25.f, 0.02f));
    CHECK(a0 > 0.f);
    CHECK(Near(a0, 0.3f * a1, 0.02f * 0.3f * a1));
    // the intensity factor scales it too (10.4)
    pc.ResetFilter();
    pc.Compose(f.reg, &layer, 1, 0.f, 0.5f, 1.f / 60.f, &o0);
    CHECK(Near(AngleBetweenDeg(o0.local[knee].r, f.bc.neutral.local[knee].r), 0.15f * a1, 0.02f * 0.15f * a1));
}

TEST(TestCompose_NonFiniteJointReverts)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Motion m = TracksMotion("bad", 1);
    m.tracks.push_back(MakeTrack(Joint::LeftLowerArm, "rotationDeg", "linear", { K(0, nan, 0, 0), K(1, nan, 0, 0) }));
    m.tracks.push_back(MakeTrack(Joint::RightLowerArm, "rotationDeg", "step", { K(0, 0, nan, 0), K(1, 0, nan, 0) }));
    m.tracks.push_back(MakeTrack(Joint::Hips, "translationH", "linear", { K(0, nan, 0, 0), K(1, nan, 0, 0) }));
    m.tracks.push_back(MakeTrack(Joint::Spine, "rotationDeg", "linear", { K(0, 20, 0, 0), K(1, 20, 0, 0) }));
    m.requiredJoints = { Joint::LeftLowerArm, Joint::RightLowerArm, Joint::Hips, Joint::Spine };
    f.reg.motions.push_back(m);
    f.Bind();
    PoseComposer pc;
    pc.Bind(f.rig, f.bc, Tuning());
    pc.ResetFilter();
    const ActiveLayer layer = L(0, false, 1.f, kAllRegions, 0.3);
    Pose out;
    for (int fr = 0; fr < 30; fr++) pc.Compose(f.reg, &layer, 1, 1.f, 1.f, 1.f / 60.f, &out);
    if ((int)out.local.size() != f.n) { CHECK(false); return; }
    const int arm = f.J(Joint::LeftLowerArm), rarm = f.J(Joint::RightLowerArm), spine = f.J(Joint::Spine);
    const int hips = f.J(Joint::Hips);
    CHECK(SameJoint(out.local[arm], f.bc.neutral.local[arm]));
    CHECK(SameJoint(out.local[rarm], f.bc.neutral.local[rarm]));
    CHECK(SameJoint(out.local[hips], f.bc.neutral.local[hips]));
    CHECK(AngleBetweenDeg(out.local[spine].r, f.bc.neutral.local[spine].r) > 5.f);
    bool allFinite = true;
    for (int k = 0; k < f.n; k++) if (!Finite(out.local[k])) allFinite = false;
    CHECK(allFinite);
    CHECK(pc.NonFiniteCount() > 0);
    // non-finite inputs never reach the pose
    const ActiveLayer weird = L(0, false, nan, kAllRegions, nan);
    pc.Compose(f.reg, &weird, 1, nan, nan, nan, &out);
    pc.Compose(f.reg, &weird, 1, nan, nan, 1.f / 60.f, &out);
    for (int k = 0; k < f.n; k++) if (!Finite(out.local[k])) allFinite = false;
    CHECK(allFinite);
}

TEST(TestCompose_ClipTimePerLayer)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    f.reg.motions.push_back(ClipMotion("walk", "Walking", true));
    f.Bind();
    const int ci = ClipIndex(f.rig, "Walking");
    const float dur = f.rig.clips[ci].duration;
    PoseComposer pc;
    pc.Bind(f.rig, f.bc, NoSmoothing());
    ClipPlayer a, b;
    a.Start();
    for (int i = 0; i < 20; i++) a.Advance(1.f / 60.f, 0, 0, 0.8f, 1.25f, dur);
    b.Start();
    b.Advance(1.f / 60.f, 0, 0, 0.8f, 1.25f, dur);
    CHECK(std::fabs(a.Time() - b.Time()) > 0.2);
    const ActiveLayer layers[2] = { L(0, false, 1.f, RegionBit(Region::LeftArm), 0, &a),
                                    L(0, false, 1.f, RegionBit(Region::RightArm), 0, &b) };
    Pose out;
    pc.ResetFilter();
    pc.Compose(f.reg, layers, 2, 1.f, 1.f, 1.f / 60.f, &out);
    if ((int)out.local.size() != f.n) { CHECK(false); return; }
    Pose sa = f.bc.neutral, sb = f.bc.neutral;
    SampleClip(f.rig, ci, a.Time(), &sa);
    SampleClip(f.rig, ci, b.Time(), &sb);
    bool leftOk = true, rightOk = true, differ = false;
    for (int k = 0; k < f.n; k++) {
        if (f.bc.modelRegion[k] == Region::LeftArm) {
            if (AngleBetweenDeg(out.local[k].r, sa.local[k].r) > 0.01f) leftOk = false;
            if (AngleBetweenDeg(sa.local[k].r, sb.local[k].r) > 1.f) differ = true;
        }
        if (f.bc.modelRegion[k] == Region::RightArm && AngleBetweenDeg(out.local[k].r, sb.local[k].r) > 0.01f)
            rightOk = false;
    }
    CHECK(leftOk);
    CHECK(rightOk);
    CHECK(differ);
}

TEST(TestCompose_NoAllocation)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    f.reg.motions.push_back(ConstRot("spine", Joint::Spine, 20, 10, 0));
    f.reg.motions.push_back(ClipMotion("walk", "Walking", true));
    Motion acc = TracksMotion("acc", 1);
    acc.tracks.push_back(MakeTrack(Joint::Hips, "translationH", "cubic", { K(0, 0, -0.05f, 0), K(0.5f, 0, 0, 0), K(1, 0, -0.05f, 0) }));
    acc.requiredJoints = { Joint::Hips };
    f.reg.motions.push_back(acc);
    f.Bind();
    PoseComposer pc;
    pc.Bind(f.rig, f.bc, Tuning());
    const size_t sig = pc.CapacitySignature();
    CHECK(sig != 0);
    ClipPlayer cp;
    cp.Start();
    Pose out;
    pc.Compose(f.reg, nullptr, 0, 1.f, 1.f, 1.f / 60.f, &out);   // sizes the caller's pose once
    const size_t outCap = out.local.capacity();
    const float dur = f.rig.clips[ClipIndex(f.rig, "Walking")].duration;
    for (int fr = 0; fr < 600; fr++) {
        cp.Advance(1.f / 60.f, 0, 0, 0.8f, 1.25f, dur);
        const ActiveLayer layers[3] = { L(0, false, 1.f, RegionBit(Region::Core), fr * 0.03),
                                        L(1, false, 1.f, kAllRegions & ~RegionBit(Region::Core), 0, &cp),
                                        L(2, true, 0.7f, RegionBit(Region::Core), fr * 0.03) };
        pc.Compose(f.reg, layers, 3, 0.6f, 0.8f, 1.f / 60.f, &out);
        if (fr % 97 == 0) pc.ResetFilter();
    }
    CHECK(pc.CapacitySignature() == sig);
    CHECK(out.local.capacity() == outCap);
}

// 13.1 (review I1): even a hand-made BoundCharacter whose neutral pose is non-finite, on a rig whose height is NaN,
// composes to a finite pose: the bad joints use their rest pose, H falls back to 1 and the Hips still translate.
TEST(TestCompose_NonFiniteNeutralAndHeight)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Motion m = TracksMotion("dip", 1);
    m.tracks.push_back(MakeTrack(Joint::Hips, "translationH", "linear", { K(0, 0, -0.05f, 0), K(1, 0, -0.05f, 0) }));
    m.tracks.push_back(MakeTrack(Joint::Spine, "rotationDeg", "linear", { K(0, 20, 0, 0), K(1, 20, 0, 0) }));
    m.requiredJoints = { Joint::Hips, Joint::Spine };
    f.reg.motions.push_back(m);
    f.Bind();
    const int hips = f.J(Joint::Hips), chest = f.J(Joint::Chest);
    BoundCharacter bad = f.bc;
    bad.neutral.local[hips].r.x = nan;
    bad.neutral.local[chest].t.y = std::numeric_limits<float>::infinity();
    f.rig.height = nan;
    PoseComposer pc;
    pc.Bind(f.rig, bad, Tuning());
    const ActiveLayer layer = L(0, false, 1.f, kAllRegions, 0.3);
    Pose out;
    for (int fr = 0; fr < 120; fr++) pc.Compose(f.reg, &layer, 1, 1.f, 1.f, 1.f / 60.f, &out);
    if ((int)out.local.size() != f.n) { CHECK(false); return; }
    bool allFinite = true;
    for (int k = 0; k < f.n; k++) if (!Finite(out.local[k])) allFinite = false;
    CHECK(allFinite);
    // the Hips moved down by about 0.05 * 1 (H = 1) in character space
    std::vector<Mat4> go(f.n, Mat4Identity()), gr(f.n, Mat4Identity());
    ComputeGlobals(f.rig, f.bc.order, out, &go);
    Pose ref = out;
    ref.local[hips].t = f.rig.joints[hips].restT;
    ComputeGlobals(f.rig, f.bc.order, ref, &gr);
    const float dy = f.Pos(go, hips).y - f.Pos(gr, hips).y;
    CHECK(Near(dy, -0.05f, 0.005f));
    // the composer's filter state stays finite too: a reset frame and an idle frame are finite
    pc.ResetFilter();
    pc.Compose(f.reg, nullptr, 0, 1.f, 1.f, 1.f / 60.f, &out);
    for (int k = 0; k < f.n; k++) if (!Finite(out.local[k])) allFinite = false;
    CHECK(allFinite);
    CHECK(SameJoint(out.local[hips], JointPose{ f.rig.joints[hips].restT, f.rig.joints[hips].restR, f.rig.joints[hips].restS }));
}

// Ruling I2: the validator rejects clip accents; one that reaches Compose anyway is skipped (no unbounded override).
TEST(TestCompose_ClipAccentSkipped)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    f.reg.motions.push_back(ClipMotion("walk", "Walking", true));
    f.Bind();
    const float dur = f.rig.clips[ClipIndex(f.rig, "Walking")].duration;
    ClipPlayer cp;
    cp.Start();
    for (int i = 0; i < 30; i++) cp.Advance(1.f / 60.f, 0, 0, 0.8f, 1.25f, dur);
    PoseComposer pc;
    pc.Bind(f.rig, f.bc, NoSmoothing());
    const ActiveLayer acc = L(0, true, 0.5f, kAllRegions, 0, &cp);
    Pose out;
    pc.Compose(f.reg, &acc, 1, 1.f, 1.f, 1.f / 60.f, &out);
    if ((int)out.local.size() != f.n) { CHECK(false); return; }
    bool neutral = true;
    for (int k = 0; k < f.n; k++) if (!SameJoint(out.local[k], f.bc.neutral.local[k])) neutral = false;
    CHECK(neutral);
}

// ---- M4 Task 2: the composer split ------------------------------------------------------------

namespace {

fs::path RepoRoot() { return fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path(); }

// the shipped library and model, bound with the descriptor ChooseDescriptor picks (Mixamo)
struct Lib {
    Registry reg;
    RigModel rig;
    BoundCharacter bc;
    int n = 0;
    bool ok = false;

    bool Load() {
        Diagnostics d;
        const bool content = LoadContent(RepoRoot() / "content" / "dance", &reg, &d) && d.items.empty();
        if (!content) printf("  content/dance: %s", d.ToText().c_str());
        ok = content && LoadShippedRig(&rig) && !rig.joints.empty();
        if (!ok) return false;
        DescriptorChoice ch = ChooseDescriptor(rig, "skeleton-30k-slim.glb", nullptr, reg);
        ok = BindCharacter(rig, ch.desc, reg, &bc).status == "OK";
        n = (int)rig.joints.size();
        return ok;
    }
};

Pose SizedPose(int n)
{
    Pose p;
    p.local.assign((size_t)n, JointPose{ Vec3{ 0, 0, 0 }, QuatIdentity(), Vec3{ 1, 1, 1 } });
    return p;
}

bool NearJoint(const JointPose& a, const JointPose& b, float eps)
{
    return Near(a.t.x, b.t.x, eps) && Near(a.t.y, b.t.y, eps) && Near(a.t.z, b.t.z, eps) && Near(a.s.x, b.s.x, eps) &&
           Near(a.s.y, b.s.y, eps) && Near(a.s.z, b.s.z, eps) && std::fabs(std::fabs(Dot(a.r, b.r)) - 1.f) <= eps;
}

}  // namespace

// For 3 shipped phrases (tracks + accent, layer regions, an in-place clip) over 120 frames, ComposeLayers followed by
// PostProcess gives exactly (memcmp) what Compose gives, a ResetFilter in the middle included.
TEST(TestCompose_SplitEqualsCompose)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    const Registry& reg = lib.reg;
    const char* ids[3] = { "house.basic-eight", "chillout.sway-and-float", "core.warmup" };
    for (const char* id : ids) {
        const int pi = reg.FindPhrase(id);
        CHECK(pi >= 0);
        if (pi < 0) continue;
        const Phrase& ph = reg.phrases[pi];
        PoseComposer whole, split;
        whole.Bind(lib.rig, lib.bc, reg.tuning);
        split.Bind(lib.rig, lib.bc, reg.tuning);
        ClipPlayer pw[kMaxComposeLayers], ps[kMaxComposeLayers];
        ActiveLayer aw[kMaxComposeLayers], as[kMaxComposeLayers];
        const Layer* src[kMaxComposeLayers];
        float dur[kMaxComposeLayers];
        bool on[kMaxComposeLayers];
        int nl = 0;
        for (const Layer& l : ph.layers) {
            const int mi = reg.FindMotion(l.motion);
            if (mi < 0 || !lib.bc.motionUsable[mi] || nl >= kMaxComposeLayers) continue;
            const Motion& m = reg.motions[mi];
            ActiveLayer a{};
            a.motion = mi; a.accent = l.role == "accent"; a.weight = l.weight;
            a.regionMask = LayerRegionMask(reg, m, l);
            a.count = 0; a.clip = nullptr; a.span = l.end - l.start; a.stretch = l.stretch;
            dur[nl] = (m.kind == "clip" && lib.bc.motionClip[mi] >= 0) ? lib.rig.clips[lib.bc.motionClip[mi]].duration : 0.f;
            aw[nl] = a; as[nl] = a;
            if (dur[nl] > 0) { aw[nl].clip = &pw[nl]; as[nl].clip = &ps[nl]; }
            src[nl] = &l;
            on[nl] = false;
            nl++;
        }
        CHECK(nl == (int)ph.layers.size());
        const double bpm = 120, dt = 1.0 / 60.0;
        Pose ow, os = SizedPose(lib.n), raw = SizedPose(lib.n);
        bool same = true, moved = false;
        for (int fr = 0; fr < 120; fr++) {
            if (fr == 60) { whole.ResetFilter(); split.ResetFilter(); }
            const double c = std::fmod(bpm / 60.0 * (fr * dt), (double)ph.lengthCounts);
            ActiveLayer lw[kMaxComposeLayers], ls[kMaxComposeLayers];
            int k = 0;
            for (int i = 0; i < nl; i++) {
                const bool now = c >= src[i]->start && c < src[i]->end;
                if (now && !on[i] && dur[i] > 0) { pw[i].Start(); ps[i].Start(); }
                on[i] = now;
                if (!now) continue;
                if (dur[i] > 0) {
                    const Motion& m = reg.motions[aw[i].motion];
                    pw[i].Advance((float)dt, (float)bpm, m.clipBpm, m.rateMin, m.rateMax, dur[i]);
                    ps[i].Advance((float)dt, (float)bpm, m.clipBpm, m.rateMin, m.rateMax, dur[i]);
                }
                aw[i].count = as[i].count = c - src[i]->start;
                lw[k] = aw[i]; ls[k] = as[i];
                k++;
            }
            const float act = 0.5f + 0.4f * (float)std::sin(fr * 0.1), factor = 0.8f + 0.2f * (float)std::cos(fr * 0.07);
            whole.Compose(reg, lw, k, act, factor, (float)dt, &ow);
            split.ComposeLayers(reg, ls, k, act, factor, &raw);
            split.PostProcess(raw, (float)dt, &os);
            if ((int)ow.local.size() != lib.n || (int)os.local.size() != lib.n ||
                std::memcmp(ow.local.data(), os.local.data(), sizeof(JointPose) * (size_t)lib.n) != 0) {
                printf("  %s: frame %d differs\n", id, fr);
                same = false;
                break;
            }
            for (int j = 0; j < lib.n; j++)
                if (AngleBetweenDeg(ow.local[j].r, lib.bc.neutral.local[j].r) > 1.f) moved = true;
        }
        CHECK(same);
        CHECK(moved);
        CHECK(whole.NonFiniteCount() == split.NonFiniteCount());
    }
}

TEST(TestCompose_BlendEndpoints)
{
    const float pi = 3.14159265f;
    const int n = 3;
    Pose a = SizedPose(n), b = SizedPose(n), o = SizedPose(n);
    a.local[0] = JointPose{ Vec3{ 0.1f, -0.2f, 0.3f }, FromEulerDeg(10, 20, 30), Vec3{ 1, 1, 1 } };
    b.local[0] = JointPose{ Vec3{ -0.4f, 0.5f, 0.6f }, FromEulerDeg(-40, 5, 70), Vec3{ 2, 0.5f, 1 } };
    a.local[1] = JointPose{ Vec3{ 1, 2, 3 }, QuatIdentity(), Vec3{ 1, 1, 1 } };
    b.local[1] = JointPose{ Vec3{ 3, 2, 1 }, FromAxisAngle(Vec3{ 1, 0, 0 }, pi / 2), Vec3{ 3, 3, 3 } };
    a.local[2].r = FromAxisAngle(Vec3{ 1, 0, 0 }, pi / 2);
    b.local[2].r = FromAxisAngle(Vec3{ 0, 1, 0 }, pi / 2);

    BlendPoses(a, b, 0.f, &o);
    for (int k = 0; k < n; k++) CHECK(NearJoint(o.local[k], a.local[k], 1e-6f));
    BlendPoses(a, b, 1.f, &o);
    for (int k = 0; k < n; k++) CHECK(NearJoint(o.local[k], b.local[k], 1e-6f));
    // w is clamped to 0..1 (NaN -> 0)
    BlendPoses(a, b, -3.f, &o);
    for (int k = 0; k < n; k++) CHECK(NearJoint(o.local[k], a.local[k], 1e-6f));
    BlendPoses(a, b, 7.f, &o);
    for (int k = 0; k < n; k++) CHECK(NearJoint(o.local[k], b.local[k], 1e-6f));
    BlendPoses(a, b, std::numeric_limits<float>::quiet_NaN(), &o);
    for (int k = 0; k < n; k++) CHECK(NearJoint(o.local[k], a.local[k], 1e-6f));

    BlendPoses(a, b, 0.5f, &o);
    // identity and a 90 degree rotation: 45 degrees from each end; T and S lerped
    CHECK(Near(AngleBetweenDeg(o.local[1].r, a.local[1].r), 45.f, 1e-3f));
    CHECK(Near(AngleBetweenDeg(o.local[1].r, b.local[1].r), 45.f, 1e-3f));
    CHECK(Near(o.local[1].t.x, 2.f, 1e-6f) && Near(o.local[1].t.z, 2.f, 1e-6f) && Near(o.local[1].s.y, 2.f, 1e-6f));
    // 90 degrees about X and 90 degrees about Y: the midpoint of their arc
    const float half = 0.5f * AngleBetweenDeg(a.local[2].r, b.local[2].r);
    CHECK(Near(AngleBetweenDeg(o.local[2].r, a.local[2].r), half, 1e-3f));
    CHECK(Near(AngleBetweenDeg(o.local[2].r, b.local[2].r), half, 1e-3f));
    // two 90 degree rotations about X (90 and 180): 45 degrees from each, 135 from the identity
    const Quat x90 = FromAxisAngle(Vec3{ 1, 0, 0 }, pi / 2), x180 = FromAxisAngle(Vec3{ 1, 0, 0 }, pi);
    Pose c = SizedPose(1), d = SizedPose(1), e = SizedPose(1);
    c.local[0].r = x90; d.local[0].r = x180;
    BlendPoses(c, d, 0.5f, &e);
    CHECK(Near(AngleBetweenDeg(e.local[0].r, x90), 45.f, 1e-3f));
    CHECK(Near(AngleBetweenDeg(e.local[0].r, x180), 45.f, 1e-3f));
    CHECK(Near(AngleBetweenDeg(e.local[0].r, QuatIdentity()), 135.f, 1e-3f));

    // aliasing out == &a is allowed
    Pose al = a;
    BlendPoses(al, b, 0.5f, &al);
    for (int k = 0; k < n; k++) CHECK(SameJoint(al.local[k], o.local[k]));
    // a size mismatch writes nothing
    Pose small = SizedPose(2);
    const Pose before = small;
    BlendPoses(a, b, 0.5f, &small);
    for (int k = 0; k < 2; k++) CHECK(SameJoint(small.local[k], before.local[k]));
    const Pose keep = o;
    BlendPoses(a, SizedPose(2), 0.5f, &o);
    CHECK(o.local.size() == 3);
    for (int k = 0; k < n; k++) CHECK(SameJoint(o.local[k], keep.local[k]));
}

// L3 on the blended path: a 180 degree step between two raw poses, blended at w 0 -> 1 in one frame, moves at most
// 12 degrees in that frame at 60 fps.
TEST(TestCompose_PostProcessAfterBlend)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    f.reg.motions.push_back(ConstRot("a", Joint::Spine, 90, 0, 0));
    f.reg.motions.push_back(ConstRot("b", Joint::Spine, -90, 0, 0));
    f.Bind();
    const int spine = f.J(Joint::Spine), hips = f.J(Joint::Hips);
    const ActiveLayer la = L(0, false, 1.f, kAllRegions), lb = L(1, false, 1.f, kAllRegions);
    for (int smooth = 0; smooth < 2; smooth++) {
        Tuning t;
        if (!smooth) t.smoothingSec = 0;
        PoseComposer pc;
        pc.Bind(f.rig, f.bc, t);
        Pose ra = SizedPose(f.n), rb = SizedPose(f.n), vis = SizedPose(f.n), o1 = SizedPose(f.n), o2 = SizedPose(f.n);
        pc.ComposeLayers(f.reg, &la, 1, 1.f, 1.f, &ra);
        pc.ComposeLayers(f.reg, &lb, 1, 1.f, 1.f, &rb);
        CHECK(Near(AngleBetweenDeg(ra.local[spine].r, rb.local[spine].r), 180.f, 0.01f));
        pc.ResetFilter();
        BlendPoses(ra, rb, 0.f, &vis);
        pc.PostProcess(vis, 1.f / 60.f, &o1);
        BlendPoses(ra, rb, 1.f, &vis);
        pc.PostProcess(vis, 1.f / 60.f, &o2);
        const float moved = AngleBetweenDeg(o1.local[spine].r, o2.local[spine].r);
        CHECK(moved <= 12.f + 1e-3f);
        if (!smooth) CHECK(moved > 11.9f);   // the speed limit, not something else, holds it back
        else CHECK(moved > 0.1f);
        for (int k = 0; k < f.n; k++) CHECK(AngleBetweenDeg(o1.local[k].r, o2.local[k].r) <= 12.f + 1e-3f);
    }
    // a size mismatch writes nothing
    PoseComposer pc;
    pc.Bind(f.rig, f.bc, Tuning());
    const Pose blank = SizedPose(f.n);
    Pose wrong = SizedPose(f.n - 1), out = SizedPose(f.n);
    pc.ComposeLayers(f.reg, &la, 1, 1.f, 1.f, &wrong);
    for (int k = 0; k < f.n - 1; k++) CHECK(SameJoint(wrong.local[k], blank.local[k]));
    pc.PostProcess(wrong, 1.f / 60.f, &out);
    for (int k = 0; k < f.n; k++) CHECK(SameJoint(out.local[k], blank.local[k]));
    Pose raw = SizedPose(f.n);
    pc.ComposeLayers(f.reg, &la, 1, 1.f, 1.f, &raw);
    pc.PostProcess(raw, 1.f / 60.f, &wrong);
    for (int k = 0; k < f.n - 1; k++) CHECK(SameJoint(wrong.local[k], blank.local[k]));
    // a non-finite raw joint (a caller's blend) never reaches the output or the filter state (13.1)
    const float nan = std::numeric_limits<float>::quiet_NaN();
    raw.local[spine].r.x = nan;
    raw.local[hips].t.y = nan;
    const int before = pc.NonFiniteCount();
    pc.ResetFilter();
    pc.PostProcess(raw, 1.f / 60.f, &out);
    pc.PostProcess(raw, 1.f / 60.f, &out);
    bool allFinite = true;
    for (int k = 0; k < f.n; k++) if (!Finite(out.local[k])) allFinite = false;
    CHECK(allFinite);
    CHECK(SameJoint(out.local[spine], f.bc.neutral.local[spine]));
    CHECK(SameJoint(out.local[hips], f.bc.neutral.local[hips]));
    CHECK(pc.NonFiniteCount() > before);
}

// A clip layer passed kAllRegions writes only the clip motion's declared regions (M3a review M2).
TEST(TestCompose_ClipMaskIntersect)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    Motion c = ClipMotion("walk", "Walking", true);
    c.regions = { Region::RightArm, Region::RightLeg };
    f.reg.motions.push_back(c);
    f.Bind();
    const float dur = f.rig.clips[ClipIndex(f.rig, "Walking")].duration;
    PoseComposer pc;
    pc.Bind(f.rig, f.bc, NoSmoothing());
    ClipPlayer cp;
    cp.Start();
    Pose raw = SizedPose(f.n), out;
    bool outsideSame = true, rightMoved = false;
    for (int fr = 0; fr < 60; fr++) {
        cp.Advance(1.f / 60.f, 0, 0, 0.8f, 1.25f, dur);
        const ActiveLayer layer = L(0, false, 1.f, kAllRegions, 0, &cp);
        pc.ComposeLayers(f.reg, &layer, 1, 1.f, 1.f, &raw);
        pc.Compose(f.reg, &layer, 1, 1.f, 1.f, 1.f / 60.f, &out);
        if ((int)out.local.size() != f.n) { CHECK(false); return; }
        for (int k = 0; k < f.n; k++) {
            const Region r = f.bc.modelRegion[k];
            if (r == Region::RightArm || r == Region::RightLeg) {
                if (AngleBetweenDeg(raw.local[k].r, f.bc.neutral.local[k].r) > 0.5f) rightMoved = true;
            } else if (!SameJoint(raw.local[k], f.bc.neutral.local[k]) || !SameJoint(out.local[k], f.bc.neutral.local[k])) {
                outsideSame = false;
            }
        }
    }
    CHECK(outsideSame);
    CHECK(rightMoved);
}

TEST(TestCompose_RegionMaskHelper)
{
    Registry reg;
    Diagnostics d;
    CHECK(LoadContent(RepoRoot() / "content" / "dance", &reg, &d) && d.items.empty());
    const int wave = reg.FindMotion("core.arm-wave"), jack = reg.FindMotion("house.jacking");
    CHECK(wave >= 0 && jack >= 0);
    if (wave < 0 || jack < 0) return;
    Layer l;
    l.motion = "x"; l.role = "primary"; l.start = 0; l.end = 8; l.weight = 1; l.stretch = false;
    CHECK(LayerRegionMask(reg, reg.motions[wave], l) == RegionBit(Region::RightArm));
    CHECK(LayerRegionMask(reg, reg.motions[jack], l) ==
          (RegionBit(Region::Core) | RegionBit(Region::Head) | RegionBit(Region::LeftLeg) | RegionBit(Region::RightLeg)));
    // the layer's regions win when they are set
    l.regions = { Region::LeftLeg };
    CHECK(LayerRegionMask(reg, reg.motions[jack], l) == RegionBit(Region::LeftLeg));
    l.regions = { Region::Head, Region::LeftArm };
    CHECK(LayerRegionMask(reg, reg.motions[wave], l) == (RegionBit(Region::Head) | RegionBit(Region::LeftArm)));
    // clips: their declared regions; a hand-made clip motion without regions covers every region
    l.regions.clear();
    Motion clip = ClipMotion("c", "Walking", true);
    CHECK(LayerRegionMask(reg, clip, l) == kAllRegions);
    clip.regions = { Region::Core, Region::RightLeg };
    CHECK(LayerRegionMask(reg, clip, l) == (RegionBit(Region::Core) | RegionBit(Region::RightLeg)));
    const int walk = reg.FindMotion("clip.walk");
    CHECK(walk >= 0 && LayerRegionMask(reg, reg.motions[walk], l) != 0u);
}

// 7.5 rule 8: an outgoing primary A at weight 1 and an incoming primary B at weight t on one joint give
// slerp(A, B, t), whichever of the two has the lower motion index (outgoing layers are composed first).
TEST(TestCompose_OutgoingFirstGivesCrossfade)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    Motion a = ConstRot("a", Joint::Spine, 20, 0, -10);
    Motion b = ConstRot("b", Joint::Spine, -15, 10, 5);
    a.intensityMin = a.intensityMax = 1.f;
    b.intensityMin = b.intensityMax = 1.f;
    f.reg.motions.push_back(a);
    f.reg.motions.push_back(b);
    f.Bind();
    PoseComposer pc;
    pc.Bind(f.rig, f.bc, NoSmoothing());
    const int spine = f.J(Joint::Spine);
    float worst = 0;
    for (int order = 0; order < 2; order++) {
        const int ma = order == 0 ? 0 : 1, mb = 1 - ma;   // the outgoing motion has the lower, then the higher index
        Pose pa = SizedPose(f.n), pb = SizedPose(f.n), pr = SizedPose(f.n);
        const ActiveLayer la = L(ma, false, 1.f, kAllRegions), lb = L(mb, false, 1.f, kAllRegions);
        pc.ComposeLayers(f.reg, &la, 1, 1.f, 1.f, &pa);
        pc.ComposeLayers(f.reg, &lb, 1, 1.f, 1.f, &pb);
        for (float t : { 0.f, 0.25f, 0.5f, 0.8f, 1.f }) {
            ActiveLayer both[2] = { L(mb, false, t, kAllRegions), L(ma, false, 1.f, kAllRegions) };
            both[1].outgoing = true;
            pc.ComposeLayers(f.reg, both, 2, 1.f, 1.f, &pr);
            const Quat want = Slerp(pa.local[spine].r, pb.local[spine].r, t);
            worst = std::fmax(worst, AngleBetweenDeg(pr.local[spine].r, want));
        }
    }
    printf("  worst deviation from slerp(outgoing, incoming, t): %.6f deg\n", worst);
    CHECK(worst < 1e-4f * 57.2958f);   // 1e-4 rad
}

// 7.5 (review I1): a held outgoing primary A (Spine and Chest) under an incoming primary B that has no Chest track:
// the Chest is mixed toward neutral by B's ramp, and as the ramp reaches 1 the pose reaches B alone (no snap when
// A's tail ends), also at an intensity below 1 and an authored weight below 1.
TEST(TestCompose_TailNoSnapOnUnanimatedJoint)
{
    Fx f;
    CHECK(f.Load());
    if (!f.ok) return;
    Motion a = ConstRot("a", Joint::Spine, 20, 0, -10);
    a.tracks.push_back(MakeTrack(Joint::Chest, "rotationDeg", "linear", { K(0, 15, 5, 0), K(1, 15, 5, 0) }));
    a.requiredJoints.push_back(Joint::Chest);
    Motion b = ConstRot("b", Joint::Spine, -15, 10, 5);
    f.reg.motions.push_back(a);
    f.reg.motions.push_back(b);
    f.Bind();
    PoseComposer pc;
    pc.Bind(f.rig, f.bc, NoSmoothing());
    const int chest = f.J(Joint::Chest), spine = f.J(Joint::Spine);
    const unsigned core = RegionBit(Region::Core);
    float worstEnd = 0, chestMid = -1, chestA = -1;
    for (float activity : { 1.f, 0.f }) {
        for (float wb : { 1.f, 0.7f }) {
            Pose alone = SizedPose(f.n), both = SizedPose(f.n), outOnly = SizedPose(f.n);
            ActiveLayer lb = L(1, false, wb, core);
            pc.ComposeLayers(f.reg, &lb, 1, activity, 1.f, &alone);   // B alone, not blending
            ActiveLayer out = L(0, false, 1.f, core);
            out.outgoing = true; out.holdMask = core; out.baseWeight = 1.f;
            pc.ComposeLayers(f.reg, &out, 1, activity, 1.f, &outOnly);
            for (float r : { 0.5f, 0.9999f }) {   // the last tail frame has a ramp just below 1
                ActiveLayer in = L(1, false, wb * r, core);
                in.ramp = r; in.baseWeight = wb;
                const ActiveLayer two[2] = { in, out };
                pc.ComposeLayers(f.reg, two, 2, activity, 1.f, &both);
                if (r > 0.9f) {
                    for (int k = 0; k < f.n; k++)
                        worstEnd = std::fmax(worstEnd, AngleBetweenDeg(both.local[k].r, alone.local[k].r));
                } else if (activity == 1.f && wb == 1.f) {
                    chestMid = AngleBetweenDeg(both.local[chest].r, f.bc.neutral.local[chest].r);
                    chestA = AngleBetweenDeg(outOnly.local[chest].r, f.bc.neutral.local[chest].r);
                }
            }
        }
    }
    printf("  ramp 0.9999 vs incoming alone: worst %.6f deg; Chest at ramp 0.5: %.3f deg of %.3f (outgoing)\n",
           worstEnd, chestMid, chestA);
    CHECK(spine >= 0 && chest >= 0);
    CHECK(worstEnd < 0.01f);
    CHECK(chestA > 5.f && std::fabs(chestMid - 0.5f * chestA) < 0.05f * chestA);
}
