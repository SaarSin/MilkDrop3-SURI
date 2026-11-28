// test_library.cpp
//
// Phase 17 M3a Task 5: the shipped dance library (content/dance; spec 19, 20 V1 and L1) on the shipped model.
//   * Loads: the library loads with 0 errors and has the M3a size (8 track motions, 6 clips, 3 dance styles + core).
//   * AllUsableOnShippedModel: every motion and phrase is usable on skeleton-30k-slim.glb.
//   * SpecV1: each track motion, 8 counts at 120 BPM through the PoseComposer (shipped tuning), keeps each foot
//     within 0.08 h of neutral horizontally, and a low foot (y within 0.01 h of its minimum) slides at most 0.15 h/s.
//     Project ruling (M3a final review I3, beyond V1's wording): after a one-cycle settle, neither foot lifts above
//     nor sinks below its neutral height by more than 0.01 h, at full intensity and at intensity 0.6 (activity 0).
//     M3b ruling: a motion tagged "step" may lift a foot up to 0.08 h.
//   * Calm: no track motion turns any joint faster than 360 deg/s at 130 BPM, measured on the motion itself
//     (EvaluateTracks deltas at full weight and intensity, before the speed limit and the smoothing).
//   * SpecL1Adjacent: adjacent accents and adjacent same-region primaries are valid layer layouts.
//   * DogHeadNod: the char.dog-head rig (Neck, Head only) can do core.head-nod and no leg or arm motion.
//   * PhrasesV1 (M3b): phrase-level V1 on every track-only phrase, at the in-band tempos of every style whose pool
//     holds it (each count rate, the band's min and max), 120 BPM for a phrase in no dance pool; the step lift limit
//     (0.08 h) only for a phrase with a step motion.
//   * PhrasesCalm (M3b, review focus 3 included): Calm on every pooled phrase at each count rate, at the band's max.
//   * PhrasesComposedSwitchSpeed (layer blend): the composed pose (before the speed limit and the smoothing) of every
//     pooled track-only phrase during a layer switch, two plays, at the band's max, against 360 deg/s (reported only).
//   * AutoStyleStable124 (M3b review focus 2): Auto at a steady 124 BPM does not flip between the overlapping styles;
//     a tempo ramp makes it switch, and every switch keeps the styleHoldCounts spacing.
//   * DogBindsNewStyles (M3b review focus 4): the dog binds the whole library; an unusable phrase has a reason.

#include "../mini_test.h"
#include "dance/bind.h"
#include "dance/compose.h"
#include "dance/content_json.h"
#include "dance/engine.h"
#include "dance/motion.h"
#include "dance/runs.h"
#include "figure/figure_model.h"
#include "test_music.h"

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

// spike (Rokoko): recorded dances (tag "mocap") travel on the floor and move at the dancer's own speed - the user
// chose them as recorded (2026-11-22), so the in-place (V1) and calm-speed rules do not apply to them
bool IsMocapPhrase(const Registry& reg, const Phrase& ph)
{
    for (const Layer& l : ph.layers) {
        const int mi = reg.FindMotion(l.motion);
        if (mi >= 0 && HasTag(reg.motions[mi], "mocap")) return true;
    }
    return false;
}

// a phrase with a captured-step layer (tag "captured"): outside the dance-in-place phrase rules (TestLibrary_CapturedSane)
bool HasCapturedLayer(const Registry& reg, const Phrase& ph)
{
    for (const Layer& l : ph.layers) {
        const int mi = reg.FindMotion(l.motion);
        if (mi >= 0 && HasTag(reg.motions[mi], "captured")) return true;
    }
    return false;
}

// fills the layers of one frame (beat = music beats elapsed, t = seconds elapsed) and returns how many
typedef std::function<int(double beat, double t, ActiveLayer* out)> LayerSource;

