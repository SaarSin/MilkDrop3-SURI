// test_runs.cpp
//
// Phase 17 M4 Task 3: the run player (dance/runs.*; spec 8.1, 8.3, 8.4, 9.2, 13.2; tests T4, T5), on the shipped
// library and model.

#include "../mini_test.h"
#include "dance/bind.h"
#include "dance/compose.h"
#include "dance/content_json.h"
#include "dance/motion.h"
#include "dance/planner.h"
#include "dance/runs.h"
#include "figure/figure_model.h"

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace dance;
namespace fs = std::filesystem;

namespace {

fs::path Repo() { return fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path(); }

// the shipped library and model, bound with the descriptor ChooseDescriptor picks (Mixamo)
struct Lib {
    Registry reg;
    RigModel rig;
    BoundCharacter bc;
    bool ok = false;

    bool Load() {
        Diagnostics d;
        const bool content = LoadContent(Repo() / "content" / "dance", &reg, &d) && d.items.empty();
        if (!content) printf("  content/dance: %s", d.ToText().c_str());
        fs::path p = Repo() / "content" / "models" / "skeleton" / "skeleton-30k-slim.glb";
        FigureModel m; std::string err;
        if (content && !LoadFigureFile(p.wstring(), &m, &err)) printf("  model: %s\n", err.c_str());
        else if (content) MakeRigModel(m, &rig);
        ok = content && !rig.joints.empty();
        if (!ok) return false;
        DescriptorChoice ch = ChooseDescriptor(rig, "skeleton-30k-slim.glb", nullptr, reg);
        ok = BindCharacter(rig, ch.desc, reg, &bc).status == "OK";
        return ok;
    }
    int P(const char* id) const { return reg.FindPhrase(id); }
    int M(const char* id) const { return reg.FindMotion(id); }
};

RunPlan Plan(int phrase, float rate, int plays) { RunPlan r; r.phrase = phrase; r.countRate = rate; r.plays = plays; r.safeMotion = -1; return r; }

const ActiveLayer* FindLayer(const ActiveLayer* l, int n, int motion)
{
    for (int i = 0; i < n; i++) if (l[i].motion == motion) return &l[i];
    return nullptr;
}

// the clip time difference b - a, wrapped to (-dur/2, dur/2]
double WrapDiff(double a, double b, double dur)
{
    double d = std::fmod(b - a, dur);
    if (d > dur / 2) d -= dur;
    if (d <= -dur / 2) d += dur;
    return d;
}

}  // namespace

// T4 (8.3): plays = min + round((max - min) * (1 - activity)); RunPlays is the planner's (Task 5).
TEST(TestRuns_T4_RepeatByActivity)
{
    Phrase p; p.id = "r"; p.lengthCounts = 8; p.repeatMin = 2; p.repeatMax = 4;
    CHECK(RunPlays(p, 0.0f) == 4);
    CHECK(RunPlays(p, 1.0f) == 2);
    CHECK(RunPlays(p, 0.5f) == 3);
}

// T5 (8.4): an 8-count phrase, 1 play, at 128 BPM (3.75 s) with minRunSec 8 ends at count 24, not before 8 s.
TEST(TestRuns_T5_MinHold)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 8;
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    const int pi = lib.P("house.basic-eight");
    CHECK(pi >= 0 && lib.reg.phrases[pi].lengthCounts == 8);
    if (pi < 0) return;
    const double start = 2.0, bpm = 128, dt = 1.0 / 60.0;
    rp.Start(Plan(pi, 1, 1), start, 0);
    CHECK(std::fabs(rp.EndBeat(0) - (start + 8)) < 1e-9);
    ActiveLayer layers[kMaxComposeLayers];
    double firstEndCount = -1, firstEndSec = -1;
    for (int f = 0; f <= 60 * 14; f++) {
        const double t = f * dt, beat = start + bpm / 60 * t;
        rp.Update(beat, t, (float)dt, (float)bpm, 0, layers);
        if (rp.AtEnd(beat, t)) { firstEndCount = (beat - start); firstEndSec = t; break; }
    }
    printf("  AtEnd first at count %.4f, %.3f s\n", firstEndCount, firstEndSec);
    CHECK(firstEndCount >= 24 && firstEndCount < 24 + bpm / 60 * dt + 1e-9);
    CHECK(firstEndSec >= 8);
    CHECK(std::fabs(rp.EndBeat(firstEndSec) - (start + 24)) < 1e-9);
}

