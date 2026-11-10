// test_runs.cpp
//
// Phase 17 M4 Tasks 3-4: the run player and the crossfade (dance/runs.*; spec 8.1, 8.3-8.5, 9.2, 13.2, 13.3; tests
// T4-T7), on the shipped library and model.
// Phase 17 layer blend: the blend at layer switches inside a phrase (spec 7.5).

#include "../mini_test.h"
#include "alloc_count.h"
#include "dance/bind.h"
#include "dance/compose.h"
#include "dance/content_json.h"
#include "dance/motion.h"
#include "dance/planner.h"
#include "dance/runs.h"
#include "figure/figure_model.h"

#include <algorithm>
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
// count is countInPhrase - 4; the whole-phrase primary is always active and counts from the run start. Without the
// blend (7.5, tested below).
TEST(TestRuns_LayerSpans)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    lib.reg.tuning.layerBlendCounts = 0;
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

// 9.2: a partial clip layer (an in-memory phrase, clip.house on counts 2..6 of 8) restarts at t = 0 at each start
// (without the blend; with it, TestRuns_PartialClipBlendRestarts).
TEST(TestRuns_PartialClipRestarts)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    lib.reg.tuning.layerBlendCounts = 0;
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

// ---- Task 4: crossfades and the frozen pose (8.5, 13.3; tests T6, T7) ----

namespace {

// the largest per-joint rotation step (degrees) between two poses
float MaxStepDeg(const Pose& a, const Pose& b)
{
    float m = 0;
    for (size_t j = 0; j < a.local.size() && j < b.local.size(); j++) {
        const float d = AngleBetweenDeg(a.local[j].r, b.local[j].r);
        if (d > m) m = d;
    }
    return m;
}

// the largest per-joint difference between two poses of the same size: rotation (degrees), translation and scale
// components; a size mismatch or a non-finite difference gives 1e9
float MaxDiff(const Pose& a, const Pose& b)
{
    if (a.local.size() != b.local.size()) return 1e9f;
    float m = 0;
    for (size_t j = 0; j < a.local.size(); j++) {
        const JointPose& p = a.local[j];
        const JointPose& q = b.local[j];
        const float v[7] = { AngleBetweenDeg(p.r, q.r), p.t.x - q.t.x, p.t.y - q.t.y, p.t.z - q.t.z,
                             p.s.x - q.s.x, p.s.y - q.s.y, p.s.z - q.s.z };
        for (float x : v) {
            if (!std::isfinite(x)) return 1e9f;
            m = std::max(m, std::fabs(x));
        }
    }
    return m;
}

}  // namespace

// T6 (8.5): the length is crossfadeCounts at bpmS, clamped to fade.minSec..maxSec; the weight is smoothstep in time.
TEST(TestRuns_T6_FadeSeconds)
{
    FadeTuning f;   // 1.2 .. 3.0
    CHECK(std::fabs(CrossfadeSeconds(2, 120, f) - 1.2f) < 1e-6f);   // 1.0 s, raised to the minimum
    CHECK(std::fabs(CrossfadeSeconds(4, 100, f) - 2.4f) < 1e-6f);
    CHECK(std::fabs(CrossfadeSeconds(8, 60, f) - 3.0f) < 1e-6f);    // 8.0 s, lowered to the maximum
    CHECK(std::fabs(Smoothstep01(0.5f) - 0.5f) < 1e-6f);
    CHECK(std::fabs(Smoothstep01(0.25f) - 0.15625f) < 1e-6f);
    CHECK(Smoothstep01(0) == 0.f && Smoothstep01(1) == 1.f && Smoothstep01(-1) == 0.f && Smoothstep01(2) == 1.f);
    CHECK(Smoothstep01(NAN) == 0.f);

    Crossfade cf;
    cf.Bind(3);
    CHECK(!cf.Active() && cf.Weight() == 1.f && !cf.FromFrozen() && cf.Frozen().local.size() == 3);
    cf.Start(2.4f);
    CHECK(cf.Active() && cf.Weight() == 0.f && !cf.FromFrozen() && std::fabs(cf.Seconds() - 2.4f) < 1e-6f);
    cf.Advance(0.6f);
    CHECK(std::fabs(cf.Weight() - 0.15625f) < 1e-5f);
    cf.Advance(0.6f);
    CHECK(std::fabs(cf.Weight() - 0.5f) < 1e-5f);
    cf.Advance(1.2f);
    CHECK(!cf.Active() && cf.Weight() == 1.f);
}

