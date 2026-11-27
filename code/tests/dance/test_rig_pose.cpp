// test_rig_pose.cpp
//
// Phase 17 M1: canonical rig, Mat4 helper and character-space pose maths (spec 5.1, 6.4, 6.5, 6.7).

#include "../mini_test.h"
#include "dance/quat.h"
#include "dance/mat4.h"
#include "dance/rig.h"
#include "dance/pose.h"
#include <cmath>
#include <cstring>

using namespace dance;

static const float kPi = 3.14159265358979f;
static float Rad(float d) { return d * kPi / 180.0f; }
static bool Near(float a, float b, float tol = 1e-4f) { return std::fabs(a - b) <= tol; }
static bool NearV(const Vec3& v, float x, float y, float z, float tol = 1e-4f)
{
    return Near(v.x, x, tol) && Near(v.y, y, tol) && Near(v.z, z, tol);
}
static Quat QX(float deg) { Vec3 a = { 1, 0, 0 }; return FromAxisAngle(a, Rad(deg)); }
static Quat QY(float deg) { Vec3 a = { 0, 1, 0 }; return FromAxisAngle(a, Rad(deg)); }

static RigJoint MakeJoint(const char* name, int parent, Vec3 t, Quat r)
{
    RigJoint j;
    j.name = name;
    j.parent = parent;
    j.restT = t;
    j.restR = r;
    Vec3 one = { 1, 1, 1 };
    j.restS = one;
    return j;
}

static RigModel MakeRig()
{
    RigModel rig;
    rig.rootAncestors = Mat4Identity();
    rig.height = 1.0f;
    return rig;
}

TEST(TestRig_JointNamesAndRegions)
{
    int counts[6] = { 0, 0, 0, 0, 0, 0 };
    for (int i = 0; i < (int)Joint::Count; ++i) {
        const char* n = JointName((Joint)i);
        CHECK(n != nullptr);
        Joint back = Joint::Count;
        CHECK(JointFromName(n, &back));
        CHECK((int)back == i);
        counts[(int)RegionOf((Joint)i)]++;
    }
    CHECK(JointName(Joint::Count) == nullptr);
    Joint dummy;
    CHECK(!JointFromName("hips", &dummy));
    CHECK(counts[(int)Region::Core] == 3);
    CHECK(counts[(int)Region::Head] == 2);
    CHECK(counts[(int)Region::LeftArm] == 4);
    CHECK(counts[(int)Region::RightArm] == 4);
    CHECK(counts[(int)Region::LeftLeg] == 3);
    CHECK(counts[(int)Region::RightLeg] == 3);
    for (int i = 0; i < (int)Region::Count; ++i) {
        Region back = Region::Count;
        CHECK(RegionFromName(RegionName((Region)i), &back));
        CHECK((int)back == i);
    }
    CHECK(std::strcmp(RegionName(Region::LeftArm), "leftArm") == 0);
    Region rdummy;
    CHECK(!RegionFromName("Core", &rdummy));
}

TEST(TestRig_ParentFirstOrder)
{
    RigModel rig = MakeRig();
    Vec3 z = { 0, 0, 0 };
    rig.joints.push_back(MakeJoint("child", 1, z, QuatIdentity()));
    rig.joints.push_back(MakeJoint("parent", 2, z, QuatIdentity()));
    rig.joints.push_back(MakeJoint("root", -1, z, QuatIdentity()));
    std::vector<int> o = ParentFirstOrder(rig);
    CHECK(o.size() == 3);
    int pos[3] = { -1, -1, -1 };
    for (size_t k = 0; k < o.size(); ++k) pos[o[k]] = (int)k;
    CHECK(pos[2] < pos[1]);
    CHECK(pos[1] < pos[0]);
}

TEST(TestPose_SpecP1)
{
    RigModel rig = MakeRig();
    Vec3 z = { 0, 0, 0 }, down = { 0, -1, 0 };
    rig.joints.push_back(MakeJoint("root", -1, z, QuatIdentity()));
    rig.joints.push_back(MakeJoint("child", 0, down, QuatIdentity()));
    std::vector<int> order = ParentFirstOrder(rig);
    Pose pose = RestPose(rig);
    Quat delta[2] = { FromEulerDeg(90, 0, 0), QuatIdentity() };
    std::vector<Mat4> g(rig.joints.size());
    ApplyCharacterDeltas(rig, order, delta, nullptr, nullptr, &pose, &g);
    Vec3 p = Mat4TransformPoint(g[1], z);
    CHECK(NearV(p, 0, 0, -1));
}

