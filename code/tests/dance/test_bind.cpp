// test_bind.cpp
//
// Phase 17 M1 Task 5: descriptor choice and character binding (spec 5.2, 5.3, 6.4, 9.1).

#include "../mini_test.h"
#include "dance/bind.h"
#include "dance/content_json.h"
#include "dance/motion.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <filesystem>
#include <fstream>

using namespace dance;
namespace fs = std::filesystem;

namespace {

fs::path FixtureDir() { return fs::path(__FILE__).parent_path() / "fixtures"; }

RigModel LoadFixtureRig()
{
    std::ifstream f(FixtureDir() / "rigs" / "meshy-skeleton-67.json", std::ios::binary);
    nlohmann::json j = nlohmann::json::parse(f);
    RigModel rig;
    rig.rootAncestors = Mat4Identity();
    for (int i = 0; i < 16; i++) rig.rootAncestors.m[i] = j["rootAncestors"][i].get<float>();
    rig.height = j["height"].get<float>();
    for (const auto& e : j["joints"]) {
        RigJoint r;
        r.name = e["name"].get<std::string>();
        r.parent = e["parent"].get<int>();
        r.restT = { e["t"][0].get<float>(), e["t"][1].get<float>(), e["t"][2].get<float>() };
        r.restR = { e["r"][0].get<float>(), e["r"][1].get<float>(), e["r"][2].get<float>(), e["r"][3].get<float>() };
        r.restS = { e["s"][0].get<float>(), e["s"][1].get<float>(), e["s"][2].get<float>() };
        rig.joints.push_back(r);
    }
    for (const auto& c : j["clips"]) {
        RigClip rc;
        rc.name = c["name"].get<std::string>();
        rc.duration = c["duration"].get<float>();
        for (const auto& a : c["animatedJoints"]) rc.animatedJoints.push_back(a.get<int>());
        rig.clips.push_back(rc);
    }
    return rig;
}

Registry LoadGood()
{
    Registry r;
    Diagnostics d;
    LoadContent(FixtureDir() / "content-good", &r, &d);
    return r;
}

RigJoint MakeJoint(const char* name, int parent, Vec3 t)
{
    RigJoint j;
    j.name = name; j.parent = parent; j.restT = t; j.restR = QuatIdentity();
    j.restS = { 1, 1, 1 };
    return j;
}

RigModel MakeRig()
{
    RigModel rig;
    rig.rootAncestors = Mat4Identity();
    rig.height = 1.0f;
    return rig;
}

RigModel DogRig()
{
    RigModel rig = MakeRig();
    rig.joints.push_back(MakeJoint("root", -1, { 0, 0, 0 }));
    rig.joints.push_back(MakeJoint("dog_neck_01", 0, { 0, 1, 0 }));
    rig.joints.push_back(MakeJoint("dog_head", 1, { 0, 0.2f, 0 }));
    return rig;
}

int FindJoint(const RigModel& rig, const char* name)
{
    for (size_t i = 0; i < rig.joints.size(); i++) if (rig.joints[i].name == name) return (int)i;
    return -1;
}

int FindClip(const RigModel& rig, const char* name)
{
    for (size_t i = 0; i < rig.clips.size(); i++) if (rig.clips[i].name == name) return (int)i;
    return -1;
}

const MotionCheck* FindMotionCheck(const CompatibilityReport& r, const char* id)
{
    for (const MotionCheck& m : r.motions) if (m.id == id) return &m;
    return nullptr;
}

bool Has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

Character MakeChar(const char* id, const char* file, const char* prefix)
{
    Character c;
    c.id = id;
    if (file) c.matchFile = file;
    if (prefix) c.matchJointPrefix = prefix;
    return c;
}

}  // namespace

