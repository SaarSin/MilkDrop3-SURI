// test_state.cpp
//
// Phase 17 M2: tests for the dance state machine (dance/dance_state.*, spec 12, 13.1).

#include "../mini_test.h"
#include "dance/dance_state.h"
#include <cmath>
#include <cstring>

using namespace dance;

static const float DT = 1.f / 60.f;

static MusicSnapshot S(bool silent, bool drop, float energy) {
    MusicSnapshot s;
    s.bpm = 120.f; s.confidence = 0.9f; s.beatPhase = 0.5f; s.energy = energy; s.silent = silent; s.drop = drop;
    return s;
}

// Runs frames of a fixed snapshot; returns the frame count when the state first differs from the start (0 if never).
static int RunUntilLeave(DanceStateMachine& d, const MusicSnapshot& m, int maxFrames) {
    DanceState from = d.State();
    for (int i = 1; i <= maxFrames; i++) {
        d.Update(m, DT);
        if (d.State() != from) return i;
    }
    return 0;
}

static void ToNormal(DanceStateMachine& d) {
    RunUntilLeave(d, S(false, false, 0.9f), 60 * 30);
}

TEST(TestState_SpecS1) {
    for (int k = 0; k < 3; k++) {
        DanceStateMachine d;
        ToNormal(d);
        if (k == 1) {
            d.Update(S(false, false, 0.9f), DT);
            d.Update(S(false, true, 0.9f), DT);
            CHECK(d.State() == DanceState::Peak);
        }
        if (k == 2) {
            d.Start();
            CHECK(d.State() == DanceState::WarmUp);
            d.Update(S(false, false, 0.9f), DT);   // the first frame after Start() never fades (m-1)
            CHECK(d.State() == DanceState::WarmUp);
        }
        DanceState before = d.State();
        StateChange c = d.Update(S(true, false, 0.f), DT);
        CHECK(d.State() == DanceState::Silence);
        CHECK(c.changed && c.from == before && c.to == DanceState::Silence);
        CHECK(c.fadeSec == 2.0f);
        c = d.Update(S(true, false, 0.f), DT);
        CHECK(!c.changed);
        c = d.Update(S(false, false, 0.5f), DT);
        CHECK(c.changed && c.from == DanceState::Silence && c.to == DanceState::WarmUp);
        CHECK(d.State() == DanceState::WarmUp);
        CHECK(d.TimeInState() == 0.f);
    }
}

TEST(TestState_SpecS2) {
    DanceStateMachine d;
    ToNormal(d);
    CHECK(d.State() == DanceState::Normal);
    d.Update(S(false, false, 0.9f), DT);
    StateChange c = d.Update(S(false, true, 0.9f), DT);
    CHECK(c.changed && c.to == DanceState::Peak && c.fadeSec == 2.0f);
    // repeated drop edges during Peak do not restart the timer
    int n = 0;
    for (int i = 1; i <= 60 * 8 && d.State() == DanceState::Peak; i++) {
        d.Update(S(false, (i % 100) < 50, 0.9f), DT);
        n = i;
    }
    CHECK(d.State() == DanceState::Normal);
    CHECK(n >= 6 * 60 - 1 && n <= 6 * 60 + 1);

    // a drop held true does not re-trigger
    DanceStateMachine e;
    ToNormal(e);
    e.Update(S(false, false, 0.9f), DT);
    e.Update(S(false, true, 0.9f), DT);   // edge -> Peak
    CHECK(e.State() == DanceState::Peak);
    for (int i = 0; i < 60 * 6 + 2; i++) e.Update(S(false, true, 0.9f), DT);
    CHECK(e.State() == DanceState::Normal);
    for (int i = 0; i < 60; i++) e.Update(S(false, true, 0.9f), DT);
    CHECK(e.State() == DanceState::Normal);

    // drops in WarmUp and Silence are ignored
    DanceStateMachine w;
    for (int i = 0; i < 30; i++) w.Update(S(false, (i % 2) == 0, 0.9f), DT);
    CHECK(w.State() == DanceState::WarmUp);
    w.Update(S(true, true, 0.f), DT);
    CHECK(w.State() == DanceState::Silence);
    w.Update(S(true, false, 0.f), DT);
    w.Update(S(true, true, 0.f), DT);
    CHECK(w.State() == DanceState::Silence);
}