TEST(TestPose_SpecP2)
{
    RigModel rig = MakeRig();
    Vec3 z = { 0, 0, 0 }, down = { 0, -1, 0 };
    rig.joints.push_back(MakeJoint("root", -1, z, QY(90)));
    rig.joints.push_back(MakeJoint("joint", 0, z, QuatIdentity()));
    rig.joints.push_back(MakeJoint("child", 1, down, QuatIdentity()));
    std::vector<int> order = ParentFirstOrder(rig);
    Pose pose = RestPose(rig);
    Quat delta[3] = { QuatIdentity(), FromEulerDeg(90, 0, 0), QuatIdentity() };
    std::vector<Mat4> g(rig.joints.size());
    ApplyCharacterDeltas(rig, order, delta, nullptr, nullptr, &pose, &g);
    CHECK(NearV(Mat4TransformPoint(g[2], z), 0, 0, -1));
}

TEST(TestPose_SpecP3)
{
    RigModel rig = MakeRig();
    Vec3 s = { 0.01f, 0.01f, 0.01f };
    rig.rootAncestors = Mat4FromTRS(Vec3{ 0, 0, 0 }, QuatIdentity(), s);
    rig.height = 1.8f;
    rig.joints.push_back(MakeJoint("Hips", -1, Vec3{ 0, 100, 0 }, QuatIdentity()));
    std::vector<int> order = ParentFirstOrder(rig);
    Pose pose = RestPose(rig);
    Vec3 th[1] = { { 0, -0.03f, 0 } };
    std::vector<Mat4> g(rig.joints.size());
    ApplyCharacterDeltas(rig, order, nullptr, th, nullptr, &pose, &g);
    Vec3 p = Mat4TransformPoint(g[0], Vec3{ 0, 0, 0 });
    CHECK(Near(p.y, 0.946f));
}

TEST(TestPose_SpecP7)
{
    Vec3 a = ClampAccentDeg(Vec3{ 40, 0, 0 }, 0.5f, 15.0f);
    CHECK(NearV(a, 15, 0, 0));
    Vec3 b = ClampAccentDeg(Vec3{ -10, 20, 0 }, 0.5f, 15.0f);
    CHECK(NearV(b, -5, 10, 0));
}

TEST(TestPose_SpecP8)
{
    LimitsDeg lim = { { -10, -180, -180 }, { 10, 180, 180 } };
    Quat l = LimitRelativeRotation(QX(25), lim);
    CHECK(AngleBetweenDeg(l, QX(10)) < 0.01f);
    Quat u = LimitRelativeRotation(QX(5), lim);
    CHECK(AngleBetweenDeg(u, QX(5)) < 0.01f);
}

TEST(TestPose_LimitsLargeRotations)
{
    // a pitch of 120 is ToEulerDeg [60, 180, 180]; the limit clamps the nearer triple [120, 0, 0] -> [30, 0, 0]
    LimitsDeg lim = { { -30, -180, -180 }, { 30, 180, 180 } };
    CHECK(!WithinLimits(QX(120), lim));
    CHECK(AngleBetweenDeg(LimitRelativeRotation(QX(120), lim), QX(30)) < 0.05f);
    CHECK(WithinLimits(QX(25), lim));
    // wide limits keep any rotation, including a turn of the whole body
    LimitsDeg wide = { { -180, -180, -180 }, { 180, 180, 180 } };
    const Quat back = FromEulerDeg(0, 180, 0), odd = FromEulerDeg(130, -170, 100);
    CHECK(WithinLimits(back, wide) && WithinLimits(odd, wide));
    CHECK(AngleBetweenDeg(LimitRelativeRotation(odd, wide), odd) < 0.05f);
    // accents: clamp the nearer triple, so [120, 0, 0] clamps to [15, 0, 0], not to [15, 15, 15]
    const Vec3 a = ClampAccentDeg(ToEulerDegNearest(QX(120)), 1.0f, 15.0f);
    CHECK(NearV(a, 15, 0, 0, 0.01f));
}

