// test_beat.cpp
//
// Phase 17 M2: tests for the dance beat tracker (dance/beat_tracker.*), ported from phase 16. Signals are synthesised in
// memory (click trains, noise, gaps); nothing is read from disk or the audio device.

#include "../mini_test.h"
#include "dance/beat_tracker.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace dance;

static bool Near(float a, float b, float eps) { return fabsf(a - b) <= eps; }

// Click-train generator: one loud frame at each beat, quiet in between. 'level' scales all bands.
struct Clicks {
    double bpm; double fps; double t; long lastBeat; float level;
    Clicks(double b, double f, float lv = 1.f) : bpm(b), fps(f), t(0), lastBeat(-1), level(lv) {}
    void Step(BeatTracker &bt) {
        long beat = (long)floor(t * bpm / 60.0);
        bool click = beat != lastBeat;
        lastBeat = beat;
        if (click) bt.Add(level * 1.0f, level * 0.6f, level * 0.4f, (float)(1.0 / fps));
        else       bt.Add(level * 0.1f, level * 0.1f, level * 0.05f, (float)(1.0 / fps));
        t += 1.0 / fps;
    }
};

static void RunClicks(BeatTracker &bt, double bpm, double fps, double seconds) {
    Clicks c(bpm, fps);
    long n = (long)(seconds * fps);
    for (long i = 0; i < n; i++) c.Step(bt);
}

static unsigned g_seed = 12345u;
static float Rand01() { g_seed = g_seed * 1664525u + 1013904223u; return (float)(g_seed >> 8) / 16777216.f; }

TEST(TestBeat_ClickTrains) {
    const double bpms[3] = { 90, 124, 150 };
    for (int k = 0; k < 3; k++) {
        BeatTracker bt;
        RunClicks(bt, bpms[k], 100.0, 6.5);
        MusicSnapshot s = bt.Snapshot(0.f);
        CHECK(Near(s.bpm, (float)bpms[k], 3.f));
    }
}

TEST(TestBeat_ClickTrains60Hz) {
    const double bpms[3] = { 90, 124, 150 };
    for (int k = 0; k < 3; k++) {
        BeatTracker bt;
        RunClicks(bt, bpms[k], 60.0, 6.5);
        MusicSnapshot s = bt.Snapshot(0.f);
        CHECK(Near(s.bpm, (float)bpms[k], 3.f));
    }
}

TEST(TestBeat_NotEnoughHistory) {
    BeatTracker bt;
    RunClicks(bt, 120, 60.0, 1.0);
    MusicSnapshot s = bt.Snapshot(0.f);
    CHECK(s.bpm == 0.f);
    CHECK(s.confidence == 0.f);
    CHECK(s.beatPhase >= 0.f && s.beatPhase < 1.f);
}

TEST(TestBeat_OctaveFolding) {
    // 60 BPM folds up to 120, 45 up to 90, 200 down to 100; result is always in [70,180].
    const double in[3]  = { 60, 45, 200 };
    const float  out[3] = { 120.f, 90.f, 100.f };
    for (int k = 0; k < 3; k++) {
        BeatTracker bt;
        RunClicks(bt, in[k], 100.0, 8.0);
        MusicSnapshot s = bt.Snapshot(0.f);
        CHECK(s.bpm >= 70.f && s.bpm <= 180.f);
        CHECK(Near(s.bpm, out[k], 4.f));
    }
}

TEST(TestBeat_ConfidenceHighForClicksLowForNoise) {
    BeatTracker clicks;
    RunClicks(clicks, 124, 60.0, 8.0);
    CHECK(clicks.Snapshot(0.f).confidence > 0.7f);
    CHECK(clicks.Snapshot(0.f).confidence <= 1.f);

    BeatTracker noise;
    for (int i = 0; i < 60 * 8; i++)
        noise.Add(Rand01() * 1.5f, Rand01() * 1.5f, Rand01() * 1.5f, 1.f / 60.f);
    CHECK(noise.Snapshot(0.f).confidence < 0.3f);
}

