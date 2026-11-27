// test_planner.cpp
//
// Phase 17 M4 Task 5: the deterministic planner (spec 8.3, 10, 13.2; tests PL1, PL3, PL4, E2, Review Focus 3 and 4).

#include "../mini_test.h"
#include "dance/bind.h"
#include "dance/content_json.h"
#include "dance/planner.h"
#include "figure/figure_model.h"

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "alloc_count.h"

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

RigJoint MakeJoint(const char* name, int parent, Vec3 t)
{
    RigJoint j;
    j.name = name; j.parent = parent; j.restT = t; j.restR = QuatIdentity(); j.restS = { 1, 1, 1 };
    return j;
}

// the dog of test R3: an unmapped root, then the dog's neck and head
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

Phrase MakePhrase(const char* id, float intensity, float energyTarget, float energyWidth, int repMin, int repMax)
{
    Phrase p;
    p.id = id; p.lengthCounts = 8; p.intensity = intensity; p.energyTarget = energyTarget; p.energyWidth = energyWidth;
    p.repeatMin = repMin; p.repeatMax = repMax; p.crossfadeCounts = 2;
    return p;
}

Style MakeStyle(const char* id, const char* fallback, std::vector<PoolEntry> pool)
{
    Style s;
    s.id = id; s.name = id; s.fallbackStyle = fallback; s.bpmMin = 100; s.bpmMax = 140;
    s.phrasePool = pool;
    return s;
}

Motion MakeMotion(const char* id, std::vector<std::string> fallback)
{
    Motion m;
    m.id = id; m.kind = "tracks"; m.fallback = fallback;
    return m;
}

// a registry of three equal phrases in one style "a" (phrases p0..p2)
void ThreeEqual(Registry* reg, BoundCharacter* bc)
{
    for (const char* id : { "p0", "p1", "p2" }) reg->phrases.push_back(MakePhrase(id, 0.5f, 0.5f, 1.0f, 1, 1));
    reg->styles.push_back(MakeStyle("a", "", { { "p0", 1 }, { "p1", 1 }, { "p2", 1 } }));
    bc->phraseUsable.assign(3, true);
}

bool Near(float a, float b, float tol = 1e-6f) { return std::fabs(a - b) <= tol; }

}  // namespace

TEST(TestPlanner_RunPlays)
{
    Phrase p = MakePhrase("r", 0.5f, 0.5f, 1.0f, 2, 4);
    CHECK(RunPlays(p, 0.0f) == 4);
    CHECK(RunPlays(p, 1.0f) == 2);
    CHECK(RunPlays(p, 0.5f) == 3);
    CHECK(RunPlays(p, -3.0f) == 4);   // clamped
    CHECK(RunPlays(p, 7.0f) == 2);
    Phrase q = MakePhrase("q", 0.5f, 0.5f, 1.0f, 1, 2);
    CHECK(RunPlays(q, 0.5f) == 2);    // 1 + round(0.5) = 2: half rounds away from zero
}

TEST(TestPlanner_PL1_Formulas)
{
    CHECK(Near(Fit(135, 115, 130), std::exp(-0.25f)));
    CHECK(Fit(120, 115, 130) == 1.0f);

    Registry reg;
    CHECK(LoadLibrary(&reg));
    const int hh = reg.FindStyle("hiphop.style");
    CHECK(hh >= 0);
    if (hh < 0) return;
    BpmFit f = PhraseBpmFit(reg.styles[hh], 180);
    CHECK(Near(f.countRate, 0.5f));
    CHECK(Near(f.value, 0.8f));
    BpmFit f2 = PhraseBpmFit(reg.styles[hh], 90);
    CHECK(Near(f2.countRate, 1.0f));
    CHECK(Near(f2.value, 1.0f));

    CHECK(Near(EnergyFit(0.9f, 0.6f, 0.5f), std::exp(-0.36f)));
    CHECK(Near(ActivityFit(0.6f, 0.65f), 0.96f));
    CHECK(Near(ActivityFit(0, 1), 0.2f));

    RunHistory h;
    CHECK(h.Novelty(5) == 1.0f);
    h.Push(5);
    CHECK(Near(h.Novelty(5), 0.3f));
    h.Push(6);
    CHECK(Near(h.Novelty(5), 0.3f));
    h.Push(7);
    CHECK(Near(h.Novelty(5), 0.6f));    // third most recent
    CHECK(Near(h.Novelty(7), 0.3f));
    for (int i = 10; i < 15; i++) h.Push(i);
    CHECK(Near(h.Novelty(5), 0.6f));    // run 8
    h.Push(20);
    CHECK(h.Novelty(5) == 1.0f);        // run 9: out of the ring
    h.Clear();
    CHECK(h.Novelty(20) == 1.0f);

    Phrase p = MakePhrase("s", 0.6f, 0.6f, 0.5f, 1, 1);
    // 4 * 0.8 * exp(-0.36) * 0.96 * 0.6, written out by hand
    CHECK(Near(PhraseScore(p, 4.0f, 0.8f, 0.9f, 0.65f, 0.6f), 1.285957f));
}