// T7 (8.5): in the middle of a fade from A to B, a retarget to C (a state change). On that frame the blended pose
// equals the frozen copy (<= 1e-5) and the visible pose moves no more than one frame of normal motion. The frame
// follows Task 6's visible path: raw outgoing (run A, or the frozen pose) and raw incoming -> BlendPoses -> PostProcess.
TEST(TestRuns_T7_RetargetNoJump)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    const int pa = lib.P("house.basic-eight"), pb = lib.P("house.jack-and-wave"), pc = lib.P("core.peak");
    CHECK(pa >= 0 && pb >= 0 && pc >= 0);
    if (pa < 0 || pb < 0 || pc < 0) return;
    const Tuning& tu = lib.reg.tuning;
    PoseComposer comp;
    comp.Bind(lib.rig, lib.bc, tu);
    const Pose& N = lib.bc.neutral;
    Pose rawOut = N, rawIn = N, blend = N, visible = N, prev = N;
    RunPlayer out, in;
    out.Bind(lib.rig, lib.reg, lib.bc);
    in.Bind(lib.rig, lib.reg, lib.bc);
    Crossfade cf;
    cf.Bind((int)N.local.size());
    ActiveLayer lo[kMaxComposeLayers], li[kMaxComposeLayers];
    const double bpm = 120, dt = 1.0 / 60.0;
    const float lead = TrackLeadCounts((float)tu.smoothingSec, (float)bpm, 1);
    out.Start(Plan(pa, 1, 1), 0, 0);
    bool inRun = false, retargeted = false;
    float fadeSec = 0, normalStep = 0, retargetStep = -1, retargetRaw = -1, maxStepAfter = 0, wAtRetarget = -1;
    double fadeStartSec = -1;
    for (int f = 0; f <= 60 * 8; f++) {
        const double t = f * dt, beat = bpm / 60 * t;
        if (!inRun && beat >= 8) {          // the run boundary: fade from A to B
            in.Start(Plan(pb, 1, 1), 8, t);
            fadeSec = CrossfadeSeconds(lib.reg.phrases[pb].crossfadeCounts, (float)bpm, tu.fade);
            cf.Start(fadeSec);
            inRun = true;
            fadeStartSec = t;
        }
        bool retargetFrame = false;
        if (inRun && !retargeted && t - fadeStartSec >= fadeSec * 0.5) {   // a state change in mid-fade: to C
            wAtRetarget = cf.Weight();
            cf.Retarget(visible, (float)tu.stateFadeSec);                  // visible = the last frame's output
            in.Start(Plan(pc, 1, 1), std::floor(beat), t);
            retargeted = retargetFrame = true;
        }
        const bool fading = cf.Active();
        if (!cf.FromFrozen()) {
            const int n = out.Update(beat, t, (float)dt, (float)bpm, lead, lo);
            comp.ComposeLayers(lib.reg, lo, n, 0.5f, 1.f, &rawOut);
        }
        if (inRun) {
            const int n = in.Update(beat, t, (float)dt, (float)bpm, lead, li);
            comp.ComposeLayers(lib.reg, li, n, 0.5f, 1.f, &rawIn);
        }
        if (!inRun) blend = rawOut;
        else if (fading) BlendPoses(cf.FromFrozen() ? cf.Frozen() : rawOut, rawIn, cf.Weight(), &blend);
        else blend = rawIn;
        if (retargetFrame) retargetRaw = MaxDiff(blend, cf.Frozen());
        prev = visible;
        comp.PostProcess(blend, (float)dt, &visible);
        if (f > 0) {
            const float step = MaxStepDeg(prev, visible);
            if (retargetFrame) retargetStep = step;
            else if (!retargeted && t > 1) normalStep = std::max(normalStep, step);
            else if (retargeted) maxStepAfter = std::max(maxStepAfter, step);
        }
        cf.Advance((float)dt);
    }
    const float limit = (float)(tu.maxJointSpeedDegPerSec * dt);
    printf("  fade %.2f s, w %.3f at the retarget; normal step max %.3f deg, retarget step %.4f deg "
           "(raw vs frozen %.2g), after %.3f deg (limit %.1f)\n",
           fadeSec, wAtRetarget, normalStep, retargetStep, retargetRaw, maxStepAfter, limit);
    CHECK(retargeted && wAtRetarget > 0.3f && wAtRetarget < 0.7f);
    CHECK(!cf.Active() && !cf.FromFrozen());       // the retargeted fade (2 s) ended before 8 s
    CHECK(retargetRaw >= 0 && retargetRaw <= 1e-5f);
    CHECK(normalStep > 0 && retargetStep >= 0 && retargetStep <= normalStep);
    CHECK(maxStepAfter <= limit + 1e-3f);
}

