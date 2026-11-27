// test_clip.cpp
//
// Phase 17 M3a Task 2: clip sampling, tempo-matched clip playback and the clip-based neutral pose
// (dance/motion.*, dance/bind.cpp; spec 5.2, 6.1, 9.2). Reads the shipped model for the sampling tests.

#include "../mini_test.h"
#include "dance/bind.h"
#include "dance/motion.h"
#include "figure/figure_model.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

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

int ClipIndex(const RigModel& rig, const char* name)
{
    for (size_t i = 0; i < rig.clips.size(); i++) if (rig.clips[i].name == name) return (int)i;
    return -1;
}

// a three-joint rig with one hand-made clip (Hips: linear T, step S)
RigModel TinyRig()
{
    RigModel rig;
    rig.rootAncestors = Mat4Identity();
    rig.height = 1.f;
    for (int i = 0; i < 3; i++) {
        RigJoint j;
        j.name = i == 0 ? "Hips" : (i == 1 ? "A" : "B");
        j.parent = i == 0 ? -1 : 0;
        j.restT = { 0, (float)i, 0 };
        j.restR = QuatIdentity();
        j.restS = { 1, 1, 1 };
        rig.joints.push_back(j);
    }
    RigClip c;
    c.name = "C";
    c.duration = 1.f;
    c.animatedJoints.push_back(0);
    RigTrack t;
    t.joint = 0; t.path = RigTrack::T; t.step = false;
    t.times = { 0.f, 0.5f };
    t.values = { 0, 0, 0, 2, 4, 6 };
    c.tracks.push_back(t);
    RigTrack s = t;
    s.step = true;
    s.path = RigTrack::S;
    s.values = { 1, 1, 1, 3, 3, 3 };
    c.tracks.push_back(s);
    rig.clips.push_back(c);
    return rig;
}

float RunRate(ClipPlayer* p, float bpmS, float clipBpm, int frames, float dt)
{
    for (int i = 0; i < frames; i++) p->Advance(dt, bpmS, clipBpm, 0.8f, 1.25f, 4.f);
    return p->Rate();
}

} // namespace

TEST(TestClip_SpecK2)
{
    ClipPlayer p;
    p.Start();
    p.Advance(0.016f, 100.f, 95.f, 0.8f, 1.25f, 4.f);
    CHECK(Near(p.Rate(), 100.f / 95.f, 1e-3f));

    ClipPlayer q;
    q.Start();
    q.Advance(0.016f, 160.f, 95.f, 0.8f, 1.25f, 4.f);
    CHECK(Near(q.Rate(), 1.25f, 1e-6f));

    ClipPlayer s;
    s.Start();
    s.Advance(0.016f, 100.f, 95.f, 0.8f, 1.25f, 4.f);
    float prev = s.Rate();
    const float dt = 0.016f;
    for (int i = 0; i < 400; i++) {
        s.Advance(dt, 128.f, 95.f, 0.8f, 1.25f, 4.f);
        CHECK(std::fabs(s.Rate() - prev) <= 0.5f * dt + 1e-6f);
        prev = s.Rate();
    }
    CHECK(Near(prev, 1.25f, 1e-5f));
}

TEST(TestClip_RateClampAndSlew)
{
    ClipPlayer a; a.Start();
    CHECK(Near(RunRate(&a, 60.f, 120.f, 1, 0.016f), 0.8f, 1e-6f));
    ClipPlayer b; b.Start();
    CHECK(Near(RunRate(&b, 220.f, 95.f, 1, 0.016f), 1.25f, 1e-6f));

    ClipPlayer c; c.Start();
    c.Advance(0.016f, 95.f, 95.f, 0.8f, 1.25f, 4.f);
    CHECK(Near(c.Rate(), 1.f, 1e-6f));
    const float before = c.Rate();
    c.Advance(0.02f, 190.f, 95.f, 0.8f, 1.25f, 4.f);
    CHECK(std::fabs(c.Rate() - before) <= 0.5f * 0.02f + 1e-6f);
    CHECK(c.Rate() > before);

    // clipBpm 0 or bpmS 0 -> rate 1
    ClipPlayer d; d.Start();
    CHECK(Near(RunRate(&d, 150.f, 0.f, 1, 0.016f), 1.f, 1e-6f));
    ClipPlayer e; e.Start();
    CHECK(Near(RunRate(&e, 0.f, 95.f, 1, 0.016f), 1.f, 1e-6f));

    // time advances by dt*rate and wraps (dt clamps to 0.25)
    ClipPlayer w; w.Start();
    for (int i = 0; i < 100; i++) w.Advance(0.2f, 0.f, 0.f, 0.8f, 1.25f, 1.5f);
    CHECK(w.Time() >= 0 && w.Time() < 1.5);
    CHECK(std::fabs(w.Time() - std::fmod(100 * (double)0.2f, 1.5)) < 1e-4);
}

