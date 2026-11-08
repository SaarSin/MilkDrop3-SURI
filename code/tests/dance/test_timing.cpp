// test_timing.cpp
//
// Phase 17 M2: integration of the beat tracker and the musical clock (spec 8.1, 11): synthetic band
// levels go through BeatTracker::Add -> Snapshot(0) -> MusicalClock::Update, in the per-frame order of
// docs/dance/architecture.md, and the clock's integer beat crossings are compared with the true kick
// times. Signals are synthesised in memory; nothing is read from disk or the audio device.

#include "../mini_test.h"
#include "dance/beat_tracker.h"
#include "dance/musical_clock.h"
#include <cmath>
#include <cstdio>

using namespace dance;

namespace {

// Frame-based drum pattern over a quiet background (0.1, 0.1, 0.05): a kick on the first frame of every
// beat (bands 1.0, 0.6, 0.4, as in test_beat's click trains) and, when 'off' > 0, an off-beat onset on
// the first frame of every half beat. 'off' is the onset strength relative to the kick: the off-beat
// band levels are background * (kick / background)^off, so the tracker's log-onset of the off-beat is
// 'off' times that of the kick. Frame i covers [i/fps, (i+1)/fps]; an event in frame i sounds at i/fps.
struct KickRun {
    double bpm, fps, off;
    BeatTracker bt;
    MusicalClock clk;
    double worst = 0, sumErr = 0;    // clock crossings vs the nearest kick (s)
    int scored = 0, within = 0;      // crossings scored, and those within 25 ms of a kick
    int tempoGlitchFrames = 0;       // scored frames whose tracker tempo is more than 5 % off
    double phaseWorst = 0;           // worst tracker beat-phase error at kick frames with the right tempo (s)
    int phaseScored = 0;
    KickRun(double b, double f, double o) : bpm(b), fps(f), off(o) {}

    // first frame start at or after the true time x (seconds): when a kick due at x is presented
    double Presented(double x) const { return ceil(x * fps - 1e-9) / fps; }

    void Run(double sec, double scoreFrom) {
        const double dt = 1.0 / fps, rate = bpm / 60.0;
        const long n = (long)(sec * fps + 0.5);
        for (long i = 0; i < n; i++) {
            const double t = i * dt;
            const double h0 = floor((t - dt) * rate * 2.0 + 1e-9), h1 = floor(t * rate * 2.0 + 1e-9);
            float a = 0.f;                               // onset strength in this frame
            if (i == 0 || h1 != h0) a = fmod(h1, 2.0) == 0.0 ? 1.f : (float)off;   // even half beats: kicks
            if (a > 0.f) bt.Add(0.1f * powf(10.f, a), 0.1f * powf(6.f, a), 0.05f * powf(8.f, a), (float)dt);
            else         bt.Add(0.1f, 0.1f, 0.05f, (float)dt);
            const MusicSnapshot s = bt.Snapshot(0.f);
            const double p0 = clk.BeatPosition();
            clk.Update(s, (float)dt);
            const double p1 = clk.BeatPosition();
            if (t < scoreFrom) continue;
            const bool tempoOk = fabs(s.bpm / bpm - 1.0) <= 0.05;
            if (!tempoOk) tempoGlitchFrames++;
            if (a == 1.f && tempoOk) {
                // the kick sounded at t; the snapshot describes t + dt, so its phase should be dt * rate
                double e = (double)s.beatPhase - dt * rate;
                e -= floor(e + 0.5);
                if (fabs(e) / rate > phaseWorst) phaseWorst = fabs(e) / rate;
                phaseScored++;
            }
            if (floor(p1) > floor(p0)) {
                const double tc = t + dt * (floor(p1) - p0) / (p1 - p0);   // crossing time of the clock
                double best = 1e9, signedBest = 0;
                const double k0 = floor(tc * rate + 0.5);
                for (int j = -1; j <= 1; j++) {
                    const double tk = Presented((k0 + j) / rate);
                    if (fabs(tc - tk) < best) { best = fabs(tc - tk); signedBest = tc - tk; }
                }
                if (best > worst) worst = best;
                if (best <= 0.025) within++;
                sumErr += signedBest;
                scored++;
            }
        }
    }
};

}  // namespace

// Off-beat onsets must not pull the clock off the kick (the beat phase comes from period folding).
TEST(TestTiming_TrackerToClockOffbeat) {
    const double bpms[2] = { 120.0, 128.0 };
    const double offs[3] = { 0.0, 0.6, 0.8 };       // plain kick, off-beat 0.6, off-beat 0.8
    for (int b = 0; b < 2; b++) {
        for (int o = 0; o < 3; o++) {
            KickRun r(bpms[b], 60.0, offs[o]);
            r.Run(30.0, 10.0);                      // settle 10 s, score the next 20 s
            const double mean = r.scored ? r.sumErr / r.scored : 0.0;
            printf("  %.0f BPM off-beat %.1f: clock worst %.2f ms, mean %+.2f ms, %d/%d crossings within 25 ms; "
                   "tracker phase at kicks worst %.2f ms (%d kicks); tempo-glitch frames %d\n",
                   bpms[b], offs[o], r.worst * 1000.0, mean * 1000.0, r.within, r.scored,
                   r.phaseWorst * 1000.0, r.phaseScored, r.tempoGlitchFrames);
            CHECK(r.scored >= 30);
            CHECK(r.phaseScored >= 30);
            CHECK(r.phaseWorst <= 0.025);           // the tracker's phase is on the kick whenever its tempo is right
            CHECK(r.tempoGlitchFrames == 0);
            CHECK(fabs(mean) <= 0.010);             // no systematic lock off the kick
            CHECK(r.worst <= 0.025);
        }
    }
}

// 128 BPM at 60 fps with off-beat onsets at 0.8 of the kick: the frame grid quantises the 28.125-frame beat
// into a pattern that repeats every 8 beats (3.75 s). In M2 this made the tempo estimate flip to 2/3 of the
// tempo (~85.3 BPM) for ~0.5 s per pattern, which threw the clock off by ~107 ms. From 5 s on, the tracker
// tempo must never leave +-5 % and every clock crossing must be within 25 ms of a kick.
TEST(TestTiming_Offbeat128NoTwoThirdsFlip) {
    KickRun r(128.0, 60.0, 0.8);
    r.Run(30.0, 5.0);
    const double mean = r.scored ? r.sumErr / r.scored : 0.0;
    printf("  128 BPM off-beat 0.8 from 5 s: clock worst %.2f ms, mean %+.2f ms, %d/%d within 25 ms; "
           "tempo-glitch frames %d\n", r.worst * 1000.0, mean * 1000.0, r.within, r.scored, r.tempoGlitchFrames);
    CHECK(r.scored >= 50);
    CHECK(r.tempoGlitchFrames == 0);
    CHECK(fabs(mean) <= 0.010);
    CHECK(r.worst <= 0.025);
}