// PL3: novelty weights (0.3 / 0.6) plus the hard rule: a phrase that was both of the last 2 runs scores 0 unless it
// is the only phrase with a score.
TEST(TestPlanner_PL3_Novelty)
{
    Registry reg; BoundCharacter bc;
    ThreeEqual(&reg, &bc);
    Character ch;
    int worstStreak = 0, runs = 0, repeats = 0, perPhrase[3] = { 0, 0, 0 };
    for (uint64_t seed = 1; seed <= 20; seed++) {
        SeededRandom rng(seed);
        RunHistory h;
        int prev = -1, streak = 0;
        for (int run = 0; run < 50; run++) {
            RunPlan plan;
            CHECK(PlanRun(reg, bc, 0, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan) == PlanSource::Pool);
            h.Push(plan.phrase);
            runs++; perPhrase[plan.phrase]++;
            if (plan.phrase == prev) repeats++;
            streak = plan.phrase == prev ? streak + 1 : 1;
            prev = plan.phrase;
            if (streak > worstStreak) worstStreak = streak;
        }
    }
    printf("  PL3: %d runs, %d immediate repeats, longest streak %d\n", runs, repeats, worstStreak);
    CHECK(worstStreak < 3);
    CHECK(repeats < runs * 27 / 100);    // weights alone give about 21%, 33% without novelty
    for (int i = 0; i < 3; i++) CHECK(perPhrase[i] > runs / 5);   // all three still get played

    // exact weights: after runs p0 then p1 (p1 the latest) the scores are 0.3, 0.3, 1, so p2 is drawn 1 / 1.6 = 62.5%
    {
        RunHistory h;
        h.Push(0); h.Push(1);
        SeededRandom rng(99);
        int c = 0;
        for (int i = 0; i < 4000; i++) {
            RunPlan plan;
            CHECK(PickPhrase(reg, bc, 0, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan));
            if (plan.phrase == 2) c++;
        }
        CHECK(c > 4000 * 0.60 && c < 4000 * 0.65);
    }
    // after p1, p1 the hard rule removes p1: p0 and p2 split 50/50 and p1 is never drawn
    {
        RunHistory h;
        h.Push(1); h.Push(1);
        SeededRandom rng(98);
        int c[3] = { 0, 0, 0 };
        for (int i = 0; i < 4000; i++) {
            RunPlan plan;
            CHECK(PickPhrase(reg, bc, 0, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan));
            c[plan.phrase]++;
        }
        CHECK(c[1] == 0);
        CHECK(c[0] > 4000 * 0.46 && c[0] < 4000 * 0.54);
    }
}

TEST(TestPlanner_SinglePhraseStillRepeats)
{
    Registry reg; BoundCharacter bc;
    reg.phrases.push_back(MakePhrase("only", 0.5f, 0.5f, 1.0f, 1, 1));
    reg.styles.push_back(MakeStyle("a", "", { { "only", 1 } }));
    bc.phraseUsable.assign(1, true);
    Character ch;
    SeededRandom rng(1);
    RunHistory h;
    for (int i = 0; i < 10; i++) {
        RunPlan plan;
        CHECK(PlanRun(reg, bc, 0, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan) == PlanSource::Pool);
        CHECK(plan.phrase == 0);
        h.Push(plan.phrase);
    }
    CHECK(h.RepeatedTwice(0));
}

TEST(TestPlanner_PL4_Hysteresis)
{
    Tuning t;
    CHECK(!ShouldSwitchStyle(1.2f, 1.0f, 16, 8, t));
    CHECK(ShouldSwitchStyle(1.31f, 1.0f, 16, 8, t));
    CHECK(!ShouldSwitchStyle(1.31f, 1.0f, 15, 8, t));
    CHECK(!ShouldSwitchStyle(1.31f, 1.0f, 16, 7.9, t));
    CHECK(!ShouldSwitchStyle(1.31f, 1.05f, 16, 8, t));   // S < 1 style: the + 0.05 raises the bar (1.3625)
}