// The V1 foot measurement over `beats` music beats at `bpm` and 60 fps, plus `settleBeats` more. Distance and low-foot
// speed: the first `beats` beats (unfiltered start included). Lift and sink: after the settle (what is seen).
FootStats MeasureFeetFrom(const RigModel& rig, const BoundCharacter& bc, const Registry& reg, const LayerSource& src,
                          double beats, double settleBeats, float activity, double bpm)
{
    FootStats st;
    const int n = (int)rig.joints.size();
    const float H = rig.height;
    const int feet[2] = { bc.modelJoint[(int)Joint::LeftFoot], bc.modelJoint[(int)Joint::RightFoot] };
    if (feet[0] < 0 || feet[1] < 0) return st;
    std::vector<Mat4> gN(n, Mat4Identity()), g(n, Mat4Identity());
    ComputeGlobals(rig, bc.order, bc.neutral, &gN);

    const double fps = 60, dt = 1.0 / fps;
    const int frames = (int)std::lround(beats * 60.0 / bpm * fps);
    const int settle = (int)std::lround(settleBeats * 60.0 / bpm * fps);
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
                const float sp = (float)(std::hypot(p.x - q.x, p.z - q.z) / H / dt);
                st.maxLowSpeed = std::fmax(st.maxLowSpeed, sp);
            }
        }
    }
    return st;
}

// the same for fixed layers at 120 BPM: each layer's count is the beats elapsed (count rate 1)
FootStats MeasureFeet(const RigModel& rig, const BoundCharacter& bc, const Registry& reg, const ActiveLayer* layers,
                      int count, double beats, double settleBeats, float activity)
{
    return MeasureFeetFrom(rig, bc, reg,
        [&](double beat, double, ActiveLayer* out) {
            for (int i = 0; i < count; i++) { out[i] = layers[i]; out[i].count = beat; }
            return count;
        }, beats, settleBeats, activity, 120.0);
}

// One tempo a pooled phrase plays at: a dance style whose pool holds it, one of the style's count rates, and a count
// tempo at an edge of the style's band. Per spec 10.2 the planner picks rate r when bpmS * r fits the band, so the
// music runs at countBpm / r and the counts at countBpm / 60 per second.
struct PhraseTempo { std::string style; float rate; float countBpm; };

// The tempos of a phrase: every dance style (not the core fallback, whose 40-220 band is a catch-all) whose pool
// holds it, each of its count rates (1 when it has none), at the band's min and max (only the max when maxOnly).
// Empty for a phrase in no dance pool.
std::vector<PhraseTempo> PoolTempos(const Registry& reg, const std::string& phrase, bool maxOnly)
{
    std::vector<PhraseTempo> out;
    for (const Style& s : reg.styles) {
        if (s.role == "core") continue;
        bool inPool = false;
        for (const auto& e : s.phrasePool) if (e.phrase == phrase) inPool = true;
        if (!inPool) continue;
        const std::vector<float> rates = s.countRates.empty() ? std::vector<float>{ 1.f } : s.countRates;
        for (float r : rates) {
            if (!maxOnly) out.push_back({ s.id, r, s.bpmMin });
            out.push_back({ s.id, r, s.bpmMax });
        }
    }
    return out;
}

// One Auto run (no lock, seed 1, energy 0.6) of `seconds` seconds at the tempo bpmAt(t). Counts the style changes and
// checks their spacing: the counts in a style are summed as the engine sums them (each Normal frame adds its beat
// advance times the count rate of the run that played it), and every change made with no other state in between
// must come at least styleHoldCounts counts after the previous one.
struct AutoStyleStats { int changes = 0, changesAfter20 = 0, spaced = 0; bool tooClose = false; std::string last; };

