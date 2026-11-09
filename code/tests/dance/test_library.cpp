// test_library.cpp
//
// Phase 17 M3a Task 5: the shipped dance library (content/dance; spec 19, 20 V1 and L1) on the shipped model.
//   * Loads: the library loads with 0 errors and has the M3a size (8 track motions, 6 clips, 3 dance styles + core).
//   * AllUsableOnShippedModel: every motion and phrase is usable on skeleton-30k-slim.glb.
//   * SpecV1: each track motion, 8 counts at 120 BPM through the PoseComposer (shipped tuning), keeps each foot
//     within 0.08 h of neutral horizontally, and a low foot (y within 0.01 h of its minimum) slides at most 0.15 h/s.
//     Project ruling (M3a final review I3, beyond V1's wording): after a one-cycle settle, neither foot lifts above
//     nor sinks below its neutral height by more than 0.01 h, at full intensity and at intensity 0.6 (activity 0).
//   * Calm: no track motion turns any joint faster than 360 deg/s at 130 BPM, measured on the motion itself
//     (EvaluateTracks deltas at full weight and intensity, before the speed limit and the smoothing).
//   * SpecL1Adjacent: adjacent accents and adjacent same-region primaries are valid layer layouts.
//   * HipHopHalfTime: every phrase of the hiphop.style pool, played by the RunPlayer at count rate 1 and 0.5, passes
//     Calm (each active track layer at full weight and intensity, 130 BPM) and the phrase-level V1 of StepPhrasesV1
//     (track-only phrases; a clip phrase plays the clip's own footwork, outside V1 as in SpecV1).
//   * DogHeadNod: the char.dog-head rig (Neck, Head only) can do core.head-nod and no leg or arm motion.
//   * StepPhrasesV1 (M3b): phrase-level V1 at every count rate of the styles whose pools hold the phrase.
//   * AutoStyleStable124 (M3b review focus 2): Auto at a steady 124 BPM does not flip between the overlapping styles.
//   * DogBindsNewStyles (M3b review focus 4): the dog binds the whole library; an unusable phrase has a reason.

#include "../mini_test.h"
#include "dance/bind.h"
#include "dance/compose.h"
#include "dance/content_json.h"
#include "dance/engine.h"
#include "dance/motion.h"
#include "dance/runs.h"
#include "figure/figure_model.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

using namespace dance;
namespace fs = std::filesystem;