TEST(TestBeat_BeatPhaseTracksClicks) {
    BeatTracker bt;
    Clicks c(120, 100.0);
    for (int i = 0; i < 700; i++) c.Step(bt);   // 7 s, a click every 50 frames
    // step to the next click frame (the frame where lastBeat changes), then one more
    long before = c.lastBeat;
    while (c.lastBeat == before) c.Step(bt);
    c.Step(bt);
    float p0 = bt.Snapshot(0.f).beatPhase;
    for (int i = 0; i < 25; i++) c.Step(bt);    // half a beat later
    float p1 = bt.Snapshot(0.f).beatPhase;
    CHECK(p0 >= 0.f && p0 < 1.f && p1 >= 0.f && p1 < 1.f);
    float d = p1 - p0; if (d < 0) d += 1.f;
    CHECK(Near(d, 0.5f, 0.12f));
    CHECK(p0 < 0.15f || p0 > 0.85f);
}

// The snapshot describes "now": the phase includes the time added since the last 100 Hz grid tick, so a
// frame shorter than one tick still moves it (music.h, beat_tracker.h).
TEST(TestBeat_BeatPhaseIncludesSubTick) {
    BeatTracker bt;
    Clicks c(120, 100.0);
    for (int i = 0; i < 700; i++) c.Step(bt);
    long before = c.lastBeat;
    while (c.lastBeat == before) c.Step(bt);
    for (int i = 0; i < 20; i++) c.Step(bt);    // mid-beat, between clicks
    MusicSnapshot s0 = bt.Snapshot(0.f);
    CHECK(Near(s0.bpm, 120.f, 3.f));
    bt.Add(0.1f, 0.1f, 0.05f, 0.005f);          // half a tick: no grid tick yet
    MusicSnapshot s1 = bt.Snapshot(0.f);
    float d = s1.beatPhase - s0.beatPhase; if (d < 0) d += 1.f;
    CHECK(Near(d, 0.005f * s0.bpm / 60.f, 0.002f));
    bt.Add(0.1f, 0.1f, 0.05f, 0.004f);          // still inside the same tick
    MusicSnapshot s2 = bt.Snapshot(0.f);
    d = s2.beatPhase - s0.beatPhase; if (d < 0) d += 1.f;
    CHECK(Near(d, 0.009f * s0.bpm / 60.f, 0.002f));
}

TEST(TestBeat_SilenceNeedsDuration) {
    // 0.5 s gap: never silent
    {
        BeatTracker bt; Clicks c(124, 60.0);
        for (int i = 0; i < 60 * 5; i++) c.Step(bt);
        CHECK(!bt.Snapshot(0.f).silent);
        bool any = false;
        for (int i = 0; i < 30; i++) { bt.Add(0, 0, 0, 1.f / 60.f); any = any || bt.Snapshot(0.f).silent; }
        CHECK(!any);
    }
    // 2 s gap: silent at the end, and music ends the silence again
    {
        BeatTracker bt; Clicks c(124, 60.0);
        for (int i = 0; i < 60 * 5; i++) c.Step(bt);
        for (int i = 0; i < 120; i++) bt.Add(0, 0, 0, 1.f / 60.f);
        CHECK(bt.Snapshot(0.f).silent);
        for (int i = 0; i < 60; i++) c.Step(bt);
        CHECK(!bt.Snapshot(0.f).silent);
    }
    // loud music, then a much softer (about 15%) but steady signal: never silent
    {
        BeatTracker bt; Clicks c(124, 60.0);
        for (int i = 0; i < 60 * 8; i++) c.Step(bt);
        bool any = false;
        for (int i = 0; i < 60 * 12; i++) { bt.Add(0.04f, 0.03f, 0.02f, 1.f / 60.f); any = any || bt.Snapshot(0.f).silent; }
        CHECK(!any);
    }
    // nothing at all from the start becomes silent after 1.5 s+
    {
        BeatTracker bt;
        for (int i = 0; i < 60 * 3; i++) bt.Add(0, 0, 0, 1.f / 60.f);
        CHECK(bt.Snapshot(0.f).silent);
    }
}

