// test_tracks.cpp
//
// Phase 17 M3a Task 3: keyframe-track evaluation (dance/motion.*; spec 4.4, 6.3, 6.6, 8.3).

#include "../mini_test.h"
#include "dance/motion.h"
#include "dance/quat.h"
#include <cmath>
#include <string>

using namespace dance;

namespace {

bool Near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

Key K(float c, float x, float y, float z) { Key k; k.count = c; k.value = Vec3{ x, y, z }; return k; }

Track MakeTrack(Joint j, const char* prop, const char* interp, std::vector<Key> keys)
{
    Track t; t.joint = j; t.property = prop; t.interpolation = interp; t.keyframes = keys;
    return t;
}

Motion MakeMotion(float dur, bool loop)
{
    Motion m; m.id = "test.m"; m.kind = "tracks"; m.durationCounts = dur; m.loop = loop;
    m.intensityMin = 0.3f; m.intensityMax = 1.0f; m.clipBpm = 0; m.rateMin = 0; m.rateMax = 0; m.inPlace = false;
    return m;
}

// spec 4.9 core.knee-bounce (left leg + hips; interpolation default cubic)
Motion KneeBounce()
{
    Motion m = MakeMotion(1, true);
    m.id = "core.knee-bounce";
    m.tracks.push_back(MakeTrack(Joint::LeftUpperLeg, "rotationDeg", "cubic",
        { K(0, -12, 0, 0), K(0.5f, 0, 0, 0), K(1, -12, 0, 0) }));
    m.tracks.push_back(MakeTrack(Joint::LeftLowerLeg, "rotationDeg", "cubic",
        { K(0, 25, 0, 0), K(0.5f, 0, 0, 0), K(1, 25, 0, 0) }));
    m.tracks.push_back(MakeTrack(Joint::Hips, "translationH", "cubic",
        { K(0, 0, -0.03f, 0), K(0.5f, 0, 0, 0), K(1, 0, -0.03f, 0) }));
    return m;
}

Quat Deg(float x, float y, float z) { return FromEulerDeg(x, y, z); }

}  // namespace

TEST(TestTracks_AtKeysExact)
{
    const Motion m = KneeBounce();
    MotionDeltas d;
    EvaluateTracks(m, 0.0, 8.0f, false, &d);
    CHECK(d.joint[(int)Joint::LeftUpperLeg].hasRot);
    CHECK(AngleBetweenDeg(d.joint[(int)Joint::LeftUpperLeg].rot, Deg(-12, 0, 0)) < 1e-3f);
    CHECK(AngleBetweenDeg(d.joint[(int)Joint::LeftLowerLeg].rot, Deg(25, 0, 0)) < 1e-3f);
    CHECK(d.joint[(int)Joint::Hips].hasTrans);
    CHECK(Near(d.joint[(int)Joint::Hips].transH.y, -0.03f, 1e-6f));
    EvaluateTracks(m, 0.5, 8.0f, false, &d);
    CHECK(AngleBetweenDeg(d.joint[(int)Joint::LeftUpperLeg].rot, Deg(0, 0, 0)) < 1e-3f);
    CHECK(Near(d.joint[(int)Joint::Hips].transH.y, 0.0f, 1e-6f));
    EvaluateTracks(m, 1.0, 8.0f, false, &d);   // loop: count 1 wraps to the first key
    CHECK(AngleBetweenDeg(d.joint[(int)Joint::LeftUpperLeg].rot, Deg(-12, 0, 0)) < 1e-3f);
}

TEST(TestTracks_Linear)
{
    Motion m = MakeMotion(1, true);
    m.tracks.push_back(MakeTrack(Joint::Spine, "rotationDeg", "linear", { K(0, 0, 0, 0), K(1, 40, 0, 0) }));
    MotionDeltas d;
    EvaluateTracks(m, 0.5, 4.0f, false, &d);
    CHECK(AngleBetweenDeg(d.joint[(int)Joint::Spine].rot, Deg(20, 0, 0)) < 1e-3f);
}

