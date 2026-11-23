// test_clock.cpp
//
// Phase 17 M2: tests for the musical clock and timing modes (dance/musical_clock.*, spec 8.1, 8.2, 13.1).
// Snapshots are synthesised in memory; nothing is read from disk or the audio device.

#include "../mini_test.h"
#include "dance/frame.h"
#include "dance/musical_clock.h"
#include "dance/seeded_random.h"
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace dance;

static MusicSnapshot Snap(float bpm, float phase, float conf) {
    MusicSnapshot s;
    s.bpm = bpm; s.confidence = conf; s.beatPhase = phase; s.energy = 0.5f; s.silent = false; s.drop = false;
    return s;
}

static double Frac(double x) { return x - floor(x); }

// Runs the clock against a true beat grid and records the worst crossing error (seconds) at times >= settleFrom.
// Frame convention (musical_clock.h): the snapshot fed with Update(snap, dt) describes "now", the end of the
// frame interval, so the true beat is advanced by dt BEFORE its phase is sampled; the position after the
// update also stands for "now" (t + dt). 'scored' counts the crossings that were measured.
struct GridRun {
    MusicalClock clk;
    double t = 0, trueBeats = 0, worst = 0, fps;
    int scored = 0;
    bool decreased = false, incOk = true;
    double bpmNow;
    GridRun(double bpm, double ph0, double f = 60.0) : fps(f), bpmNow(bpm) { trueBeats = ph0; }
    void Run(double sec, double settleFrom) {
        const double dt = 1.0 / fps;
        long n = (long)(sec * fps + 0.5);
        for (long i = 0; i < n; i++) {
            const double rate = bpmNow / 60.0;
            const double tb0 = trueBeats;                 // true beat count at t
            trueBeats += rate * dt;                       // ... and at t + dt ("now")
            float ph = (float)Frac(trueBeats);
            double p0 = clk.BeatPosition();
            clk.Update(Snap((float)bpmNow, ph, 0.9f), (float)dt);
            double p1 = clk.BeatPosition();
            float gain = clk.PllGain();
            if (p1 < p0) decreased = true;
            if (p1 - p0 > (clk.SmoothedBpm() / 60.0) * dt + 0.5 * gain * dt + 1e-9) incOk = false;
            if (floor(p1) > floor(p0) && t >= settleFrom) {
                double tc = t + dt * (floor(p1) - p0) / (p1 - p0);       // crossing time of the clock
                double k = floor(tb0 + rate * (tc - t) + 0.5);             // nearest true beat index
                double tTrue = t + (k - tb0) / rate;
                double e = fabs(tc - tTrue);
                if (e > worst) worst = e;
                scored++;
            }
            t += dt;
        }
    }
};

TEST(TestClock_SpecT1Crossings) {
    GridRun g(120.0, 0.3);
    g.Run(25.0, 5.0);
    printf("  T1 worst crossing error: %.2f ms (%d crossings)\n", g.worst * 1000.0, g.scored);
    CHECK(!g.decreased);
    CHECK(g.scored >= 30);
    CHECK(g.worst <= 0.002);
}

TEST(TestClock_SpecT1Crossings30And144Fps) {
    const double fps[2] = { 30.0, 144.0 };
    for (int k = 0; k < 2; k++) {
        GridRun g(120.0, 0.3, fps[k]);
        g.Run(25.0, 5.0);
        printf("  T1 @%.0f fps worst crossing error: %.2f ms (%d crossings)\n", fps[k], g.worst * 1000.0, g.scored);
        CHECK(!g.decreased);
        CHECK(g.scored >= 30);
        CHECK(g.worst <= 0.003);
    }
}

TEST(TestClock_SpecT2TempoStep) {
    GridRun g(100.0, 0.3);
    g.Run(10.0, 1e9);
    g.bpmNow = 128.0;     // phase stays continuous: trueBeats keeps accumulating
    g.Run(8.0, 1e9);
    g.Run(15.0, 0.0);     // from 8 s after the step, score the crossings (15 s: >= 30 of them)
    printf("  T2 worst crossing error after 8 s: %.2f ms (%d crossings)\n", g.worst * 1000.0, g.scored);
    CHECK(!g.decreased);
    CHECK(g.incOk);
    CHECK(g.scored >= 30);
    CHECK(g.worst <= 0.005);
}