namespace {

fs::path Repo() { return fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path(); }

bool LoadLibrary(Registry* reg)
{
    Diagnostics d;
    bool ok = LoadContent(Repo() / "content" / "dance", reg, &d);
    if (!ok || !d.items.empty()) printf("  content/dance: %s", d.ToText().c_str());
    return ok && d.items.empty();
}

bool LoadShippedRig(RigModel* rig)
{
    fs::path p = Repo() / "content" / "models" / "skeleton" / "skeleton-30k-slim.glb";
    FigureModel m; std::string err;
    if (!LoadFigureFile(p.wstring(), &m, &err)) { printf("  model: %s\n", err.c_str()); return false; }
    MakeRigModel(m, rig);
    return !rig->joints.empty();
}

unsigned MaskOf(const Motion& m)
{
    unsigned mask = 0;
    for (Region r : MotionRegions(m)) mask |= RegionBit(r);
    return mask;
}

RigJoint MakeJoint(const char* name, int parent, Vec3 t)
{
    RigJoint j;
    j.name = name; j.parent = parent; j.restT = t; j.restR = QuatIdentity(); j.restS = { 1, 1, 1 };
    return j;
}

// the rig of test R3: an unmapped root, then the dog's neck and head
RigModel DogRig()
{
    RigModel rig;
    rig.rootAncestors = Mat4Identity();
    rig.height = 1.0f;
    rig.joints.push_back(MakeJoint("root", -1, { 0, 0, 0 }));
    rig.joints.push_back(MakeJoint("dog_neck_01", 0, { 0, 1, 0 }));
    rig.joints.push_back(MakeJoint("dog_head", 1, { 0, 0.2f, 0 }));
    return rig;
}

Layer MakeLayer(const char* motion, const char* role, float start, float end, float weight)
{
    Layer l;
    l.motion = motion; l.role = role; l.start = start; l.end = end; l.weight = weight; l.stretch = false;
    return l;
}

Phrase MakePhrase(const char* id, std::vector<Layer> layers)
{
    Phrase p;
    p.id = id; p.lengthCounts = 8; p.intensity = 0.5f; p.energyTarget = 0.5f; p.energyWidth = 1.0f;
    p.repeatMin = 1; p.repeatMax = 2; p.crossfadeCounts = 2; p.layers = layers;
    return p;
}

bool HasCode(const Diagnostics& d, const char* code)
{
    for (const Diag& g : d.items) if (g.code == code) return true;
    return false;
}

// V1 measurement: max horizontal distance from neutral and max low-foot speed, both in h
struct FootStats { float maxDist = 0, maxLowSpeed = 0, maxSink = 0, maxLift = 0; };

bool HasTag(const Motion& m, const char* tag)
{
    for (const std::string& t : m.tags) if (t == tag) return true;
    return false;
}

// fills the layers of one frame (count = counts elapsed, t = seconds elapsed) and returns how many
typedef std::function<int(double count, double t, ActiveLayer* out)> LayerSource;

// The V1 foot measurement over `counts` counts at 120 BPM and 60 fps, plus `settleCounts` more. Distance and low-foot
// speed: the first `counts` counts (unfiltered start included). Lift and sink: after the settle (what is seen).
FootStats MeasureFeetFrom(const RigModel& rig, const BoundCharacter& bc, const Registry& reg, const LayerSource& src,
                          double counts, double settleCounts, float activity)
{
    FootStats st;
    const int n = (int)rig.joints.size();
    const float H = rig.height;
    const int feet[2] = { bc.modelJoint[(int)Joint::LeftFoot], bc.modelJoint[(int)Joint::RightFoot] };
    if (feet[0] < 0 || feet[1] < 0) return st;
    std::vector<Mat4> gN(n, Mat4Identity()), g(n, Mat4Identity());
    ComputeGlobals(rig, bc.order, bc.neutral, &gN);

    const double bpm = 120, fps = 60, dt = 1.0 / fps;
    const int frames = (int)std::lround(counts * 60.0 / bpm * fps);
    const int settle = (int)std::lround(settleCounts * 60.0 / bpm * fps);
    PoseComposer pc;
    pc.Bind(rig, bc, reg.tuning);
    pc.ResetFilter();
    ActiveLayer layers[kMaxComposeLayers];
    std::vector<Vec3> pos[2];
    Pose out;
    for (int f = 0; f <= frames + settle; f++) {
        const double t = f * dt;
        const int cnt = src(bpm / 60.0 * t, t, layers);
        pc.Compose(reg, layers, cnt, activity, 1.f, (float)dt, &out);
        ComputeGlobals(rig, bc.order, out, &g);
        for (int s = 0; s < 2; s++) pos[s].push_back(Vec3{ g[feet[s]].m[12], g[feet[s]].m[13], g[feet[s]].m[14] });
    }
    for (int s = 0; s < 2; s++) {
        const float nx = gN[feet[s]].m[12], nz = gN[feet[s]].m[14], ny = gN[feet[s]].m[13];
        float ymin = pos[s][0].y;
        for (size_t f = 0; f <= (size_t)frames; f++) ymin = std::fmin(ymin, pos[s][f].y);
        for (size_t f = 0; f < pos[s].size(); f++) {
            const Vec3& p = pos[s][f];
            if ((int)f >= settle) {
                st.maxSink = std::fmax(st.maxSink, (ny - p.y) / H);
                st.maxLift = std::fmax(st.maxLift, (p.y - ny) / H);
            }
            if (f > (size_t)frames) continue;
            const float dist = std::hypot(p.x - nx, p.z - nz) / H;
            st.maxDist = std::fmax(st.maxDist, dist);
            if (f > 0 && p.y <= ymin + 0.01f * H) {
                const Vec3& q = pos[s][f - 1];
                const float sp = (float)(std::hypot(p.x - q.x, p.z - q.z) / H / dt);                st.maxLowSpeed = std::fmax(st.maxLowSpeed, sp);
            }
        }
    }
    return st;
}

// synthetic snapshots with a continuous beat phase (copied from test_engine.cpp's Music; no shared header)
struct Music {
    double beats = 0.3;
    MusicSnapshot Step(float dt, float bpm, float conf, float energy)
    {
        beats += (double)bpm / 60.0 * (double)dt;
        MusicSnapshot s;
        s.bpm = bpm;
        s.confidence = conf;
        s.beatPhase = (float)(beats - std::floor(beats));
        s.energy = energy;
        s.silent = false;
        s.drop = false;
        return s;
    }
};

// the same for fixed layers: each layer's count is the counts elapsed
FootStats MeasureFeet(const RigModel& rig, const BoundCharacter& bc, const Registry& reg, const ActiveLayer* layers,
                      int count, double counts, double settleCounts, float activity)
{
    return MeasureFeetFrom(rig, bc, reg,
        [&](double c, double, ActiveLayer* out) {
            for (int i = 0; i < count; i++) { out[i] = layers[i]; out[i].count = c; }
            return count;
        }, counts, settleCounts, activity);
}

}  // namespace