TEST(TestBind_SpecR1)
{
    RigModel rig = LoadFixtureRig();
    CHECK(rig.joints.size() == 67);
    CHECK(MixamoMatchCount(rig) == 19);
    Registry empty;
    DescriptorChoice ch = ChooseDescriptor(rig, "skeleton-30k-slim.glb", nullptr, empty);
    CHECK(ch.source == "mixamo");
    BoundCharacter bc;
    CompatibilityReport rep = BindCharacter(rig, ch.desc, empty, &bc);
    CHECK(rep.status == "OK");
    CHECK(rep.mapped.size() == 19);
    CHECK(rep.missing.empty());
    CHECK(bc.modelJoint[(int)Joint::Chest] == FindJoint(rig, "mixamorig:Spine2"));
    CHECK(bc.modelJoint[(int)Joint::Spine] == FindJoint(rig, "mixamorig:Spine"));
    int spine1 = FindJoint(rig, "mixamorig:Spine1");
    CHECK(spine1 >= 0);
    for (int i = 0; i < (int)Joint::Count; i++) CHECK(bc.modelJoint[i] != spine1);
}

TEST(TestBind_SpecR2)
{
    RigModel rig = LoadFixtureRig();   // root joint "mixamorig:Hips"
    Registry reg;
    reg.characters.push_back(MakeChar("c.file", "model.glb", nullptr));
    reg.characters.push_back(MakeChar("c.prefix", nullptr, "mixamorig:"));
    Character sidecar = MakeChar("sidecar", nullptr, nullptr);
    sidecar.hasJoint[(int)Joint::Hips] = true;
    sidecar.joints[(int)Joint::Hips].bone = "mixamorig:Hips";

    CHECK(ChooseDescriptor(rig, "model.glb", &sidecar, reg).source == "sidecar");
    CHECK(ChooseDescriptor(rig, "model.glb", &sidecar, reg).desc.id == "sidecar");
    DescriptorChoice c2 = ChooseDescriptor(rig, "model.glb", nullptr, reg);
    CHECK(c2.source == "match.file");
    CHECK(c2.desc.id == "c.file");
    reg.characters.erase(reg.characters.begin());
    DescriptorChoice c3 = ChooseDescriptor(rig, "model.glb", nullptr, reg);
    CHECK(c3.source == "match.jointPrefix");
    CHECK(c3.desc.id == "c.prefix");
    reg.characters.clear();
    CHECK(ChooseDescriptor(rig, "model.glb", nullptr, reg).source == "mixamo");

    RigModel rig2 = MakeRig();
    rig2.joints.push_back(MakeJoint("Hips", -1, { 0, 0, 0 }));
    CHECK(ChooseDescriptor(rig2, "x.glb", nullptr, reg).source == "generic");
}

TEST(TestBind_SpecR3)
{
    Registry reg = LoadGood();
    CHECK(reg.FindCharacter("char.dog-head") >= 0);
    RigModel rig = DogRig();
    const Character& dog = reg.characters[reg.FindCharacter("char.dog-head")];
    BoundCharacter bc;
    CompatibilityReport rep = BindCharacter(rig, dog, reg, &bc);
    CHECK(rep.status == "OK");
    CHECK(rep.mapped.size() == 2);
    CHECK(bc.modelJoint[(int)Joint::Neck] == 1);
    CHECK(bc.modelJoint[(int)Joint::Head] == 2);
    CHECK(bc.modelJoint[(int)Joint::Hips] == -1);
    const MotionCheck* nod = FindMotionCheck(rep, "core.head-nod");
    CHECK(nod && nod->usable && nod->reason.empty());
    const MotionCheck* knee = FindMotionCheck(rep, "core.knee-bounce");
    CHECK(knee && !knee->usable && knee->reason == "MISSING_JOINT LeftUpperLeg");
    CHECK(rep.motions.size() == reg.motions.size());
    CHECK(bc.hasLimits[1] && bc.limits[1].hi[1] == 30.0f);
    CHECK(rep.phrasesPerStyle.size() == reg.styles.size());
}

TEST(TestBind_SpecR4)
{
    Registry reg;
    RigModel empty = MakeRig();
    BoundCharacter bc;
    CHECK(BindCharacter(empty, GenericDescriptor(empty), reg, &bc).status == "RIG_UNSUPPORTED");
    RigModel ab = MakeRig();
    ab.joints.push_back(MakeJoint("a", -1, { 0, 0, 0 }));
    ab.joints.push_back(MakeJoint("b", 0, { 0, 1, 0 }));
    CHECK(BindCharacter(ab, GenericDescriptor(ab), reg, &bc).status == "RIG_UNSUPPORTED");
    DescriptorChoice ch = ChooseDescriptor(ab, "ab.glb", nullptr, reg);
    CHECK(ch.source == "generic");
    CHECK(BindCharacter(ab, ch.desc, reg, &bc).status == "RIG_UNSUPPORTED");
}

