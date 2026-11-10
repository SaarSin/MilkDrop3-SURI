// test_quat.cpp
//
// Phase 17 M0: quaternion and character-space Euler maths (spec 6.2-6.5).

#include "../mini_test.h"
#include "dance/quat.h"
#include "dance/seeded_random.h"

#include <cmath>

using namespace dance;

static const float kPi = 3.14159265358979f;
static float Rad(float d) { return d * kPi / 180.0f; }
static bool Near(float a, float b, float tol = 1e-4f) { return std::fabs(a - b) <= tol; }
static bool NearV(const Vec3& v, float x, float y, float z, float tol = 1e-4f)
{
    return Near(v.x, x, tol) && Near(v.y, y, tol) && Near(v.z, z, tol);
}
static Quat QAxis(float ax, float ay, float az, float deg)
{
    Vec3 a = { ax, ay, az };
    return FromAxisAngle(a, Rad(deg));
}
static Quat Neg(const Quat& q) { Quat r = { -q.x, -q.y, -q.z, -q.w }; return r; }

TEST(TestQuat_MulOrder)
{
    Quat a = QAxis(0, 1, 0, 90), b = QAxis(1, 0, 0, 90);
    Vec3 z = { 0, 0, 1 };
    CHECK(NearV(Rotate(Mul(a, b), z), 0, -1, 0));
    CHECK(NearV(Rotate(Mul(b, a), z), 1, 0, 0));
}

TEST(TestQuat_SpecP4)
{
    Vec3 z = { 0, 0, 1 };
    CHECK(NearV(Rotate(FromEulerDeg(90, 90, 0), z), 0, -1, 0));
}

TEST(TestQuat_SpecP5)
{
    Quat id = QuatIdentity(), x90 = QAxis(1, 0, 0, 90), x45 = QAxis(1, 0, 0, 45);
    CHECK(AngleBetweenDeg(Nlerp(id, x90, 0.5f), x45) < 0.01f);
    CHECK(AngleBetweenDeg(Slerp(id, x90, 0.5f), x45) < 0.01f);
}

TEST(TestQuat_SpecP6)
{
    Quat q = QAxis(1, 0, 0, 30);
    CHECK(AngleBetweenDeg(Nlerp(q, Neg(q), 0.5f), q) < 0.01f);
    CHECK(AngleBetweenDeg(Slerp(q, Neg(q), 0.5f), q) < 0.01f);
}

TEST(TestQuat_SignRules)
{
    Vec3 up = { 0, 1, 0 }, down = { 0, -1, 0 }, fwd = { 0, 0, 1 };
    CHECK(Rotate(FromEulerDeg(10, 0, 0), up).z > 0);
    CHECK(Rotate(FromEulerDeg(10, 0, 0), down).z < 0);
    CHECK(Rotate(FromEulerDeg(0, 10, 0), fwd).x > 0);
    CHECK(Rotate(FromEulerDeg(0, 0, 10), up).x < 0);
    CHECK(Rotate(FromEulerDeg(0, 0, 10), down).x > 0);
}

TEST(TestQuat_EulerRoundTrip)
{
    const float xs[] = { -89, -80, -30, 0, 45, 80, 89 };
    const float ys[] = { -170, -60, 0, 90, 170 };
    const float zs[] = { -170, -45, 0, 30, 170 };
    int bad = 0;
    for (float x : xs) for (float y : ys) for (float z : zs)
    {
        Vec3 e = ToEulerDeg(FromEulerDeg(x, y, z));
        if (!NearV(e, x, y, z, 0.01f)) ++bad;
    }
    CHECK(bad == 0);
}

TEST(TestQuat_EulerNearPoleExact)
{
    // Within ~0.81 degrees of +-90 pitch the old z = 0 shortcut reconstructed wrongly.
    const float xs[] = { 89.2f, -89.2f, 89.5f, -89.5f, 89.9f, -89.9f };
    float worst = 0.0f;
    for (float x : xs)
    {
        Quat q = FromEulerDeg(x, -120, -150);
        Vec3 e = ToEulerDeg(q);
        float err = AngleBetweenDeg(FromEulerDeg(e.x, e.y, e.z), q);
        if (err > worst) worst = err;
        CHECK(err < 0.01f);
    }
    printf("  near-pole worst error: %.6f deg\n", worst);
}

TEST(TestQuat_EulerGimbalFinite)
{
    const float xs[] = { 90, -90, 89.999f, -89.999f };
    for (float x : xs)
    {
        Quat q = FromEulerDeg(x, 30, 20);
        Vec3 e = ToEulerDeg(q);
        CHECK(std::isfinite(e.x) && std::isfinite(e.y) && std::isfinite(e.z));
        CHECK(AngleBetweenDeg(FromEulerDeg(e.x, e.y, e.z), q) < 0.05f);
    }
}