TEST(TestLibrary_Loads)
{
    Registry reg;
    CHECK(LoadLibrary(&reg));
    int tracks = 0, clips = 0, dance = 0, core = 0;
    for (const Motion& m : reg.motions) { if (m.kind == "tracks") tracks++; else if (m.kind == "clip") clips++; }
    for (const Style& s : reg.styles) {
        if (s.role == "core") { core++; continue; }
        dance++;
        if (s.phrasePool.size() < 3) { printf("  %s has %d phrases\n", s.id.c_str(), (int)s.phrasePool.size()); CHECK(false); }
    }
    CHECK(tracks >= 8);
    CHECK(clips >= 6);
    CHECK(dance >= 3);
    CHECK(core == 1);

    const char* motions[] = { "core.head-nod", "core.sway", "core.knee-bounce", "core.arm-wave", "core.body-wave",
                              "house.jacking", "hiphop.bounce", "chillout.slow-wave", "clip.idle", "clip.walk",
                              "clip.hiphop", "clip.house", "clip.peak", "clip.run", "core.step-touch",
                              "core.two-step", "core.shoulder-roll", "core.head-isolation", "core.arm-lift",
                              "trance.pulse-bounce", "trance.reach",
                              "house.shuffle", "house.groove-step", "hiphop.rock", "hiphop.body-roll",
                              "hiphop.chest-pop" };
    for (const char* id : motions) { if (reg.FindMotion(id) < 0) { printf("  missing motion %s\n", id); CHECK(false); } }
    const char* styles[] = { "core.style", "house.style", "hiphop.style", "chillout.style", "trance.style",
                             "deephouse.style" };
    for (const char* id : styles) { if (reg.FindStyle(id) < 0) { printf("  missing style %s\n", id); CHECK(false); } }
    const char* phrases[] = { "core.idle", "core.warmup", "core.peak", "core.free-run", "trance.pulse-eight",
                              "trance.reach-and-pulse", "trance.hands-up", "house.shuffle-eight",
                              "house.step-and-jack", "hiphop.rock-and-pop", "hiphop.roll-and-step",
                              "deephouse.groove-eight", "deephouse.roll-and-two-step", "deephouse.smooth-sway",
                              "chillout.shoulder-float" };
    for (const char* id : phrases) { if (reg.FindPhrase(id) < 0) { printf("  missing phrase %s\n", id); CHECK(false); } }
    int hh = reg.FindStyle("hiphop.style");
    CHECK(hh >= 0 && reg.styles[hh].countRates.size() == 2 && reg.styles[hh].countRates[0] == 1.f &&
          reg.styles[hh].countRates[1] == 0.5f);

    // shipped phrases: at every count, one main move plus at most one subtle accent, or two primaries on disjoint
    // regions (a 16-count phrase may change its primaries at count 8)
    for (const Phrase& p : reg.phrases) {
        for (float c = 0; c < (float)p.lengthCounts; c += 0.25f) {
            int prim = 0, acc = 0;
            for (const Layer& l : p.layers)
                if (l.start <= c && c < l.end) (l.role == "primary" ? prim : acc)++;
            if (prim < 1 || prim > 2 || acc > 1 || (prim == 2 && acc > 0)) {
                printf("  phrase %s at count %.2f: %d primaries, %d accents\n", p.id.c_str(), c, prim, acc);
                CHECK(false);
                break;
            }
        }
    }
}