// 13.3: the fade length in seconds is fixed when the fade starts; a tempo change during the fade changes neither its
// length nor the monotonic rise of the weight.
TEST(TestRuns_FadeLengthFixedAtStart)
{
    FadeTuning ft;
    const float sec = CrossfadeSeconds(4, 100, ft);
    CHECK(std::fabs(sec - 2.4f) < 1e-6f);
    Crossfade cf;
    cf.Bind(1);
    cf.Start(sec);
    const float dt = 1.f / 60;
    float bpm = 100, last = -1, endAt = -1;
    bool monotonic = true;
    for (int f = 0; f < 60 * 5; f++) {
        const float t = f * dt;
        if (!cf.Active()) { endAt = t; break; }
        if (t > 0.5f) bpm = 160;                          // the tempo jumps: a fade started now would last 1.5 s
        if (t > 1.5f) bpm = 60;                           // ... and then 3.0 s
        const float other = CrossfadeSeconds(4, bpm, ft); // what a new fade would get; this one is unaffected
        CHECK(std::isfinite(other));
        const float w = cf.Weight();
        if (w < last) monotonic = false;
        last = w;
        cf.Advance(dt);
    }
    printf("  fade of %.2f s ended after %.4f s\n", sec, endAt);
    CHECK(monotonic);
    CHECK(std::fabs(cf.Seconds() - sec) < 1e-6f);
    CHECK(endAt >= sec - 1e-4f && endAt < sec + dt + 1e-4f);
}

// Review focus 4: no tempo gives fade.maxSec, never NaN; invalid inputs stay finite and in range.
TEST(TestRuns_ZeroBpmFade)
{
    FadeTuning f;
    const float s = CrossfadeSeconds(2, 0, f);
    CHECK(std::isfinite(s) && std::fabs(s - 3.0f) < 1e-6f);
    CHECK(std::fabs(CrossfadeSeconds(2, -5, f) - 3.0f) < 1e-6f);
    CHECK(std::fabs(CrossfadeSeconds(2, NAN, f) - 3.0f) < 1e-6f);
    CHECK(std::fabs(CrossfadeSeconds(2, INFINITY, f) - 3.0f) < 1e-6f);
    CHECK(std::fabs(CrossfadeSeconds(NAN, 120, f) - 3.0f) < 1e-6f);
    CHECK(std::fabs(CrossfadeSeconds(0, 120, f) - 1.2f) < 1e-6f);
    Crossfade cf;
    cf.Bind(2);
    cf.Start(s);
    bool finite = true;
    for (int i = 0; i < 400; i++) { if (!std::isfinite(cf.Weight())) finite = false; cf.Advance(1.f / 60); }
    CHECK(finite && !cf.Active());
    cf.Start(0);          // a zero or invalid length ends at once
    CHECK(!cf.Active() && cf.Weight() == 1.f);
    cf.Start(NAN);
    CHECK(!cf.Active() && cf.Weight() == 1.f);
    cf.Start(1.2f);
    cf.Advance(NAN);      // an invalid dt does not advance
    cf.Advance(-1.f);
    CHECK(cf.Active() && cf.Weight() == 0.f);
}

// Per frame: starts, retargets and advances leave the frozen pose's buffer where Bind put it; a retarget with a pose
// of the wrong size keeps the live outgoing source.
TEST(TestRuns_FadeNoAllocation)
{
    Crossfade cf;
    cf.Bind(52);
    const JointPose* data = cf.Frozen().local.data();
    const size_t cap = cf.Frozen().local.capacity();
    Pose v; v.local.assign(52, JointPose{ {0, 0.5f, 0}, {0, 0, 0, 1}, {1, 1, 1} });
    Pose wrong; wrong.local.assign(60, v.local[0]);
    cf.Start(1.5f);
    cf.Retarget(wrong, 2.f);
    CHECK(cf.Active() && !cf.FromFrozen());
    cf.Retarget(v, 2.f);
    CHECK(cf.Active() && cf.FromFrozen() && MaxDiff(cf.Frozen(), v) == 0.f);
    for (int i = 0; i < 1000; i++) {
        if (i % 50 == 0) cf.Start(1.5f);
        if (i % 50 == 25) cf.Retarget(i % 100 == 25 ? v : wrong, 2.f);
        cf.Advance(1.f / 60);
    }
    CHECK(cf.Frozen().local.data() == data && cf.Frozen().local.capacity() == cap && cf.Frozen().local.size() == 52);
}

// ---- 7.5: the blend at layer switches inside a phrase (layerBlendCounts) ----