TEST(TestQuat_EulerAltAndNearest)
{
    // the other Euler triple is the same rotation
    const float xs[] = { -89, -30, 0, 45, 89 };
    const float ys[] = { -170, 0, 90, 180 };
    const float zs[] = { -170, 0, 30 };
    int bad = 0;
    for (float x : xs) for (float y : ys) for (float z : zs) {
        const Vec3 a = EulerAltDeg(Vec3{ x, y, z });
        if (AngleBetweenDeg(FromEulerDeg(a.x, a.y, a.z), FromEulerDeg(x, y, z)) > 0.01f) ++bad;
        if (!(a.y > -180.0f && a.y <= 180.0f && a.z > -180.0f && a.z <= 180.0f)) ++bad;
    }
    CHECK(bad == 0);
    // a pitch beyond 90 comes back as itself; small angles are ToEulerDeg's
    CHECK(NearV(ToEulerDegNearest(QAxis(1, 0, 0, 120)), 120, 0, 0, 0.01f));
    CHECK(NearV(ToEulerDegNearest(QAxis(1, 0, 0, -150)), -150, 0, 0, 0.01f));
    CHECK(NearV(ToEulerDegNearest(FromEulerDeg(20, 170, -10)), 20, 170, -10, 0.01f));
}

TEST(TestQuat_SlerpEndpointsAndMid)
{
    Quat a = QAxis(0, 1, 0, 20), b = QAxis(0, 1, 0, 140);
    CHECK(AngleBetweenDeg(Slerp(a, b, 0.0f), a) < 0.01f);
    CHECK(AngleBetweenDeg(Slerp(a, b, 1.0f), b) < 0.01f);
    Quat m = Slerp(a, b, 0.5f);
    CHECK(Near(AngleBetweenDeg(m, a), 60.0f, 0.01f));
    CHECK(Near(AngleBetweenDeg(m, b), 60.0f, 0.01f));
}

TEST(TestQuat_SlerpNearlyEqual)
{
    Vec3 ax = { 1, 0, 0 };
    Quat a = FromAxisAngle(ax, 0.5f);
    Quat b = FromAxisAngle(ax, 0.5f + 1e-6f);
    Quat m = Slerp(a, b, 0.5f);
    CHECK(std::isfinite(m.x) && std::isfinite(m.y) && std::isfinite(m.z) && std::isfinite(m.w));
    CHECK(Near(m.x, a.x, 1e-5f) && Near(m.y, a.y, 1e-5f) && Near(m.z, a.z, 1e-5f) && Near(m.w, a.w, 1e-5f));
}

TEST(TestQuat_CatmullRomEnds)
{
    Quat q0 = QAxis(1, 0, 0, 0), q1 = QAxis(1, 0, 0, 10), q2 = QAxis(1, 0, 0, 20), q3 = QAxis(1, 0, 0, 30);
    CHECK(AngleBetweenDeg(CatmullRom(q0, q1, q2, q3, 0.0f), q1) < 0.01f);
    CHECK(AngleBetweenDeg(CatmullRom(q0, q1, q2, q3, 1.0f), q2) < 0.01f);
    CHECK(AngleBetweenDeg(CatmullRom(q0, q1, q2, q3, 0.5f), QAxis(1, 0, 0, 15)) < 0.01f);
}

TEST(TestQuat_CatmullRomHemisphere)
{
    Quat q0 = QAxis(1, 0, 0, 0), q1 = QAxis(1, 0, 0, 10), q2 = QAxis(1, 0, 0, 20), q3 = QAxis(1, 0, 0, 30);
    Quat r = CatmullRom(q0, q1, Neg(q2), q3, 0.5f);
    CHECK(AngleBetweenDeg(r, QAxis(1, 0, 0, 15)) < 0.01f);
}

TEST(TestQuat_NormalizeBad)
{
    Quat z = { 0, 0, 0, 0 };
    Quat n = { NAN, 0, 0, 1 };
    Quat a = Normalize(z), b = Normalize(n);
    CHECK(a.x == 0 && a.y == 0 && a.z == 0 && a.w == 1);
    CHECK(b.x == 0 && b.y == 0 && b.z == 0 && b.w == 1);
}

TEST(TestQuat_RotatePreservesLength)
{
    SeededRandom r(1);
    Vec3 v = { 1, 2, 3 };
    float len = std::sqrt(14.0f);
    int bad = 0, made = 0;
    while (made < 100)
    {
        Quat q = { (float)(r.NextUnit() * 2 - 1), (float)(r.NextUnit() * 2 - 1),
                   (float)(r.NextUnit() * 2 - 1), (float)(r.NextUnit() * 2 - 1) };
        if (Dot(q, q) < 1e-3f) continue;
        q = Normalize(q);
        Vec3 o = Rotate(q, v);
        if (!Near(std::sqrt(o.x * o.x + o.y * o.y + o.z * o.z), len)) ++bad;
        ++made;
    }
    CHECK(bad == 0);
}