TEST(TestLibrary_AllUsableOnShippedModel)
{
    Registry reg;
    RigModel rig;
    CHECK(LoadLibrary(&reg));
    CHECK(LoadShippedRig(&rig));
    if (rig.joints.empty()) return;
    DescriptorChoice ch = ChooseDescriptor(rig, "skeleton-30k-slim.glb", nullptr, reg);
    CHECK(ch.source == "mixamo");
    BoundCharacter bc;
    CompatibilityReport rep = BindCharacter(rig, ch.desc, reg, &bc);
    CHECK(rep.status == "OK");
    CHECK(bc.motionUsable.size() == reg.motions.size());
    CHECK(bc.phraseUsable.size() == reg.phrases.size());
    for (const MotionCheck& m : rep.motions)
        if (!m.usable) { printf("  motion %s unusable: %s\n", m.id.c_str(), m.reason.c_str()); CHECK(false); }
    for (size_t i = 0; i < bc.phraseUsable.size(); i++)
        if (!bc.phraseUsable[i]) { printf("  phrase %s unusable\n", reg.phrases[i].id.c_str()); CHECK(false); }
}

TEST(TestLibrary_SpecV1)
{
    Registry reg;
    RigModel rig;
    CHECK(LoadLibrary(&reg));
    CHECK(LoadShippedRig(&rig));
    if (rig.joints.empty()) return;
    DescriptorChoice ch = ChooseDescriptor(rig, "skeleton-30k-slim.glb", nullptr, reg);
    BoundCharacter bc;
    BindCharacter(rig, ch.desc, reg, &bc);
    const int feet[2] = { bc.modelJoint[(int)Joint::LeftFoot], bc.modelJoint[(int)Joint::RightFoot] };
    CHECK(feet[0] >= 0 && feet[1] >= 0);
    if (feet[0] < 0 || feet[1] < 0) return;

    int checked = 0;
    const float acts[2] = { 1.f, 0.f };   // intensity max (1.0) and min (0.6 for every shipped track motion)
    for (int mi = 0; mi < (int)reg.motions.size(); mi++) {
        const Motion& m = reg.motions[mi];
        if (m.kind != "tracks") continue;
        checked++;
        const float liftLimit = HasTag(m, "step") ? 0.08f : 0.01f;   // a step lifts a foot; everything else stays down
        for (float act : acts) {
            ActiveLayer L;
            L.motion = mi; L.accent = false; L.weight = 1.f; L.regionMask = MaskOf(m); L.clip = nullptr;
            L.span = 8.f; L.stretch = false; L.count = 0;
            const FootStats st = MeasureFeet(rig, bc, reg, &L, 1, 8, m.durationCounts, act);   // settle: one motion cycle
            printf("  V1 %-20s i %s  dist %.4f h  low-foot speed %.4f h/s  lift %.4f h  sink %.4f h\n", m.id.c_str(),
                   act > 0.5f ? "1.0" : "min", st.maxDist, st.maxLowSpeed, st.maxLift, st.maxSink);
            if (st.maxDist > 0.08f || st.maxLowSpeed > 0.15f) { printf("  V1 FAIL %s\n", m.id.c_str()); CHECK(false); }
            if (st.maxLift > liftLimit || st.maxSink > 0.01f) { printf("  V1 FEET FAIL %s\n", m.id.c_str()); CHECK(false); }
        }
    }
    CHECK(checked >= 8);
}