namespace {

Layer Lay(const char* motion, const char* role, float start, float end, float weight, std::vector<Region> regions)
{
    Layer l; l.motion = motion; l.role = role; l.start = start; l.end = end; l.weight = weight; l.stretch = false;
    l.regions = regions;
    return l;
}

// an in-memory phrase of `len` counts, usable for the bound character; returns its index
int AddPhrase(Lib* lib, const char* id, int len, const std::vector<Layer>& layers)
{
    Phrase ph;
    ph.id = id; ph.lengthCounts = len; ph.intensity = 0.5f; ph.energyTarget = 0.5f; ph.energyWidth = 1;
    ph.repeatMin = 1; ph.repeatMax = 1; ph.crossfadeCounts = 2;
    ph.layers = layers;
    lib->reg.phrases.push_back(ph);
    lib->bc.phraseUsable.push_back(true);
    return (int)lib->reg.phrases.size() - 1;
}

// steps the player at 1/64 count (count rate 1, 120 BPM) from count `from` up to `to` and returns the layers at `to`
int StepTo(RunPlayer* rp, double from, double to, ActiveLayer* layers)
{
    for (double c = from; c < to; c += 1.0 / 64) rp->Update(c, c * 0.5, 1.f / 128, 120, 0, layers);
    return rp->Update(to, to * 0.5, 1.f / 128, 120, 0, layers);
}

// the weight of a motion's layer, -1 when absent
float WeightOf(const ActiveLayer* l, int n, int motion)
{
    const ActiveLayer* a = FindLayer(l, n, motion);
    return a ? a->weight : -1.f;
}

const std::vector<Region> kLegs = { Region::Core, Region::LeftLeg, Region::RightLeg };
const std::vector<Region> kArms = { Region::LeftArm, Region::RightArm };

}  // namespace

// Rule 3: a primary on [4, 8) after one on [0, 4) of the same regions ramps in: weight 0, smoothstep(0.5) * w and w at
// counts 4.0, 4.25 and 4.5.
TEST(TestRuns_LayerRampIn)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    lib.reg.tuning.layerBlendCounts = 0.5;
    const float w = 0.8f;
    const int pi = AddPhrase(&lib, "test.ramp-in", 8,
        { Lay("hiphop.rock", "primary", 0, 4, 1, kLegs), Lay("hiphop.bounce", "primary", 4, 8, w, kLegs) });
    const int bounce = lib.M("hiphop.bounce");
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    rp.Start(Plan(pi, 1, 1), 0, 0);
    ActiveLayer layers[kMaxComposeLayers];
    int n = StepTo(&rp, 0, 4.0, layers);
    const float w0 = WeightOf(layers, n, bounce);
    n = StepTo(&rp, 4.0, 4.25, layers);
    const float w1 = WeightOf(layers, n, bounce);
    const ActiveLayer* in = FindLayer(layers, n, bounce);
    const bool inOk = in && !in->outgoing && std::fabs(in->count - 0.25) < 1e-9;
    n = StepTo(&rp, 4.25, 4.5, layers);
    const float w2 = WeightOf(layers, n, bounce);
    printf("  incoming weight %.4f %.4f %.4f\n", w0, w1, w2);
    CHECK(w0 == 0.f);
    CHECK(std::fabs(w1 - Smoothstep01(0.5f) * w) < 1e-6f);
    CHECK(inOk);
    CHECK(w2 == w);
}

// Rule 4: the outgoing primary keeps its weight through [4, 4.5) while the incoming one covers its regions, and is
// gone from 4.5 on; its count continues past its end.
TEST(TestRuns_LayerTailHoldsWhenCovered)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    lib.reg.tuning.layerBlendCounts = 0.5;
    const int pi = AddPhrase(&lib, "test.tail-hold", 8,
        { Lay("hiphop.rock", "primary", 0, 4, 0.9f, kLegs), Lay("hiphop.bounce", "primary", 4, 8, 1, kLegs) });
    const int rock = lib.M("hiphop.rock");
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    rp.Start(Plan(pi, 1, 1), 0, 0);
    ActiveLayer layers[kMaxComposeLayers];
    int n = StepTo(&rp, 0, 3.9, layers);
    const ActiveLayer* before = FindLayer(layers, n, rock);
    CHECK(before && before->weight == 0.9f && !before->outgoing);
    bool held = true;
    double c = 3.9;
    for (double t : { 4.0, 4.125, 4.25, 4.375, 4.49 }) {
        n = StepTo(&rp, c, t, layers);
        c = t;
        const ActiveLayer* a = FindLayer(layers, n, rock);
        if (!a || a->weight != 0.9f || !a->outgoing || std::fabs(a->count - t) > 1e-9) held = false;
    }
    CHECK(held);
    n = StepTo(&rp, c, 4.5, layers);
    CHECK(FindLayer(layers, n, rock) == nullptr);
    n = StepTo(&rp, 4.5, 6.0, layers);
    CHECK(FindLayer(layers, n, rock) == nullptr && n == 1);
}