TEST(TestPlanner_StyleAtStart)
{
    Registry reg;
    CHECK(LoadLibrary(&reg));
    const int house = reg.FindStyle("house.style"), hiphop = reg.FindStyle("hiphop.style");
    CHECK(house >= 0 && hiphop >= 0);
    CHECK(ChooseStyle(reg, -1, 0, 0, 124, 0.6f, 1.0f, reg.tuning) == house);
    CHECK(ChooseStyle(reg, -1, 0, 0, 90, 0.6f, 1.0f, reg.tuning) == hiphop);
    // hysteresis once running: 90 BPM while House has run only 4 counts keeps House
    CHECK(ChooseStyle(reg, house, 4, 2, 90, 0.6f, 1.0f, reg.tuning) == house);
    CHECK(ChooseStyle(reg, house, 32, 16, 90, 0.6f, 1.0f, reg.tuning) == hiphop);
}

TEST(TestPlanner_ManualStyleNeverChosen)
{
    Registry reg;
    CHECK(LoadLibrary(&reg));
    const int rk = reg.FindStyle("trance.style"), house = reg.FindStyle("house.style");
    CHECK(rk >= 0 && house >= 0);
    if (rk < 0 || house < 0) return;
    reg.styles[rk].role = "manual";   // a manual style (picked only by a lock), here Trance with a wide range
    reg.styles[rk].bpmMin = 40; reg.styles[rk].bpmMax = 220;
    const float bpms[4] = { 70, 90, 124, 135 }, energies[3] = { 0.3f, 0.6f, 0.9f };
    for (float b : bpms)
        for (float e : energies) {
            CHECK(ChooseStyle(reg, -1, 0, 0, b, e, 1.0f, reg.tuning) != rk);
            CHECK(ChooseStyle(reg, house, 64, 60, b, e, 1.0f, reg.tuning) != rk);
        }
    // a manual style left by unlocking is replaced at once, without hysteresis
    CHECK(ChooseStyle(reg, rk, 0, 0, 124, 0.6f, 1.0f, reg.tuning) == house);
}

TEST(TestPlanner_StyleTieGoesToEarlier)
{
    Registry reg;
    reg.styles.push_back(MakeStyle("a", "", {}));
    reg.styles.push_back(MakeStyle("b", "", {}));
    CHECK(ChooseStyle(reg, -1, 0, 0, 120, 0.5f, 1.0f, reg.tuning) == 0);
}

TEST(TestPlanner_E2_Chain)
{
    Registry reg; BoundCharacter bc;
    // style "a": no usable phrase; falls back to "b" with p1; "c" has p2 but is not on the chain
    reg.phrases.push_back(MakePhrase("p0", 0.5f, 0.5f, 1.0f, 1, 2));
    reg.phrases.push_back(MakePhrase("p1", 0.5f, 0.5f, 1.0f, 1, 2));
    reg.phrases.push_back(MakePhrase("p2", 0.5f, 0.5f, 1.0f, 1, 2));
    reg.styles.push_back(MakeStyle("a", "b", { { "p0", 1 } }));
    reg.styles.push_back(MakeStyle("b", "a", { { "p1", 1 } }));   // a <-> b is a cycle: must terminate
    reg.styles.push_back(MakeStyle("c", "", { { "p2", 1 } }));
    reg.motions.push_back(MakeMotion("m.bad", { "m.safe", "m.missing" }));
    reg.motions.push_back(MakeMotion("m.safe", {}));
    bc.phraseUsable = { false, true, true };
    bc.motionUsable = { false, true };
    Character ch;
    ch.fallback = { "m.nothere", "m.bad" };
    bc.safeMotion = FindSafeMotion(reg, ch, bc.motionUsable);
    CHECK(bc.safeMotion == 1);   // via m.bad's fallback list (one level)
    SeededRandom rng(7);
    RunHistory h;
    RunPlan plan;

    CHECK(PlanRun(reg, bc, 0, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan) == PlanSource::FallbackStyle);
    CHECK(plan.phrase == 1 && plan.safeMotion == -1);
    CHECK(PlanRun(reg, bc, 1, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan) == PlanSource::Pool);

    bc.phraseUsable = { false, false, false };
    CHECK(PlanRun(reg, bc, 0, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan) == PlanSource::SafeMotion);
    CHECK(plan.phrase == -1 && plan.safeMotion == 1 && plan.plays == 1 && plan.countRate == 1.0f);   // via m.bad's fallback

    ch.fallback.clear();
    bc.safeMotion = FindSafeMotion(reg, ch, bc.motionUsable);
    CHECK(PlanRun(reg, bc, 0, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan) == PlanSource::Neutral);
    CHECK(plan.phrase == -1 && plan.safeMotion == -1);

    // no style at all: straight to the safe motion / neutral
    CHECK(PlanRun(reg, bc, -1, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan) == PlanSource::Neutral);
    ch.fallback = { "m.safe" };
    bc.safeMotion = FindSafeMotion(reg, ch, bc.motionUsable);
    CHECK(PlanRun(reg, bc, -1, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan) == PlanSource::SafeMotion);
}