// V1 on whole phrases that contain a step motion, composed as the engine does (RunPlayer: accents, windows, weights,
// region masks). The phrase length plus one settle cycle, activities 1.0 and 0.0, at every count rate of every style
// whose pool holds the phrase (rate 1 for a phrase in no pool; Task 3 review I1). Skips while no such phrase exists.
TEST(TestLibrary_StepPhrasesV1)
{
    Registry reg;
    RigModel rig;
    CHECK(LoadLibrary(&reg));
    CHECK(LoadShippedRig(&rig));
    if (rig.joints.empty()) return;
    DescriptorChoice ch = ChooseDescriptor(rig, "skeleton-30k-slim.glb", nullptr, reg);
    BoundCharacter bc;
    BindCharacter(rig, ch.desc, reg, &bc);
    int checked = 0;
    for (int pi = 0; pi < (int)reg.phrases.size(); pi++) {
        const Phrase& ph = reg.phrases[pi];
        bool step = false;
        double settle = 0;
        for (const Layer& l : ph.layers) {
            const int mi = reg.FindMotion(l.motion);
            if (mi < 0) continue;
            const Motion& m = reg.motions[mi];
            if (HasTag(m, "step")) step = true;
            if (m.kind == "tracks") settle = std::fmax(settle, (double)m.durationCounts);
        }
        if (!step) continue;
        checked++;
        // every count rate of every style whose pool holds the phrase (a style without countRates plays at 1);
        // a phrase in no pool is measured at rate 1
        std::vector<float> rates;
        for (const Style& s : reg.styles) {
            bool inPool = false;
            for (const auto& e : s.phrasePool) if (e.phrase == ph.id) inPool = true;
            if (!inPool) continue;
            const std::vector<float> sr = s.countRates.empty() ? std::vector<float>{ 1.f } : s.countRates;
            for (float r : sr) if (std::find(rates.begin(), rates.end(), r) == rates.end()) rates.push_back(r);
        }
        if (rates.empty()) rates.push_back(1.f);
        for (float rate : rates) {
            RunPlan plan; plan.phrase = pi; plan.countRate = rate; plan.plays = 1; plan.safeMotion = -1;
            const double beats = ph.lengthCounts / rate;   // one whole phrase
            for (float act : { 1.f, 0.f }) {
                RunPlayer rp;
                rp.Bind(rig, reg, bc);
                rp.Start(plan, 0, 0);
                const float lead = TrackLeadCounts((float)reg.tuning.smoothingSec, 120.f, rate);
                const FootStats st = MeasureFeetFrom(rig, bc, reg,
                    [&](double c, double t, ActiveLayer* out) { return rp.Update(c, t, 1.f / 60, 120.f, lead, out); },
                    beats, settle / rate, act);
                printf("  V1 phrase %-28s rate %.1f i %s  dist %.4f h  low-foot speed %.4f h/s  lift %.4f h  sink %.4f h\n",
                       ph.id.c_str(), rate, act > 0.5f ? "1.0" : "0.0", st.maxDist, st.maxLowSpeed, st.maxLift,
                       st.maxSink);
                if (st.maxDist > 0.08f || st.maxLowSpeed > 0.15f || st.maxLift > 0.08f || st.maxSink > 0.01f) {
                    printf("  V1 PHRASE FAIL %s rate %.1f\n", ph.id.c_str(), rate);
                    CHECK(false);
                }
            }
        }
    }
    if (checked == 0) printf("  StepPhrasesV1: no phrase has a motion tagged \"step\" yet; skipped\n");
}

TEST(TestLibrary_Calm)
{
    Registry reg;
    CHECK(LoadLibrary(&reg));
    const double bpm = 130, fps = 240, dt = 1.0 / fps;
    int checked = 0;
    for (const Motion& m : reg.motions) {
        if (m.kind != "tracks") continue;
        checked++;
        const int frames = (int)std::lround(8 * 60.0 / bpm * fps);
        MotionDeltas prev, cur;
        EvaluateTracks(m, 0.0, 8.f, false, &prev);
        float maxSpeed = 0;
        int maxJoint = -1;
        for (int f = 1; f <= frames; f++) {
            EvaluateTracks(m, bpm / 60.0 * (f * dt), 8.f, false, &cur);
            for (int j = 0; j < (int)Joint::Count; j++) {
                if (!cur.joint[j].hasRot || !prev.joint[j].hasRot) continue;
                const float sp = (float)(AngleBetweenDeg(prev.joint[j].rot, cur.joint[j].rot) / dt);
                if (sp > maxSpeed) { maxSpeed = sp; maxJoint = j; }
            }
            prev = cur;
        }
        printf("  Calm %-20s max %.1f deg/s (%s)\n", m.id.c_str(), maxSpeed, maxJoint >= 0 ? JointName((Joint)maxJoint) : "-");
        if (maxSpeed > 360.f) { printf("  Calm FAIL %s\n", m.id.c_str()); CHECK(false); }
    }
    CHECK(checked >= 8);
}