TEST(TestClock_SpecT3OnsetJitter) {
    MusicalClock clk;
    SeededRandom rng(3);
    const double dt = 1.0 / 60.0, bpm = 120.0;
    double t = 0, onset = 0;
    double nextOnset = 60.0 / bpm * (0.2 + 0.6 * rng.NextUnit());
    bool ok = true;
    for (int i = 0; i < 60 * 20; i++) {
        while (t >= nextOnset) {       // the onset of each beat falls at a random point inside it
            onset = nextOnset;
            int k = (int)floor(nextOnset * bpm / 60.0) + 1;
            nextOnset = (k + 0.2 + 0.6 * rng.NextUnit()) * 60.0 / bpm;
        }
        float ph = (float)Frac((t - onset) * bpm / 60.0);
        double p0 = clk.BeatPosition();
        clk.Update(Snap((float)bpm, ph, 0.9f), (float)dt);
        double inc = clk.BeatPosition() - p0;
        if (inc > (clk.SmoothedBpm() / 60.0) * dt + 0.04) ok = false;
        t += dt;
    }
    CHECK(ok);
}

static void Feed(MusicalClock &c, float conf, double sec, float bpm = 120.f) {
    long n = (long)(sec * 60.0 + 0.5);
    for (long i = 0; i < n; i++) c.Update(Snap(bpm, 0.5f, conf), 1.f / 60.f);
}

TEST(TestClock_ModesSpecS4) {
    MusicalClock c;
    CHECK(c.Mode() == TimingMode::Held);
    Feed(c, 0.9f, 1.0);
    CHECK(c.Mode() == TimingMode::Locked);
    Feed(c, 0.6f, 0.5);
    CHECK(c.Mode() == TimingMode::Soft);
    Feed(c, 0.3f, 3.9, 0.f);   // low confidence and no tempo (an agreeing tempo would hold: TestClock_TempoMemory)
    CHECK(c.Mode() == TimingMode::Held);
    Feed(c, 0.3f, 0.2, 0.f);
    CHECK(c.Mode() == TimingMode::FreeRun);
    Feed(c, 0.3f, 10.0);
    CHECK(fabsf(c.SmoothedBpm() - 90.f) < 5.f);
    Feed(c, 0.65f, 1.9);
    CHECK(c.Mode() == TimingMode::FreeRun);
    Feed(c, 0.65f, 0.2);
    CHECK(c.Mode() == TimingMode::Soft);
    CHECK(!strcmp(TimingModeName(TimingMode::Locked), "locked"));
    CHECK(!strcmp(TimingModeName(TimingMode::Soft), "soft"));
    CHECK(!strcmp(TimingModeName(TimingMode::Held), "held"));
    CHECK(!strcmp(TimingModeName(TimingMode::FreeRun), "free-run"));
}

TEST(TestClock_SilenceCountsAsZero) {
    MusicalClock c;
    Feed(c, 0.9f, 1.0);
    MusicSnapshot s = Snap(120.f, 0.5f, 0.9f);
    s.silent = true;
    for (int i = 0; i < 60 * 3; i++) c.Update(s, 1.f / 60.f);
    CHECK(c.Mode() == TimingMode::Held);
    for (int i = 0; i < 60 * 2; i++) c.Update(s, 1.f / 60.f);
    CHECK(c.Mode() == TimingMode::FreeRun);
}

TEST(TestClock_IntensityAndGain) {
    MusicalClock c;
    Feed(c, 0.9f, 0.5);
    CHECK(c.IntensityFactor() == 1.f && c.PllGain() == 2.f);
    Feed(c, 0.6f, 0.5);
    CHECK(c.IntensityFactor() == 0.8f && c.PllGain() == 0.5f);
    Feed(c, 0.3f, 1.0);
    CHECK(c.Mode() == TimingMode::Held);
    CHECK(c.IntensityFactor() == 0.8f && c.PllGain() == 0.f);
    Feed(c, 0.3f, 4.0, 0.f);
    CHECK(c.Mode() == TimingMode::FreeRun);
    CHECK(c.IntensityFactor() == 0.5f && c.PllGain() == 0.f);
}