TEST(TestBind_ClipBinding)
{
    RigModel rig = LoadFixtureRig();
    Registry reg = LoadGood();
    Character mx = MixamoDescriptor(rig);
    BoundCharacter bc;
    CompatibilityReport rep = BindCharacter(rig, mx, reg, &bc);
    int idle = reg.FindMotion("core.idle-clip");
    CHECK(idle >= 0);
    const MotionCheck* mc = FindMotionCheck(rep, "core.idle-clip");
    CHECK(mc && mc->usable);
    CHECK(bc.motionClip[idle] == FindClip(rig, "Idle_02"));
    CHECK(bc.motionClip[idle] >= 0);
    CHECK(bc.motionUsable[idle]);

    // a missing clip
    Motion nope = reg.motions[idle];
    nope.id = "t.nope"; nope.clip = "Nope";
    reg.motions.push_back(nope);
    // a clip that animates no head joint
    RigModel rig2 = rig;
    RigClip hands;
    hands.name = "HandsOnly"; hands.duration = 1.0f;
    hands.animatedJoints.push_back(FindJoint(rig, "mixamorig:LeftHand"));
    rig2.clips.push_back(hands);
    Motion emp = reg.motions[idle];
    emp.id = "t.empty"; emp.clip = "HandsOnly"; emp.regions.clear(); emp.regions.push_back(Region::Head);
    reg.motions.push_back(emp);
    // a zero-duration clip
    RigClip zero;
    zero.name = "Zero"; zero.duration = 0.0f;
    zero.animatedJoints.push_back(FindJoint(rig, "mixamorig:Head"));
    rig2.clips.push_back(zero);
    Motion zm = reg.motions[idle];
    zm.id = "t.zero"; zm.clip = "Zero";
    reg.motions.push_back(zm);

    BoundCharacter bc2;
    CompatibilityReport rep2 = BindCharacter(rig2, MixamoDescriptor(rig2), reg, &bc2);
    const MotionCheck* a = FindMotionCheck(rep2, "t.nope");
    CHECK(a && !a->usable && a->reason == "MISSING_CLIP Nope");
    const MotionCheck* b = FindMotionCheck(rep2, "t.empty");
    CHECK(b && !b->usable && b->reason == "EMPTY_CLIP HandsOnly");
    const MotionCheck* c = FindMotionCheck(rep2, "t.zero");
    CHECK(c && !c->usable && c->reason == "EMPTY_CLIP Zero");
    CHECK(bc2.motionClip[reg.FindMotion("t.nope")] == -1);
}

TEST(TestBind_ModelRegions)
{
    RigModel rig = LoadFixtureRig();
    BoundCharacter bc;
    Registry reg;
    BindCharacter(rig, MixamoDescriptor(rig), reg, &bc);
    CHECK(bc.modelRegion[FindJoint(rig, "mixamorig:LeftHandIndex1")] == Region::LeftArm);
    CHECK(bc.modelRegion[FindJoint(rig, "mixamorig:Spine1")] == Region::Core);
    CHECK(bc.modelRegion[FindJoint(rig, "mixamorig:HeadTop_End")] == Region::Head);
    CHECK(bc.modelRegion[FindJoint(rig, "mixamorig:Hips")] == Region::Core);
    CHECK(bc.order.size() == rig.joints.size());
}

TEST(TestBind_BoneCaseSensitive)
{
    RigModel rig = LoadFixtureRig();
    Character d = MixamoDescriptor(rig);
    d.joints[(int)Joint::Hips].bone = "mixamorig:hips";
    BoundCharacter bc;
    Registry reg;
    CompatibilityReport rep = BindCharacter(rig, d, reg, &bc);
    CHECK(bc.modelJoint[(int)Joint::Hips] == -1);
    CHECK(std::find(rep.missing.begin(), rep.missing.end(), Joint::Hips) != rep.missing.end());
    CHECK(Has(rep.warnings, "MISSING_BONE Hips mixamorig:hips"));
}