TEST(TestLibrary_SpecL1Adjacent)
{
    Registry reg;
    CHECK(LoadLibrary(&reg));
    {   // two accents back to back, over one primary
        Phrase p = MakePhrase("test.adjacent-accents", {
            MakeLayer("house.jacking", "primary", 0, 8, 1.0f),
            MakeLayer("core.head-nod", "accent", 0, 4, 0.3f),
            MakeLayer("core.arm-wave", "accent", 4, 8, 0.3f) });
        Diagnostics d;
        CheckPhraseLayers(p, "test.json", reg, &d);
        if (!d.items.empty()) printf("%s", d.ToText().c_str());
        CHECK(d.items.empty());
    }
    {   // two primaries on the same region (core), back to back
        Phrase p = MakePhrase("test.adjacent-primaries", {
            MakeLayer("house.jacking", "primary", 0, 4, 1.0f),
            MakeLayer("core.sway", "primary", 4, 8, 1.0f) });
        Diagnostics d;
        CheckPhraseLayers(p, "test.json", reg, &d);
        if (!d.items.empty()) printf("%s", d.ToText().c_str());
        CHECK(d.items.empty());
    }
    {   // control: the same primaries overlapping by one count conflict
        Phrase p = MakePhrase("test.overlap", {
            MakeLayer("house.jacking", "primary", 0, 6, 1.0f),
            MakeLayer("core.sway", "primary", 4, 8, 1.0f) });
        p.layers[0].stretch = true;
        Diagnostics d;
        CheckPhraseLayers(p, "test.json", reg, &d);
        CHECK(HasCode(d, "LAYER_CONFLICT"));
    }
}

// Review focus 3: Hip-Hop plays at count rate 0.5 (half time) as well as 1. Every phrase of its pool, played by the
// RunPlayer at both rates, passes Calm (each active track layer's own rotation speed, full weight and intensity,
// 130 BPM, measured on the layer's motion as TestLibrary_Calm does) and the phrase-level V1 of StepPhrasesV1.
TEST(TestLibrary_HipHopHalfTime)
{
    Registry reg;
    RigModel rig;
    CHECK(LoadLibrary(&reg));
    CHECK(LoadShippedRig(&rig));
    if (rig.joints.empty()) return;
    DescriptorChoice ch = ChooseDescriptor(rig, "skeleton-30k-slim.glb", nullptr, reg);
    BoundCharacter bc;
    BindCharacter(rig, ch.desc, reg, &bc);
    const int si = reg.FindStyle("hiphop.style");
    CHECK(si >= 0);
    if (si < 0) return;
    int checked = 0;
    for (const auto& entry : reg.styles[si].phrasePool) {
        const int pi = reg.FindPhrase(entry.phrase);
        if (pi < 0) { printf("  missing phrase %s\n", entry.phrase.c_str()); CHECK(false); continue; }
        const Phrase& ph = reg.phrases[pi];
        checked++;
        double settle = 0;
        bool clip = false;
        for (const Layer& l : ph.layers) {
            const int mi = reg.FindMotion(l.motion);
            if (mi < 0) continue;
            if (reg.motions[mi].kind == "tracks") settle = std::fmax(settle, (double)reg.motions[mi].durationCounts);
            else clip = true;
        }
        for (float rate : { 1.f, 0.5f }) {
            RunPlan plan; plan.phrase = pi; plan.countRate = rate; plan.plays = 1; plan.safeMotion = -1;
            const double beats = ph.lengthCounts / rate;   // one whole phrase

            // Calm: per active track layer (keyed by motion and region mask), the joint speed between frames
            {
                const double bpm = 130, fps = 240, dt = 1.0 / fps;
                RunPlayer rp;
                rp.Bind(rig, reg, bc);
                rp.Start(plan, 0, 0);
                ActiveLayer layers[kMaxComposeLayers];
                struct Prev { int motion; unsigned mask; MotionDeltas d; };
                std::vector<Prev> prev, cur;
                float maxSpeed = 0;
                std::string where = "-";
                const int frames = (int)std::lround(beats * 60.0 / bpm * fps);
                for (int f = 0; f <= frames; f++) {
                    const double t = f * dt;
                    const int n = rp.Update(bpm / 60.0 * t, t, (float)dt, (float)bpm, 0.f, layers);
                    cur.clear();
                    for (int k = 0; k < n; k++) {
                        const ActiveLayer& L = layers[k];
                        if (L.motion < 0 || reg.motions[L.motion].kind != "tracks") continue;
                        Prev p; p.motion = L.motion; p.mask = L.regionMask;
                        EvaluateTracks(reg.motions[L.motion], L.count, L.span, L.stretch, &p.d);
                        for (const Prev& q : prev) {
                            if (q.motion != p.motion || q.mask != p.mask) continue;
                            for (int j = 0; j < (int)Joint::Count; j++) {
                                if (!p.d.joint[j].hasRot || !q.d.joint[j].hasRot) continue;
                                const float sp = (float)(AngleBetweenDeg(q.d.joint[j].rot, p.d.joint[j].rot) / dt);
                                if (sp > maxSpeed) {
                                    maxSpeed = sp;
                                    where = reg.motions[L.motion].id + " " + JointName((Joint)j);
                                }
                            }
                        }
                        cur.push_back(p);
                    }
                    prev.swap(cur);
                }
                printf("  Calm phrase %-24s rate %.1f  max %.1f deg/s (%s)\n", ph.id.c_str(), rate, maxSpeed, where.c_str());
                if (maxSpeed > 360.f) { printf("  Calm PHRASE FAIL %s\n", ph.id.c_str()); CHECK(false); }
            }

            // V1 at 120 BPM, activities 1.0 and 0.0, the phrase plus one settle cycle. Like SpecV1, V1 covers track
            // motions only: a phrase with a clip layer (hiphop.groove) plays the clip's own footwork and is skipped.
            if (clip) { printf("  V1 phrase %-26s rate %.1f  skipped (clip layer)\n", ph.id.c_str(), rate); continue; }
            for (float act : { 1.f, 0.f }) {
                RunPlayer rp;
                rp.Bind(rig, reg, bc);
                rp.Start(plan, 0, 0);
                const float lead = TrackLeadCounts((float)reg.tuning.smoothingSec, 120.f, rate);
                const FootStats st = MeasureFeetFrom(rig, bc, reg,
                    [&](double c, double t, ActiveLayer* out) { return rp.Update(c, t, 1.f / 60, 120.f, lead, out); },
                    beats, settle / rate, act);
                printf("  V1 phrase %-26s rate %.1f i %s  dist %.4f h  low-foot speed %.4f h/s  lift %.4f h  sink %.4f h\n",
                       ph.id.c_str(), rate, act > 0.5f ? "1.0" : "0.0", st.maxDist, st.maxLowSpeed, st.maxLift, st.maxSink);
                if (st.maxDist > 0.08f || st.maxLowSpeed > 0.15f || st.maxLift > 0.08f || st.maxSink > 0.01f) {
                    printf("  V1 HALF-TIME FAIL %s\n", ph.id.c_str());
                    CHECK(false);
                }
            }
        }
    }
    CHECK(checked >= 3);
}