// SURI (spike): tempo memory. Held with a tracker tempo that matches the remembered one, or one of its musical ratios
// (the tracker's confusions on dense music), does not count toward free-run; an unrelated tempo, no tempo or silence
// does. Free-run then still comes after freeRunAfterSec of such time.
TEST(TestClock_TempoMemory) {
    MusicalClock c;
    Feed(c, 0.9f, 3.0, 128.f);
    CHECK(c.Mode() == TimingMode::Locked);
    const float agreeing[] = { 128.f, 126.f, 85.3f, 170.7f, 64.f, 256.f, 96.f };   // 1, ~1, 2/3, 4/3, 1/2, 2, 3/4
    for (float b : agreeing) Feed(c, 0.3f, 6.0, b);
    CHECK(c.Mode() == TimingMode::Held);
    CHECK(fabsf(c.SmoothedBpm() - 128.f) < 1.f);   // held keeps the remembered tempo
    Feed(c, 0.3f, 3.9, 100.f);                     // unrelated
    CHECK(c.Mode() == TimingMode::Held);
    Feed(c, 0.3f, 0.2, 100.f);
    CHECK(c.Mode() == TimingMode::FreeRun);

    MusicalClock d;                                // the held timer counts only the disagreeing time
    Feed(d, 0.9f, 3.0, 128.f);
    Feed(d, 0.3f, 3.0, 100.f);
    Feed(d, 0.3f, 20.0, 128.f);
    Feed(d, 0.3f, 0.9, 0.f);
    CHECK(d.Mode() == TimingMode::Held);           // 3.9 s without agreement so far
    Feed(d, 0.3f, 0.2, 0.f);
    CHECK(d.Mode() == TimingMode::FreeRun);
}

TEST(TestClock_LongFrameClamped) {
    MusicalClock a, b;
    Feed(a, 0.9f, 2.0);
    Feed(b, 0.9f, 2.0);
    double a0 = a.BeatPosition(), b0 = b.BeatPosition();
    a.Update(Snap(120.f, 0.5f, 0.9f), 3.0f);
    b.Update(Snap(120.f, 0.5f, 0.9f), 0.25f);
    CHECK(a.BeatPosition() - a0 <= b.BeatPosition() - b0 + 1e-9);
    CHECK(a.BeatPosition() - a0 > 0);
}

TEST(TestClock_BadInputs) {
    const float nan = std::nanf(""), inf = INFINITY;
    const float bad[3] = { nan, inf, -inf };
    for (int field = 0; field < 5; field++) {
        for (int b = 0; b < 3; b++) {
            MusicalClock c;
            Feed(c, 0.9f, 2.0);
            MusicSnapshot s = Snap(120.f, 0.5f, 0.9f);
            float dt = 1.f / 60.f;
            if (field == 0) s.bpm = bad[b];
            if (field == 1) s.confidence = bad[b];
            if (field == 2) s.beatPhase = bad[b];
            if (field == 3) s.energy = bad[b];
            if (field == 4) dt = bad[b];
            double prev = c.BeatPosition();
            for (int i = 0; i < 120; i++) {
                c.Update(s, dt);
                double p = c.BeatPosition();
                CHECK(std::isfinite(p));
                CHECK(p >= prev);
                CHECK(std::isfinite(c.SmoothedBpm()));
                prev = p;
            }
        }
    }
    // NaN phase: no correction, the increment equals bpmS/60*dt.
    MusicalClock c;
    Feed(c, 0.9f, 2.0);
    double p0 = c.BeatPosition();
    c.Update(Snap(120.f, nan, 0.9f), 1.f / 60.f);
    double expect = c.SmoothedBpm() / 60.0 * (1.0 / 60.0);
    CHECK(fabs((c.BeatPosition() - p0) - expect) < 1e-6);
    // Out-of-range phase: also no correction.
    p0 = c.BeatPosition();
    c.Update(Snap(120.f, 1.5f, 0.9f), 1.f / 60.f);
    expect = c.SmoothedBpm() / 60.0 * (1.0 / 60.0);
    CHECK(fabs((c.BeatPosition() - p0) - expect) < 1e-6);
    // bpm 400 is treated as 0: no tempo ever arrives, so the clock stays still.
    MusicalClock z;
    for (int i = 0; i < 60; i++) z.Update(Snap(400.f, 0.5f, 0.9f), 1.f / 60.f);
    CHECK(z.SmoothedBpm() == 0.f);
    CHECK(z.BeatPosition() == 0.0);
}