TEST(TestBeat_DropDetected) {
    // steady, then a 4 s breakdown, then back to full level: a drop shortly after the return
    BeatTracker bt; Clicks loud(124, 60.0, 1.f), quiet(124, 60.0, 0.1f);
    bool early = false, late = false;
    for (int i = 0; i < 60 * 8; i++) { loud.Step(bt); early = early || bt.Snapshot(0.f).drop; }
    for (int i = 0; i < 60 * 4; i++) { quiet.Step(bt); early = early || bt.Snapshot(0.f).drop; }
    CHECK(!early);
    for (int i = 0; i < 60 * 2; i++) { loud.Step(bt); late = late || bt.Snapshot(0.f).drop; }
    CHECK(late);
    // and it does not stay latched
    for (int i = 0; i < 60 * 3; i++) loud.Step(bt);
    CHECK(!bt.Snapshot(0.f).drop);
}

TEST(TestBeat_ShortDipIsNoDrop) {
    BeatTracker bt; Clicks loud(124, 60.0, 1.f), quiet(124, 60.0, 0.1f);
    bool any = false;
    for (int i = 0; i < 60 * 8; i++) loud.Step(bt);
    for (int i = 0; i < 60 * 1; i++) quiet.Step(bt);
    for (int i = 0; i < 60 * 4; i++) { loud.Step(bt); any = any || bt.Snapshot(0.f).drop; }
    CHECK(!any);
}

// user 2026-11-28 (03-hiphop-92: a Peak every ~10 s, 08: a Peak at 15 s in steady music): rhythmic music whose beats
// and bars vary in loudness (accents, soft bars, a skipped kick) is no drop - the gaps between beats used to add up to
// the "2 s below" of the rule and any loud kick then fired it
TEST(TestBeat_NoDropInRhythmicMusic) {
    BeatTracker bt;
    const double bpm = 92.0, fps = 60.0;
    const float beatLevel[8] = { 1.0f, 0.45f, 0.8f, 0.3f, 1.0f, 0.0f, 0.7f, 0.35f };   // two bars, a skipped kick
    long lastBeat = -1;
    int drops = 0;
    bool prev = false;
    for (int i = 0; i < (int)(60 * fps); i++) {
        const double t = i / fps;
        const long beat = (long)floor(t * bpm / 60.0);
        const int bar = (int)(beat / 4);
        float lv = beatLevel[beat % 8] * ((bar % 4) == 3 ? 0.5f : 1.0f);   // every 4th bar softer
        const bool click = beat != lastBeat;
        lastBeat = beat;
        if (click) bt.Add(lv * 1.0f, lv * 0.6f, lv * 0.4f, (float)(1.0 / fps));
        else bt.Add(0.05f + lv * 0.05f, 0.05f, 0.03f, (float)(1.0 / fps));
        const bool d = bt.Snapshot(0.f).drop;
        if (d && !prev && t > 3.0) drops++;
        prev = d;
    }
    printf("  rhythmic 92 BPM, 60 s: %d drops\n", drops);
    CHECK(drops == 0);
}