// Rule 4: an arm primary on [0, 4) with nothing after it on the arms fades out as 1 - smoothstep; an accent always
// fades.
TEST(TestRuns_LayerTailFadesWhenUncovered)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    lib.reg.tuning.layerBlendCounts = 0.5;
    const int pi = AddPhrase(&lib, "test.tail-fade", 8,
        { Lay("core.arm-lift", "primary", 0, 4, 1, kArms), Lay("hiphop.bounce", "primary", 0, 8, 1, kLegs),
          Lay("core.head-nod", "accent", 0, 4, 0.5f, { Region::Head }) });
    const int arm = lib.M("core.arm-lift"), bounce = lib.M("hiphop.bounce"), nod = lib.M("core.head-nod");
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    rp.Start(Plan(pi, 1, 1), 0, 0);
    ActiveLayer layers[kMaxComposeLayers];
    int n = StepTo(&rp, 0, 0.25, layers);
    CHECK(WeightOf(layers, n, arm) == 1.f && WeightOf(layers, n, bounce) == 1.f);   // first play: no ramp at 0
    bool fades = true;
    double c = 0.25;
    for (double t : { 4.0, 4.125, 4.25, 4.375 }) {
        n = StepTo(&rp, c, t, layers);
        c = t;
        const float r = 1.f - Smoothstep01((float)((t - 4.0) / 0.5));
        const ActiveLayer* a = FindLayer(layers, n, arm);
        const ActiveLayer* acc = FindLayer(layers, n, nod);
        if (!a || !a->outgoing || std::fabs(a->weight - r) > 1e-6f) fades = false;
        if (!acc || !acc->outgoing || std::fabs(acc->weight - 0.5f * r) > 1e-6f) fades = false;
        if (WeightOf(layers, n, bounce) != 1.f) fades = false;
    }
    CHECK(fades);
    n = StepTo(&rp, c, 4.5, layers);
    CHECK(n == 1 && FindLayer(layers, n, bounce));
}

// Rule 5: in a 2-play run a layer on [4, 8) keeps its tail into counts 8.0-8.5 of the next play, held, while the layer
// on [0, 4) ramps in; past the run end (1 play) a run that is not fading out has no tail and no ramp; a run extended at
// its end wraps, and so does a run that keeps playing as the outgoing run of a crossfade (SetFadingOut, final review
// I1), until Start clears that.
TEST(TestRuns_TailWrapsOnRepeat)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    lib.reg.tuning.layerBlendCounts = 0.5;
    const int pi = AddPhrase(&lib, "test.tail-wrap", 8,
        { Lay("hiphop.rock", "primary", 0, 4, 1, kLegs), Lay("hiphop.bounce", "primary", 4, 8, 1, kLegs) });
    const int rock = lib.M("hiphop.rock"), bounce = lib.M("hiphop.bounce");
    ActiveLayer layers[kMaxComposeLayers];
    {
        RunPlayer rp;
        rp.Bind(lib.rig, lib.reg, lib.bc);
        rp.Start(Plan(pi, 1, 2), 0, 0);
        int n = StepTo(&rp, 0, 0.25, layers);
        CHECK(WeightOf(layers, n, rock) == 1.f && WeightOf(layers, n, bounce) == -1.f);   // first play: no ramp
        bool tail = true;
        double c = 0.25;
        for (double t : { 8.0, 8.125, 8.25, 8.375, 8.49 }) {
            n = StepTo(&rp, c, t, layers);
            c = t;
            const ActiveLayer* b = FindLayer(layers, n, bounce);
            if (!b || !b->outgoing || b->weight != 1.f || std::fabs(b->count - (t - 4.0)) > 1e-9) tail = false;
            const float r = Smoothstep01((float)((t - 8.0) / 0.5));
            const ActiveLayer* a = FindLayer(layers, n, rock);
            if (!a || a->outgoing || std::fabs(a->weight - r) > 1e-6f || std::fabs(a->count - (t - 8.0)) > 1e-9)
                tail = false;
        }
        CHECK(tail);
        n = StepTo(&rp, c, 8.5, layers);
        CHECK(n == 1 && WeightOf(layers, n, rock) == 1.f);
    }
    {
        RunPlayer rp;   // 1 play, not marked fading out: past the end there is no tail into the next play
        rp.Bind(lib.rig, lib.reg, lib.bc);
        rp.Start(Plan(pi, 1, 1), 0, 0);
        const int n = StepTo(&rp, 0, 8.25, layers);
        CHECK(rp.AtEnd(8.25, 8.25 * 0.5));
        CHECK(n == 1 && WeightOf(layers, n, rock) == 1.f && WeightOf(layers, n, bounce) == -1.f);
    }
    {
        RunPlayer rp;   // 1 play; the engine fades away from it at its end (8.5): it keeps wrapping as if it continued
        rp.Bind(lib.rig, lib.reg, lib.bc);
        rp.Start(Plan(pi, 1, 1), 0, 0);
        StepTo(&rp, 0, 7.99, layers);
        CHECK(rp.AtEnd(8.0, 4.0));
        rp.SetFadingOut();
        int n = StepTo(&rp, 7.99, 8.0, layers);
        const ActiveLayer* b = FindLayer(layers, n, bounce);
        CHECK(n == 2 && b && b->outgoing && b->weight == 1.f && WeightOf(layers, n, rock) == 0.f);
        n = StepTo(&rp, 8.0, 8.25, layers);
        CHECK(n == 2 && WeightOf(layers, n, bounce) == 1.f && std::fabs(WeightOf(layers, n, rock) - 0.5f) < 1e-6f);
        n = StepTo(&rp, 8.25, 16.25, layers);   // later plays wrap too while the fade lasts
        CHECK(n == 2 && WeightOf(layers, n, bounce) == 1.f && std::fabs(WeightOf(layers, n, rock) - 0.5f) < 1e-6f);
        rp.Start(Plan(pi, 1, 1), 16.25, 8.125);   // a new run clears the mark
        StepTo(&rp, 16.25, 24.0, layers);
        n = StepTo(&rp, 24.0, 24.25, layers);
        CHECK(n == 1 && WeightOf(layers, n, rock) == 1.f);
    }
    {
        RunPlayer rp;   // 1 play, extended at its end (the engine's same-phrase carry-on): the tail wraps
        rp.Bind(lib.rig, lib.reg, lib.bc);
        rp.Start(Plan(pi, 1, 1), 0, 0);
        StepTo(&rp, 0, 7.99, layers);
        CHECK(rp.AtEnd(8.0, 4.0));
        rp.Extend(1, 4.0);
        const int n = StepTo(&rp, 7.99, 8.25, layers);
        CHECK(n == 2 && WeightOf(layers, n, bounce) == 1.f && std::fabs(WeightOf(layers, n, rock) - 0.5f) < 1e-6f);
    }
}