// 8.3: house.basic-eight's accent (core.head-nod, counts 4..8) is active only for counts [4, 8) of each play, and its
// count is countInPhrase - 4; the whole-phrase primary is always active and counts from the run start.
TEST(TestRuns_LayerSpans)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    const int pi = lib.P("house.basic-eight"), nod = lib.M("core.head-nod"), jack = lib.M("house.jacking");
    CHECK(pi >= 0 && nod >= 0 && jack >= 0);
    if (pi < 0 || nod < 0 || jack < 0) return;
    rp.Start(Plan(pi, 1, 3), 0, 0);
    CHECK(rp.LayerCount() == 2);
    ActiveLayer layers[kMaxComposeLayers];
    bool spansOk = true, countsOk = true;
    for (int i = 0; i < 24 * 16; i++) {
        const double beat = i / 16.0 + 1.0 / 64;
        const int n = rp.Update(beat, beat * 0.5, 1.f / 60, 120, 0, layers);
        const double cip = std::fmod(beat, 8.0);
        const ActiveLayer* a = FindLayer(layers, n, nod);
        const ActiveLayer* p = FindLayer(layers, n, jack);
        if ((a != nullptr) != (cip >= 4 && cip < 8) || !p) spansOk = false;
        if (a && (std::fabs(a->count - (cip - 4)) > 1e-9 || !a->accent || a->span != 4.f)) countsOk = false;
        if (p && (std::fabs(p->count - beat) > 1e-9 || p->accent || p->span != 8.f)) countsOk = false;
    }
    CHECK(spansOk);
    CHECK(countsOk);
}

// 9.2 + ruling: house.hand-sway (16 counts, clip.house) at 124 BPM keeps its clip time across the 16-count boundary.
TEST(TestRuns_ClipKeepsTimeAcrossRepeats)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    const int pi = lib.P("house.hand-sway"), mi = lib.M("clip.house");
    CHECK(pi >= 0 && mi >= 0 && lib.reg.phrases[pi].lengthCounts == 16);
    if (pi < 0 || mi < 0) return;
    const float dur = lib.rig.clips[lib.bc.motionClip[mi]].duration;
    rp.Start(Plan(pi, 1, 2), 0, 0);
    const double bpm = 124, dt = 1.0 / 60.0;
    ActiveLayer layers[kMaxComposeLayers];
    double prev = -1;
    bool continuous = true, crossed = false, firstZero = false;
    for (int f = 0; f < 60 * 15; f++) {
        const double t = f * dt, beat = bpm / 60 * t;
        const int n = rp.Update(beat, t, (float)dt, (float)bpm, 0, layers);
        CHECK(n == 1);
        if (n != 1 || !layers[0].clip) return;
        const double ct = layers[0].clip->Time();
        if (f == 0) firstZero = ct == 0.0;
        if (prev >= 0) {
            const double d = WrapDiff(prev, ct, dur);
            if (d < 0 || d > 2 * dt * layers[0].clip->Rate()) continuous = false;
        }
        if (beat >= 16 && beat - bpm / 60 * dt < 16) crossed = true;
        prev = ct;
    }
    CHECK(firstZero);
    CHECK(crossed);
    CHECK(continuous);
}

// 9.2: a partial clip layer (an in-memory phrase, clip.house on counts 2..6 of 8) restarts at t = 0 at each start.
TEST(TestRuns_PartialClipRestarts)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    Phrase ph;
    ph.id = "test.partial-clip"; ph.lengthCounts = 8; ph.intensity = 0.5f; ph.energyTarget = 0.5f; ph.energyWidth = 1;
    ph.repeatMin = 1; ph.repeatMax = 1; ph.crossfadeCounts = 2;
    Layer l; l.motion = "clip.house"; l.role = "primary"; l.start = 2; l.end = 6; l.weight = 1; l.stretch = false;
    ph.layers.push_back(l);
    lib.reg.phrases.push_back(ph);
    lib.bc.phraseUsable.push_back(true);
    const int pi = (int)lib.reg.phrases.size() - 1;
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    rp.Start(Plan(pi, 1, 3), 0, 0);
    const double bpm = 120, dt = 1.0 / 60.0;
    ActiveLayer layers[kMaxComposeLayers];
    bool was = false, ok = true;
    int starts = 0;
    for (int f = 0; f < 60 * 12; f++) {
        const double t = f * dt, beat = bpm / 60 * t + 1e-6;
        const int n = rp.Update(beat, t, (float)dt, (float)bpm, 0, layers);
        const double cip = std::fmod(beat, 8.0);
        const bool on = n == 1;
        if (on != (cip >= 2 && cip < 6)) ok = false;
        if (on && !layers[0].clip) { ok = false; break; }
        if (on && !was) { starts++; if (layers[0].clip->Time() != 0.0) ok = false; }
        if (on && was && !(layers[0].clip->Time() > 0)) ok = false;
        was = on;
    }
    CHECK(ok);
    CHECK(starts == 3);
}