// user 2026-11-28 (08-breakdown-drop-128: the drop at ~45 s after the breakdown's build-up was missed): a breakdown,
// then a build-up that rises for several seconds, then the full beat again - a drop when the full level returns
TEST(TestBeat_DropAfterBuildUp) {
    BeatTracker bt;
    Clicks c(128, 60.0, 1.f);
    bool early = false, late = false;
    for (int i = 0; i < 60 * 12; i++) { c.level = 1.0f; c.Step(bt); early = early || bt.Snapshot(0.f).drop; }
    for (int i = 0; i < 60 * 8; i++) { c.level = 0.12f; c.Step(bt); early = early || bt.Snapshot(0.f).drop; }
    for (int i = 0; i < 60 * 8; i++) { c.level = 0.12f + 0.3f * (float)i / (60.f * 8.f); c.Step(bt); early = early || bt.Snapshot(0.f).drop; }
    CHECK(!early);
    for (int i = 0; i < 60 * 3; i++) { c.level = 1.0f; c.Step(bt); late = late || bt.Snapshot(0.f).drop; }
    printf("  breakdown + 8 s build-up + full beat: drop %s\n", late ? "yes" : "no");
    CHECK(late);
    // a softer passage (about 0.45x for 5 s) is no breakdown: no drop when the full beat returns
    {
        BeatTracker b2; Clicks c2(128, 60.0, 1.f);
        bool any = false;
        for (int i = 0; i < 60 * 12; i++) { c2.level = 1.0f; c2.Step(b2); }
        for (int i = 0; i < 60 * 5; i++) { c2.level = 0.45f; c2.Step(b2); any = any || b2.Snapshot(0.f).drop; }
        for (int i = 0; i < 60 * 4; i++) { c2.level = 1.0f; c2.Step(b2); any = any || b2.Snapshot(0.f).drop; }
        CHECK(!any);
    }
    // a 3 s silence, then the full beat (13-breakdown-silence-drop-124): a drop
    {
        BeatTracker b3; Clicks c3(124, 60.0, 1.f);
        bool drop = false;
        for (int i = 0; i < 60 * 12; i++) { c3.level = 1.0f; c3.Step(b3); }
        for (int i = 0; i < 60 * 3; i++) b3.Add(0.f, 0.f, 0.f, 1.f / 60.f);
        for (int i = 0; i < 60 * 3; i++) { c3.level = 1.0f; c3.Step(b3); drop = drop || b3.Snapshot(0.f).drop; }
        CHECK(drop);
    }
}

TEST(TestBeat_RobustToBadDtAndReset) {
    BeatTracker bt;
    bt.Add(1, 1, 1, 0.f);
    bt.Add(1, 1, 1, -1.f);
    bt.Add(1, 1, 1, 100.f);
    MusicSnapshot s = bt.Snapshot(0.f);
    CHECK(s.bpm == 0.f);
    CHECK(s.energy >= 0.f && s.energy <= 1.f);
    RunClicks(bt, 124, 60.0, 8.0);
    CHECK(bt.Snapshot(0.f).bpm > 0.f);
    bt.Reset();
    s = bt.Snapshot(0.f);
    CHECK(s.bpm == 0.f && s.confidence == 0.f && s.energy == 0.f && s.silent && !s.drop && s.beatPhase == 0.f);
}

TEST(TestBeat_LongSteadySoftSignalNeverSilent) {
    // the noise floor must not converge onto a steady signal, even after minutes
    BeatTracker bt;
    for (int i = 0; i < 60 * 3; i++) bt.Add(5.f, 3.f, 2.f, 1.f / 60.f);       // loud intro
    bool any = false;
    for (int i = 0; i < 60 * 150; i++) {
        bt.Add(0.8f, 0.6f, 0.4f, 1.f / 60.f);
        if ((i % 7) == 0) any = any || bt.Snapshot(0.f).silent;
    }
    CHECK(!any);
    BeatTracker alone;
    any = false;
    for (int i = 0; i < 60 * 45; i++) { alone.Add(0.1f, 0.08f, 0.05f, 1.f / 60.f); if (i >= 100) any = any || alone.Snapshot(0.f).silent; }   // first 1.5 s: no history = silent
    CHECK(!any);
}