TEST(TestBind_NeutralOffsets)
{
    RigModel rig = LoadFixtureRig();
    Character withClip = MixamoDescriptor(rig);
    CHECK(withClip.neutralClip == "Idle_02");

    // a T-pose rig without the clip: arm along +X (the figure's left), forearm further out
    RigModel t = MakeRig();
    t.joints.push_back(MakeJoint("mixamorig:Hips", -1, { 0, 1, 0 }));
    t.joints.push_back(MakeJoint("mixamorig:LeftArm", 0, { 0.2f, 0, 0 }));
    t.joints.push_back(MakeJoint("mixamorig:LeftForeArm", 1, { 0.3f, 0, 0 }));
    Character d = MixamoDescriptor(t);
    CHECK(d.neutralClip.empty());
    CHECK(d.hasNeutralOffset[(int)Joint::LeftUpperArm]);
    BoundCharacter bc;
    Registry reg;
    BindCharacter(t, d, reg, &bc);
    std::vector<Mat4> restG(t.joints.size()), neutG(t.joints.size());
    ComputeGlobals(t, bc.order, RestPose(t), &restG);
    ComputeGlobals(t, bc.order, bc.neutral, &neutG);
    float restY = Mat4TransformPoint(restG[2], { 0, 0, 0 }).y;
    float neutY = Mat4TransformPoint(neutG[2], { 0, 0, 0 }).y;
    CHECK(neutY < restY - 0.1f);
}

// user 2026-11-26: "the figure leans to its right instead of facing me" - Idle_02 frame 0 (the neutral pose) stands
// turned: hips -23, chest -12 degrees. The neutral keeps the clip's stance but faces the camera like the rest pose.
static float YawDeg(const Mat4& g)
{
    const Vec3 f = Mat4TransformDir(g, { 0, 0, 1 });
    return std::atan2(f.x, f.z) * 57.29578f;
}

TEST(TestBind_NeutralClipFacesFront)
{
    RigModel rig = LoadFixtureRig();
    Character c = MixamoDescriptor(rig);
    CHECK(c.neutralClip == "Idle_02");
    BoundCharacter bc;
    Registry reg;
    BindCharacter(rig, c, reg, &bc);
    std::vector<Mat4> restG(rig.joints.size()), neutG(rig.joints.size());
    ComputeGlobals(rig, bc.order, RestPose(rig), &restG);
    ComputeGlobals(rig, bc.order, bc.neutral, &neutG);
    for (Joint jt : { Joint::Hips, Joint::Chest, Joint::Head }) {
        const int k = bc.modelJoint[(int)jt];
        CHECK(k >= 0);
        if (k < 0) continue;
        float d = YawDeg(neutG[k]) - YawDeg(restG[k]);
        while (d > 180.f) d -= 360.f;
        while (d < -180.f) d += 360.f;
        printf("  neutral facing %s: %.1f deg\n", JointName(jt), d);
        CHECK(std::fabs(d) < 3.f);
    }
    // the stance is kept: joints off the hips-to-head chain stay exactly as the clip has them (some away from rest)
    Pose clip = RestPose(rig);
    int ci = -1;
    for (int i = 0; i < (int)rig.clips.size(); i++) if (rig.clips[i].name == "Idle_02") ci = i;
    CHECK(ci >= 0);
    if (ci < 0) return;
    SampleClip(rig, ci, 0.0, &clip);
    const Pose rest = RestPose(rig);
    int posed = 0;
    for (int jt = 0; jt < (int)Joint::Count; jt++) {
        const int k = bc.modelJoint[jt];
        if (k < 0 || jt == (int)Joint::Hips || jt == (int)Joint::Spine || jt == (int)Joint::Chest ||
            jt == (int)Joint::Neck || jt == (int)Joint::Head) continue;
        CHECK(AngleBetweenDeg(bc.neutral.local[k].r, clip.local[k].r) < 0.01f);
        if (AngleBetweenDeg(clip.local[k].r, rest.local[k].r) > 1.f) posed++;
    }
    // (the fixture's Idle_02 leaves the limbs at rest; TestBind_NeutralFromClip checks the shipped model's posed limbs)
    printf("  neutral: %d limb joints posed by the clip\n", posed);
}

static int CountPrefix(const std::vector<std::string>& v, const std::string& prefix)
{
    int n = 0;
    for (const std::string& s : v) if (s.compare(0, prefix.size(), prefix) == 0) n++;
    return n;
}