TEST(TestTracks_CubicPassesKeysAndIsSmooth)
{
    Motion m = MakeMotion(4, true);
    m.tracks.push_back(MakeTrack(Joint::Spine, "rotationDeg", "cubic",
        { K(0, 0, 0, 0), K(1, 10, 0, 0), K(2, 35, 0, 0), K(3, 20, 0, 0), K(4, 0, 0, 0) }));
    MotionDeltas d;
    const float expect[4] = { 0, 10, 35, 20 };
    for (int k = 0; k < 4; k++) {
        EvaluateTracks(m, (double)k, 4.0f, false, &d);
        CHECK(AngleBetweenDeg(d.joint[(int)Joint::Spine].rot, Deg(expect[k], 0, 0)) < 1e-3f);
    }
    // continuity of the angular velocity across every key (including the wrap at 0)
    const double h = 1e-3;
    for (int k = 0; k < 4; k++) {
        const double c = (double)k;
        MotionDeltas a, b, e;
        EvaluateTracks(m, c < h ? 4.0 - h : c - h, 4.0f, false, &a);
        EvaluateTracks(m, c, 4.0f, false, &b);
        EvaluateTracks(m, c + h, 4.0f, false, &e);
        // single-axis rotation: the pitch angle's finite derivative is the angular velocity (acos is too coarse at this step)
        const float pa = ToEulerDeg(a.joint[(int)Joint::Spine].rot).x, pb = ToEulerDeg(b.joint[(int)Joint::Spine].rot).x,
                    pe = ToEulerDeg(e.joint[(int)Joint::Spine].rot).x;
        const float dl = pb - pa;
        const float l = dl / (float)h;
        const float r = (pe - pb) / (float)h;
        const float mean = 0.5f * (l + r);
        CHECK(std::fabs(mean) > 1.0f);
        CHECK(std::fabs(l - r) < 0.05f * std::fabs(mean));
    }
}

TEST(TestTracks_LoopWrap)
{
    const Motion m = KneeBounce();
    MotionDeltas a, b;
    EvaluateTracks(m, 1.25, 8.0f, false, &a);
    EvaluateTracks(m, 0.25, 8.0f, false, &b);
    CHECK(AngleBetweenDeg(a.joint[(int)Joint::LeftUpperLeg].rot, b.joint[(int)Joint::LeftUpperLeg].rot) < 1e-3f);
    CHECK(Near(a.joint[(int)Joint::Hips].transH.y, b.joint[(int)Joint::Hips].transH.y, 1e-6f));
}

TEST(TestTracks_NonLoopHolds)
{
    Motion m = MakeMotion(1, false);
    m.tracks.push_back(MakeTrack(Joint::Spine, "rotationDeg", "cubic", { K(0, 0, 0, 0), K(0.5f, 10, 0, 0), K(1, 30, 0, 0) }));
    m.tracks.push_back(MakeTrack(Joint::Hips, "translationH", "linear", { K(0, 0, 0, 0), K(1, 0, 0.05f, 0) }));
    MotionDeltas d;
    EvaluateTracks(m, 3.0, 8.0f, false, &d);
    CHECK(AngleBetweenDeg(d.joint[(int)Joint::Spine].rot, Deg(30, 0, 0)) < 1e-3f);
    CHECK(Near(d.joint[(int)Joint::Hips].transH.y, 0.05f, 1e-6f));
}

TEST(TestTracks_Stretch)
{
    Motion m = MakeMotion(2, true);
    m.tracks.push_back(MakeTrack(Joint::Spine, "rotationDeg", "linear", { K(0, 0, 0, 0), K(1, 40, 0, 0), K(2, 0, 0, 0) }));
    MotionDeltas a, b;
    EvaluateTracks(m, 4.0, 8.0f, true, &a);
    EvaluateTracks(m, 1.0, 8.0f, false, &b);
    CHECK(AngleBetweenDeg(a.joint[(int)Joint::Spine].rot, Deg(40, 0, 0)) < 1e-3f);
    CHECK(AngleBetweenDeg(a.joint[(int)Joint::Spine].rot, b.joint[(int)Joint::Spine].rot) < 1e-3f);
}

TEST(TestTracks_OnlyItsJoints)
{
    const Motion m = KneeBounce();
    MotionDeltas d;
    EvaluateTracks(m, 0.3, 8.0f, false, &d);
    for (int j = 0; j < (int)Joint::Count; j++) {
        const bool rot = j == (int)Joint::LeftUpperLeg || j == (int)Joint::LeftLowerLeg;
        const bool tr = j == (int)Joint::Hips;
        CHECK(d.joint[j].hasRot == rot);
        CHECK(d.joint[j].hasTrans == tr);
    }
}