TEST(TestClock_FlickeringTempoSmooth) {
    MusicalClock c;
    const float dt = 1.f / 60.f;
    float prev = 0; bool first = true, ok = true;
    for (int i = 0; i < 60 * 20; i++) {
        float bpm = ((i / 15) % 2 == 0) ? 120.f : 124.f;
        c.Update(Snap(bpm, 0.5f, 0.9f), dt);
        float b = c.SmoothedBpm();
        if (b < 120.f - 1e-3f || b > 124.f + 1e-3f) ok = false;
        if (!first && fabsf(b - prev) > 4.f * dt / 2.f + 1e-4f) ok = false;
        prev = b; first = false;
    }
    CHECK(ok);
}

TEST(TestClock_NoHeldOrFreeRunChatter) {
    MusicalClock c;
    bool ok = true;
    for (int i = 0; i < 60 * 10; i++) {
        c.Update(Snap(120.f, 0.5f, (i % 2) ? 0.81f : 0.79f), 1.f / 60.f);
        if (c.Mode() == TimingMode::Held || c.Mode() == TimingMode::FreeRun) ok = false;
        if (c.PllGain() != 0.5f && c.PllGain() != 2.f) ok = false;
    }
    CHECK(ok);
}

TEST(TestFrame_SanitizeDt) {
    CHECK(SanitizeDt(1.f / 60.f) == 1.f / 60.f);
    CHECK(SanitizeDt(0.25f) == 0.25f);
    CHECK(SanitizeDt(0.3f) == 0.25f);
    CHECK(SanitizeDt(3.0f) == 0.25f);
    CHECK(SanitizeDt(0.f) == 0.f);
    CHECK(SanitizeDt(-1.f) == 0.f);
    CHECK(SanitizeDt(std::nanf("")) == 0.f);
    CHECK(SanitizeDt(INFINITY) == 0.f);
    CHECK(SanitizeDt(-INFINITY) == 0.f);
}

// Leaving free-run for locked/soft takes the tracker's tempo at once (no ramp up from the synthetic 90 BPM).
TEST(TestClock_RecoverSnapsTempo) {
    MusicalClock c;
    Feed(c, 0.9f, 5.0, 128.f);
    CHECK(c.Mode() == TimingMode::Locked);
    MusicSnapshot s = Snap(128.f, 0.5f, 0.9f);
    s.silent = true;
    for (int i = 0; i < 60 * 10; i++) c.Update(s, 1.f / 60.f);
    CHECK(c.Mode() == TimingMode::FreeRun);
    CHECK(fabsf(c.SmoothedBpm() - 90.f) < 5.f);
    bool seen = false;
    for (int i = 0; i < 60 * 5 && !seen; i++) {
        c.Update(Snap(128.f, 0.5f, 0.9f), 1.f / 60.f);
        if (c.Mode() == TimingMode::Locked || c.Mode() == TimingMode::Soft) {
            seen = true;
            printf("  first locked/soft frame after free-run: bpmS %.2f\n", c.SmoothedBpm());
            CHECK(fabsf(c.SmoothedBpm() - 128.f) <= 0.5f);
        }
    }
    CHECK(seen);
}