TEST(TestClip_SampleMatchesKeys)
{
    RigModel rig;
    CHECK(LoadShippedRig(&rig));
    const int ci = ClipIndex(rig, "Idle_02");
    CHECK(ci >= 0);
    if (ci < 0) return;
    const RigClip& c = rig.clips[ci];
    const RigTrack* tr = nullptr;
    for (const RigTrack& t : c.tracks)
        if (t.path == RigTrack::R && t.times.size() >= 3 && !t.step) { tr = &t; break; }
    CHECK(tr != nullptr);
    if (!tr) return;
    const size_t k = tr->times.size() / 2;
    Pose p = RestPose(rig);
    SampleClip(rig, ci, (double)tr->times[k], &p);
    const float* v = &tr->values[k * 4];
    const Quat want = { v[0], v[1], v[2], v[3] };
    const Quat got = p.local[tr->joint].r;
    CHECK(Near(got.x, want.x, 1e-5f) && Near(got.y, want.y, 1e-5f) && Near(got.z, want.z, 1e-5f) && Near(got.w, want.w, 1e-5f));

    const float* v2 = &tr->values[(k + 1) * 4];
    const Quat next = { v2[0], v2[1], v2[2], v2[3] };
    const double mid = 0.5 * ((double)tr->times[k] + (double)tr->times[k + 1]);
    SampleClip(rig, ci, mid, &p);
    const Quat expect = Slerp(want, next, 0.5f);
    CHECK(AngleBetweenDeg(p.local[tr->joint].r, expect) < 0.01f);
}

TEST(TestClip_WrapsAndStep)
{
    RigModel rig = TinyRig();
    Pose a = RestPose(rig), b = RestPose(rig);
    SampleClip(rig, 0, 1.1, &a);
    SampleClip(rig, 0, 0.1, &b);
    CHECK(Near(a.local[0].t.y, b.local[0].t.y, 1e-5f));
    CHECK(Near(a.local[0].t.y, 0.8f, 1e-5f));   // 0.1/0.5 * 4
    SampleClip(rig, 0, -0.9, &a);               // negative time wraps too
    CHECK(Near(a.local[0].t.y, 0.8f, 1e-5f));

    // step S holds the earlier key until the next one; linear T is mid-way
    Pose s = RestPose(rig);
    SampleClip(rig, 0, 0.25, &s);
    CHECK(Near(s.local[0].t.z, 3.f, 1e-5f));
    CHECK(Near(s.local[0].s.x, 1.f, 1e-6f));
    // after the last key both hold the last key
    SampleClip(rig, 0, 0.75, &s);
    CHECK(Near(s.local[0].s.x, 3.f, 1e-6f));
    CHECK(Near(s.local[0].t.z, 6.f, 1e-5f));
}

TEST(TestClip_UnanimatedJointsKeepNeutral)
{
    RigModel rig = TinyRig();
    Pose p = RestPose(rig);
    p.local[1].t = { 7, 8, 9 };
    p.local[2].r = Normalize({ 0.1f, 0.2f, 0.3f, 0.9f });
    const JointPose j1 = p.local[1], j2 = p.local[2];
    SampleClip(rig, 0, 0.3, &p);
    CHECK(p.local[1].t.x == j1.t.x && p.local[1].t.y == j1.t.y && p.local[1].t.z == j1.t.z);
    CHECK(p.local[2].r.x == j2.r.x && p.local[2].r.y == j2.r.y && p.local[2].r.z == j2.r.z && p.local[2].r.w == j2.r.w);
    CHECK(p.local[0].t.y != 0.f);
    // bad clip index / short pose do nothing
    Pose q = RestPose(rig);
    SampleClip(rig, 5, 0.3, &q);
    Pose shortP; shortP.local.resize(1);
    SampleClip(rig, 0, 0.3, &shortP);
    CHECK(q.local[0].t.y == 0.f);
}