static bool EndsWith(const std::string& s, const std::string& tail)
{
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

TEST(TestBind_NonUniformScaleCollapsed)
{
    RigModel rig = MakeRig();
    rig.joints.push_back(MakeJoint("mixamorig:Hips", -1, { 0, 1, 0 }));
    rig.joints.push_back(MakeJoint("mixamorig:Spine", 0, { 0, 0.1f, 0 }));
    rig.joints.push_back(MakeJoint("mixamorig:Spine1", 1, { 0, 0.1f, 0 }));
    rig.joints[1].restS = { 1, 1, 1.05f };   // the child inherits the stretch: two joints are non-uniform
    Registry reg;
    BoundCharacter bc;
    CompatibilityReport rep = BindCharacter(rig, GenericDescriptor(rig), reg, &bc);
    CHECK(CountPrefix(rep.warnings, "NONUNIFORM_SCALE ") == 1);
    CHECK(Has(rep.warnings, "NONUNIFORM_SCALE mixamorig:Spine (+1 more)"));
    CHECK(!Has(rep.warnings, "NONUNIFORM_SCALE mixamorig:Hips"));

    // a single joint has no "(+N more)" tail
    RigModel one = MakeRig();
    one.joints.push_back(MakeJoint("mixamorig:Hips", -1, { 0, 1, 0 }));
    one.joints.push_back(MakeJoint("mixamorig:Spine", 0, { 0, 0.1f, 0 }));
    one.joints[1].restS = { 1, 1, 1.05f };
    BoundCharacter bc2;
    CompatibilityReport rep2 = BindCharacter(one, GenericDescriptor(one), reg, &bc2);
    CHECK(Has(rep2.warnings, "NONUNIFORM_SCALE mixamorig:Spine"));
    CHECK(CountPrefix(rep2.warnings, "NONUNIFORM_SCALE ") == 1);
}

TEST(TestBind_NegativeScaleWarnedOnce)
{
    RigModel rig = MakeRig();
    rig.rootAncestors = Mat4FromTRS({ 0, 0, 0 }, QuatIdentity(), { -1, 1, 1 });
    rig.joints.push_back(MakeJoint("mixamorig:Hips", -1, { 0, 1, 0 }));
    rig.joints.push_back(MakeJoint("mixamorig:Spine", 0, { 0, 0.1f, 0 }));
    rig.joints.push_back(MakeJoint("mixamorig:Spine1", 1, { 0, 0.1f, 0 }));
    Registry reg;
    BoundCharacter bc;
    CompatibilityReport rep = BindCharacter(rig, GenericDescriptor(rig), reg, &bc);
    CHECK(CountPrefix(rep.warnings, "NEGATIVE_SCALE ") == 1);
    for (const std::string& w : rep.warnings)
        if (w.compare(0, 15, "NEGATIVE_SCALE ") == 0) {
            CHECK(w == "NEGATIVE_SCALE mixamorig:Hips (+2 more)");
            CHECK(EndsWith(w, "(+2 more)"));
        }
    CHECK(CountPrefix(rep.warnings, "NONUNIFORM_SCALE ") == 0);

    // a positive scale gives no such warning
    RigModel ok = MakeRig();
    ok.joints.push_back(MakeJoint("mixamorig:Hips", -1, { 0, 1, 0 }));
    BoundCharacter bc2;
    CompatibilityReport rep2 = BindCharacter(ok, GenericDescriptor(ok), reg, &bc2);
    CHECK(CountPrefix(rep2.warnings, "NEGATIVE_SCALE ") == 0);
}

TEST(TestBind_DuplicateBoneIgnored)
{
    RigModel rig = DogRig();
    Character c;
    c.id = "char.dup";
    c.hasJoint[(int)Joint::Neck] = true;
    c.joints[(int)Joint::Neck].bone = "dog_neck_01";
    c.hasJoint[(int)Joint::Head] = true;
    c.joints[(int)Joint::Head].bone = "dog_neck_01";   // same bone again, bypassing the parser
    Registry reg;
    BoundCharacter bc;
    CompatibilityReport rep = BindCharacter(rig, c, reg, &bc);
    CHECK(bc.modelJoint[(int)Joint::Neck] == 1);
    CHECK(bc.modelJoint[(int)Joint::Head] == -1);
    CHECK(Has(rep.warnings, "DUPLICATE_BONE Head dog_neck_01"));
    CHECK(rep.mapped.size() == 1 && rep.mapped[0] == Joint::Neck);
    bool headMissing = false;
    for (Joint j : rep.missing) if (j == Joint::Head) headMissing = true;
    CHECK(headMissing);
}

// 13.1 (review I1): a non-finite neutral-clip sample must never reach the neutral pose. That joint keeps its rest
// pose (a NaN Hips key would otherwise take the whole figure), and a bad rig height is reported.
TEST(TestBind_NonFiniteNeutralFallsBackToRest)
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    RigModel rig = MakeRig();
    rig.height = nan;
    rig.joints.push_back(MakeJoint("mixamorig:Hips", -1, { 0, 1, 0 }));
    rig.joints.push_back(MakeJoint("mixamorig:Spine", 0, { 0, 0.1f, 0 }));
    rig.joints.push_back(MakeJoint("mixamorig:Spine2", 1, { 0, 0.1f, 0 }));
    RigClip idle;
    idle.name = "Idle_02";
    idle.duration = 1.0f;
    RigTrack hr;   // Hips rotation: NaN at time 0
    hr.joint = 0; hr.path = RigTrack::R; hr.step = false;
    hr.times = { 0.0f, 1.0f };
    hr.values = { nan, 0, 0, 1,   0, 0, 0, 1 };
    RigTrack st;   // Spine translation: Inf at time 0
    st.joint = 1; st.path = RigTrack::T; st.step = false;
    st.times = { 0.0f, 1.0f };
    st.values = { 0, inf, 0,   0, 0.1f, 0 };
    RigTrack cr;   // Chest rotation: a finite key, kept
    cr.joint = 2; cr.path = RigTrack::R; cr.step = false;
    cr.times = { 0.0f, 1.0f };
    cr.values = { 0, 0, 0.38268343f, 0.92387953f,   0, 0, 0.38268343f, 0.92387953f };
    idle.tracks = { hr, st, cr };
    idle.animatedJoints = { 0, 1, 2 };
    rig.clips.push_back(idle);

    Character c;
    c.id = "char.nan";
    c.hasJoint[(int)Joint::Hips] = true;  c.joints[(int)Joint::Hips].bone = "mixamorig:Hips";
    c.hasJoint[(int)Joint::Spine] = true; c.joints[(int)Joint::Spine].bone = "mixamorig:Spine";
    c.hasJoint[(int)Joint::Chest] = true; c.joints[(int)Joint::Chest].bone = "mixamorig:Spine2";
    c.neutralClip = "Idle_02";
    c.neutralTime = 0;
    Registry reg;
    BoundCharacter bc;
    CompatibilityReport rep = BindCharacter(rig, c, reg, &bc);
    CHECK(bc.neutral.local.size() == 3);
    if (bc.neutral.local.size() != 3) return;
    for (const JointPose& j : bc.neutral.local) {
        const float v[10] = { j.t.x, j.t.y, j.t.z, j.r.x, j.r.y, j.r.z, j.r.w, j.s.x, j.s.y, j.s.z };
        for (float f : v) CHECK(std::isfinite(f));
    }
    CHECK(bc.neutral.local[0].r.w == 1.0f && bc.neutral.local[0].t.y == 1.0f);   // Hips: rest
    CHECK(bc.neutral.local[1].t.y == 0.1f);                                       // Spine: rest
    CHECK(std::fabs(bc.neutral.local[2].r.z - 0.38268343f) < 1e-6f);              // Chest: the clip's key
    CHECK(Has(rep.warnings, "NONFINITE_NEUTRAL mixamorig:Hips"));
    CHECK(Has(rep.warnings, "NONFINITE_NEUTRAL mixamorig:Spine"));
    CHECK(!Has(rep.warnings, "NONFINITE_NEUTRAL mixamorig:Spine2"));
    CHECK(Has(rep.warnings, "BAD_HEIGHT"));
    CHECK(RigHeight(rig) == 1.0f);
    rig.height = -2.0f;
    CHECK(RigHeight(rig) == 1.0f);
    rig.height = inf;
    CHECK(RigHeight(rig) == 1.0f);
    rig.height = 1.7f;
    CHECK(RigHeight(rig) == 1.7f);
}