TEST(TestPlanner_TagFilter)
{
    Registry reg; BoundCharacter bc;
    Phrase a = MakePhrase("a", 0.5f, 0.5f, 1.0f, 1, 1); a.tags = { "idle" };
    Phrase b = MakePhrase("b", 0.5f, 0.5f, 1.0f, 1, 1); b.tags = { "peak" };
    reg.phrases = { a, b };
    reg.styles.push_back(MakeStyle("s", "", { { "a", 1 }, { "b", 1 } }));
    bc.phraseUsable = { true, true };
    SeededRandom rng(3);
    RunHistory h;
    RunPlan plan;
    for (int i = 0; i < 20; i++) {
        CHECK(PickPhrase(reg, bc, 0, "peak", 120, 0.5f, 0.5f, h, &rng, &plan));
        CHECK(plan.phrase == 1);
    }
    CHECK(!PickPhrase(reg, bc, 0, "warmup", 120, 0.5f, 0.5f, h, &rng, &plan));
}

// SURI (user, 2026-11-23): a "menuOnly" pool entry is listed in the dance menu (and plays when locked) but is never
// drawn automatically; a pool of menu-only entries only gives nothing
TEST(TestPlanner_MenuOnlyNeverPicked)
{
    Registry reg; BoundCharacter bc;
    reg.phrases = { MakePhrase("a", 0.5f, 0.5f, 1.0f, 1, 1), MakePhrase("b", 0.5f, 0.5f, 1.0f, 1, 1) };
    reg.styles.push_back(MakeStyle("s", "", { { "a", 1 }, { "b", 100 } }));
    reg.styles[0].phrasePool[1].menuOnly = true;
    bc.phraseUsable = { true, true };
    SeededRandom rng(5);
    RunHistory h;
    RunPlan plan;
    for (int i = 0; i < 50; i++) {
        CHECK(PickPhrase(reg, bc, 0, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan));
        CHECK(plan.phrase == 0);
    }
    reg.styles[0].phrasePool[0].menuOnly = true;
    CHECK(!PickPhrase(reg, bc, 0, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan));

    // shipped content: the recorded single steps (step 1, step 2, steps 1+2) are menu-only, the full dances are not
    Registry lib;
    CHECK(LoadLibrary(&lib));
    int menuOnly = 0, full = 0;
    for (const Style& s : lib.styles)
        for (const PoolEntry& e : s.phrasePool) {
            const bool step = e.phrase.find("-step-") != std::string::npos || e.phrase.find("-steps") != std::string::npos;
            if (e.phrase.rfind("rokoko.", 0) == 0) {
                if (step) { CHECK(e.menuOnly); menuOnly += e.menuOnly; }
                else { CHECK(!e.menuOnly); full++; }
            }
        }
    printf("  rokoko pool entries: %d menu-only steps, %d full dances\n", menuOnly, full);
    CHECK(menuOnly > 0 && full > 0);
}