AutoStyleStats RunAutoStyle(const char* label, const std::function<float(double)>& bpmAt, int seconds)
{
    AutoStyleStats r;
    RigModel rig;   // outlives the engine
    CHECK(LoadShippedRig(&rig));
    if (rig.joints.empty()) return r;
    DanceEngine e;
    Diagnostics d;
    CHECK(e.LoadContent((Repo() / "content" / "dance").wstring(), &d));
    CHECK(d.items.empty());
    const CompatibilityReport rep = e.RegisterCharacter(rig, nullptr, "skeleton-30k-slim.glb");
    CHECK(rep.status == "OK");
    Registry reg;   // the same library, for the tuning
    CHECK(LoadLibrary(&reg));
    SessionConfig sc;
    sc.styleId = ""; sc.seed = 1; sc.activity = 0.65f;
    e.Start(sc);
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    const double hold = (double)reg.tuning.styleHoldCounts;
    double counts = 0;
    bool wasNormal = false, clean = false;   // clean: Normal on every frame since the last change
    for (int f = 1; f <= seconds * 60; f++) {
        const double t = f / 60.0;
        const double beat0 = e.BeatPosition();
        const double rate0 = (double)e.RunInfo().countRate;
        e.Update(mu.Step(dt, bpmAt(t), 0.9f, 0.6f), dt, &out);
        const EngineStatus s = e.Status();
        const bool normal = s.state == DanceState::Normal && s.styleId[0];
        if (!normal) { wasNormal = false; clean = false; continue; }
        if (wasNormal) counts += (e.BeatPosition() - beat0) * rate0;
        wasNormal = true;
        if (r.last == s.styleId) continue;
        if (!r.last.empty()) {
            r.changes++;
            if (t > 20.0) r.changesAfter20++;
            printf("  %s: %s -> %s at %.2f s (%.1f BPM), %.2f counts in the style%s\n", label, r.last.c_str(),
                   s.styleId, t, bpmAt(t), counts, clean ? "" : " (not checked: another state in between)");
            if (clean) {
                r.spaced++;
                if (counts < hold - 1e-3) r.tooClose = true;
            }
        } else {
            printf("  %s: first style %s at %.2f s\n", label, s.styleId, t);
        }
        r.last = s.styleId;
        counts = 0;
        clean = true;
    }
    printf("  %s: %d style changes, %d after 20 s, %d spacing-checked, last style %s\n", label, r.changes,
           r.changesAfter20, r.spaced, r.last.c_str());
    return r;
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
    const char* phrases[] = { "core.idle", "core.warmup", "core.peak", "trance.pulse-eight",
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
        if (HasTag(m, "mocap")) continue;   // recorded dances: see IsMocapPhrase
        if (HasTag(m, "captured")) continue;   // captured: TestLibrary_CapturedSane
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

// V1 on whole track-only phrases, composed as the engine does (RunPlayer: accents, windows, weights, region masks,
// the track lead). The phrase length plus one settle cycle, activities 1.0 and 0.0. A phrase in a dance pool is
// measured at its in-band tempos (PoolTempos: each style, each count rate, the band's min and max); a phrase in no
// dance pool at 120 BPM, rate 1. The lift limit is 0.08 h only for a phrase with a step motion, else 0.01 h (the
// SpecV1 ruling). A phrase with a clip layer plays the clip's own footwork and is outside V1, as in SpecV1.
// Captured steps (tag "captured": real dance motion captured from video, tools/dance-lab/video_to_content.py) are
// outside the library's dance-in-place rules (V1 distance, lift and slide; Calm 360 deg/s): a hurdle lifts the knee
// 0.18 h, happy feet pivots on the ball, a spin turns faster than 360 deg/s. What they must keep: finite poses and
// feet that never go through the floor.
TEST(TestLibrary_CapturedSane)
{
    Registry reg;
    RigModel rig;
    CHECK(LoadLibrary(&reg));
    CHECK(LoadShippedRig(&rig));
    if (rig.joints.empty()) return;
    DescriptorChoice ch = ChooseDescriptor(rig, "skeleton-30k-slim.glb", nullptr, reg);
    BoundCharacter bc;
    BindCharacter(rig, ch.desc, reg, &bc);
    // the feet: ankles and toes (toes are not canonical joints: found by name)
    std::vector<int> pts;
    for (const char* nm : { "LeftFoot", "RightFoot", "LeftToeBase", "RightToeBase", "LeftToe_End", "RightToe_End" })
        for (int j = 0; j < (int)rig.joints.size(); j++) {
            const std::string& n = rig.joints[j].name;
            if (n.size() >= strlen(nm) && n.compare(n.size() - strlen(nm), std::string::npos, nm) == 0) { pts.push_back(j); break; }
        }
    CHECK(pts.size() == 6);
    if (pts.size() != 6) return;
    const int n = (int)rig.joints.size();
    const float H = rig.height;
    std::vector<Mat4> gN(n, Mat4Identity()), g(n, Mat4Identity());
    ComputeGlobals(rig, bc.order, bc.neutral, &gN);
    float floorY = 1e30f;                                 // the neutral pose's lowest foot point
    for (int j : pts) floorY = std::fmin(floorY, gN[j].m[13]);
    // heels: the rig has no heel bone; a point directly below each ankle at its foot's lowest neutral point, riding on
    // the foot (standing on the heel with the toes up, the ankle is ~5 cm above the floor while the heel touches it)
    Vec3 heelLocal[2];
    for (int s2 = 0; s2 < 2; s2++) {
        const Mat4& A = gN[pts[s2]];
        const float footFloor = std::fmin(A.m[13], std::fmin(gN[pts[2 + s2]].m[13], gN[pts[4 + s2]].m[13]));
        const float d[3] = { 0.f, footFloor - A.m[13], 0.f };
        float inv[9];
        CHECK(Mat3Inverse(A, inv));
        heelLocal[s2] = Vec3{ inv[0] * d[0] + inv[1] * d[1] + inv[2] * d[2], inv[3] * d[0] + inv[4] * d[1] + inv[5] * d[2],
                              inv[6] * d[0] + inv[7] * d[1] + inv[8] * d[2] };
    }
    int checked = 0;
    for (int mi = 0; mi < (int)reg.motions.size(); mi++) {
        const Motion& m = reg.motions[mi];
        if (m.kind != "tracks" || !HasTag(m, "captured")) continue;
        checked++;
        // every frame of the step (count 0 .. durationCounts at 120 BPM, 60 fps), not the held end pose
        PoseComposer pc;
        pc.Bind(rig, bc, reg.tuning);
        pc.ResetFilter();
        ActiveLayer L;
        L.motion = mi; L.accent = false; L.weight = 1.f; L.regionMask = MaskOf(m); L.clip = nullptr;
        L.span = m.durationCounts; L.stretch = false; L.count = 0;
        const double fps = 60, dt = 1.0 / fps, bpm = 120;
        const int frames = (int)std::lround(m.durationCounts * 60.0 / bpm * fps);
        float sink = 0, lowest = 1e30f;
        bool finite = true;
        Pose out;
        for (int f = 0; f <= frames; f++) {
            L.count = bpm / 60.0 * f * dt;
            pc.Compose(reg, &L, 1, 1.f, 1.f, (float)dt, &out);
            ComputeGlobals(rig, bc.order, out, &g);
            float low = 1e30f;
            for (int j : pts) {
                const float y = g[j].m[13];
                if (!std::isfinite(y)) finite = false;
                low = std::fmin(low, y);
            }
            for (int s2 = 0; s2 < 2; s2++) {
                const float y = Mat4TransformPoint(g[pts[s2]], heelLocal[s2]).y;
                if (!std::isfinite(y)) finite = false;
                low = std::fmin(low, y);
            }
            sink = std::fmax(sink, (floorY - low) / H);
            lowest = std::fmin(lowest, low);
        }
        const float ground = (lowest - floorY) / H;       // the step's lowest point vs the floor: 0 = it touches it
        printf("  Captured %-22s sink %.4f h  lowest point %+.4f h\n", m.id.c_str(), sink, ground);
        if (!finite || sink > 0.01f) { printf("  Captured SINK FAIL %s\n", m.id.c_str()); CHECK(false); }
        if (ground > 0.01f) { printf("  Captured FLOAT FAIL %s (never touches the floor)\n", m.id.c_str()); CHECK(false); }
    }
    // the shipped library has no captured steps (user 2026-11-27: the Video House steps, captured from a tutorial video
    // with no licence, stay on suri/p17-video-house); the rule stays for captured content added later
    printf("  captured steps checked: %d\n", checked);
}

TEST(TestLibrary_PhrasesV1)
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
    std::vector<std::string> stepChecked;
    for (int pi = 0; pi < (int)reg.phrases.size(); pi++) {
        const Phrase& ph = reg.phrases[pi];
        if (IsMocapPhrase(reg, ph)) continue;
        if (HasCapturedLayer(reg, ph)) { printf("  V1 phrase %-28s skipped (captured)\n", ph.id.c_str()); continue; }
        bool step = false, clip = false;
        double settle = 0;
        for (const Layer& l : ph.layers) {
            const int mi = reg.FindMotion(l.motion);
            if (mi < 0) continue;
            const Motion& m = reg.motions[mi];
            if (HasTag(m, "step")) step = true;
            if (m.kind == "tracks") settle = std::fmax(settle, (double)m.durationCounts);
            else clip = true;
        }
        if (clip) { printf("  V1 phrase %-28s skipped (clip layer)\n", ph.id.c_str()); continue; }
        checked++;
        if (step) stepChecked.push_back(ph.id);
        const float liftLimit = step ? 0.08f : 0.01f;
        std::vector<PhraseTempo> tempos = PoolTempos(reg, ph.id, false);
        if (tempos.empty()) tempos.push_back({ "no pool", 1.f, 120.f });
        for (const PhraseTempo& tp : tempos) {
            // two plays (final review I2), so the switch at the loop point (the wrap blend) is measured too; past the
            // run end the player keeps wrapping as the engine's outgoing run does (SetFadingOut)
            RunPlan plan; plan.phrase = pi; plan.countRate = tp.rate; plan.plays = 2; plan.safeMotion = -1;
            const float bpm = tp.countBpm / tp.rate;              // the music tempo
            const double beats = 2.0 * ph.lengthCounts / tp.rate;  // two whole phrases
            const float lead = TrackLeadCounts((float)reg.tuning.smoothingSec, bpm, tp.rate);
            for (float act : { 1.f, 0.f }) {
                RunPlayer rp;
                rp.Bind(rig, reg, bc);
                rp.Start(plan, 0, 0);
                const FootStats st = MeasureFeetFrom(rig, bc, reg,
                    [&](double beat, double t, ActiveLayer* out) {
                        if (rp.AtEnd(beat, t)) rp.SetFadingOut();
                        return rp.Update(beat, t, 1.f / 60, bpm, lead, out);
                    },
                    beats, settle / tp.rate, act, bpm);
                printf("  V1 phrase %-28s %-15s rate %.1f %5.1f BPM i %s  dist %.4f h  low-foot speed %.4f h/s  "
                       "lift %.4f h  sink %.4f h\n", ph.id.c_str(), tp.style.c_str(), tp.rate, bpm,
                       act > 0.5f ? "1.0" : "0.0", st.maxDist, st.maxLowSpeed, st.maxLift, st.maxSink);
                if (st.maxDist > 0.08f || st.maxLowSpeed > 0.15f || st.maxLift > liftLimit || st.maxSink > 0.01f) {
                    printf("  V1 PHRASE FAIL %s %s rate %.1f %.1f BPM\n", ph.id.c_str(), tp.style.c_str(), tp.rate, bpm);
                    CHECK(false);
                }
            }
        }
    }
    // every shipped stepping phrase is measured (a renamed step tag or a lost step layer drops coverage loudly)
    const char* stepping[] = { "core.step-and-roll", "trance.reach-and-pulse", "house.shuffle-eight",
                               "house.step-and-jack", "hiphop.roll-and-step", "deephouse.groove-eight",
                               "deephouse.roll-and-two-step", "deephouse.smooth-sway" };
    for (const char* id : stepping) {
        if (std::find(stepChecked.begin(), stepChecked.end(), id) == stepChecked.end()) {
            printf("  V1 phrase %s not measured as a stepping phrase\n", id);
            CHECK(false);
        }
    }
    CHECK(checked >= 18);   // 19 before core.free-run left the library
}

TEST(TestLibrary_Calm)
{
    Registry reg;
    CHECK(LoadLibrary(&reg));
    const double bpm = 130, fps = 240, dt = 1.0 / fps;
    int checked = 0;
    for (const Motion& m : reg.motions) {
        if (m.kind != "tracks") continue;
        if (HasTag(m, "mocap")) continue;   // recorded dances: see IsMocapPhrase
        if (HasTag(m, "captured")) continue;   // captured: TestLibrary_CapturedSane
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

// Calm on whole pooled phrases (review focus 3 among them: Hip-Hop at count rate 0.5 as well as 1). Every phrase of
// every dance style's pool, played by the RunPlayer at each of the style's count rates at the band's max count tempo
// (the fastest in-band play): each active track layer's own rotation speed (full weight and intensity, measured on
// the layer's motion as TestLibrary_Calm does) stays at or below 360 deg/s. Clip layers are outside Calm.
TEST(TestLibrary_PhrasesCalm)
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
    bool hipHopHalf = false;
    for (int pi = 0; pi < (int)reg.phrases.size(); pi++) {
        const Phrase& ph = reg.phrases[pi];
        if (IsMocapPhrase(reg, ph)) continue;
        if (HasCapturedLayer(reg, ph)) continue;   // captured: TestLibrary_CapturedSane
        const std::vector<PhraseTempo> tempos = PoolTempos(reg, ph.id, true);
        if (!tempos.empty()) checked++;
        for (const PhraseTempo& tp : tempos) {
            if (tp.style == "hiphop.style" && tp.rate == 0.5f) hipHopHalf = true;
            RunPlan plan; plan.phrase = pi; plan.countRate = tp.rate; plan.plays = 1; plan.safeMotion = -1;
            const double bpm = tp.countBpm / tp.rate, fps = 240, dt = 1.0 / fps;
            const double beats = ph.lengthCounts / tp.rate;   // one whole phrase
            RunPlayer rp;
            rp.Bind(rig, reg, bc);
            rp.Start(plan, 0, 0);
            ActiveLayer layers[kMaxComposeLayers];
            // per active track layer (keyed by motion and region mask), the joint speed between frames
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
            printf("  Calm phrase %-28s %-15s rate %.1f %5.1f BPM  max %.1f deg/s (%s)\n", ph.id.c_str(),
                   tp.style.c_str(), tp.rate, bpm, maxSpeed, where.c_str());
            if (maxSpeed > 360.f) {
                printf("  Calm PHRASE FAIL %s %s rate %.1f\n", ph.id.c_str(), tp.style.c_str(), tp.rate);
                CHECK(false);
            }
        }
    }
    CHECK(hipHopHalf);
    CHECK(checked >= 20);
}

// Calm at the layer switches (layer blend, spec 7.5): every track-only phrase of every dance style's pool, played by
// the RunPlayer for two plays (so the wrap from the last window into the first one blends too) at each of the style's
// count rates at the band's max count tempo. The composed pose (PoseComposer::ComposeLayers, before the speed limit
// and the smoothing; activity 1, intensity factor 1): the fastest model joint turn on the frames of a switch, against
// Calm's 360 deg/s (some layer is outgoing or ramping in, or was on the frame before). The speed over the whole phrase is printed
// for reference only. A phrase with a clip layer is outside Calm, as in PhrasesCalm. For now the switch speed is
// printed and counted, not asserted (see the note at the end).
TEST(TestLibrary_PhrasesComposedSwitchSpeed)
{
    Registry reg;
    RigModel rig;
    CHECK(LoadLibrary(&reg));
    CHECK(LoadShippedRig(&rig));
    if (rig.joints.empty()) return;
    DescriptorChoice ch = ChooseDescriptor(rig, "skeleton-30k-slim.glb", nullptr, reg);
    BoundCharacter bc;
    BindCharacter(rig, ch.desc, reg, &bc);
    const int n = (int)rig.joints.size();
    int checked = 0, switched = 0, over = 0;
    for (int pi = 0; pi < (int)reg.phrases.size(); pi++) {
        const Phrase& ph = reg.phrases[pi];
        bool clip = false;
        for (const Layer& l : ph.layers) {
            const int mi = reg.FindMotion(l.motion);
            if (mi >= 0 && reg.motions[mi].kind != "tracks") clip = true;
        }
        const std::vector<PhraseTempo> tempos = PoolTempos(reg, ph.id, true);
        if (clip || tempos.empty()) continue;
        checked++;
        for (const PhraseTempo& tp : tempos) {
            RunPlan plan; plan.phrase = pi; plan.countRate = tp.rate; plan.plays = 2; plan.safeMotion = -1;
            const double bpm = tp.countBpm / tp.rate, fps = 240, dt = 1.0 / fps;
            const double beats = 2.0 * ph.lengthCounts / tp.rate;   // two whole phrases
            RunPlayer rp;
            rp.Bind(rig, reg, bc);
            rp.Start(plan, 0, 0);
            PoseComposer pc;
            pc.Bind(rig, bc, reg.tuning);
            ActiveLayer layers[kMaxComposeLayers];
            Pose prev, cur;
            prev.local.resize(n);
            cur.local.resize(n);
            float maxSwitch = 0, maxAll = 0;
            std::string whereSwitch = "-", whereAll = "-";
            bool prevBlend = false;
            int blendFrames = 0;
            // two phrases and one count past the run end, where the player keeps wrapping as the engine's outgoing
            // run does (SetFadingOut, final review I1), so the switch at the loop point is measured at both wraps
            const int frames = (int)std::lround((beats + 1.0 / tp.rate) * 60.0 / bpm * fps);
            for (int f = 0; f <= frames; f++) {
                const double t = f * dt;
                if (rp.AtEnd(bpm / 60.0 * t, t)) rp.SetFadingOut();
                const int cnt = rp.Update(bpm / 60.0 * t, t, (float)dt, (float)bpm, 0.f, layers);
                bool blend = false;
                for (int k = 0; k < cnt; k++) if (layers[k].outgoing || layers[k].ramp < 1.f) blend = true;
                if (blend) blendFrames++;
                pc.ComposeLayers(reg, layers, cnt, 1.f, 1.f, &cur);
                if (f > 0) {
                    for (int j = 0; j < n; j++) {
                        const float sp = (float)(AngleBetweenDeg(prev.local[j].r, cur.local[j].r) / dt);
                        if (sp <= maxAll && (!(blend || prevBlend) || sp <= maxSwitch)) continue;
                        char at[64];
                        snprintf(at, sizeof at, " @%.2f play %d", rp.CountInPhrase(bpm / 60.0 * t),
                                 (int)(rp.RunCount(bpm / 60.0 * t) / ph.lengthCounts));
                        if (sp > maxAll) { maxAll = sp; whereAll = rig.joints[j].name + at; }
                        if ((blend || prevBlend) && sp > maxSwitch) { maxSwitch = sp; whereSwitch = rig.joints[j].name + at; }
                    }
                }
                prevBlend = blend;
                prev.local.swap(cur.local);
            }
            if (blendFrames) switched++;
            printf("  Composed %-28s %-15s rate %.1f %5.1f BPM  switch max %.1f deg/s (%s)  whole max %.1f deg/s (%s)  "
                   "%d blend frames\n", ph.id.c_str(), tp.style.c_str(), tp.rate, bpm, maxSwitch, whereSwitch.c_str(),
                   maxAll, whereAll.c_str(), blendFrames);
            if (maxSwitch > 360.f) {
                over++;
                printf("  Composed SWITCH OVER 360 %s %s rate %.1f\n", ph.id.c_str(), tp.style.c_str(), tp.rate);
            }
        }
    }
    // Reported, not asserted (layer blend Task 2): the Trance phrases go over 360 deg/s at 145 BPM (see the task
    // report); the limit is not loosened, and the ruling is pending. Make this a CHECK once they are under it.
    printf("  Composed: %d phrase tempos over 360 deg/s during a switch\n", over);
    CHECK(checked >= 15);
    CHECK(switched >= 10);   // the blend is really exercised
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
// 124 BPM at energy 0.6 for 120 s: after the first 20 s the style never changes (the run is deterministic, so any
// change is a regression). A second run ramps the tempo across the bands so that the style does change, and every
// change is at least styleHoldCounts counts after the previous one (the spacing check is then not vacuous).
TEST(TestLibrary_AutoStyleStable124)
{
    Registry reg;
    CHECK(LoadLibrary(&reg));
    CHECK(reg.FindStyle("deephouse.style") >= 0);
    const AutoStyleStats steady = RunAutoStyle("Auto124", [](double) { return 124.f; }, 120);
    CHECK(!steady.last.empty());
    CHECK(steady.changesAfter20 == 0);
    CHECK(!steady.tooClose);
    // 124 BPM for 20 s, then 1 BPM/s up to 145 (Trance), 20 s there, then 2 BPM/s down to 90 (Hip-Hop)
    const AutoStyleStats ramp = RunAutoStyle("AutoRamp", [](double t) {
        if (t <= 20.0) return 124.f;
        if (t <= 41.0) return (float)(124.0 + (t - 20.0));
        if (t <= 61.0) return 145.f;
        return (float)std::fmax(90.0, 145.0 - 2.0 * (t - 61.0));
    }, 150);
    CHECK(ramp.spaced >= 2);
    CHECK(!ramp.tooClose);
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