TEST(TestPose_SpecP9)
{
    Vec3 z = { 0, 0, 0 };
    RigModel a = MakeRig();   // parent first
    a.joints.push_back(MakeJoint("p", -1, Vec3{ 0, 1, 0 }, QY(30)));
    a.joints.push_back(MakeJoint("c", 0, Vec3{ 0, -1, 0.5f }, QX(20)));
    RigModel b = MakeRig();   // child first
    b.joints.push_back(MakeJoint("c", 1, Vec3{ 0, -1, 0.5f }, QX(20)));
    b.joints.push_back(MakeJoint("p", -1, Vec3{ 0, 1, 0 }, QY(30)));
    std::vector<Mat4> ga(2), gb(2);
    ComputeGlobals(a, ParentFirstOrder(a), RestPose(a), &ga);
    ComputeGlobals(b, ParentFirstOrder(b), RestPose(b), &gb);
    (void)z;
    bool same = true;
    for (int i = 0; i < 16; ++i) {
        if (!Near(ga[0].m[i], gb[1].m[i], 1e-5f)) same = false;   // parent
        if (!Near(ga[1].m[i], gb[0].m[i], 1e-5f)) same = false;   // child
    }
    CHECK(same);
}

TEST(TestPose_CorrectionApplied)
{
    RigModel rig = MakeRig();
    Quat r = QX(30);
    rig.joints.push_back(MakeJoint("root", -1, Vec3{ 0, 0, 0 }, r));
    Pose pose = RestPose(rig);
    std::vector<Mat4> g(1);
    Quat corr[1] = { QY(90) };
    ApplyCharacterDeltas(rig, ParentFirstOrder(rig), nullptr, nullptr, corr, &pose, &g);
    Quat expect = Normalize(Mul(Mul(corr[0], r), Conjugate(corr[0])));
    CHECK(AngleBetweenDeg(pose.local[0].r, expect) < 0.001f);
}

TEST(TestPose_NoDeltaIsRest)
{
    RigModel rig = MakeRig();
    rig.joints.push_back(MakeJoint("p", -1, Vec3{ 0, 1, 0 }, QY(33)));
    rig.joints.push_back(MakeJoint("c", 0, Vec3{ 0, -1, 0.5f }, QX(21)));
    Pose rest = RestPose(rig);
    Pose pose = RestPose(rig);
    std::vector<Mat4> g(2);
    ApplyCharacterDeltas(rig, ParentFirstOrder(rig), nullptr, nullptr, nullptr, &pose, &g);
    CHECK(std::memcmp(pose.local.data(), rest.local.data(), sizeof(JointPose) * 2) == 0);
    Quat id[2] = { QuatIdentity(), QuatIdentity() };
    Vec3 zero[2] = { { 0, 0, 0 }, { 0, 0, 0 } };
    ApplyCharacterDeltas(rig, ParentFirstOrder(rig), id, zero, id, &pose, &g);
    CHECK(std::memcmp(pose.local.data(), rest.local.data(), sizeof(JointPose) * 2) == 0);
}

TEST(TestMat4_RotationAndUniform)
{
    Mat4 m = Mat4FromTRS(Vec3{ 0, 0, 0 }, QX(30), Vec3{ 2, 2, 2 });
    CHECK(AngleBetweenDeg(Mat4Rotation(m), QX(30)) < 0.001f);
    CHECK(Mat4ScaleIsUniform(m, 0.01f));
    Mat4 n = Mat4FromTRS(Vec3{ 0, 0, 0 }, QX(30), Vec3{ 1, 1, 1.05f });
    CHECK(!Mat4ScaleIsUniform(n, 0.01f));
    float inv[9];
    CHECK(Mat3Inverse(m, inv));
    CHECK(Near(inv[0], 0.5f));
}