TEST(TestBind_NeutralFromClip)
{
    RigModel rig;
    CHECK(LoadShippedRig(&rig));
    if (rig.joints.empty()) return;
    const Character d = MixamoDescriptor(rig);
    CHECK(d.neutralClip == "Idle_02");
    BoundCharacter bc;
    Registry reg;
    BindCharacter(rig, d, reg, &bc);
    Pose want = RestPose(rig);
    SampleClip(rig, ClipIndex(rig, "Idle_02"), 0.0, &want);
    CHECK(bc.neutral.local.size() == want.local.size());
    bool differsFromRest = false;
    const Pose rest = RestPose(rig);
    for (size_t i = 0; i < want.local.size() && i < bc.neutral.local.size(); i++) {
        const JointPose& a = bc.neutral.local[i];
        const JointPose& b = want.local[i];
        CHECK(Near(a.t.x, b.t.x, 1e-5f) && Near(a.t.y, b.t.y, 1e-5f) && Near(a.t.z, b.t.z, 1e-5f));
        CHECK(Near(a.r.x, b.r.x, 1e-5f) && Near(a.r.y, b.r.y, 1e-5f) && Near(a.r.z, b.r.z, 1e-5f) && Near(a.r.w, b.r.w, 1e-5f));
        CHECK(Near(a.s.x, b.s.x, 1e-5f) && Near(a.s.y, b.s.y, 1e-5f) && Near(a.s.z, b.s.z, 1e-5f));
        if (AngleBetweenDeg(b.r, rest.local[i].r) > 0.1f) differsFromRest = true;
    }
    CHECK(differsFromRest);
}

// user 2026-11-26: "the figure leans to its right instead of facing me" - Idle_02 frame 0 (the neutral pose) stands
// turned (chest -12 degrees). The neutral stays exactly the clip's (captured steps rest on it); the output turns the
// whole figure at the hips (BoundCharacter::facing) so the chest faces the camera like the rest pose.
static float YawDeg(const Mat4& g)
{
    const Vec3 f = Mat4TransformDir(g, { 0, 0, 1 });
    return std::atan2(f.x, f.z) * 57.29578f;
}

TEST(TestBind_NeutralClipFacesFront)
{
    RigModel rig;
    CHECK(LoadShippedRig(&rig));
    if (rig.joints.empty()) return;
    Character c = MixamoDescriptor(rig);
    CHECK(c.neutralClip == "Idle_02");
    BoundCharacter bc;
    Registry reg;
    BindCharacter(rig, c, reg, &bc);
    // the neutral is the clip's sample, untouched
    Pose clip = RestPose(rig);
    const int ci = ClipIndex(rig, "Idle_02");
    CHECK(ci >= 0);
    if (ci < 0) return;
    SampleClip(rig, ci, 0.0, &clip);
    for (size_t k = 0; k < rig.joints.size(); k++) CHECK(AngleBetweenDeg(bc.neutral.local[k].r, clip.local[k].r) < 0.01f);
    // the output turn: at the hips, and with it the chest faces front
    const int hips = bc.modelJoint[(int)Joint::Hips], chest = bc.modelJoint[(int)Joint::Chest];
    CHECK(bc.facingJoint == hips && hips >= 0 && chest >= 0);
    if (hips < 0 || chest < 0) return;
    Pose turned = bc.neutral;
    turned.local[hips].r = Normalize(Mul(bc.facing, turned.local[hips].r));
    turned.local[hips].t = Rotate(bc.facing, turned.local[hips].t);
    std::vector<Mat4> restG(rig.joints.size()), before(rig.joints.size()), after(rig.joints.size());
    ComputeGlobals(rig, bc.order, RestPose(rig), &restG);
    ComputeGlobals(rig, bc.order, bc.neutral, &before);
    ComputeGlobals(rig, bc.order, turned, &after);
    float d0 = YawDeg(before[chest]) - YawDeg(restG[chest]), d1 = YawDeg(after[chest]) - YawDeg(restG[chest]);
    printf("  neutral chest facing %.1f deg, after the output turn %.1f deg (turn %.1f)\n", d0, d1, bc.facingDeg);
    CHECK(std::fabs(d0) > 5.f);   // Idle_02 stands turned
    CHECK(std::fabs(d1) < 1.f);
    // a rigid turn: the feet keep their height
    const int foot = bc.modelJoint[(int)Joint::LeftFoot];
    if (foot >= 0) {
        const float y0 = Mat4TransformPoint(before[foot], { 0, 0, 0 }).y, y1 = Mat4TransformPoint(after[foot], { 0, 0, 0 }).y;
        CHECK(std::fabs(y0 - y1) < 1e-4f);
    }
}