// Free-run -> held -> locked: with a profile whose recoverConf is below softConf, recovery from free-run can land in
// held. Leaving that held for locked/soft must still take the tracker's tempo at once, not crawl up from the
// synthetic free-run tempo with tau 2 s. (With the default profile recovery never lands in held: recoverConf 0.6
// is above softConf 0.5.)
TEST(TestClock_RecoveryFromFreeRunViaHeld) {
    TimingTuning t;
    t.softConf = 0.6;          // so 0.55 is held ...
    t.recoverConf = 0.5;       // ... and is enough to leave free-run
    t.recoverSec = 0.5;
    MusicalClock c(t);
    Feed(c, 0.3f, 6.0, 120.f);
    CHECK(c.Mode() == TimingMode::FreeRun);
    CHECK(c.SmoothedBpm() < 100.f);                // on its way to freeRunBpm 90, far from 120
    const float freeBpm = c.SmoothedBpm();
    Feed(c, 0.55f, 1.0, 120.f);
    CHECK(c.Mode() == TimingMode::Held);
    CHECK(c.SmoothedBpm() < 100.f);                // held keeps the (free-run) value it had
    bool ok = false;
    for (int i = 0; i < 60 * 3 && !ok; i++) {
        c.Update(Snap(120.f, 0.5f, 0.9f), 1.f / 60.f);
        if (fabsf(c.SmoothedBpm() - 120.f) <= 1.f) ok = true;
    }
    printf("  free-run %.2f -> held -> locked: bpmS %.2f\n", freeBpm, c.SmoothedBpm());
    CHECK(c.Mode() == TimingMode::Locked);
    CHECK(ok);
    // the flag does not leak: a plain held -> locked later still low-passes (no snap)
    Feed(c, 0.9f, 5.0, 120.f);
    Feed(c, 0.3f, 1.0, 120.f);
    CHECK(c.Mode() == TimingMode::Held);
    c.Update(Snap(130.f, 0.5f, 0.9f), 1.f / 60.f);
    CHECK(c.SmoothedBpm() < 121.f);
}

// A first locked frame after free-run -> held that carries no valid tempo (bpm 0) must not use up the
// snap: the next frame with a tempo still snaps bpmS from the free-run value to the tracker's tempo.
TEST(TestClock_RecoverySnapSurvivesZeroTempoFrame) {
    TimingTuning t;
    t.softConf = 0.6;
    t.recoverConf = 0.5;
    t.recoverSec = 0.5;
    MusicalClock c(t);
    Feed(c, 0.3f, 6.0, 120.f);
    Feed(c, 0.55f, 1.0, 120.f);
    CHECK(c.Mode() == TimingMode::Held);
    const float before = c.SmoothedBpm();
    c.Update(Snap(0.f, 0.5f, 0.9f), 1.f / 60.f);       // locked, but no tempo this frame
    CHECK(c.Mode() == TimingMode::Locked);
    CHECK(c.SmoothedBpm() == before);
    c.Update(Snap(120.f, 0.5f, 0.9f), 1.f / 60.f);
    CHECK(fabsf(c.SmoothedBpm() - 120.f) <= 0.01f);
    // and from free-run straight to locked with a zero-tempo first frame
    MusicalClock d;
    Feed(d, 0.3f, 10.0, 120.f);
    CHECK(d.Mode() == TimingMode::FreeRun);
    for (int i = 0; i < 60 * 2 + 1; i++) d.Update(Snap(0.f, 0.5f, 0.9f), 1.f / 60.f);
    CHECK(d.Mode() == TimingMode::Locked);
    d.Update(Snap(120.f, 0.5f, 0.9f), 1.f / 60.f);
    CHECK(fabsf(d.SmoothedBpm() - 120.f) <= 0.01f);
}

// Confidence flickering around lockConf steps the raw factor 1.0 <-> 0.8 every frame; the smoothed factor
// (tau 1 s) moves at most 0.2 * dt / 1 s per frame and stays within the two values.
TEST(TestClock_IntensitySmooth) {
    MusicalClock c;
    const float dt = 1.f / 60.f;
    bool stepOk = true, rangeOk = true, rawFlips = false;
    float prev = 0.f, prevRaw = 0.f;
    for (int i = 0; i < 60 * 10; i++) {
        c.Update(Snap(120.f, 0.5f, (i % 2) ? 0.81f : 0.79f), dt);
        const float f = c.IntensityFactorSmoothed(), raw = c.IntensityFactor();
        if (i > 0 && fabsf(f - prev) > 0.2f * dt / 1.0f + 1e-6f) stepOk = false;
        if (f < 0.8f - 1e-6f || f > 1.0f + 1e-6f) rangeOk = false;
        if (i > 0 && raw != prevRaw) rawFlips = true;
        prev = f; prevRaw = raw;
    }
    CHECK(rawFlips);                     // the raw mode value does chatter
    CHECK(stepOk);
    CHECK(rangeOk);
    // it starts at the first value: one locked frame on a fresh clock reads 1.0
    MusicalClock d;
    d.Update(Snap(120.f, 0.5f, 0.9f), dt);
    CHECK(d.IntensityFactorSmoothed() == 1.0f);
}