TEST(TestPlanner_DogFallsBackToSafeMotion)
{
    Registry reg;
    CHECK(LoadLibrary(&reg));
    const int ci = reg.FindCharacter("char.dog-head");
    const int house = reg.FindStyle("house.style");
    CHECK(ci >= 0 && house >= 0);
    if (ci < 0 || house < 0) return;
    RigModel rig = DogRig();
    BoundCharacter bc;
    CompatibilityReport rep = BindCharacter(rig, reg.characters[ci], reg, &bc);
    CHECK(rep.status == "OK");
    SeededRandom rng(1);
    RunHistory h;
    RunPlan plan;
    PlanSource src = PlanRun(reg, bc, house, nullptr, 124, 0.6f, 0.5f, h, &rng, &plan);
    CHECK(src == PlanSource::SafeMotion);
    CHECK(plan.phrase == -1);
    CHECK(plan.safeMotion == reg.FindMotion("core.head-nod"));
    CHECK(plan.safeMotion >= 0);
    CHECK(bc.safeMotion == plan.safeMotion);   // resolved once, at bind time
    // the run-end path allocates nothing
    const long before = g_testNewCount;
    g_testCountNew = true;
    bool allSafe = true;
    for (int i = 0; i < 1000; i++) {
        allSafe = allSafe && PlanRun(reg, bc, house, nullptr, 124, 0.6f, 0.5f, h, &rng, &plan) == PlanSource::SafeMotion;
        allSafe = allSafe && PlanRun(reg, bc, house, "peak", 124, 0.6f, 0.5f, h, &rng, &plan) == PlanSource::SafeMotion;
    }
    g_testCountNew = false;
    CHECK(allSafe);
    CHECK(g_testNewCount == before);
}

TEST(TestPlanner_ShippedModelHasSafeMotion)
{
    Registry reg;
    CHECK(LoadLibrary(&reg));
    FigureModel m; std::string err;
    fs::path path = Repo() / "content" / "models" / "skeleton" / "skeleton-30k-slim.glb";
    if (!LoadFigureFile(path.wstring(), &m, &err)) { printf("  model: %s\n", err.c_str()); CHECK(false); return; }
    RigModel rig;
    MakeRigModel(m, &rig);
    DescriptorChoice ch = ChooseDescriptor(rig, "skeleton-30k-slim.glb", nullptr, reg);
    BoundCharacter bc;
    BindCharacter(rig, ch.desc, reg, &bc);
    CHECK(bc.safeMotion >= 0);
    if (bc.safeMotion >= 0) CHECK(bc.motionUsable[bc.safeMotion]);
}

TEST(TestPlanner_BuiltInDescriptorsHaveSafeMotion)
{
    RigModel rig = DogRig();
    for (const Character& c : { MixamoDescriptor(rig), GenericDescriptor(rig) }) {
        CHECK(c.fallback.size() == 3);
        CHECK(c.fallback.size() == 3 && c.fallback[0] == "clip.idle" && c.fallback[1] == "core.sway" &&
              c.fallback[2] == "core.head-nod");
    }
}

TEST(TestPlanner_ZeroBpm)
{
    Registry reg;
    CHECK(LoadLibrary(&reg));
    const int house = reg.FindStyle("house.style");
    CHECK(house >= 0);
    if (house < 0) return;
    BpmFit f = PhraseBpmFit(reg.styles[house], 0);
    CHECK(f.value == 0.5f && f.countRate == 1.0f);
    CHECK(PhraseBpmFit(reg.styles[house], -5).value == 0.5f);
    // every style scores finite and positive with no tempo
    for (const Style& s : reg.styles) {
        float sc = StyleScore(s, 0, 0.5f, 0.0f);
        CHECK(std::isfinite(sc) && sc > 0.0f);
    }
    CHECK(ChooseStyle(reg, -1, 0, 0, 0, 0.5f, 0.0f, reg.tuning) >= 0);
    // a full-library bind (all usable) plans with bpmS 0
    BoundCharacter bc;
    bc.phraseUsable.assign(reg.phrases.size(), true);
    bc.motionUsable.assign(reg.motions.size(), true);
    SeededRandom rng(5);
    RunHistory h;
    RunPlan plan;
    Character ch;
    CHECK(PlanRun(reg, bc, house, nullptr, 0, 0.5f, 0.5f, h, &rng, &plan) == PlanSource::Pool);
    CHECK(plan.countRate == 1.0f && plan.plays >= 1 && plan.phrase >= 0);
}

TEST(TestPlanner_Deterministic)
{
    Registry reg; BoundCharacter bc;
    ThreeEqual(&reg, &bc);
    Character ch;
    auto sequence = [&](uint64_t seed) {
        SeededRandom rng(seed);
        RunHistory h;
        std::vector<int> seq;
        for (int i = 0; i < 30; i++) {
            RunPlan plan;
            PlanRun(reg, bc, 0, nullptr, 120, 0.5f, 0.5f, h, &rng, &plan);
            h.Push(plan.phrase);
            seq.push_back(plan.phrase);
        }
        return seq;
    };
    CHECK(sequence(11) == sequence(11));
    CHECK(sequence(11) != sequence(12));
}