// Rule 3 (final review M1): a layer at count 0 that ends before the phrase end ramps in on a wrapped play even when no
// layer of the previous play tails into it (here a [4, 6) arm layer ends well before the phrase end): its regions come
// from neutral, so it must not snap in.
TEST(TestRuns_WrapRampWithoutTail)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    lib.reg.tuning.layerBlendCounts = 0.5;
    const int pi = AddPhrase(&lib, "test.wrap-no-tail", 8,
        { Lay("hiphop.rock", "primary", 0, 4, 1, kLegs), Lay("core.arm-wave", "primary", 4, 6, 1, kArms) });
    const int rock = lib.M("hiphop.rock"), wave = lib.M("core.arm-wave");
    CHECK(rock >= 0 && wave >= 0);
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    rp.Start(Plan(pi, 1, 2), 0, 0);
    ActiveLayer layers[kMaxComposeLayers];
    int n = StepTo(&rp, 0, 0.25, layers);
    CHECK(WeightOf(layers, n, rock) == 1.f);   // first play: the run crossfade blends it
    n = StepTo(&rp, 0.25, 8.25, layers);
    CHECK(n == 1 && WeightOf(layers, n, wave) == -1.f);
    CHECK(std::fabs(WeightOf(layers, n, rock) - 0.5f) < 1e-6f);
    n = StepTo(&rp, 8.25, 8.5, layers);
    CHECK(WeightOf(layers, n, rock) == 1.f);
}

// Rule 1: with layerBlendCounts 0 the layers equal today's (active on [start, end), weight as authored, count from the
// layer start or, for a whole-phrase layer, from the run start) at 400 sample counts of two plays, per phrase.
TEST(TestRuns_BlendZeroIsOld)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    lib.reg.tuning.layerBlendCounts = 0;
    int compared = 0;
    bool same = true;
    for (const char* id : { "core.step-and-roll", "hiphop.rock-and-pop", "chillout.shoulder-float",
                            "house.basic-eight" }) {
        const int pi = lib.P(id);
        CHECK(pi >= 0);
        if (pi < 0) continue;
        const Phrase& ph = lib.reg.phrases[pi];
        RunPlayer rp;
        rp.Bind(lib.rig, lib.reg, lib.bc);
        rp.Start(Plan(pi, 1, 2), 0, 0);
        const double len = ph.lengthCounts, lead = 0.125;
        ActiveLayer layers[kMaxComposeLayers];
        for (int i = 0; i < 400; i++) {
            const double run = 2 * len * i / 400.0 + 1.0 / 128;
            const int n = rp.Update(run, run * 0.5, 1.f / 60, 120, (float)lead, layers);
            const double cip = std::fmod(run, len);
            int k = 0;
            for (const Layer& l : ph.layers) {
                const int mi = lib.M(l.motion.c_str());
                const Motion& m = lib.reg.motions[mi];
                const bool clip = m.kind == "clip";
                const bool whole = l.start <= 0 && l.end >= len && (clip || m.loop);
                if (!whole && !(l.start <= cip && cip < l.end)) continue;
                double count = whole ? run : cip - l.start;
                if (!clip) count += lead;
                if (k >= n) { same = false; break; }
                const ActiveLayer& a = layers[k++];
                if (a.motion != mi || a.accent != (l.role == "accent") || a.weight != l.weight || a.outgoing ||
                    a.regionMask != LayerRegionMask(lib.reg, m, l) || std::fabs(a.count - count) > 1e-9 ||
                    a.span != l.end - l.start || a.stretch != l.stretch || (a.clip != nullptr) != clip)
                    same = false;
            }
            if (k != n) same = false;
            compared++;
        }
    }
    CHECK(compared == 1600);
    CHECK(same);
}