TEST(TestLibrary_DogHeadNod)
{
    Registry reg;
    CHECK(LoadLibrary(&reg));
    const int ci = reg.FindCharacter("char.dog-head");
    CHECK(ci >= 0);
    if (ci < 0) return;
    RigModel rig = DogRig();
    BoundCharacter bc;
    CompatibilityReport rep = BindCharacter(rig, reg.characters[ci], reg, &bc);
    CHECK(rep.status == "OK");
    const int nod = reg.FindMotion("core.head-nod");
    CHECK(nod >= 0 && bc.motionUsable[nod]);
    const unsigned limbs = RegionBit(Region::LeftArm) | RegionBit(Region::RightArm) | RegionBit(Region::LeftLeg) |
                           RegionBit(Region::RightLeg);
    int limbMotions = 0;
    for (size_t i = 0; i < reg.motions.size(); i++) {
        const Motion& m = reg.motions[i];
        if (m.kind != "tracks" || !(MaskOf(m) & limbs)) continue;
        limbMotions++;
        if (bc.motionUsable[i]) { printf("  dog can do %s\n", m.id.c_str()); CHECK(false); }
    }
    CHECK(limbMotions >= 4);   // knee-bounce, arm-wave, hiphop.bounce, chillout.slow-wave
}

// Review focus 2: Deep House (110-125) and Trance (125-145) overlap House (115-130). In Auto (no lock, seed 1), a steady
// 124 BPM at energy 0.6 for 120 s: after the first 20 s the style changes at most 3 times, and no two style changes
// are less than styleHoldCounts counts apart (counts = beats * the playing run's countRate, as in PL4).
TEST(TestLibrary_AutoStyleStable124)
{
    RigModel rig;   // outlives the engine
    CHECK(LoadShippedRig(&rig));
    if (rig.joints.empty()) return;
    DanceEngine e;
    Diagnostics d;
    CHECK(e.LoadContent((Repo() / "content" / "dance").wstring(), &d));
    CHECK(d.items.empty());
    const CompatibilityReport rep = e.RegisterCharacter(rig, nullptr, "skeleton-30k-slim.glb");
    CHECK(rep.status == "OK");
    Registry reg;   // the same library, for the style list and the tuning
    CHECK(LoadLibrary(&reg));
    CHECK(reg.FindStyle("deephouse.style") >= 0);
    SessionConfig sc;
    sc.styleId = ""; sc.seed = 1; sc.activity = 0.65f;
    e.Start(sc);
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    const double hold = (double)reg.tuning.styleHoldCounts;
    std::string cur;
    double lastChangeBeat = -1;
    int changesAfter20 = 0, changes = 0;
    bool tooClose = false;
    for (int f = 1; f <= 120 * 60; f++) {
        const double t = f / 60.0;
        e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f), dt, &out);
        const EngineStatus s = e.Status();
        if (s.state != DanceState::Normal || !s.styleId[0]) continue;
        if (cur == s.styleId) continue;
        if (!cur.empty()) {
            changes++;
            if (t > 20.0) changesAfter20++;
            const double counts = (e.BeatPosition() - lastChangeBeat) * (double)e.RunInfo().countRate;
            printf("  Auto124: %s -> %s at %.2f s, %.1f counts after the last change\n", cur.c_str(), s.styleId, t,
                   lastChangeBeat >= 0 ? counts : -1.0);
            if (lastChangeBeat >= 0 && counts < hold - 1.0) tooClose = true;
            lastChangeBeat = e.BeatPosition();
        } else {
            printf("  Auto124: first style %s at %.2f s\n", s.styleId, t);
        }
        cur = s.styleId;
    }
    printf("  Auto124: %d style changes, %d after 20 s, last style %s\n", changes, changesAfter20, cur.c_str());
    CHECK(!cur.empty());
    CHECK(changesAfter20 <= 3);
    CHECK(!tooClose);
}