TEST(TestState_SpecS3) {
    {
        DanceStateMachine d;
        int n = RunUntilLeave(d, S(false, false, 0.9f), 60 * 30);
        CHECK(n >= 359 && n <= 361);
        CHECK(d.State() == DanceState::Normal);
    }
    {
        DanceStateMachine d;
        int n = RunUntilLeave(d, S(false, false, 0.2f), 60 * 30);
        CHECK(n >= 1199 && n <= 1201);
    }
    {
        DanceStateMachine d;
        for (int i = 0; i < 600; i++) d.Update(S(false, false, 0.2f), DT);
        CHECK(d.State() == DanceState::WarmUp);
        int n = RunUntilLeave(d, S(false, false, 0.9f), 60 * 30);
        CHECK(n >= 1 && n <= 2);   // ends at about 10 s
    }
}

TEST(TestState_SpecS5LockIndependent) {
    // The machine has no style-lock input, so silence is entered regardless of any planner lock.
    DanceStateMachine d;
    ToNormal(d);
    d.Update(S(true, false, 0.f), DT);
    CHECK(d.State() == DanceState::Silence);
    CHECK(strcmp(DanceStateName(DanceState::Silence), "Silence") == 0);
    CHECK(strcmp(DanceStateName(DanceState::Peak), "Peak") == 0);
    CHECK(strcmp(DanceStateName(DanceState::WarmUp), "Warm-up") == 0);
    CHECK(strcmp(DanceStateName(DanceState::Normal), "Normal") == 0);
}

TEST(TestState_DropAtWarmupEdge) {
    DanceStateMachine d;
    for (int i = 0; i < 355; i++) d.Update(S(false, true, 0.9f), DT);   // drop held during warm-up: ignored
    CHECK(d.State() == DanceState::WarmUp);
    while (d.State() == DanceState::WarmUp) d.Update(S(false, false, 0.9f), DT);
    CHECK(d.State() == DanceState::Normal);
    StateChange c = d.Update(S(false, true, 0.9f), DT);
    CHECK(c.changed && d.State() == DanceState::Peak);
}

TEST(TestState_LongFrameNoFalseSilence) {
    DanceStateMachine d;
    StateChange c = d.Update(S(false, false, 0.9f), 3.0f);
    CHECK(!c.changed);
    CHECK(d.State() == DanceState::WarmUp);
    CHECK(d.TimeInState() <= 0.25f + 1e-6f);
}

TEST(TestState_BadInputs) {
    DanceStateMachine d;
    d.Update(S(false, false, 0.2f), DT);
    // NaN energy keeps the last valid (low) energy: warm-up is still extended past 6 s
    for (int i = 0; i < 60 * 8; i++) d.Update(S(false, false, NAN), DT);
    CHECK(d.State() == DanceState::WarmUp);
    float t = d.TimeInState();
    d.Update(S(false, false, 0.2f), NAN);
    d.Update(S(false, false, 0.2f), -1.f);
    d.Update(S(false, false, 0.2f), 0.f);
    d.Update(S(false, false, 0.2f), INFINITY);
    CHECK(d.TimeInState() == t);
}

// The tracker reports silent for its first 1.5 s, so the first frame after Start() may well be silent:
// that frame picks Silence directly, without a WarmUp -> Silence fade (no double fade at start-up).
TEST(TestState_StartSilentNoFade) {
    DanceStateMachine d;
    StateChange c = d.Update(S(true, false, 0.f), DT);
    CHECK(d.State() == DanceState::Silence);
    CHECK(c.changed && c.from == DanceState::WarmUp && c.to == DanceState::Silence);
    CHECK(c.fadeSec == 0.f);
    // music after that start-up silence fades as usual
    c = d.Update(S(false, false, 0.5f), DT);
    CHECK(c.changed && c.to == DanceState::WarmUp && c.fadeSec == 2.0f);

    // the same after an explicit Start() from Normal
    DanceStateMachine e;
    ToNormal(e);
    e.Start();
    c = e.Update(S(true, false, 0.f), DT);
    CHECK(c.changed && c.to == DanceState::Silence && c.fadeSec == 0.f);

    // a first frame with music stays in WarmUp and reports no change
    DanceStateMachine f;
    c = f.Update(S(false, false, 0.9f), DT);
    CHECK(!c.changed && c.fadeSec == 0.f && f.State() == DanceState::WarmUp);
    // later silence fades normally
    c = f.Update(S(true, false, 0.f), DT);
    CHECK(c.changed && c.to == DanceState::Silence && c.fadeSec == 2.0f);
}