// Per frame: two plays of a phrase with switches, with the blend, allocate nothing (player and layer pass).
TEST(TestRuns_NoAllocWithBlend)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    lib.reg.tuning.layerBlendCounts = 0.5;
    const int pi = lib.P("core.step-and-roll");
    if (pi < 0) { CHECK(false); return; }
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    PoseComposer comp;
    comp.Bind(lib.rig, lib.bc, lib.reg.tuning);
    Pose raw = lib.bc.neutral;
    ActiveLayer layers[kMaxComposeLayers];
    rp.Start(Plan(pi, 1, 2), 0, 0);
    const double bpm = 120, dt = 1.0 / 60.0, len = lib.reg.phrases[pi].lengthCounts;
    int tails = 0;
    const long before = g_testNewCount;
    g_testCountNew = true;
    for (int f = 0; bpm / 60 * f * dt < 2 * len + 1; f++) {
        const double t = f * dt, beat = bpm / 60 * t;
        const int n = rp.Update(beat, t, (float)dt, (float)bpm, 0.1f, layers);
        for (int i = 0; i < n; i++) if (layers[i].outgoing) tails++;
        comp.ComposeLayers(lib.reg, layers, n, 0.5f, 1.f, &raw);
    }
    g_testCountNew = false;
    const long allocs = g_testNewCount - before;
    printf("  %d tail layer-frames over two plays, %ld allocations\n", tails, allocs);
    CHECK(allocs == 0);
    CHECK(tails > 0);
}

// Rules 3-4 with a clip: clip.house on counts 2..6 of 8 restarts at t = 0 at each start (weight 0 there), and its
// clip time keeps advancing through its tail [6, 6.5), where it fades (no primary covers it).
TEST(TestRuns_PartialClipBlendRestarts)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    lib.reg.tuning.layerBlendCounts = 0.5;
    Layer l; l.motion = "clip.house"; l.role = "primary"; l.start = 2; l.end = 6; l.weight = 1; l.stretch = false;
    const int pi = AddPhrase(&lib, "test.partial-clip-blend", 8, { l });
    const int mi = lib.M("clip.house");
    if (mi < 0) { CHECK(false); return; }
    const double dur = lib.rig.clips[lib.bc.motionClip[mi]].duration;
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    rp.Start(Plan(pi, 1, 3), 0, 0);
    const double bpm = 120, dt = 1.0 / 60.0;
    ActiveLayer layers[kMaxComposeLayers];
    bool was = false, ok = true;
    double prevTime = 0;
    int starts = 0, tailFrames = 0;
    for (int f = 0; f < 60 * 12; f++) {
        const double t = f * dt, beat = bpm / 60 * t + 1e-6;
        const int n = rp.Update(beat, t, (float)dt, (float)bpm, 0, layers);
        const double cip = std::fmod(beat, 8.0);
        const bool on = n == 1;
        if (on != (cip >= 2 && cip < 6.5)) ok = false;
        if (on && !layers[0].clip) { ok = false; break; }
        if (on && !was) {   // one frame in: less than 0.07 counts into the ramp
            starts++;
            if (layers[0].clip->Time() != 0.0 || layers[0].weight > 0.05f) ok = false;
        }
        if (on && was && !(WrapDiff(prevTime, layers[0].clip->Time(), dur) > 0)) ok = false;
        if (on && cip >= 6) {
            tailFrames++;
            const float r = 1.f - Smoothstep01((float)((cip - 6.0) / 0.5));
            if (!layers[0].outgoing || std::fabs(layers[0].weight - r) > 1e-5f) ok = false;
        }
        if (on) prevTime = layers[0].clip->Time();
        was = on;
    }
    CHECK(ok);
    CHECK(starts == 3);
    CHECK(tailFrames > 0);
}