TEST(TestPose_SizeGuard)
{
    RigModel rig = MakeRig();
    rig.joints.push_back(MakeJoint("p", -1, Vec3{ 0, 1, 0 }, QY(33)));
    rig.joints.push_back(MakeJoint("c", 0, Vec3{ 0, -1, 0.5f }, QX(21)));
    std::vector<int> order = ParentFirstOrder(rig);
    Quat delta[2] = { QX(40), QX(40) };
    Quat corr[2] = { QY(20), QY(20) };
    Vec3 th[2] = { { 0, 0.1f, 0 }, { 0, 0.1f, 0 } };

    Pose rest = RestPose(rig);
    Pose shortPose = RestPose(rig);
    shortPose.local.resize(1);
    std::vector<Mat4> g(2, Mat4Identity());
    ApplyCharacterDeltas(rig, order, delta, th, corr, &shortPose, &g);
    CHECK(shortPose.local.size() == 1);
    CHECK(std::memcmp(shortPose.local.data(), rest.local.data(), sizeof(JointPose)) == 0);
    Mat4 id = Mat4Identity();
    CHECK(std::memcmp(&g[0], &id, sizeof(Mat4)) == 0);

    Pose pose = RestPose(rig);
    std::vector<Mat4> shortG(1, Mat4Identity());
    ApplyCharacterDeltas(rig, order, delta, th, corr, &pose, &shortG);
    CHECK(std::memcmp(pose.local.data(), rest.local.data(), sizeof(JointPose) * 2) == 0);
    CHECK(shortG.size() == 1);
    CHECK(std::memcmp(&shortG[0], &id, sizeof(Mat4)) == 0);

    ComputeGlobals(rig, order, pose, &shortG);
    CHECK(shortG.size() == 1);
    CHECK(std::memcmp(&shortG[0], &id, sizeof(Mat4)) == 0);
    ComputeGlobals(rig, order, shortPose, &g);
    CHECK(std::memcmp(&g[0], &id, sizeof(Mat4)) == 0);
}

TEST(TestPose_CorrectionThenDelta)
{
    RigModel rig = MakeRig();
    rig.joints.push_back(MakeJoint("p", -1, Vec3{ 0, 1, 0 }, QY(33)));
    rig.joints.push_back(MakeJoint("c", 0, Vec3{ 0, -1, 0.5f }, QX(21)));
    std::vector<int> order = ParentFirstOrder(rig);
    Quat corr[2] = { QY(50), QX(35) };
    Quat delta[2] = { QX(25), QY(40) };
    std::vector<Mat4> gN(2), gD(2);

    Pose n = RestPose(rig);
    ApplyCharacterDeltas(rig, order, nullptr, nullptr, corr, &n, &gN);   // N: correction applied once
    Pose d = n;
    ApplyCharacterDeltas(rig, order, delta, nullptr, nullptr, &d, &gD);  // per frame: correction = nullptr
    // root: rot(G) = delta0 * rot(G^N); child also carries the root's delta (character-space deltas compose down the chain)
    CHECK(AngleBetweenDeg(Mat4Rotation(gD[0]), Mul(delta[0], Mat4Rotation(gN[0]))) < 0.01f);
    CHECK(AngleBetweenDeg(Mat4Rotation(gD[1]), Mul(delta[1], Mul(delta[0], Mat4Rotation(gN[1])))) < 0.01f);
}

TEST(TestPose_TransHUnderRotatedParent)
{
    RigModel rig = MakeRig();
    rig.rootAncestors = Mat4Identity();
    rig.height = 1.8f;
    Vec3 s = { 0.01f, 0.01f, 0.01f };
    RigJoint parent = MakeJoint("parent", -1, Vec3{ 0, 0, 0 }, QY(90));
    parent.restS = s;
    rig.joints.push_back(parent);
    rig.joints.push_back(MakeJoint("Hips", 0, Vec3{ 3, 100, 7 }, QuatIdentity()));
    std::vector<int> order = ParentFirstOrder(rig);
    std::vector<Mat4> g0(2), g1(2);
    Pose rest = RestPose(rig);
    ComputeGlobals(rig, order, rest, &g0);
    Pose pose = RestPose(rig);
    Vec3 th[2] = { { 0, 0, 0 }, { 0, -0.03f, 0 } };
    ApplyCharacterDeltas(rig, order, nullptr, th, nullptr, &pose, &g1);
    Vec3 p0 = Mat4TransformPoint(g0[1], Vec3{ 0, 0, 0 });
    Vec3 p1 = Mat4TransformPoint(g1[1], Vec3{ 0, 0, 0 });
    CHECK(Near(p1.y - p0.y, -0.054f, 1e-4f));
    CHECK(Near(p1.x, p0.x, 1e-4f));
    CHECK(Near(p1.z, p0.z, 1e-4f));
}
