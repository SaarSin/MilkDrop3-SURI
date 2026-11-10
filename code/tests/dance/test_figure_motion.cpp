// test_figure_motion.cpp
//
// Phase 17 M5: tests for figure/figure_motion.* (facing, neon colour, colour smoothing, placement).

#include "../mini_test.h"
#include "figure/figure_motion.h"
#include <limits>
#include <math.h>

using namespace dance;

namespace {
const double kPi = 3.14159265358979323846;
bool Near(float a, float b, float eps = 1e-4f) { return fabsf(a - b) <= eps; }
// a - b wrapped to [-pi, pi)
double WrapDiff(double a, double b) {
    double d = fmod(a - b + kPi, 2.0 * kPi);
    if (d < 0.0) d += 2.0 * kPi;
    return d - kPi;
}
}

TEST(TestFigureMotion_YawFront)
{
    const float lim = (float)(FigureFacing::kSwayDeg * kPi / 180.0) + 1e-5f;
    bool ok = true;
    for (int i = 0; i < 4000; i++) {   // t in [0, 40) at 0.01 s
        const float y = FigureYaw(i * 0.01);
        if (!(fabsf(y) <= lim)) ok = false;
    }
    CHECK(ok);
    CHECK(Near(FigureYaw(0.0), 0.0f));
    CHECK(FigureYaw(-5.0) == FigureYaw(0.0));                                    // negative t counts as 0
    CHECK(FigureYaw(std::numeric_limits<double>::quiet_NaN()) == FigureYaw(0.0));
    CHECK(Near(FigureYaw(2.5), (float)(FigureFacing::kSwayDeg * kPi / 180.0)));  // a quarter sway period
}

TEST(TestFigureMotion_YawFullTurn)
{
    // Unwrapped yaw from 40 s to 45 s: the sway is sin(2 pi t / 10), equal at both ends (0), so exactly one turn.
    double total = 0.0;
    double prev = FigureYaw(40.0);
    bool continuous = true, inRange = true;
    for (int i = 1; i <= 5000; i++) {
        const double y = FigureYaw(40.0 + i * 0.001);
        const double d = WrapDiff(y, prev);
        if (fabs(d) > 0.01) continuous = false;
        total += d;
        prev = y;
    }
    CHECK(fabs(total - 2.0 * kPi) < 1e-3);
    CHECK(continuous);
    // continuous modulo 2 pi everywhere (several cycles), and always within [-pi, pi)
    prev = FigureYaw(0.0);
    for (int i = 1; i <= 160000; i++) {   // 0 .. 160 s at 1 ms
        const double y = FigureYaw(i * 0.001);
        if (fabs(WrapDiff(y, prev)) > 0.01) continuous = false;
        if (!(y >= -kPi && y < kPi)) inRange = false;
        prev = y;
    }
    CHECK(continuous);
    CHECK(inRange);
    // after the turn the figure faces front again
    CHECK(fabsf(FigureYaw(46.0)) <= (float)(FigureFacing::kSwayDeg * kPi / 180.0) + 1e-5f);
}

TEST(TestFigureMotion_AwayLessThan10Percent)
{
    int away = 0, n = 0;
    for (int i = 0; i <= 7500; i++, n++)   // 0 .. 750 s at 0.1 s
        if (fabsf(FigureYaw(i * 0.1)) > (float)(kPi / 2.0)) away++;
    CHECK(away > 0);                       // the turns do happen
    CHECK(away * 10 < n);
}

TEST(TestFigureMotion_NeonDarkIsCyan)
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    float o[3];
    FigureNeonColour(0, 0, 0, 1.0f, o);
    CHECK(Near(o[0], 0) && Near(o[1], 1) && Near(o[2], 1));
    FigureNeonColour(0.05f, 0.02f, 0.07f, 1.0f, o);           // below 0.08: still dark
    CHECK(Near(o[0], 0) && Near(o[1], 1) && Near(o[2], 1));
    FigureNeonColour(nan, nan, nan, nan, o);
    CHECK(Near(o[0], 0) && Near(o[1], 1) && Near(o[2], 1));
    FigureNeonColour(-1, -2, -3, 1.0f, o);
    CHECK(Near(o[0], 0) && Near(o[1], 1) && Near(o[2], 1));

    // full brightness, hue kept at average bass
    FigureNeonColour(0.5f, 0.0f, 0.0f, 1.0f, o);
    CHECK(Near(o[0], 1) && Near(o[1], 0) && Near(o[2], 0));
    FigureNeonColour(0.2f, 0.1f, 0.0f, 1.0f, o);
    CHECK(Near(o[0], 1) && Near(o[1], 0.5f) && Near(o[2], 0));
    // white keeps no hue
    FigureNeonColour(1, 1, 1, 3.0f, o);
    CHECK(Near(o[0], 1) && Near(o[1], 1) && Near(o[2], 1));
    // loud bass turns the hue forward, at most a third of the wheel: red -> (almost) green
    FigureNeonColour(1, 0, 0, 100.0f, o);
    CHECK(o[1] > 0.9f && o[0] < 0.1f);
    // quiet bass turns it back by at most 0.1 of the wheel: red -> towards magenta
    FigureNeonColour(1, 0, 0, 0.0f, o);
    CHECK(Near(o[0], 1) && Near(o[1], 0) && o[2] > 0.5f);
    for (int k = 0; k < 3; k++) CHECK(o[k] >= 0.0f && o[k] <= 1.0f);
}