// Rule 4 per region (review I2): an outgoing primary on core and arms with an incoming primary on core only holds
// its core at the full weight and fades its arms; composed, its core joints equal the full outgoing pose and its arm
// joints sit halfway at ramp 0.5.
TEST(TestRuns_TailPartialCoverage)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    lib.reg.tuning.layerBlendCounts = 0.5;
    const std::vector<Region> coreArms = { Region::Core, Region::LeftArm, Region::RightArm };
    const int pi = AddPhrase(&lib, "test.tail-partial", 8,
        { Lay("hiphop.rock", "primary", 0, 4, 1, coreArms),
          Lay("hiphop.bounce", "primary", 4, 8, 1, { Region::Core }) });
    const int rock = lib.M("hiphop.rock");
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    rp.Start(Plan(pi, 1, 1), 0, 0);
    ActiveLayer layers[kMaxComposeLayers];
    const int n = StepTo(&rp, 0, 4.25, layers);
    const ActiveLayer* a = FindLayer(layers, n, rock);
    CHECK(a != nullptr);
    if (!a) return;
    const unsigned core = RegionBit(Region::Core);
    printf("  outgoing: holdMask %#x ramp %.4f weight %.4f baseWeight %.4f\n", a->holdMask, a->ramp, a->weight,
           a->baseWeight);
    CHECK(a->outgoing && a->holdMask == core && a->baseWeight == 1.f);
    CHECK(std::fabs(a->ramp - 0.5f) < 1e-6f && std::fabs(a->weight - 0.5f) < 1e-6f);

    // composed alone: the held core equals the full outgoing pose, the arms are at half of it
    PoseComposer comp;
    comp.Bind(lib.rig, lib.bc, lib.reg.tuning);
    Pose tail = lib.bc.neutral, full = lib.bc.neutral;
    comp.ComposeLayers(lib.reg, a, 1, 1.f, 1.f, &tail);
    ActiveLayer plain = *a;
    plain.outgoing = false; plain.ramp = 1.f; plain.holdMask = 0; plain.weight = 1.f;
    comp.ComposeLayers(lib.reg, &plain, 1, 1.f, 1.f, &full);
    const Pose& N = lib.bc.neutral;
    float coreDiff = 0, armWorst = 0, armMax = 0;
    for (size_t k = 0; k < N.local.size(); k++) {
        const Region r = lib.bc.modelRegion[k];
        const float fullDeg = AngleBetweenDeg(full.local[k].r, N.local[k].r);
        const float tailDeg = AngleBetweenDeg(tail.local[k].r, N.local[k].r);
        if (r == Region::Core) coreDiff = std::max(coreDiff, AngleBetweenDeg(tail.local[k].r, full.local[k].r));
        if ((r == Region::LeftArm || r == Region::RightArm) && fullDeg > 1.f) {
            armMax = std::max(armMax, fullDeg);
            armWorst = std::max(armWorst, std::fabs(tailDeg - 0.5f * fullDeg) / fullDeg);
        }
    }
    printf("  core vs full outgoing %.6f deg; arms: largest %.2f deg, worst deviation from half %.4f\n", coreDiff,
           armMax, armWorst);
    CHECK(coreDiff < 1e-3f);
    CHECK(armMax > 1.f && armWorst < 0.05f);
}

// Review I1 on shipped content: in hiphop.roll-and-step the held core.two-step and core.head-isolation replace
// hiphop.body-roll at count 8, but two-step has no Chest track. The composed raw pose has no jump when body-roll's
// tail ends at 8.5: the largest step across 8.5 is no larger than twice the largest step inside the tail.
TEST(TestRuns_RollAndStepNoSnapAtTailEnd)
{
    Lib lib;
    CHECK(lib.Load());
    if (!lib.ok) return;
    lib.reg.tuning.minRunSec = 0;
    lib.reg.tuning.layerBlendCounts = 0.5;
    const int pi = lib.P("hiphop.roll-and-step");
    if (pi < 0) { CHECK(false); return; }
    RunPlayer rp;
    rp.Bind(lib.rig, lib.reg, lib.bc);
    PoseComposer comp;
    comp.Bind(lib.rig, lib.bc, lib.reg.tuning);
    rp.Start(Plan(pi, 1, 1), 0, 0);
    ActiveLayer layers[kMaxComposeLayers];
    Pose raw = lib.bc.neutral, prev = lib.bc.neutral;
    float inside = 0, across = 0;
    const double step = 1.0 / 256;
    StepTo(&rp, 0, 8.0 - step, layers);
    for (double c = 8.0 - step; c <= 8.75; c += step) {
        const int n = rp.Update(c, c * 0.5, (float)(step * 0.5), 120, 0, layers);
        comp.ComposeLayers(lib.reg, layers, n, 1.f, 1.f, &raw);
        if (c > 8.0) {
            const float d = MaxStepDeg(prev, raw);
            if (c < 8.5 - step / 2) inside = std::max(inside, d);
            else if (c < 8.5 + 2 * step) across = std::max(across, d);
        }
        prev = raw;
    }
    printf("  largest raw step: inside the tail %.3f deg, across its end %.3f deg\n", inside, across);
    CHECK(inside > 0);
    CHECK(across <= 2 * inside);
}