// ---- any facing (user 2026-11-10): rotationDeg up to +-180, neighbouring keys turn the short way ----

namespace {
// the yaw of the figure's front (+Z) under q, degrees in (-180, 180]
float YawDeg(const Quat& q)
{
    const Vec3 f = Rotate(q, Vec3{ 0, 0, 1 });
    return std::atan2(f.x, f.z) * 57.29577951f;
}
float WrapDeg(float a)
{
    a = std::fmod(a, 360.0f);
    if (a > 180.0f) a -= 360.0f;
    else if (a <= -180.0f) a += 360.0f;
    return a;
}
}  // namespace

TEST(TestTracks_ShortWayAcross180)
{
    // 170 -> -170 is a 20 degree turn through 180 (opposite quaternion hemispheres), not 340 through 0
    const char* modes[] = { "linear", "cubic" };
    for (const char* mode : modes) {
        Motion m = MakeMotion(2, true);
        m.tracks.push_back(MakeTrack(Joint::Hips, "rotationDeg", mode, { K(0, 0, 170, 0), K(1, 0, -170, 0), K(2, 0, 170, 0) }));
        MotionDeltas d;
        EvaluateTracks(m, 0.5, 8.0f, false, &d);
        CHECK(AngleBetweenDeg(d.joint[(int)Joint::Hips].rot, Deg(0, 180, 0)) < 0.5f);
        bool shortWay = true;
        for (int i = 0; i <= 100; i++) {
            EvaluateTracks(m, i * 0.01, 8.0f, false, &d);
            if (std::fabs(YawDeg(d.joint[(int)Joint::Hips].rot)) < 165.0f) shortWay = false;
        }
        CHECK(shortWay);
    }
}

TEST(TestTracks_StepHoldsBeyond90)
{
    Motion m = MakeMotion(2, false);
    m.tracks.push_back(MakeTrack(Joint::Hips, "rotationDeg", "step", { K(0, 0, 179, 0), K(1, 0, -179, 0), K(2, 120, 0, 0) }));
    MotionDeltas d;
    EvaluateTracks(m, 0.9, 8.0f, false, &d);
    CHECK(AngleBetweenDeg(d.joint[(int)Joint::Hips].rot, Deg(0, 179, 0)) < 1e-3f);
    EvaluateTracks(m, 1.5, 8.0f, false, &d);
    CHECK(AngleBetweenDeg(d.joint[(int)Joint::Hips].rot, Deg(0, -179, 0)) < 1e-3f);
    EvaluateTracks(m, 2.0, 8.0f, false, &d);
    CHECK(AngleBetweenDeg(d.joint[(int)Joint::Hips].rot, Deg(120, 0, 0)) < 1e-3f);
}

TEST(TestTracks_FullSpinBySuccessiveKeys)
{
    // a looping full turn of the Hips: 0, 90, 180, -90, 0. The yaw keeps turning one way and adds up to 360.
    const char* modes[] = { "linear", "cubic" };
    for (const char* mode : modes) {
        Motion m = MakeMotion(4, true);
        m.tracks.push_back(MakeTrack(Joint::Hips, "rotationDeg", mode,
            { K(0, 0, 0, 0), K(1, 0, 90, 0), K(2, 0, 180, 0), K(3, 0, -90, 0), K(4, 0, 0, 0) }));
        MotionDeltas d;
        EvaluateTracks(m, 0.0, 8.0f, false, &d);
        float prev = YawDeg(d.joint[(int)Joint::Hips].rot), total = 0.0f;
        bool monotonic = true;
        for (int i = 1; i <= 400; i++) {
            EvaluateTracks(m, i * 0.01, 8.0f, false, &d);
            const float y = YawDeg(d.joint[(int)Joint::Hips].rot);
            const float step = WrapDeg(y - prev);
            if (!(step > 0.0f && step < 5.0f)) monotonic = false;
            total += step;
            prev = y;
        }
        CHECK(monotonic);
        CHECK(Near(total, 360.0f, 0.05f));
    }
}