// 8.1, 13.3: a tempo step 100 -> 128 BPM at count 5 does not move the boundary at count 8 (in counts).
TEST(TestRuns_BoundariesInCounts)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    const int pi = lib.P("house.basic-eight");
    if (pi < 0) { CHECK(pi >= 0); return; }
    const double start = 3.0, dt = 1.0 / 60.0;
    rp.Start(Plan(pi, 1, 1), start, 0);
    const double endBefore = rp.EndBeat(0);
    ActiveLayer layers[kMaxComposeLayers];
    double beat = start, t = 0, prevCip = 0, wrapCount = -1;
    bool endedEarly = false;
    for (int f = 0; f < 60 * 6; f++) {
        const double bpm = (beat - start) < 5 ? 100 : 128;
        beat += bpm / 60 * dt; t += dt;
        rp.Update(beat, t, (float)dt, (float)bpm, 0, layers);
        const double cip = rp.CountInPhrase(beat);
        if (wrapCount < 0 && cip < prevCip) wrapCount = beat - start;
        if (rp.AtEnd(beat, t) && beat - start < 8) endedEarly = true;
        prevCip = cip;
    }
    CHECK(std::fabs(rp.EndBeat(t) - endBefore) < 1e-9);
    CHECK(std::fabs(endBefore - (start + 8)) < 1e-9);
    CHECK(wrapCount >= 8 && wrapCount < 8 + 128.0 / 60 * dt + 1e-9);
    CHECK(!endedEarly);
}

// 8.1: with countRate 0.5 an 8-count phrase lasts 16 beats.
TEST(TestRuns_HalfTime)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    const int pi = lib.P("house.basic-eight");
    if (pi < 0) { CHECK(pi >= 0); return; }
    rp.Start(Plan(pi, 0.5f, 1), 10.0, 0);
    CHECK(rp.CountRate() == 0.5f && rp.StartBeat() == 10.0);
    CHECK(std::fabs(rp.EndBeat(0) - 26.0) < 1e-9);
    CHECK(std::fabs(rp.CountInPhrase(18.0) - 4.0) < 1e-9);
    ActiveLayer layers[kMaxComposeLayers];
    rp.Update(25.99, 5, 1.f / 60, 120, 0, layers);
    CHECK(!rp.AtEnd(25.99, 5));
    rp.Update(26.0, 5.01, 1.f / 60, 120, 0, layers);
    CHECK(rp.AtEnd(26.0, 5.01));
}

// The ruling "Smoothing lag": track layers get count + leadCounts; clip layers are not shifted.
TEST(TestRuns_TrackLead)
{
    CHECK(std::fabs(TrackLeadCounts(0.06f, 120, 1) - 0.12f) < 1e-6f);
    CHECK(std::fabs(TrackLeadCounts(0.06f, 120, 0.5f) - 0.06f) < 1e-6f);
    CHECK(TrackLeadCounts(0.06f, 0, 1) == 0.f);
    CHECK(TrackLeadCounts(0.06f, std::nanf(""), 1) == 0.f);
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    const int pi = lib.P("house.basic-eight"), nod = lib.M("core.head-nod"), jack = lib.M("house.jacking");
    if (pi < 0) { CHECK(pi >= 0); return; }
    rp.Start(Plan(pi, 1, 2), 0, 0);
    ActiveLayer layers[kMaxComposeLayers];
    const int n = rp.Update(13.0, 6, 1.f / 60, 120, 0.25f, layers);
    const ActiveLayer* a = FindLayer(layers, n, nod);
    const ActiveLayer* p = FindLayer(layers, n, jack);
    CHECK(a && std::fabs(a->count - (5.0 - 4.0 + 0.25)) < 1e-9);
    CHECK(p && std::fabs(p->count - 13.25) < 1e-9);
}