// Review focus 4: the dog-head character (Neck and Head only) binds the whole library, the new styles included, with
// no error; every phrase is usable or reported unusable with a reason (a primary layer's motion reported unusable).
TEST(TestLibrary_DogBindsNewStyles)
{
    Registry reg;
    CHECK(LoadLibrary(&reg));
    CHECK(reg.FindStyle("deephouse.style") >= 0);
    const int ci = reg.FindCharacter("char.dog-head");
    CHECK(ci >= 0);
    if (ci < 0) return;
    RigModel rig = DogRig();
    BoundCharacter bc;
    CompatibilityReport rep = BindCharacter(rig, reg.characters[ci], reg, &bc);
    CHECK(rep.status == "OK");
    CHECK(bc.phraseUsable.size() == reg.phrases.size());
    CHECK(rep.motions.size() == reg.motions.size());
    CHECK(rep.phrasesPerStyle.size() == reg.styles.size());
    if (bc.phraseUsable.size() != reg.phrases.size() || rep.motions.size() != reg.motions.size()) return;
    int usable = 0, unusable = 0;
    for (size_t p = 0; p < reg.phrases.size(); p++) {
        const Phrase& ph = reg.phrases[p];
        if (bc.phraseUsable[p]) { usable++; continue; }
        unusable++;
        std::string reason;
        for (const Layer& l : ph.layers) {
            if (l.role != "primary") continue;
            const int mi = reg.FindMotion(l.motion);
            if (mi < 0) { reason = "missing motion " + l.motion; break; }
            if (!rep.motions[mi].usable) { reason = rep.motions[mi].id + ": " + rep.motions[mi].reason; break; }
        }
        if (reason.empty()) { printf("  dog: phrase %s unusable with no reason\n", ph.id.c_str()); CHECK(false); }
    }
    for (const auto& ps : rep.phrasesPerStyle)
        printf("  dog: %-16s %d usable phrases\n", ps.first.c_str(), (int)ps.second.size());
    printf("  dog: %d phrases usable, %d unusable with a reason\n", usable, unusable);
    // every Deep House phrase moves the legs, so the dog has none of them
    for (const auto& ps : rep.phrasesPerStyle)
        if (ps.first == "deephouse.style" && !ps.second.empty()) { printf("  dog can do Deep House\n"); CHECK(false); }
}