TEST(TestFigureMotion_ColourSmootherNaN)
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    ColourSmoother s;
    CHECK(s.rgb[0] == 0 && s.rgb[1] == 1 && s.rgb[2] == 1 && s.bass == 1);
    const float bad[3] = { nan, inf, -inf };
    for (int i = 0; i < 200; i++) s.Step(bad, nan, 1.0f / 60.0f);
    for (int k = 0; k < 3; k++) CHECK(isfinite(s.rgb[k]) && s.rgb[k] >= 0.0f && s.rgb[k] <= 1.0f);
    CHECK(isfinite(s.bass) && s.bass > 0.0f);
    s.Step(bad, inf, 1.0f / 60.0f);
    s.Step(bad, -inf, nan);
    s.Step(bad, 2.0f, inf);
    for (int k = 0; k < 3; k++) CHECK(isfinite(s.rgb[k]));
    CHECK(isfinite(s.bass) && s.bass > 0.0f);

    // time constants: after one tau, 1 - 1/e of the step
    ColourSmoother c;
    const float red[3] = { 1, 0, 0 };
    for (int i = 0; i < 25; i++) c.Step(red, 1.0f, 0.01f);   // 0.25 s
    CHECK(Near(c.rgb[0], 1.0f - expf(-1.0f), 1e-3f));
    ColourSmoother b;
    for (int i = 0; i < 150; i++) b.Step(red, 2.0f, 0.01f);  // 1.5 s
    CHECK(Near(b.bass, 2.0f - expf(-1.0f), 1e-3f));
    // a zero or negative dt changes nothing
    const float before = b.rgb[1];
    b.Step(red, 50.0f, 0.0f);
    b.Step(red, 50.0f, -1.0f);
    CHECK(b.rgb[1] == before && Near(b.bass, 2.0f - expf(-1.0f), 1e-3f));
}

TEST(TestFigureMotion_PlacementFeetAndHeight)
{
    const float lo[3] = { -1, 0, 3 }, hi[3] = { 1, 2, 5 };
    const FigurePlacement p = PlaceFigure(lo, hi);
    CHECK(Near(lo[1] * p.scale + p.offset[1], -0.76f));   // feet 12 % above the bottom edge
    CHECK(Near(hi[1] * p.scale + p.offset[1], 0.54f));    // 65 % of the view height
    CHECK(Near(0.0f * p.scale + p.offset[0], 0.0f));      // x centred
    CHECK(Near(4.0f * p.scale + p.offset[2], 0.0f));      // z centred
    CHECK(Near(p.scale, 0.65f));

    // offset bounds: same height, other origin
    const float lo2[3] = { 10, -5, -2 }, hi2[3] = { 12, -1, 0 };
    const FigurePlacement q = PlaceFigure(lo2, hi2);
    CHECK(Near(lo2[1] * q.scale + q.offset[1], -0.76f) && Near(hi2[1] * q.scale + q.offset[1], 0.54f));
    CHECK(Near(11.0f * q.scale + q.offset[0], 0.0f) && Near(-1.0f * q.scale + q.offset[2], 0.0f));

    // flat or broken bounds stay finite
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float flat[3] = { 0, 1, 0 }, bad[3] = { nan, nan, nan };
    const FigurePlacement f = PlaceFigure(flat, flat);
    const FigurePlacement g = PlaceFigure(bad, hi);
    CHECK(isfinite(f.scale) && f.scale > 0 && isfinite(f.offset[0]) && isfinite(f.offset[1]) && isfinite(f.offset[2]));
    CHECK(isfinite(g.scale) && g.scale > 0 && isfinite(g.offset[0]) && isfinite(g.offset[1]) && isfinite(g.offset[2]));
}