// 13.2 step 3: the safe motion core.sway plays as one 8-count primary layer, active at every count, held minRunSec.
TEST(TestRuns_SafeMotion)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 8;
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    const int sway = lib.M("core.sway");
    if (sway < 0) { CHECK(sway >= 0); return; }
    RunPlan plan = Plan(-1, 1, 1);
    plan.safeMotion = sway;
    rp.Start(plan, 0, 0);
    CHECK(rp.Phrase() == -1 && rp.SafeMotion() == sway && rp.LengthCounts() == 8 && rp.Plays() == 1);
    unsigned expectedMask = 0;
    for (Region r : MotionRegions(lib.reg.motions[sway])) expectedMask |= RegionBit(r);
    CHECK(expectedMask != 0u);
    const double bpm = 128, dt = 1.0 / 60.0;
    ActiveLayer layers[kMaxComposeLayers];
    bool always = true, endedEarly = false;
    double endSec = -1;
    for (int f = 0; f <= 60 * 14; f++) {
        const double t = f * dt, beat = bpm / 60 * t;
        const int n = rp.Update(beat, t, (float)dt, (float)bpm, 0, layers);
        if (n != 1 || layers[0].motion != sway || layers[0].accent || layers[0].weight != 1.f ||
            layers[0].regionMask != expectedMask || std::fabs(layers[0].count - beat) > 1e-9)
            always = false;
        if (rp.AtEnd(beat, t)) { if (t < 8) endedEarly = true; endSec = t; break; }
    }
    CHECK(always);
    CHECK(!endedEarly);
    CHECK(endSec >= 8 && endSec < 11.25 + dt);
}

// 13.2: an unusable accent is dropped and the phrase still plays; an unusable primary gives no layers and no crash.
TEST(TestRuns_UnusableLayers)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    const int pi = lib.P("house.basic-eight"), nod = lib.M("core.head-nod"), jack = lib.M("house.jacking");
    if (pi < 0 || nod < 0 || jack < 0) { CHECK(false); return; }
    ActiveLayer layers[kMaxComposeLayers];
    {
        BoundCharacter bc = lib.bc;
        bc.motionUsable[nod] = false;
        RunPlayer rp;
        rp.Bind(lib.rig, lib.reg, bc);
        rp.Start(Plan(pi, 1, 1), 0, 0);
        CHECK(rp.LayerCount() == 1);
        const int n = rp.Update(5.0, 1, 1.f / 60, 120, 0, layers);
        CHECK(n == 1 && layers[0].motion == jack);
    }
    {
        BoundCharacter bc = lib.bc;
        bc.motionUsable[jack] = false;
        RunPlayer rp;
        rp.Bind(lib.rig, lib.reg, bc);
        rp.Start(Plan(pi, 1, 1), 0, 0);
        CHECK(rp.LayerCount() == 0);
        CHECK(rp.Update(5.0, 1, 1.f / 60, 120, 0, layers) == 0);
        RunPlan bad = Plan(9999, 1, 1);
        rp.Start(bad, 0, 0);
        CHECK(rp.Update(5.0, 1, 1.f / 60, 120, 0, layers) == 0);
        rp.Start(Plan(-1, 1, 1), 0, 0);   // Neutral: an empty 8-count run
        CHECK(rp.Update(5.0, 1, 1.f / 60, 120, 0, layers) == 0 && rp.LengthCounts() == 8);
    }
}

// Per frame: 10 000 updates (and run starts) leave the player's buffers and the clip pointers unchanged.
TEST(TestRuns_NoAllocation)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    const int a = lib.P("house.basic-eight"), b = lib.P("house.hand-sway");
    if (a < 0 || b < 0) { CHECK(false); return; }
    rp.Start(Plan(b, 1, 1), 0, 0);
    ActiveLayer layers[kMaxComposeLayers];
    rp.Update(0, 0, 1.f / 60, 124, 0, layers);
    const ClipPlayer* clip = layers[0].clip;
    const size_t sig = rp.CapacitySignature();
    const double dt = 1.0 / 60.0;
    bool sameClip = true;
    double beat = 0;
    for (int f = 1; f <= 10000; f++) {
        const double t = f * dt;
        beat += 2.0 * dt;
        if (rp.AtEnd(beat, t)) rp.Start(Plan(rp.Phrase() == a ? b : a, 1, 1), beat, t);
        const int n = rp.Update(beat, t, (float)dt, 120, 0.12f, layers);
        if (rp.Phrase() == b && (n != 1 || layers[0].clip != clip)) sameClip = false;
    }
    CHECK(rp.CapacitySignature() == sig);
    CHECK(sameClip);
}
