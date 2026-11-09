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
//   * DogHeadNod: the char.dog-head rig (Neck, Head only) can do core.head-nod and no leg or arm motion.

#include "../mini_test.h"
#include "dance/bind.h"
#include "dance/compose.h"
#include "dance/content_json.h"
#include "dance/motion.h"
#include "figure/figure_model.h"

#include <cmath>
#include <filesystem>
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

// V1 measurement for one track motion: max horizontal distance from neutral and max low-foot speed, both in h
struct FootStats { float maxDist = 0, maxLowSpeed = 0, maxSink = 0, maxLift = 0; };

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
                              "core.two-step", "core.shoulder-roll", "core.head-isolation", "core.arm-lift" };
    for (const char* id : motions) { if (reg.FindMotion(id) < 0) { printf("  missing motion %s\n", id); CHECK(false); } }
    const char* styles[] = { "core.style", "house.style", "hiphop.style", "chillout.style" };
    for (const char* id : styles) { if (reg.FindStyle(id) < 0) { printf("  missing style %s\n", id); CHECK(false); } }
    const char* phrases[] = { "core.idle", "core.warmup", "core.peak", "core.free-run" };
    for (const char* id : phrases) { if (reg.FindPhrase(id) < 0) { printf("  missing phrase %s\n", id); CHECK(false); } }
    int hh = reg.FindStyle("hiphop.style");
    CHECK(hh >= 0 && reg.styles[hh].countRates.size() == 2 && reg.styles[hh].countRates[0] == 1.f &&
          reg.styles[hh].countRates[1] == 0.5f);

    // shipped phrases: one main move plus at most one subtle accent, or two primaries on disjoint regions
    for (const Phrase& p : reg.phrases) {
        int prim = 0, acc = 0;
        for (const Layer& l : p.layers) (l.role == "primary" ? prim : acc)++;
        if (prim < 1 || prim > 2 || acc > 1 || (prim == 2 && acc > 0)) {
            printf("  phrase %s: %d primaries, %d accents\n", p.id.c_str(), prim, acc);
            CHECK(false);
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
    const int n = (int)rig.joints.size();
    const float H = rig.height;
    const int feet[2] = { bc.modelJoint[(int)Joint::LeftFoot], bc.modelJoint[(int)Joint::RightFoot] };
    CHECK(feet[0] >= 0 && feet[1] >= 0);
    if (feet[0] < 0 || feet[1] < 0) return;
    std::vector<Mat4> gN(n, Mat4Identity()), g(n, Mat4Identity());
    ComputeGlobals(rig, bc.order, bc.neutral, &gN);

    const double bpm = 120, fps = 60, dt = 1.0 / fps;
    const int frames = (int)std::lround(8 * 60.0 / bpm * fps);   // 8 counts
    int checked = 0;
    const float acts[2] = { 1.f, 0.f };   // intensity max (1.0) and min (0.6 for every shipped track motion)
    for (int mi = 0; mi < (int)reg.motions.size(); mi++) {
        const Motion& m = reg.motions[mi];
        if (m.kind != "tracks") continue;
        checked++;
        const int settle = (int)std::lround(m.durationCounts * 60.0 / bpm * fps);   // one motion cycle
        for (float act : acts) {
            PoseComposer pc;
            pc.Bind(rig, bc, reg.tuning);
            pc.ResetFilter();
            ActiveLayer L;
            L.motion = mi; L.accent = false; L.weight = 1.f; L.regionMask = MaskOf(m); L.clip = nullptr;
            L.span = 8.f; L.stretch = false;
            std::vector<Vec3> pos[2];
            Pose out;
            for (int f = 0; f <= frames + settle; f++) {
                L.count = bpm / 60.0 * (f * dt);
                pc.Compose(reg, &L, 1, act, 1.f, (float)dt, &out);
                ComputeGlobals(rig, bc.order, out, &g);
                for (int s = 0; s < 2; s++) pos[s].push_back(Vec3{ g[feet[s]].m[12], g[feet[s]].m[13], g[feet[s]].m[14] });
            }
            FootStats st;
            for (int s = 0; s < 2; s++) {
                const float nx = gN[feet[s]].m[12], nz = gN[feet[s]].m[14], ny = gN[feet[s]].m[13];
                float ymin = pos[s][0].y;
                for (size_t f = 0; f <= (size_t)frames; f++) ymin = std::fmin(ymin, pos[s][f].y);
                for (size_t f = 0; f < pos[s].size(); f++) {
                    const Vec3& p = pos[s][f];
                    if ((int)f >= settle) {   // lift and sink: after the settle cycle (what is seen)
                        st.maxSink = std::fmax(st.maxSink, (ny - p.y) / H);
                        st.maxLift = std::fmax(st.maxLift, (p.y - ny) / H);
                    }
                    if (f > (size_t)frames) continue;   // V1: the first 8 counts, unfiltered start included
                    const float dist = std::hypot(p.x - nx, p.z - nz) / H;
                    st.maxDist = std::fmax(st.maxDist, dist);
                    if (f > 0 && p.y <= ymin + 0.01f * H) {
                        const Vec3& q = pos[s][f - 1];
                        const float sp = (float)(std::hypot(p.x - q.x, p.z - q.z) / H / dt);
                        st.maxLowSpeed = std::fmax(st.maxLowSpeed, sp);
                    }
                }
            }
            printf("  V1 %-20s i %s  dist %.4f h  low-foot speed %.4f h/s  lift %.4f h  sink %.4f h\n", m.id.c_str(),
                   act > 0.5f ? "1.0" : "min", st.maxDist, st.maxLowSpeed, st.maxLift, st.maxSink);
            if (st.maxDist > 0.08f || st.maxLowSpeed > 0.15f) { printf("  V1 FAIL %s\n", m.id.c_str()); CHECK(false); }
            if (st.maxLift > 0.01f || st.maxSink > 0.01f) { printf("  V1 FEET FAIL %s\n", m.id.c_str()); CHECK(false); }
        }
    }
    CHECK(checked >= 8);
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