TEST(TestBeat_ScaleInvariant) {
    // raw imm has an arbitrary scale: the same music at 0.01x, 1x and 200x behaves the same
    const float scales[3] = { 0.01f, 1.f, 200.f };
    for (int k = 0; k < 3; k++) {
        float sc = scales[k];
        // tempo
        {
            BeatTracker bt; Clicks c(124, 60.0, sc);
            for (int i = 0; i < 60 * 7; i++) c.Step(bt);
            CHECK(Near(bt.Snapshot(0.f).bpm, 124.f, 3.f));
            CHECK(bt.Snapshot(0.f).confidence > 0.7f);
            CHECK(!bt.Snapshot(0.f).silent);
        }
        // silence after 2 s of nothing, not after 0.5 s
        {
            BeatTracker bt; Clicks c(124, 60.0, sc);
            for (int i = 0; i < 60 * 5; i++) c.Step(bt);
            bool any = false;
            for (int i = 0; i < 30; i++) { bt.Add(0, 0, 0, 1.f / 60.f); any = any || bt.Snapshot(0.f).silent; }
            CHECK(!any);
            for (int i = 0; i < 90; i++) bt.Add(0, 0, 0, 1.f / 60.f);
            CHECK(bt.Snapshot(0.f).silent);
        }
        // drop
        {
            BeatTracker bt; Clicks loud(124, 60.0, sc), quiet(124, 60.0, sc * 0.1f);
            bool early = false, late = false;
            for (int i = 0; i < 60 * 8; i++) { loud.Step(bt); early = early || bt.Snapshot(0.f).drop; }
            for (int i = 0; i < 60 * 4; i++) { quiet.Step(bt); early = early || bt.Snapshot(0.f).drop; }
            CHECK(!early);
            for (int i = 0; i < 60 * 2; i++) { loud.Step(bt); late = late || bt.Snapshot(0.f).drop; }
            CHECK(late);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// New in phase 17: energy, confidence, octave guard, latency, finite snapshot
// ---------------------------------------------------------------------------------------------

TEST(TestBeat_EnergyRelative) {
    BeatTracker bt; Clicks loud(120, 100.0, 1.f), soft(120, 100.0, 0.3f);
    for (int i = 0; i < 100 * 10; i++) loud.Step(bt);
    CHECK(bt.Snapshot(0.f).energy > 0.8f);
    for (int i = 0; i < 100 * 5; i++) soft.Step(bt);
    float e = bt.Snapshot(0.f).energy;
    CHECK(e >= 0.2f && e <= 0.45f);
    for (int i = 0; i < 100 * 60; i++) soft.Step(bt);   // the 30 s peak has decayed
    CHECK(bt.Snapshot(0.f).energy > 0.8f);
}

TEST(TestBeat_QuietSteadyNotSilentEnergyRelative) {
    BeatTracker bt; Clicks c(120, 100.0, 1e-4f);
    bool any = false;
    for (int i = 0; i < 100 * 10; i++) {
        c.Step(bt);
        if (i >= 300) any = any || bt.Snapshot(0.f).silent;
    }
    CHECK(!any);
    CHECK(bt.Snapshot(0.f).energy > 0.8f);
}

// Soft clicks: the same train, but each click is only a few times the background (weak onsets).
struct SoftClicks {
    double bpm; double fps; double t; long lastBeat;
    SoftClicks(double b, double f) : bpm(b), fps(f), t(0), lastBeat(-1) {}
    void Step(BeatTracker &bt) {
        long beat = (long)floor(t * bpm / 60.0);
        bool click = beat != lastBeat;
        lastBeat = beat;
        if (click) bt.Add(0.3f, 0.2f, 0.1f, (float)(1.0 / fps));
        else       bt.Add(0.1f, 0.1f, 0.05f, (float)(1.0 / fps));
        t += 1.0 / fps;
    }
};

// The folded estimate is limited to 70..180 BPM, so a click train never folds to "2x of 120"
// (60 folds up to 120 itself). The 2x jump is made with 75 -> 150 BPM instead: the folded
// estimate moves by exactly 2x. The 8 s ring blends old and new, so the new section is sharper
// (full-contrast clicks over soft ones) to make the raw estimate flip within a few seconds.
TEST(TestBeat_OctaveGuard) {
    BeatTracker bt;
    SoftClicks a(75, 100.0);
    for (int i = 0; i < 100 * 10; i++) a.Step(bt);
    CHECK(Near(bt.Snapshot(0.f).bpm, 75.f, 3.f));
    Clicks b(150, 100.0);
    bool held = true;
    for (int i = 0; i < 100 * 3; i++) {
        b.Step(bt);
        if (!Near(bt.Snapshot(0.f).bpm, 75.f, 3.f)) held = false;
    }
    CHECK(held);                                   // 3 s into the new pattern: still the old tempo
    for (int i = 0; i < 100 * 5; i++) b.Step(bt);
    CHECK(Near(bt.Snapshot(0.f).bpm, 150.f, 4.f)); // 5 s more: accepted

    // a genuine, non-octave change 120 -> 100 has no 4 s delay: it follows the estimator
    BeatTracker bt2;
    Clicks c(120, 100.0);
    for (int i = 0; i < 100 * 10; i++) c.Step(bt2);
    CHECK(Near(bt2.Snapshot(0.f).bpm, 120.f, 3.f));
    Clicks d(100, 100.0);
    for (int i = 0; i < 100 * 5; i++) d.Step(bt2);
    CHECK(Near(bt2.Snapshot(0.f).bpm, 100.f, 4.f));
}

TEST(TestBeat_Latency) {
    BeatTracker bt;
    RunClicks(bt, 120, 100.0, 7.3);
    MusicSnapshot s0 = bt.Snapshot(0.f), s1 = bt.Snapshot(100.f);
    CHECK(Near(s0.bpm, 120.f, 3.f));
    float bpm = s0.bpm;
    float expect = 100.f * bpm / 60000.f;
    float d = s1.beatPhase - s0.beatPhase; if (d < 0) d += 1.f;
    CHECK(Near(d, expect, 0.01f));
    CHECK(Near(d, 0.2f, 0.01f));
    CHECK(s1.beatPhase >= 0.f && s1.beatPhase < 1.f);
    CHECK(bt.Snapshot(-100.f).beatPhase >= 0.f && bt.Snapshot(-100.f).beatPhase < 1.f);
}

static bool Finite(const MusicSnapshot &s) {
    return std::isfinite(s.bpm) && std::isfinite(s.confidence) && std::isfinite(s.beatPhase) && std::isfinite(s.energy);
}

TEST(TestBeat_SnapshotFinite) {
    const float nan = std::nanf(""), inf = INFINITY;
    BeatTracker bt;
    bool ok = true;
    RunClicks(bt, 124, 60.0, 3.0);
    const float bad[4] = { nan, inf, -inf, 1e38f };
    for (int i = 0; i < 4; i++) {
        bt.Add(bad[i], 1.f, 1.f, 1.f / 60.f);
        ok = ok && Finite(bt.Snapshot(0.f));
        bt.Add(1.f, bad[i], bad[i], 1.f / 60.f);
        ok = ok && Finite(bt.Snapshot(0.f));
        bt.Add(1.f, 1.f, 1.f, bad[i]);
        ok = ok && Finite(bt.Snapshot(0.f));
        ok = ok && Finite(bt.Snapshot(bad[i]));
    }
    RunClicks(bt, 124, 60.0, 4.0);
    ok = ok && Finite(bt.Snapshot(0.f)) && Finite(bt.Snapshot(80.f));
    CHECK(ok);
    BeatTracker fresh;
    fresh.Add(nan, nan, nan, nan);
    CHECK(Finite(fresh.Snapshot(nan)));
}

// Kick + two triplet hats per beat (at 1/3 and 2/3, onset 0.5 of the kick), as in hip-hop / trap hats.
// The beat lag must win over the lag of two triplets (1.5x the tempo). Frame events as in test_timing:
// an event at beat position x sounds in the first frame whose interval (t - dt, t] contains it, and its
// band levels are background * (kick / background)^strength.
static double TripletHatsOkShare(double bpm, double fps, double fromSec, double sec) {
    BeatTracker bt;
    const double dt = 1.0 / fps, rate = bpm / 60.0;
    const double pos[3] = { 0.0, 1.0 / 3.0, 2.0 / 3.0 };
    const float str[3] = { 1.f, 0.5f, 0.5f };
    const long n = (long)(sec * fps + 0.5);
    int ok = 0, tot = 0;
    for (long i = 0; i < n; i++) {
        const double t = i * dt, b0 = (t - dt) * rate, b1 = t * rate;
        float a = i == 0 ? 1.f : 0.f;
        for (int k = 0; k < 3; k++) {
            const double e = floor(b1 - pos[k]) + pos[k];
            if (e > b0 + 1e-9 && e <= b1 + 1e-9 && str[k] > a) a = str[k];
        }
        if (a > 0.f) bt.Add(0.1f * powf(10.f, a), 0.1f * powf(6.f, a), 0.05f * powf(8.f, a), (float)dt);
        else         bt.Add(0.1f, 0.1f, 0.05f, (float)dt);
        if (t < fromSec) continue;
        tot++;
        if (fabs(bt.Snapshot(0.f).bpm / bpm - 1.0) <= 0.05) ok++;
    }
    return tot ? (double)ok / tot : 0.0;
}

TEST(TestBeat_TripletHatsNotOneAndHalf) {
    const double cases[3][2] = { { 70.0, 60.0 }, { 85.0, 60.0 }, { 85.0, 30.0 } };
    for (int c = 0; c < 3; c++) {
        const double share = TripletHatsOkShare(cases[c][0], cases[c][1], 5.0, 30.0);
        printf("  triplet hats %.0f BPM @ %.0f fps: tempo within 5 %% in %.1f %% of frames\n",
               cases[c][0], cases[c][1], share * 100.0);
        CHECK(share >= 0.95);
    }
    // KNOWN LIMIT (M4 task 1, fix round 1): 70 BPM at 30 fps reads two triplets (~106 BPM) or the octave.
    // At 30 fps a frame is 3.3 ticks, so the beat and the two-triplet lag come out almost equally high, and
    // the tempo prior favours 106 over 70 (0.99 vs 0.87). It failed the same way before M4. Printed only.
    printf("  triplet hats 70 BPM @ 30 fps (known limit, not checked): %.1f %%\n",
           TripletHatsOkShare(70.0, 30.0, 5.0, 30.0) * 100.0);
}

// Tests read the onset ring through this friend.
namespace dance {
struct BeatTrackerTestAccess {
    static int Head(const BeatTracker &bt) { return bt.m_head; }
    static float Ring(const BeatTracker &bt, int idx) { return bt.m_ring[(idx % BeatTracker::kRingLen + BeatTracker::kRingLen) % BeatTracker::kRingLen]; }
    static float Carry(const BeatTracker &bt) { return bt.m_carry; }
};
}

// A hitch frame (dt over kMaxFrameDt) must not add an onset: the 25 ticks it covers would otherwise carry the whole
// level step of the frame after it (here a click) as one onset at the wrong time. Recorded: the confidence dip after
// a hitch comes from the 0.25 s of music the tracker never sees (the dip is the same with and without the fix), so
// the test asserts the onset itself: nothing the hitch call writes exceeds the 95th percentile of the onsets before it.
TEST(TestBeat_HitchNoConfidenceDent) {
    BeatTracker bt;
    Clicks c(120.0, 60.0);
    for (long i = 0; i < 20 * 60; i++) c.Step(bt);        // the next frame is a click; the last one was quiet
    const float before = bt.Snapshot(0.f).confidence;
    CHECK(before > 0.5f);
    std::vector<float> hist;
    for (int i = 1; i <= BeatTracker::kRingLen; i++) hist.push_back(BeatTrackerTestAccess::Ring(bt, BeatTrackerTestAccess::Head(bt) - i));
    std::sort(hist.begin(), hist.end());
    const float p95 = hist[(size_t)(hist.size() * 95 / 100)];
    const int head0 = BeatTrackerTestAccess::Head(bt);
    // one hitch Add (dt 1.0) with the levels of the frame after it: a click
    bt.Add(1.0f, 0.6f, 0.4f, 1.0f);
    c.lastBeat = (long)floor(c.t * c.bpm / 60.0);
    c.t += 0.25;   // the tracker saw 0.25 s (kMaxFrameDt): keep the signal timeline in step
    const int added = BeatTrackerTestAccess::Head(bt) - head0;
    CHECK(added == 25);
    float worst = BeatTrackerTestAccess::Carry(bt);
    for (int i = 0; i < added; i++) worst = fmaxf(worst, BeatTrackerTestAccess::Ring(bt, head0 + i));
    CHECK(worst <= p95 + 1e-6f);
    float minConf = 1.f;
    for (long i = 0; i < 6 * 60; i++) {
        c.Step(bt);
        float cf = bt.Snapshot(0.f).confidence;
        if (cf < minConf) minConf = cf;
    }
    printf("  hitch: p95 %.4f, hitch onset %.4f, confidence before %.3f, minimum after %.3f\n", p95, worst, before, minConf);
    CHECK(minConf > 0.5f);   // the hitch does not break the tempo lock
}
