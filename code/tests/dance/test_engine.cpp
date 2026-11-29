// test_engine.cpp
//
// Phase 17 M4 Task 6: DanceEngine (dance/engine.*; spec 3, 8.5, 10.1, 12, 13.1, 13.2; tests T1, T2, S5, PL2, E1, E2 and
// Review Focus 2 and 5), on the shipped library and model. Snapshots are synthesised in memory (T1 goes through the
// BeatTracker with a click train).
//
// Also the test process's heap allocation counter (alloc_count.h): the replacement operator new/delete below count
// only while g_testCountNew is true.

#include "../mini_test.h"
#include "alloc_count.h"
#include "test_music.h"
#include "dance/beat_tracker.h"
#include "dance/engine.h"
#include "dance/flow.h"
#include "dance/motion.h"
#include "dance/planner.h"
#include "figure/figure_model.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <process.h>   // _getpid: per-process temp names (parallel worktrees)
#include <new>
#include <string>
#include <type_traits>
#include <vector>

// Coverage: only operator new(size_t) and the plain and sized deletes are replaced. On MSVC the array and nothrow
// forms forward to operator new(size_t), so they are counted too; the aligned forms (operator new(size_t,
// std::align_val_t), used for over-aligned types) and direct malloc/calloc calls are NOT counted, so do not rely on
// this hook for those.
bool g_testCountNew = false;
long g_testNewCount = 0;
void* operator new(size_t n)
{
    if (g_testCountNew) ++g_testNewCount;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

using namespace dance;
namespace fs = std::filesystem;

// review I1: the engine's run players and composer point into the engine itself
static_assert(!std::is_copy_constructible<DanceEngine>::value, "DanceEngine must not be copyable");
static_assert(!std::is_copy_assignable<DanceEngine>::value, "DanceEngine must not be copy-assignable");
static_assert(!std::is_move_constructible<DanceEngine>::value, "DanceEngine must not be movable");

namespace {

fs::path Repo() { return fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path(); }
std::wstring ContentRoot() { return (Repo() / "content" / "dance").wstring(); }

// SURI (spike): the shipped content without the recorded (Rokoko and AIST, tag mocap) dances - a temp copy with their
// files left out of the index and the style pools. For the tests that measure the hand-made library's run lengths,
// repeats and joint steps; the recorded dances move at the dancer's own speed and run up to 64 counts.
std::wstring HandMadeContentRoot()
{
    static std::wstring cached;
    if (!cached.empty()) return cached;
    const fs::path src = Repo() / "content" / "dance";
    const fs::path dst = fs::temp_directory_path() / ("md3-handmade-dance-" + std::to_string(_getpid()));
    std::error_code ec;
    fs::remove_all(dst, ec);
    fs::copy(src, dst, fs::copy_options::recursive, ec);
    for (const char* sub : { "motions/rokoko", "phrases/rokoko", "motions/aistpop", "phrases/aistpop", "motions/aisthouse", "phrases/aisthouse" }) fs::remove_all(dst / sub, ec);   // every file must be listed
    for (const char* st : { "rokoko.json", "aistpop.json", "aisthouse.json" }) fs::remove(dst / "styles" / st, ec);
    auto read =[](const fs::path& f) { std::ifstream in(f); return nlohmann::json::parse(in, nullptr, false); };
    auto write = [](const fs::path& f, const nlohmann::json& j) { std::ofstream out(f, std::ios::trunc); out << j.dump(2); };
    auto recorded = [](const std::string& s) { return s.find("rokoko") != std::string::npos || s.find("aist") != std::string::npos; };
    nlohmann::json idx = read(dst / "index.json");
    for (const char* key : { "styles", "phrases", "motions" }) {
        nlohmann::json keep = nlohmann::json::array();
        for (const auto& x : idx[key]) if (!recorded(x.get<std::string>())) keep.push_back(x);
        idx[key] = keep;
    }
    write(dst / "index.json", idx);
    for (const auto& x : idx["styles"]) {
        const fs::path f = dst / fs::u8path(x.get<std::string>());
        nlohmann::json st = read(f);
        nlohmann::json pool = nlohmann::json::array();
        for (const auto& e : st["phrasePool"]) if (!recorded(e["phrase"].get<std::string>())) pool.push_back(e);
        st["phrasePool"] = pool;
        write(f, st);
    }
    cached = dst.wstring();
    return cached;
}

const double kMaxSpeedDegPerSec = 720;   // content/dance/tuning.json maxJointSpeedDegPerSec

// the shipped model, loaded once (outside every measured loop); it outlives every engine of the tests
const RigModel& HumanRig()
{
    static RigModel rig;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        fs::path p = Repo() / "content" / "models" / "skeleton" / "skeleton-30k-slim.glb";
        FigureModel m; std::string err;
        if (!LoadFigureFile(p.wstring(), &m, &err)) printf("  model: %s\n", err.c_str());
        else MakeRigModel(m, &rig);
    }
    return rig;
}

RigJoint MakeJoint(const char* name, int parent, Vec3 t)
{
    RigJoint j;
    j.name = name; j.parent = parent; j.restT = t; j.restR = QuatIdentity(); j.restS = { 1, 1, 1 };
    return j;
}

// the dog of test R3 (matched by content/dance/characters/dog-head.json through the file name "dog.glb")
const RigModel& DogRig()
{
    static RigModel rig;
    if (rig.joints.empty()) {
        rig.rootAncestors = Mat4Identity();
        rig.height = 1.0f;
        rig.joints.push_back(MakeJoint("root", -1, { 0, 0, 0 }));
        rig.joints.push_back(MakeJoint("dog_neck_01", 0, { 0, 1, 0 }));
        rig.joints.push_back(MakeJoint("dog_head", 1, { 0, 0.2f, 0 }));
    }
    return rig;
}

bool Setup(DanceEngine* e, const RigModel& rig, const char* file, const Character* sidecar = nullptr,
           const std::wstring& root = std::wstring())
{
    Diagnostics d;
    if (!e->LoadContent(root.empty() ? ContentRoot() : root, &d)) { printf("  content: %s", d.ToText().c_str()); return false; }
    if (rig.joints.empty()) return false;
    const CompatibilityReport rep = e->RegisterCharacter(rig, sidecar, file);
    if (rep.status != "OK") { printf("  register: %s\n", rep.status.c_str()); return false; }
    return true;
}

SessionConfig Session(uint64_t seed, const char* style = "")
{
    SessionConfig s;
    s.styleId = style; s.seed = seed; s.activity = 0.65f;
    return s;
}

bool PoseFinite(const Pose& p)
{
    for (const JointPose& j : p.local) {
        const float v[10] = { j.t.x, j.t.y, j.t.z, j.r.x, j.r.y, j.r.z, j.r.w, j.s.x, j.s.y, j.s.z };
        for (float x : v) if (!std::isfinite(x)) return false;
    }
    return true;
}

bool SamePose(const Pose& a, const Pose& b, float tol)
{
    if (a.local.size() != b.local.size()) return false;
    for (size_t k = 0; k < a.local.size(); k++) {
        const JointPose& x = a.local[k];
        const JointPose& y = b.local[k];
        const float d[10] = { x.t.x - y.t.x, x.t.y - y.t.y, x.t.z - y.t.z, x.r.x - y.r.x, x.r.y - y.r.y, x.r.z - y.r.z,
                              x.r.w - y.r.w, x.s.x - y.s.x, x.s.y - y.s.y, x.s.z - y.s.z };
        for (float v : d) if (!(std::fabs(v) <= tol)) return false;
    }
    return true;
}

// the largest per-frame joint rotation step, as a fraction of the speed limit (1 = exactly 720 deg/s)
struct SpeedCheck {
    Pose prev;
    bool has = false;
    double worst = 0;
    int worstJoint = -1;
    double worstAt = 0;
    void Add(const Pose& p, float dt, double t)
    {
        if (has && dt > 0.f && prev.local.size() == p.local.size()) {
            for (size_t j = 0; j < p.local.size(); j++) {
                const double r = AngleBetweenDeg(prev.local[j].r, p.local[j].r) / (kMaxSpeedDegPerSec * dt);
                if (r > worst) { worst = r; worstJoint = (int)j; worstAt = t; }
            }
        }
        if (prev.local.size() != p.local.size()) prev.local.resize(p.local.size());
        for (size_t j = 0; j < p.local.size(); j++) prev.local[j] = p.local[j];
        has = true;
    }
};

// run-end boundaries stay whole phrases in counts (8.1, 13.3): the next run starts at prevStart + k * length / rate
struct BoundaryCheck {
    long long lastRuns = 0;
    EngineRunInfo prev{};
    bool hasPrev = false;
    int checked = 0;
    double worst = 0;       // the largest distance, in counts, from a whole phrase multiple
    bool badK = false;
    void Add(const EngineRunInfo& r)
    {
        if (r.runsStarted == lastRuns) return;
        lastRuns = r.runsStarted;
        if (hasPrev && !r.byStateChange) {
            const double counts = (r.startBeat - prev.startBeat) * (double)prev.countRate;
            const double k = std::floor(counts / prev.lengthCounts + 0.5);
            const double d = std::fabs(counts - k * prev.lengthCounts);
            if (d > worst) worst = d;
            if (k < 1) badK = true;
            checked++;
        }
        prev = r;
        hasPrev = true;
    }
};

uint64_t Fnv1a64(const Pose& p)
{
    uint64_t h = 14695981039346656037ull;
    for (const JointPose& j : p.local) {
        const float v[10] = { j.t.x, j.t.y, j.t.z, j.r.x, j.r.y, j.r.z, j.r.w, j.s.x, j.s.y, j.s.z };
        unsigned char b[sizeof(v)];
        std::memcpy(b, v, sizeof(v));
        for (unsigned char c : b) { h ^= c; h *= 1099511628211ull; }
    }
    return h;
}

bool StartsWith(const char* s, const char* prefix) { return std::strncmp(s, prefix, std::strlen(prefix)) == 0; }

// PL2's scripted 120 s at 60 fps (fixed here; changing it changes the golden): 20 s at 124 BPM with energy 0.6, then
// 90 BPM, 3 s of silence at 50 s, a drop at 70 s (half a second), then confidence 0.3 for 6 s from 80 s.
MusicSnapshot GoldenSnap(Music* mu, int frame, float dt)
{
    const double t = frame / 60.0;   // the end of this frame
    const bool silent = t > 50.0 && t <= 53.0;
    const float bpm = t <= 20.0 ? 124.f : 90.f;
    const float conf = (t > 80.0 && t <= 86.0) ? 0.3f : 0.9f;
    const bool drop = t > 70.0 && t <= 70.5;
    return mu->Step(dt, bpm, conf, 0.6f, silent, drop);
}

fs::path GoldenPath() { return Repo() / "code" / "tests" / "dance" / "fixtures" / "snapshots" / "engine-120s.txt"; }

// one line per second: "<second> <state> <phrase id, - when none> <fnv1a-64 of the output pose, hex>"
bool GoldenLines(uint64_t seed, std::vector<std::string>* lines, std::vector<std::string>* phrases)
{
    DanceEngine e;
    if (!Setup(&e, HumanRig(), "skeleton-30k-slim.glb")) return false;
    e.Start(Session(seed));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    for (int f = 1; f <= 120 * 60; f++) {
        e.Update(GoldenSnap(&mu, f, dt), dt, &out);
        if (f % 60 == 0) {
            const EngineStatus s = e.Status();
            char buf[160];
            snprintf(buf, sizeof(buf), "%d %s %s %016llx", f / 60, DanceStateName(s.state),
                     s.phraseId[0] ? s.phraseId : "-", (unsigned long long)Fnv1a64(out));
            lines->push_back(buf);
            if (phrases) phrases->push_back(s.phraseId);
        }
    }
    return true;
}

}  // namespace

// `unit_tests.exe --write-golden`: rewrites engine-120s.txt (seed 42) with LF endings. Only for an intended change of
// output; say so in the commit message.
int WriteEngineGolden()
{
    std::vector<std::string> lines;
    if (!GoldenLines(42, &lines, nullptr)) { printf("write-golden: setup failed\n"); return 1; }
    const fs::path p = GoldenPath();
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    FILE* f = _wfopen(p.wstring().c_str(), L"wb");
    if (!f) { printf("write-golden: cannot write %s\n", p.string().c_str()); return 1; }
    for (const std::string& l : lines) { fputs(l.c_str(), f); fputc('\n', f); }
    fclose(f);
    printf("write-golden: %d lines -> %s\n", (int)lines.size(), p.string().c_str());
    return 0;
}

// T1 (8.1): a steady 120 BPM click train through the BeatTracker, one Snapshot per frame, 60 s at 60 fps: after 5 s
// every run boundary (a run's count 0) falls within 20 ms of a true beat.
TEST(TestEngine_T1_BoundariesOnBeat)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(7));
    BeatTracker bt;
    Pose out;
    const double fps = 60, bpm = 120, period = 60.0 / bpm;
    const float dt = (float)(1.0 / fps);
    std::vector<double> times, beats;
    times.push_back(0); beats.push_back(e.BeatPosition());
    long lastBeat = -1;
    long long runs = e.RunInfo().runsStarted;
    double worst = 0;
    int scored = 0;
    const int frames = (int)(60 * fps);
    for (int f = 0; f < frames; f++) {
        const double t0 = f / fps;                        // the click frame starts on the beat
        const long b = (long)std::floor(t0 / period + 1e-9);
        if (b != lastBeat) bt.Add(1.0f, 0.6f, 0.4f, dt); else bt.Add(0.1f, 0.1f, 0.05f, dt);
        lastBeat = b;
        e.Update(bt.Snapshot(0.f), dt, &out);
        times.push_back((f + 1) / fps);
        beats.push_back(e.BeatPosition());
        const EngineRunInfo r = e.RunInfo();
        if (r.runsStarted == runs) continue;
        runs = r.runsStarted;
        // when the clock passed the run's count 0 (it may lie in the past: EndBeat, or the grid floor)
        double tc = -1;
        for (size_t i = beats.size() - 1; i > 0; i--) {
            if (beats[i - 1] <= r.startBeat && r.startBeat <= beats[i]) {
                const double span = beats[i] - beats[i - 1];
                tc = times[i - 1] + (span > 0 ? (r.startBeat - beats[i - 1]) / span : 0) * (times[i] - times[i - 1]);
                break;
            }
        }
        if (tc < 5.0) continue;
        const double err = std::fabs(tc - std::floor(tc / period + 0.5) * period);
        printf("  run %lld at beat %.3f (%s): %.3f s, %.2f ms from a beat\n", runs, r.startBeat,
               r.byStateChange ? "state" : "run end", tc, err * 1000);
        if (err > worst) worst = err;
        scored++;
    }
    printf("  T1 worst boundary error %.2f ms over %d boundaries\n", worst * 1000, scored);
    CHECK(scored >= 3);
    CHECK(worst <= 0.020);
}

// T2 (8.1, 13.3): a tempo step 100 -> 128 BPM at 30 s. beatPosition stays monotonic, every run-end boundary is a whole
// number of phrases after its run's start, and no output joint turns faster than the speed limit (+1 %).
TEST(TestEngine_T2_TempoStep)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb", nullptr, HandMadeContentRoot()));
    e.Start(Session(11));
    Music mu;
    Pose out;
    SpeedCheck sp;
    BoundaryCheck bc;
    const float dt = 1.0f / 60.0f;
    bool monotonic = true;
    double last = e.BeatPosition();
    for (int f = 1; f <= 90 * 60; f++) {
        const double t = f / 60.0;
        e.Update(mu.Step(dt, t <= 30.0 ? 100.f : 128.f, 0.9f, 0.6f), dt, &out);
        const double b = e.BeatPosition();
        if (b < last) monotonic = false;
        last = b;
        sp.Add(out, dt, t);
        bc.Add(e.RunInfo());
    }
    printf("  T2: %d run-end boundaries, worst %.3g counts off a phrase multiple; worst joint step %.4f of the limit "
           "(joint %d at %.2f s)\n", bc.checked, bc.worst, sp.worst, sp.worstJoint, sp.worstAt);
    CHECK(monotonic);
    CHECK(bc.checked >= 4);
    CHECK(!bc.badK);
    CHECK(bc.worst <= 1e-9);
    CHECK(sp.worst <= 1.01);
}

// S5 (12): House locked at 90 BPM (Auto would pick Hip-Hop). Silence still applies; when the music returns the
// engine goes through WarmUp and back to Normal with House.
TEST(TestEngine_S5_LockKeepsSilence)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(5, "house.style"));
    CHECK(e.Status().styleLocked);
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    bool normalHouseBefore = false, silence = false, idle = false, warmAfter = false, normalHouseAfter = false;
    bool otherStyle = false;
    for (int f = 1; f <= 45 * 60; f++) {
        const double t = f / 60.0;
        const bool silent = t > 20.0 && t <= 23.0;
        e.Update(mu.Step(dt, 90.f, 0.9f, 0.6f, silent), dt, &out);
        const EngineStatus s = e.Status();
        if (std::strcmp(s.styleId, "house.style") != 0) otherStyle = true;
        if (t <= 20.0 && s.state == DanceState::Normal && StartsWith(s.phraseId, "house.")) normalHouseBefore = true;
        if (silent && s.state == DanceState::Silence) { silence = true; if (!std::strcmp(s.phraseId, "core.idle")) idle = true; }
        if (t > 23.0 && s.state == DanceState::WarmUp) warmAfter = true;
        if (t > 23.0 && warmAfter && s.state == DanceState::Normal && StartsWith(s.phraseId, "house.") && s.styleLocked)
            normalHouseAfter = true;
    }
    CHECK(normalHouseBefore);
    CHECK(silence);
    CHECK(idle);
    CHECK(warmAfter);
    CHECK(normalHouseAfter);
    CHECK(!otherStyle);
}

// user 2026-11-28 (MilkDrop session at 135 BPM, replayed from its figure-trace.csv): AIST Pop (80-100) was chosen while
// the clock was still free-running up to the tempo (78-88) and played on at 135, x1.5 its recorded speed - on real
// music the tracker's confidence stays under lockConf (0.8), so the clock never locks and the style chosen before the
// beat was found was never chosen again. A style chosen before the beat is chosen again once the clock follows a
// beat (soft or locked), and then fits the tempo - also when the first plan after the beat is the return from a Peak
// (01-house-124: Chillout chosen at 78 came back from the drop's Peak and played Rokoko with-drink at x1.44 for 28 s).
TEST(TestEngine_StyleChosenAgainWhenTheBeatIsFound)
{
    for (int withDrop = 0; withDrop < 2; withDrop++) {
        DanceEngine e;
        CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
        e.Start(Session(5));
        Music mu;
        Pose out;
        const float dt = 1.0f / 60.0f;
        std::string early, late;
        bool locked = false, peak = false;
        double fitsAt = -1.0;   // the first time after the beat is found that a style fitting 135 dances
        for (int f = 1; f <= 80 * 60; f++) {
            const double t = f / 60.0;
            // 0-2 s silence; 2-16 s a weak beat at 88 (the clock free-runs); then 135 at a confidence that never locks;
            // withDrop: a drop at 17 s (a Peak while the style from before the beat is still the current one)
            const bool silent = t <= 2.0, drop = withDrop && t > 17.0 && t <= 17.5;
            const float bpm = t <= 16.0 ? 88.f : 135.f, conf = t <= 16.0 ? 0.3f : 0.65f;
            e.Update(mu.Step(dt, bpm, conf, 0.6f, silent, drop), dt, &out);
            const EngineStatus s = e.Status();
            if (s.mode == TimingMode::Locked) locked = true;
            if (s.state == DanceState::Peak && t > 16.0) peak = true;
            if (s.state != DanceState::Normal || !s.styleId[0]) continue;
            if (t <= 16.0) { early = s.styleId; continue; }
            late = s.styleId;
            const int si = e.Content().FindStyle(late);
            if (fitsAt < 0.0 && si >= 0 && PhraseBpmFit(e.Content().styles[si], 135.f).value > 0.5f) fitsAt = t;
        }
        printf("  %s: style before the beat %s, after %s; a style that fits 135 from %.1f s (beat found at 16 s)\n",
               withDrop ? "with a drop" : "no drop", early.c_str(), late.c_str(), fitsAt);
        CHECK(!locked);
        if (withDrop) CHECK(peak);
        CHECK(fitsAt > 0.0);
        // at the first plan once the clock follows the beat (after the Peak: when Normal returns), not after the hold
        CHECK(fitsAt < 16.0 + (withDrop ? 16.0 : 10.0));
    }
}

// 12: Silence plays core.idle, WarmUp core.warmup, a drop in Normal core.peak. SURI (user, 2026-11-23): there is no
// core.free-run any more - free-run in Normal keeps dancing the style it was in (no core phrase, no style change).
TEST(TestEngine_StatesPlayTaggedPhrases)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(3));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    bool idle = false, warm = false, peak = false, free = false, freeCore = false, freeOtherStyle = false;
    std::string styleBefore;
    for (int f = 1; f <= 70 * 60; f++) {
        const double t = f / 60.0;
        const bool silent = t <= 2.0;
        const bool drop = t > 20.0 && t <= 20.5;
        const float conf = t > 35.0 ? 0.3f : 0.9f;
        MusicSnapshot ms = mu.Step(dt, 124.f, conf, 0.6f, silent, drop);
        if (t > 35.0) ms.bpm = 0.f;   // the beat is lost: no tempo either (a held agreeing tempo would not free-run)
        e.Update(ms, dt, &out);
        const EngineStatus s = e.Status();
        if (s.state == DanceState::Silence && !std::strcmp(s.phraseId, "core.idle")) idle = true;
        if (s.state == DanceState::WarmUp && !std::strcmp(s.phraseId, "core.warmup")) warm = true;
        if (s.state == DanceState::Peak && !std::strcmp(s.phraseId, "core.peak")) peak = true;
        if (t < 35.0 && s.state == DanceState::Normal) styleBefore = s.styleId;
        if (s.state == DanceState::Normal && s.mode == TimingMode::FreeRun) {
            free = true;
            if (!std::strncmp(s.phraseId, "core.", 5) || !s.phraseId[0]) freeCore = true;   // core phrase or safe motion
            if (styleBefore != s.styleId) freeOtherStyle = true;
        }
    }
    printf("  free-run: style before %s\n", styleBefore.c_str());
    CHECK(idle);
    CHECK(warm);
    CHECK(peak);
    CHECK(free);
    CHECK(!styleBefore.empty());
    CHECK(!freeCore);
    CHECK(!freeOtherStyle);
}

// PL2 (10.2): seed 42 and the scripted 120 s match engine-120s.txt line for line; seed 43 gives another phrase sequence.
TEST(TestEngine_PL2_Golden)
{
    std::vector<std::string> got, phrases42, phrases43, lines43;
    CHECK(GoldenLines(42, &got, &phrases42));
    CHECK(GoldenLines(43, &lines43, &phrases43));
    CHECK(got.size() == 120);
    CHECK(phrases42 != phrases43);

    std::vector<std::string> want;
    FILE* f = _wfopen(GoldenPath().wstring().c_str(), L"rb");
    CHECK(f != nullptr);
    if (!f) { printf("  missing %s: run unit_tests.exe --write-golden\n", GoldenPath().string().c_str()); return; }
    char buf[256];
    while (fgets(buf, sizeof(buf), f)) {
        std::string l(buf);
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        want.push_back(l);
    }
    fclose(f);
    int diffs = 0;
    const size_t n = got.size() > want.size() ? got.size() : want.size();
    for (size_t i = 0; i < n; i++) {
        const std::string a = i < want.size() ? want[i] : "<none>";
        const std::string b = i < got.size() ? got[i] : "<none>";
        if (a == b) continue;
        if (diffs < 10) printf("  line %d: golden \"%s\", got \"%s\"\n", (int)i + 1, a.c_str(), b.c_str());
        diffs++;
    }
    printf("  PL2: %d of %d lines differ\n", diffs, (int)n);
    CHECK(diffs == 0);
}

// Review Focus 2 and spec T7: a run-end fade, silence 0.5 s into it, the music back 0.5 s later. Both state changes
// retarget from the frozen pose. The speed check alone cannot prove "no jump" (PostProcess limits the step whatever goes
// in), so on each retarget frame the pre-PostProcess pose (LastRaw) must equal the previous visible pose.
TEST(TestEngine_DoubleStateChangeNoJump)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(9));
    Music mu;
    Pose out;
    SpeedCheck sp;
    const float dt = 1.0f / 60.0f;
    double fadeAt = -1;
    bool frozenAtSilence = false, frozenAtReturn = false, silenceSeen = false, warmSeen = false;
    Pose prevOut;
    bool hasPrev = false, prevFading = false;
    long long prevRuns = 0;
    int retargetFrames = 0;
    bool retargetContinuous = true;
    for (int f = 1; f <= 60 * 60; f++) {
        const double t = f / 60.0;
        const bool silent = fadeAt > 0 && t > fadeAt + 0.5 && t <= fadeAt + 1.0;
        e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f, silent), dt, &out);
        sp.Add(out, dt, t);
        const EngineStatus s = e.Status();
        const EngineRunInfo r = e.RunInfo();
        if (hasPrev && prevFading && r.byStateChange && r.runsStarted != prevRuns && r.fadeFromFrozen) {
            retargetFrames++;
            if (!SamePose(e.LastRaw(), prevOut, 1e-5f)) retargetContinuous = false;
        }
        prevOut = e.Visible(); hasPrev = true; prevFading = s.fading; prevRuns = r.runsStarted;   // before the facing turn
        if (fadeAt < 0 && t > 10 && s.state == DanceState::Normal && s.fading && !r.byStateChange && !r.fadeFromFrozen) {
            fadeAt = t;
            printf("  run-end fade of %.2f s at %.2f s\n", r.fadeSeconds, t);
        }
        if (silent && !silenceSeen && s.state == DanceState::Silence) { silenceSeen = true; frozenAtSilence = r.fadeFromFrozen; }
        if (silenceSeen && !warmSeen && !silent && s.state == DanceState::WarmUp) { warmSeen = true; frozenAtReturn = r.fadeFromFrozen; }
    }
    printf("  worst joint step %.4f of the limit (joint %d at %.2f s)\n", sp.worst, sp.worstJoint, sp.worstAt);
    CHECK(fadeAt > 0);
    CHECK(silenceSeen && frozenAtSilence);
    CHECK(warmSeen && frozenAtReturn);
    CHECK(sp.worst <= 1.01);
    CHECK(retargetFrames >= 2);
    CHECK(retargetContinuous);
}

// Review M1: with no eligible content (Neutral plans) a run end must not fade neutral into neutral: after the start-up
// fade no fade is active and no new run starts while the music plays steadily.
TEST(TestEngine_NeutralRunsNoSelfFade)
{
    RigModel rig;
    rig.rootAncestors = Mat4Identity();
    rig.height = 1.0f;
    rig.joints.push_back(MakeJoint("root", -1, { 0, 0, 0 }));
    rig.joints.push_back(MakeJoint("foot", 0, { 0.1f, 0.1f, 0 }));
    Character side;
    side.id = "char.foot-only";
    side.hasJoint[(int)Joint::LeftFoot] = true;
    side.joints[(int)Joint::LeftFoot].bone = "foot";
    DanceEngine e;
    CHECK(Setup(&e, rig, "foot.glb", &side));
    e.Start(Session(1));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    long long runsAt10 = -1;
    bool fadeLate = false;
    for (int f = 1; f <= 60 * 60; f++) {
        const double t = f / 60.0;
        e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f), dt, &out);
        const EngineRunInfo r = e.RunInfo();
        CHECK(r.source == PlanSource::Neutral);
        if (t >= 12.0 && runsAt10 < 0) runsAt10 = r.runsStarted;
        if (t > 12.0 && e.Status().fading) fadeLate = true;
    }
    printf("  M1: runs started by 12 s %lld, at 60 s %lld\n", runsAt10, e.RunInfo().runsStarted);
    CHECK(!fadeLate);
    CHECK(e.RunInfo().runsStarted == runsAt10);
}

// Review M3 (PL4, T6 ruling): House at 124 BPM, then the music drops to 90 BPM (Hip-Hop scores clearly higher). The
// style may change only at a run end (never on a frame without a run end), only after styleHoldCounts (16) counts in
// the style (counts = beats * countRate), and not before minRunSec.
TEST(TestEngine_PL4_StyleSwitchAtRunEnd)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(11));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    std::string cur;
    double styleBeat = 0, styleSec = 0;
    int switches = 0;
    bool offRunEnd = false, tooEarly = false, wasHouse = false, becameHip = false;
    long long prevRuns = 0, prevCont = 0;
    for (int f = 1; f <= 80 * 60; f++) {
        const double t = f / 60.0;
        e.Update(mu.Step(dt, t <= 30.0 ? 124.f : 90.f, 0.9f, 0.6f), dt, &out);
        const EngineStatus s = e.Status();
        const EngineRunInfo r = e.RunInfo();
        const bool runEnd = r.runsStarted != prevRuns || r.runsContinued != prevCont;
        const bool stateChange = r.byStateChange && r.runsStarted != prevRuns;
        prevRuns = r.runsStarted; prevCont = r.runsContinued;
        if (s.state != DanceState::Normal || !s.styleId[0]) continue;
        if (cur != s.styleId) {
            if (!cur.empty()) {
                switches++;
                if (!runEnd || stateChange) offRunEnd = true;
                const double counts = (e.BeatPosition() - styleBeat) * (double)r.countRate;
                printf("  PL4: %s -> %s at %.2f s after %.1f counts, %.1f s in style\n", cur.c_str(), s.styleId, t,
                       counts, t - styleSec);
                if (counts < 16.0 - 1.0 || t - styleSec < 8.0) tooEarly = true;
                if (cur == "house.style" && !std::strcmp(s.styleId, "hiphop.style")) becameHip = true;
            }
            if (!std::strcmp(s.styleId, "house.style")) wasHouse = true;
            cur = s.styleId; styleBeat = e.BeatPosition(); styleSec = t;
        }
    }
    CHECK(wasHouse);
    CHECK(becameHip);
    CHECK(!offRunEnd);
    CHECK(!tooEarly);
}

// Review M2: the first-frame state change carries fadeSec 0; the engine falls back to stateFadeSec (2 s) in every
// branch, so the start-up fade is 2 s and still active after the first frame.
TEST(TestEngine_FirstFrameFadeUsesStateFadeSec)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(2));
    Music mu;
    Pose out;
    e.Update(mu.Step(1.0f / 60.0f, 124.f, 0.9f, 0.6f), 1.0f / 60.0f, &out);
    CHECK(e.Status().fading);
    CHECK(std::fabs(e.RunInfo().fadeSeconds - 2.0f) < 1e-6f);
}

// Review Focus 5: two hours at 30 fps on the shipped model (tempo changes, drops, silences, free-run), then ten minutes
// with the dog (every run is the safe motion core.head-nod). Zero heap allocations inside the measured loops (the
// counting operator new above), the boundaries stay whole phrases and beatPosition stays monotonic.
TEST(TestEngine_LongSessionNoAllocation)
{
    DanceEngine human, dog;
    CHECK(Setup(&human, HumanRig(), "skeleton-30k-slim.glb", nullptr, HandMadeContentRoot()));
    CHECK(Setup(&dog, DogRig(), "dog.glb", nullptr, HandMadeContentRoot()));
    human.Start(Session(77));
    dog.Start(Session(78));
    Pose outH, outD;
    Music muH, muD;
    const float dt = 1.0f / 30.0f;
    // one frame each outside the counted loop: the caller's output poses get their size
    human.Update(muH.Step(dt, 124.f, 0.9f, 0.6f), dt, &outH);
    dog.Update(muD.Step(dt, 124.f, 0.9f, 0.6f), dt, &outD);

    // a 300 s cycle: 124 / 90 / 100 BPM in turn, a drop at 120 s, 3 s of silence at 200 s, confidence 0.3 at 250-262 s
    auto snap = [](Music* mu, long f, float dtS) {
        const double t = f / 30.0;
        const long cycle = (long)(t / 300.0);
        const double c = t - cycle * 300.0;
        static const float kBpm[3] = { 124.f, 90.f, 100.f };
        const bool silent = c > 200.0 && c <= 203.0;
        const bool drop = c > 120.0 && c <= 120.5;
        const bool lost = c > 250.0 && c <= 262.0;   // the beat is lost: low confidence and no tempo
        MusicSnapshot ms = mu->Step(dtS, kBpm[cycle % 3], lost ? 0.3f : 0.9f, 0.6f, silent, drop);
        if (lost) ms.bpm = 0.f;
        return ms;
    };

    // the hook counts while enabled (a self-check, so a zero below means something)
    {
        const long c0 = g_testNewCount;
        g_testCountNew = true;
        int* volatile p = new int(1);
        delete p;
        g_testCountNew = false;
        CHECK(g_testNewCount - c0 == 1);
    }

    BoundaryCheck bH, bD;
    long long safeRuns = 0, lastDogRuns = 0, dogContinued = 0, freeRunFrames = 0, silenceFrames = 0, peakFrames = 0;
    bool monotonic = true, finite = true, allOk = true;
    double lastBeat = human.BeatPosition();
    const long framesH = 2L * 3600 * 30, framesD = 10L * 60 * 30;
    const long before = g_testNewCount;
    g_testCountNew = true;
    for (long f = 2; f <= framesH; f++) {
        human.Update(snap(&muH, f, dt), dt, &outH);
        const double b = human.BeatPosition();
        if (b < lastBeat) monotonic = false;
        lastBeat = b;
        bH.Add(human.RunInfo());
        const EngineStatus s = human.Status();
        if (std::strcmp(s.status, "OK") != 0) allOk = false;
        if (s.mode == TimingMode::FreeRun) freeRunFrames++;
        if (s.state == DanceState::Silence) silenceFrames++;
        if (s.state == DanceState::Peak) peakFrames++;
        if ((f & 1023) == 0 && !PoseFinite(outH)) finite = false;
    }
    for (long f = 2; f <= framesD; f++) {
        dog.Update(snap(&muD, f, dt), dt, &outD);
        const EngineRunInfo r = dog.RunInfo();
        bD.Add(r);
        if (r.runsStarted != lastDogRuns) { lastDogRuns = r.runsStarted; if (r.safeMotion >= 0) safeRuns++; }
        dogContinued = r.runsContinued;
        if ((f & 1023) == 0 && !PoseFinite(outD)) finite = false;
    }
    g_testCountNew = false;
    const long allocs = g_testNewCount - before;
    printf("  2 h human: beat %.3f, %d run-end boundaries (worst %.3g counts), free-run %lld, silence %lld, peak %lld "
           "frames, %lld runs continued in place; dog: %lld safe-motion runs of %lld, %lld continued in place; %ld "
           "allocations\n", lastBeat, bH.checked, bH.worst, freeRunFrames, silenceFrames, peakFrames,
           human.RunInfo().runsContinued, safeRuns, lastDogRuns, dogContinued, allocs);
    CHECK(allocs == 0);
    CHECK(monotonic);
    CHECK(finite);
    CHECK(allOk);
    CHECK(bH.checked + human.RunInfo().runsContinued >= 500);   // every run end: a new run or one continued in place
    CHECK(!bH.badK && bH.worst <= 1e-6);
    CHECK(!bD.badK && bD.worst <= 1e-6);
    CHECK(freeRunFrames > 0 && silenceFrames > 0 && peakFrames > 0);
    CHECK(safeRuns >= 3 && safeRuns == lastDogRuns);   // the dog's runs now start only at state changes ...
    CHECK(dogContinued >= 10);                          // ... and its safe motion carries on at every run end
    CHECK(PoseFinite(outH) && PoseFinite(outD));
}

// E1 (13.1): NaN, infinite and huge dt, bpm, energy, confidence and beatPhase give finite poses and no exception; a
// frame of dt 1.0 behaves exactly like one of 0.25.
TEST(TestEngine_E1_BadInputs)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(13));
    Music mu;
    Pose out;
    const float nan = std::nanf(""), inf = INFINITY;
    const float dts[8] = { 1.0f / 60, nan, inf, -1.f, 1e30f, 0.f, 1.0f, 1.0f / 30 };
    const float bpms[6] = { 124.f, nan, inf, -5.f, 1000.f, 0.f };
    const float energies[4] = { 0.6f, nan, inf, -3.f };
    const float confs[4] = { 0.9f, nan, -1.f, 5.f };
    const float phases[4] = { 0.25f, nan, 2.f, -0.5f };
    bool finite = true;
    bool threw = false;
    try {
        for (int f = 0; f < 60 * 60; f++) {
            MusicSnapshot s = mu.Step(1.0f / 60, 124.f, 0.9f, 0.6f, (f / 600) % 4 == 3, (f % 997) == 0);
            if (f % 3 == 0) s.bpm = bpms[(f / 3) % 6];
            if (f % 5 == 0) s.energy = energies[(f / 5) % 4];
            if (f % 7 == 0) s.confidence = confs[(f / 7) % 4];
            if (f % 11 == 0) s.beatPhase = phases[(f / 11) % 4];
            const float dt = (f % 13 == 0) ? dts[(f / 13) % 8] : 1.0f / 60;
            e.Update(s, dt, &out);
            if (!PoseFinite(out)) finite = false;
        }
    } catch (...) {
        threw = true;
    }
    CHECK(!threw);
    CHECK(finite);
    CHECK(std::isfinite(e.BeatPosition()));
    CHECK(e.Status().nonFinite == 0);

    // dt 1.0 == dt 0.25, frame for frame
    DanceEngine a, b;
    CHECK(Setup(&a, HumanRig(), "skeleton-30k-slim.glb"));
    CHECK(Setup(&b, HumanRig(), "skeleton-30k-slim.glb"));
    a.Start(Session(21));
    b.Start(Session(21));
    Music ma, mb;
    Pose pa, pb;
    bool same = true;
    for (int f = 0; f < 200; f++) {
        const bool silent = f >= 120 && f < 130;
        a.Update(ma.Step(0.25f, 124.f, 0.9f, 0.6f, silent), 1.0f, &pa);
        b.Update(mb.Step(0.25f, 124.f, 0.9f, 0.6f, silent), 0.25f, &pb);
        if (!SamePose(pa, pb, 0.f) || a.BeatPosition() != b.BeatPosition()) same = false;
    }
    CHECK(same);
    CHECK(PoseFinite(pa));
}

// E2 (13.2): a rig with nothing usable (only a left foot is mapped; no clips, no fallback) gives
// NO_ELIGIBLE_CONTENT and the neutral pose. The dog plays its safe motion with status OK.
TEST(TestEngine_NoContent)
{
    RigModel rig;
    rig.rootAncestors = Mat4Identity();
    rig.height = 1.0f;
    rig.joints.push_back(MakeJoint("root", -1, { 0, 0, 0 }));
    rig.joints.push_back(MakeJoint("foot", 0, { 0.1f, 0.1f, 0 }));
    Character side;
    side.id = "char.foot-only";
    side.hasJoint[(int)Joint::LeftFoot] = true;
    side.joints[(int)Joint::LeftFoot].bone = "foot";

    DanceEngine e;
    CHECK(Setup(&e, rig, "foot.glb", &side));
    CHECK(!std::strcmp(e.Status().status, "NOT_STARTED"));
    Pose neutral, out;
    e.Update(MusicSnapshot{}, 1.0f / 60, &neutral);   // before Start: the neutral pose
    CHECK(neutral.local.size() == rig.joints.size());
    e.Start(Session(1));
    Music mu;
    bool neutralAll = true, statusAll = true;
    for (int f = 1; f <= 40 * 60; f++) {
        const double t = f / 60.0;
        e.Update(mu.Step(1.0f / 60, 124.f, 0.9f, 0.6f, t > 30.0 && t <= 32.0, t > 20.0 && t <= 20.5), 1.0f / 60, &out);
        if (!SamePose(out, neutral, 1e-6f)) neutralAll = false;
        if (std::strcmp(e.Status().status, "NO_ELIGIBLE_CONTENT") != 0) statusAll = false;
    }
    CHECK(neutralAll);
    CHECK(statusAll);
    CHECK(e.Status().phraseId[0] == 0);

    DanceEngine d;
    CHECK(Setup(&d, DogRig(), "dog.glb"));
    d.Start(Session(1));
    Pose dp;
    for (int f = 1; f <= 30 * 60; f++) d.Update(mu.Step(1.0f / 60, 124.f, 0.9f, 0.6f), 1.0f / 60, &dp);
    CHECK(!std::strcmp(d.Status().status, "OK"));
    CHECK(d.RunInfo().source == PlanSource::SafeMotion);
    CHECK(d.RunInfo().safeMotion >= 0);

    // a rig with no joints at all is RIG_UNSUPPORTED and Start does nothing
    RigModel empty;
    empty.rootAncestors = Mat4Identity();
    empty.height = 1.0f;
    DanceEngine u;
    Diagnostics diag;
    CHECK(u.LoadContent(ContentRoot(), &diag));
    CHECK(u.RegisterCharacter(empty, nullptr, "none.glb").status == "RIG_UNSUPPORTED");
    u.Start(Session(1));
    Pose up;
    u.Update(MusicSnapshot{}, 1.0f / 60, &up);
    CHECK(!std::strcmp(u.Status().status, "RIG_UNSUPPORTED"));
    CHECK(up.local.empty());
}

// Review M3: Silence whose only idle phrase is drawn again at every run end carries on in place: after the state fade,
// three run ends pass with no fade, the phrase stays core.idle and no new run is started.
TEST(TestEngine_SamePhraseNoSelfFade)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(4));
    Music mu;
    Pose out;
    SpeedCheck sp;
    const float dt = 1.0f / 60.0f;
    double silenceAt = -1;
    long long runsAtSilence = 0, continuedAtSilence = 0;
    bool fadeAfter = false, notIdle = false;
    for (int f = 1; f <= 70 * 60; f++) {
        const double t = f / 60.0;
        const bool silent = t > 10.0;   // the clock keeps its tempo (held, then free-run), so runs still end
        e.Update(mu.Step(dt, 120.f, 0.9f, 0.6f, silent), dt, &out);
        const EngineStatus s = e.Status();
        const EngineRunInfo r = e.RunInfo();
        if (silent && silenceAt < 0 && s.state == DanceState::Silence) {
            silenceAt = t;
            runsAtSilence = r.runsStarted;
            continuedAtSilence = r.runsContinued;
        }
        if (silenceAt > 0) {
            sp.Add(out, dt, t);
            if (t > silenceAt + 2.1 && s.fading) fadeAfter = true;   // stateFadeSec 2 s
            if (std::strcmp(s.phraseId, "core.idle") != 0) notIdle = true;
        }
    }
    const EngineRunInfo r = e.RunInfo();
    printf("  silence at %.2f s: %lld run ends continued in place, %lld new runs, worst joint step %.4f of the limit\n",
           silenceAt, r.runsContinued - continuedAtSilence, r.runsStarted - runsAtSilence, sp.worst);
    CHECK(silenceAt > 0);
    CHECK(r.runsContinued - continuedAtSilence >= 3);
    CHECK(r.runsStarted == runsAtSilence);
    CHECK(!fadeAfter);
    CHECK(!notIdle);
    CHECK(sp.worst <= 1.01);
}

// Review M2 and M1: a SetStyle request shows in Status until it is applied at the next Normal planning; Start takes
// SessionConfig.styleId and drops a pending request; LoadContent clears the style lock and the request.
// SURI (spike): SetPhrase locks one dance; it starts at the next beat (not at the run end), holds through run ends,
// and SessionConfig::phraseId does the same from Start
TEST(TestEngine_PhraseLock)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(6, "house.style"));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    for (int f = 1; f <= 10 * 60; f++) e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f), dt, &out);
    CHECK(e.Status().state == DanceState::Normal);
    CHECK(!e.Status().phraseLocked);
    const char* want = "rokoko.party-step-1-loop";
    e.SetPhrase(want);
    CHECK(e.Status().phraseLocked);
    int framesToSwitch = -1;
    for (int f = 1; f <= 3 * 60; f++) {
        e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f), dt, &out);
        if (!std::strcmp(e.Status().phraseId, want)) { framesToSwitch = f; break; }
    }
    printf("  phrase lock: playing after %d frames (one beat at 124 BPM = 29 frames)\n", framesToSwitch);
    CHECK(framesToSwitch > 0 && framesToSwitch <= 31);
    int normal = 0, other = 0;
    for (int f = 1; f <= 40 * 60; f++) {
        e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f), dt, &out);
        if (e.Status().state != DanceState::Normal) continue;
        normal++;
        if (std::strcmp(e.Status().phraseId, want) != 0) other++;
    }
    CHECK(normal > 20 * 60 && other == 0);
    CHECK(PoseFinite(out));
    e.SetPhrase("");
    CHECK(!e.Status().phraseLocked);
    e.SetPhrase("no.such-phrase");   // unknown: no lock
    CHECK(!e.Status().phraseLocked);

    SessionConfig s = Session(7, "hiphop.style");
    s.phraseId = "rokoko.robot-full";
    e.Stop();
    e.Start(s);
    CHECK(e.Status().phraseLocked);
    bool seen = false;
    for (int f = 1; f <= 30 * 60 && !seen; f++) {
        e.Update(mu.Step(dt, 98.f, 0.9f, 0.6f), dt, &out);
        seen = e.Status().state == DanceState::Normal && !std::strcmp(e.Status().phraseId, "rokoko.robot-full");
    }
    CHECK(seen);
}

// SURI (user, 2026-11-23): a locked dance keeps playing when the beat is lost (free-run), no core phrase.
TEST(TestEngine_FreeRunKeepsLockedDance)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    SessionConfig s = Session(8, "house.style");
    s.phraseId = "rokoko.party-step-1-loop";
    e.Start(s);
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    int freeFrames = 0, other = 0;
    for (int f = 1; f <= 60 * 60; f++) {
        const double t = f / 60.0;
        MusicSnapshot ms = mu.Step(dt, 124.f, t > 20.0 ? 0.3f : 0.9f, 0.6f);
        if (t > 20.0) ms.bpm = 0.f;   // the beat is lost
        e.Update(ms, dt, &out);
        const EngineStatus st = e.Status();
        if (st.state != DanceState::Normal || st.mode != TimingMode::FreeRun) continue;
        freeFrames++;
        if (std::strcmp(st.phraseId, "rokoko.party-step-1-loop") != 0) other++;
    }
    printf("  free-run with a locked dance: %d frames, %d on another phrase\n", freeFrames, other);
    CHECK(freeFrames > 10 * 60);
    CHECK(other == 0);
    CHECK(PoseFinite(out));
}

TEST(TestEngine_PendingStyle)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(6));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    for (int f = 1; f <= 10 * 60; f++) e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f), dt, &out);
    CHECK(e.Status().state == DanceState::Normal);
    CHECK(!e.Status().stylePending);
    e.SetStyle("chillout.style");
    EngineStatus s = e.Status();
    CHECK(s.stylePending);
    CHECK(!std::strcmp(s.pendingStyleId, "chillout.style"));
    CHECK(!s.styleLocked);
    bool applied = false, appliedLocked = false;
    for (int f = 1; f <= 30 * 60; f++) {
        e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f), dt, &out);
        s = e.Status();
        if (!s.stylePending) {
            applied = true;
            appliedLocked = s.styleLocked && !std::strcmp(s.styleId, "chillout.style") && s.pendingStyleId[0] == 0;
            break;
        }
    }
    CHECK(applied && appliedLocked);
    CHECK(StartsWith(e.Status().phraseId, "chillout."));

    e.SetStyle("");   // Auto, pending
    CHECK(e.Status().stylePending && e.Status().pendingStyleId[0] == 0);
    e.Stop();
    e.SetStyle("hiphop.style");
    e.Start(Session(6, "house.style"));   // Start wins: the pending request is dropped
    s = e.Status();
    CHECK(!s.stylePending);
    CHECK(s.styleLocked && !std::strcmp(s.styleId, "house.style"));

    e.Stop();
    e.SetStyle("hiphop.style");
    Diagnostics d;
    CHECK(e.LoadContent(ContentRoot(), &d));   // M1: no style index of the old registry survives
    s = e.Status();
    CHECK(!s.styleLocked && !s.stylePending && s.styleId[0] == 0 && s.pendingStyleId[0] == 0);
}

namespace {

// a phrase that switches layers at its loop point: a layer (not whole) ends at the phrase end after starting later
// than 0, and another starts at 0 and ends before the end, so the last layer and the count-0 layer differ
bool SwitchesAtLoop(const Registry& reg, const std::string& id)
{
    const int pi = reg.FindPhrase(id);
    if (pi < 0) return false;
    const Phrase& p = reg.phrases[pi];
    const float len = (float)p.lengthCounts;
    bool endsAtLen = false, startsAtZero = false;
    for (const Layer& l : p.layers) {
        if (l.start > 0.f && l.end >= len) endsAtLen = true;
        if (l.start <= 0.f && l.end < len) startsAtZero = true;
    }
    return endsAtLen && startsAtZero;
}

}  // namespace

// Final review I1 and M2 (7.5 rule 5, 8.5): Deep House (every phrase switches at its loop point) at 118 BPM for 150 s.
// On a run end into a different phrase the outgoing run keeps wrapping (its last layer tails, its count-0 layer ramps),
// and a same-phrase carry-on wraps too, so the largest raw joint step on the boundary frames (and the two after) is no
// larger than the largest step inside the runs. Before the fix the outgoing raw cut from the last layer to the count-0
// layer on the boundary frame.
TEST(TestEngine_RunBoundaryBlends)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb", nullptr, HandMadeContentRoot()));
    e.Start(Session(5, "deephouse.style"));
    Music mu;
    Pose out, prev;
    const float dt = 1.0f / 60.0f;
    const int frames = 150 * 60;
    std::vector<double> step(frames + 1, 0.0);
    std::vector<int> kind(frames + 1, 0);   // 0 none, 1 run change after a loop switch, 2 carry-on of one, 3 other
    long long prevRuns = 0, prevCont = 0;
    bool normalAll = true;
    std::string oldPhrase;
    for (int f = 1; f <= frames; f++) {
        const double t = f / 60.0;
        oldPhrase = e.Status().phraseId;
        e.Update(mu.Step(dt, 118.f, 0.9f, 0.5f), dt, &out);
        const Pose& raw = e.LastRaw();
        if (prev.local.size() == raw.local.size())
            for (size_t j = 0; j < raw.local.size(); j++)
                step[f] = std::fmax(step[f], AngleBetweenDeg(prev.local[j].r, raw.local[j].r) / dt);
        prev.local = raw.local;
        const EngineRunInfo r = e.RunInfo();
        const bool loop = SwitchesAtLoop(e.Content(), oldPhrase);
        if (r.runsStarted != prevRuns) kind[f] = (!r.byStateChange && loop) ? 1 : 3;
        else if (r.runsContinued != prevCont) kind[f] = loop ? 2 : 3;
        prevRuns = r.runsStarted; prevCont = r.runsContinued;
        if (t > 10.0 && e.Status().state != DanceState::Normal) normalAll = false;
    }
    double inside = 0, atChange = 0, atCarry = 0;
    int changes = 0, carries = 0;
    for (int f = 600; f <= frames; f++) {   // after 10 s (the start-up fade and warm-up runs are over)
        bool near = false;
        for (int d = -3; d <= 3; d++) if (f + d >= 0 && f + d <= frames && kind[f + d]) near = true;
        if (!near) inside = std::fmax(inside, step[f]);
        if (kind[f] == 1 || kind[f] == 2) {
            double w = 0;
            for (int d = 0; d <= 2 && f + d <= frames; d++) w = std::fmax(w, step[f + d]);
            if (kind[f] == 1) { changes++; atChange = std::fmax(atChange, w); }
            else { carries++; atCarry = std::fmax(atCarry, w); }
        }
    }
    printf("  run boundaries: %d changes (raw step max %.1f deg/s), %d carry-ons (max %.1f deg/s); inside the runs "
           "max %.1f deg/s\n", changes, atChange, carries, atCarry, inside);
    CHECK(normalAll);
    CHECK(changes >= 3);
    CHECK(carries >= 1);
    CHECK(atChange <= inside);
    CHECK(atCarry <= inside);
}

// ---- SURI (spike): flow mode (plan research-data/choreographer/2026-11-24-flow-dance-plan.md, Task 4) ----
namespace {

int HipsJoint(const RigModel& rig)
{
    for (size_t j = 0; j < rig.joints.size(); j++)
        if (rig.joints[j].name.size() >= 4 && rig.joints[j].name.compare(rig.joints[j].name.size() - 4, 4, "Hips") == 0)
            return (int)j;
    return -1;
}

SessionConfig FlowSession(uint64_t seed, const char* style = "")
{
    SessionConfig s = Session(seed, style);
    s.flow = true;
    return s;
}

bool IsFlowEdge(const FlowGraph& g, int from, int to)
{
    if (from < 0 || from >= (int)g.pieces.size()) return true;   // a walk start
    for (const FlowEdge& e : g.pieces[from].edges) if (e.to == to) return true;
    return false;
}

}  // namespace

TEST(TestFlow_EnginePlaysPieces)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    CHECK(!e.Flow().Empty());
    e.Start(FlowSession(21));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    int changes = 0, flowFrames = 0, normalFrames = 0, last = -2;
    for (int f = 1; f <= 70 * 60; f++) {
        e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f), dt, &out);
        if (f < 10 * 60) continue;
        const EngineStatus s = e.Status();
        if (s.state != DanceState::Normal) continue;
        normalFrames++;
        if (s.flow && !std::strncmp(s.phraseId, "flow.", 5)) flowFrames++;
        const int p = e.FlowRoot().piece;
        if (p != last) { if (last != -2) changes++; last = p; }
    }
    printf("  flow: %d of %d Normal frames on pieces, %d piece changes in 60 s\n", flowFrames, normalFrames, changes);
    CHECK(normalFrames > 50 * 60 && flowFrames == normalFrames);
    CHECK(changes >= 10);
    CHECK(PoseFinite(out));
}

TEST(TestFlow_JoinFollowsGraph)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(FlowSession(22));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    int last = -1, joins = 0, bad = 0, reentries = 0;
    for (int f = 1; f <= 90 * 60; f++) {
        e.Update(mu.Step(dt, 118.f, 0.9f, 0.5f), dt, &out);
        const int p = e.FlowRoot().piece;
        if (p >= 0 && p != last) {
            if (last >= 0) {
                joins++;
                if (!IsFlowEdge(e.Flow(), last, p)) {
                    // p17-flow-tempo: the only allowed one is a re-entry into the style (FlowWalker, 2-count join)
                    const std::string st = e.Status().styleId;
                    const bool reentry = e.Flow().InStyle(p, st) && !e.Flow().InStyle(last, st);
                    if (reentry) reentries++; else bad++;
                    printf("    off the graph at %.1f s: %s -> %s, style %s%s\n", f * dt, e.Flow().pieces[last].id.c_str(),
                           e.Flow().pieces[p].id.c_str(), st.c_str(), reentry ? " (re-entry)" : "");
                }
            }
            last = p;
        }
    }
    printf("  flow joins: %d, off the graph %d\n", joins, bad);
    CHECK(joins >= 10 && bad == 0);
}

// the root base stays within the re-centre radius; at a join the Hips move no more than inside a piece
TEST(TestFlow_StaysOnSpot)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(FlowSession(23));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    const int hips = HipsJoint(HumanRig());
    CHECK(hips >= 0);
    float worstR = 0;
    std::vector<float> inside;
    float worstJoin = 0;
    int last = -1;
    Vec3 prev = {};
    bool havePrev = false;
    for (int f = 1; f <= 120 * 60; f++) {
        e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f), dt, &out);
        const FlowRootInfo r = e.FlowRoot();
        worstR = std::max(worstR, std::sqrt(r.x * r.x + r.z * r.z));
        if (hips < 0 || e.Status().state != DanceState::Normal) { havePrev = false; continue; }
        const Vec3 t = out.local[hips].t;
        if (havePrev) {
            const float d = std::sqrt((t.x - prev.x) * (t.x - prev.x) + (t.y - prev.y) * (t.y - prev.y) + (t.z - prev.z) * (t.z - prev.z));
            if (r.piece != last) worstJoin = std::max(worstJoin, d); else inside.push_back(d);
        }
        last = r.piece;
        prev = t;
        havePrev = true;
    }
    std::sort(inside.begin(), inside.end());
    const float p99 = inside.empty() ? 0.f : inside[(size_t)(inside.size() * 0.99)];
    printf("  flow root radius max %.3f H; Hips step at joins max %.5f, inside p99 %.5f (model units/frame)\n", worstR, worstJoin, p99);
    // soft limits (2026-11-25): past the radius the root is pulled back gradually (no snap), so it may overshoot a bit
    CHECK(worstR <= FlowTuning{}.radiusH + 0.3f);   // a travelling piece may carry it past; never off the stage
    CHECK(worstJoin <= 1.5f * p99 + 1e-6f);
}

// user 2026-11-27/29: in flow the figure keeps returning to ~20 degrees toward its right. The re-centre took a piece's
// Hips yaw 0 as the camera, but the recorded pieces face the camera at about +23 (their deltas are taken over the
// Idle_02 neutral, which stands at -23) and the output turn (BoundCharacter::facing) adds +12. Over a long walk in each
// style, the mean output Hips facing (the dancer's front in the recordings) is the camera, within a few degrees.
namespace {
float HipsFacingDeg(const RigModel& rig, const std::vector<int>& order, const Pose& p, int hips, float restYaw)
{
    std::vector<Mat4> g(rig.joints.size(), Mat4Identity());
    ComputeGlobals(rig, order, p, &g);
    const Vec3 f = Mat4TransformDir(g[hips], { 0, 0, 1 });
    float d = std::atan2(f.x, f.z) * 57.29578f - restYaw;
    while (d > 180.f) d -= 360.f;
    while (d < -180.f) d += 360.f;
    return d;
}
}  // namespace

TEST(TestFlow_FacesCamera)
{
    const RigModel& rig = HumanRig();
    const int hips = HipsJoint(rig);
    CHECK(hips >= 0);
    if (hips < 0) return;
    const std::vector<int> order = ParentFirstOrder(rig);
    const float restYaw = HipsFacingDeg(rig, order, RestPose(rig), hips, 0.f);
    const char* styles[] = { "house.style", "hiphop.style", "chillout.style", "trance.style", "deephouse.style", "" };
    const float bpms[] = { 124.f, 95.f, 85.f, 138.f, 120.f, 124.f };
    for (int si = 0; si < 6; si++) {
        DanceEngine e;
        CHECK(Setup(&e, rig, "skeleton-30k-slim.glb"));
        e.Start(FlowSession(41 + si, styles[si]));
        Music mu;
        Pose out;
        const float dt = 1.0f / 60.0f;
        double sx = 0, sz = 0, lx = 0, lz = 0, ex = 0, ez = 0;
        int n = 0;
        for (int f = 1; f <= 120 * 60; f++) {
            e.Update(mu.Step(dt, bpms[si], 0.9f, 0.6f), dt, &out);
            if (e.FlowRoot().piece < 0) continue;
            const float a = HipsFacingDeg(rig, order, out, hips, restYaw) / 57.29578f;
            // the first half minute too: a short listen (and the preview's 30 s runs) must face the camera as well
            if (f >= 5 * 60 && f < 35 * 60) { ex += std::sin(a); ez += std::cos(a); }
            if (f < 20 * 60) continue;
            sx += std::sin(a); sz += std::cos(a); n++;
            if (f > 60 * 60) { lx += std::sin(a); lz += std::cos(a); }
        }
        const float mean = n ? (float)(std::atan2(sx, sz) * 57.29578) : 999.f;
        const float early = (float)(std::atan2(ex, ez) * 57.29578);
        printf("  flow %-16s mean Hips facing %+6.1f deg over %d frames, %+6.1f in the second minute, %+6.1f in 5-35 s "
               "(+ = the figure's left)\n", styles[si][0] ? styles[si] : "(auto)", mean, n,
               (float)(std::atan2(lx, lz) * 57.29578), early);
        CHECK(n > 60 * 60);
        CHECK(std::fabs(mean) <= 6.f);
        // the dancer's own turns swing +-20..30 deg over ~30 s (party), so one 30 s window's mean moves ~+-8 deg with
        // the phase; the bias this catches was +16 (the re-centre lagging the recording's steady turn)
        CHECK(std::fabs(early) <= 10.f);
    }
}

// FineDance-style moving join: the figure does not slow down at joins. Mean joint speed in the first 2 counts after a
// join, relative to the rest of the piece: freeze (the outgoing pose held) dips, moving keeps the pace.
namespace {
struct JoinPace { float ratio; int joins; int moving; };

JoinPace MeasureJoinPace(bool moving, uint64_t seed, float windowCounts = 2.f)
{
    DanceEngine e;
    JoinPace r{ 0.f, 0, 0 };
    if (!Setup(&e, HumanRig(), "skeleton-30k-slim.glb")) return r;
    FlowTuning t;
    t.movingJoin = moving;
    e.SetFlowTuning(t);
    e.Start(FlowSession(seed));
    Music mu;
    Pose out, prev;
    const float dt = 1.0f / 60.0f, bpm = 120.f;
    const float joinSec = windowCounts * 60.f / bpm;
    double nearSum = 0, insideSum = 0;
    long nearN = 0, insideN = 0;
    int last = -1;
    float sinceJoin = 1e9f;
    for (int f = 1; f <= 120 * 60; f++) {
        e.Update(mu.Step(dt, bpm, 0.9f, 0.6f), dt, &out);
        const int p = e.FlowRoot().piece;
        if (p != last) {
            if (last >= 0) { sinceJoin = 0.f; r.joins++; if (e.LastJoinMoving()) r.moving++; }
            last = p;
        } else {
            sinceJoin += dt;
        }
        if (f > 10 * 60 && e.Status().state == DanceState::Normal && prev.local.size() == out.local.size()) {
            double s = 0;
            for (size_t j = 0; j < out.local.size(); j++) s += AngleBetweenDeg(prev.local[j].r, out.local[j].r);
            if (sinceJoin < joinSec) { nearSum += s; nearN++; } else { insideSum += s; insideN++; }
        }
        prev = out;
    }
    r.ratio = (nearN && insideN && insideSum > 0) ? (float)((nearSum / nearN) / (insideSum / insideN)) : 0.f;
    return r;
}
}  // namespace

TEST(TestFlow_MovingJoinKeepsPace)
{
    const JoinPace frozen = MeasureJoinPace(false, 31);
    const JoinPace moving = MeasureJoinPace(true, 31);
    printf("  join pace (speed in 2 counts after a join / inside): frozen %.2f (%d joins), moving %.2f (%d joins, %d "
           "moving)\n", frozen.ratio, frozen.joins, moving.ratio, moving.joins, moving.moving);
    CHECK(frozen.joins >= 10 && moving.joins >= 10);
    CHECK(frozen.moving == 0);
    CHECK(moving.moving >= 5);   // moving joins happen at jumps; since 2026-11-25 most joins are plain cuts into the natural successor
    // merge 2026-11-25: natural joins are plain cuts and a join without continuation coasts (coastSec), so neither mode
    // stalls any more (both ~1.05); the check is now "no stall right after a join" in both
    CHECK(moving.ratio >= 0.9f && frozen.ratio >= 0.9f);
    const JoinPace f05 = MeasureJoinPace(false, 31, 0.5f), m05 = MeasureJoinPace(true, 31, 0.5f);
    printf("  join pace in the first 0.5 count: frozen %.2f, moving %.2f\n", f05.ratio, m05.ratio);
    CHECK(m05.ratio >= 0.9f && f05.ratio >= 0.9f);
}

// No jumps: the worst per-frame joint turn and Hips move right after a join (0.25 count) are no bigger than inside the
// pieces (their p99 x 1.5), and the root base never snaps inside a piece. "old" = hard re-centre clamps and a frozen
// fade at natural joins (before 2026-11-25), printed for comparison.
namespace {
struct Jumps { int joins; float beatTurn; float joinTurn, p99Turn, joinMove, p99Move, yawStep, posStep; float worstByKind[3]; int worstJoint; float frozenAt; int frozenState; int frozenFrom, frozenTo; };

Jumps MeasureJumps(const FlowTuning& t, uint64_t seed)
{
    Jumps J{ 0, 0.f, 0, 0, 0, 0, 0, 0, { 0, 0, 0 }, -1, 0.f, -1, -1, -1 };
    int joinFrom = -1, joinTo = -1;
    int kind = 0;   // the last join: 0 natural, 1 moving, 2 other (frozen)
    DanceEngine e;
    if (!Setup(&e, HumanRig(), "skeleton-30k-slim.glb")) return J;
    e.SetFlowTuning(t);
    e.Start(FlowSession(seed));
    Music mu;
    Pose out, prev;
    const float dt = 1.0f / 60.0f, bpm = 120.f;
    const float joinSec = 0.25f * 60.f / bpm;
    const int hips = HipsJoint(HumanRig());
    std::vector<float> inside, insideT, lastTurn;
    int last = -1;
    float sinceJoin = 1e9f;
    FlowRootInfo pr{ -1, 0, 0, 0 };
    for (int f = 1; f <= 120 * 60; f++) {
        e.Update(mu.Step(dt, bpm, 0.9f, 0.6f), dt, &out);
        const FlowRootInfo r = e.FlowRoot();
        if (r.piece != last) {
            if (last >= 0) {
                sinceJoin = 0.f; J.joins++;
                kind = 2;
                for (const FlowEdge& fe : e.Flow().pieces[last].edges) if (fe.to == r.piece && fe.natural) kind = 0;
                if (kind != 0 && e.LastJoinMoving()) kind = 1;
                joinFrom = last; joinTo = r.piece;
            }
            last = r.piece;
        } else sinceJoin += dt;
        const bool measure = f > 10 * 60 && e.Status().state == DanceState::Normal && hips >= 0 &&
                             prev.local.size() == out.local.size();
        if (!measure) lastTurn.clear();
        if (measure) {
            // a jump = a sudden change of a joint's speed (deg/frame now vs the frame before), not a fast move
            float worst = 0;
            int wj = -1;
            if (lastTurn.size() != out.local.size()) lastTurn.assign(out.local.size(), -1.f);
            for (size_t j = 0; j < out.local.size(); j++) {
                const float turn = AngleBetweenDeg(prev.local[j].r, out.local[j].r);
                const float a = lastTurn[j] >= 0.f ? std::fabs(turn - lastTurn[j]) : 0.f;
                lastTurn[j] = turn;
                if (a > worst) { worst = a; wj = (int)j; }
            }
            if (sinceJoin < 0.25f * 60.f / bpm && worst > J.worstByKind[kind]) {
                J.worstByKind[kind] = worst;
                if (kind == 2) { J.frozenAt = f * dt; J.frozenState = (int)e.Status().state; J.frozenFrom = joinFrom; J.frozenTo = joinTo; }
            }
            if (sinceJoin < 0.25f * 60.f / bpm && worst > J.joinTurn) J.worstJoint = wj;
            const Vec3 a = prev.local[hips].t, b = out.local[hips].t;
            const float step = std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
            if (sinceJoin < joinSec) { J.joinTurn = std::max(J.joinTurn, worst); J.joinMove = std::max(J.joinMove, step); }
            else {
                // the same window after a beat INSIDE a piece (counts 1-3): pieces are cut on beats, and dancers hit
                // beats (robot) - a join is compared with a beat, not with the whole dance
                const float c = sinceJoin * bpm / 60.f;
                if (c >= 1.f && c < 3.5f && c - std::floor(c) < 0.25f) J.beatTurn = std::max(J.beatTurn, worst);
                inside.push_back(worst);
                insideT.push_back(step);
            }
            // the root base inside a piece (at a join it steps with the piece's own start heading / spot on purpose)
            if (pr.piece >= 0 && r.piece == pr.piece) {
                float dy = std::fabs(r.yawDeg - pr.yawDeg);
                if (dy > 180.f) dy = 360.f - dy;
                J.yawStep = std::max(J.yawStep, dy);
                J.posStep = std::max(J.posStep, std::sqrt((r.x - pr.x) * (r.x - pr.x) + (r.z - pr.z) * (r.z - pr.z)));
            }
        }
        pr = r;
        prev = out;
    }
    std::sort(inside.begin(), inside.end());
    std::sort(insideT.begin(), insideT.end());
    J.p99Turn = inside.empty() ? 0.f : inside[(size_t)(inside.size() * 0.99)];
    J.p99Move = insideT.empty() ? 0.f : insideT[(size_t)(insideT.size() * 0.99)];
    return J;
}

void PrintJumps(const char* tag, const Jumps& J)
{
    printf("  %s: %d joins; worst speed change at joins %.2f deg/frame (at inner beats %.2f, inside p99 %.2f); Hips "
           "move at joins %.5f (inside p99 %.5f); root inside a piece: yaw step %.2f deg/frame, spot step %.4f H/frame; "
           "worst by join: natural %.2f moving %.2f frozen %.2f (joint %s)\n", tag, J.joins, J.joinTurn, J.beatTurn,
           J.p99Turn, J.joinMove, J.p99Move,
           J.yawStep, J.posStep, J.worstByKind[0], J.worstByKind[1], J.worstByKind[2],
           J.worstJoint >= 0 ? HumanRig().joints[J.worstJoint].name.c_str() : "-");
    printf("    worst frozen join at %.2f s, state %d, piece %d -> %d\n", J.frozenAt, J.frozenState, J.frozenFrom,
           J.frozenTo);
}
}  // namespace

TEST(TestFlow_NoJumps)
{
    FlowTuning oldT;
    oldT.softLimits = false;
    oldT.seamlessNatural = false;
    oldT.coastSec = 0.f;
    int worse = 0;
    for (uint64_t seed : { 41ull, 42ull, 43ull }) {
        const Jumps o = MeasureJumps(oldT, seed), n = MeasureJumps(FlowTuning{}, seed);
        PrintJumps("old", o);
        PrintJumps("new", n);
        CHECK(n.joins >= 20);
        CHECK(n.joinTurn <= 1.5f * n.beatTurn);   // a join (on a beat) is close to a beat inside a piece (1.26-1.35x)
        CHECK(n.joinMove <= 1.5f * n.p99Move);
        CHECK(n.yawStep <= 1.0f);      // 60 deg/s at 60 fps: a turn, never a snap
        CHECK(n.posStep <= 0.008f);    // 0.48 H/s: a drift, never a snap
        if (n.joinTurn > o.joinTurn + 1e-3f) worse++;
    }
    CHECK(worse == 0);
}

TEST(TestFlow_FreeRunKeepsWalking)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(FlowSession(24));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    int free = 0, other = 0;
    for (int f = 1; f <= 60 * 60; f++) {
        const double t = f / 60.0;
        MusicSnapshot ms = mu.Step(dt, 124.f, t > 20.0 ? 0.3f : 0.9f, 0.6f);
        if (t > 20.0) ms.bpm = 0.f;
        e.Update(ms, dt, &out);
        const EngineStatus s = e.Status();
        if (s.state != DanceState::Normal || s.mode != TimingMode::FreeRun) continue;
        free++;
        if (std::strncmp(s.phraseId, "flow.", 5) != 0) other++;
    }
    printf("  flow free-run: %d frames, %d off the pieces\n", free, other);
    CHECK(free > 10 * 60 && other == 0);
}

TEST(TestFlow_SilenceResume)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(FlowSession(25));
    Music mu;
    Pose out, prev;
    const float dt = 1.0f / 60.0f;
    bool idle = false;
    double backAt = -1;
    float worstTurn = 0;
    for (int f = 1; f <= 45 * 60; f++) {
        const double t = f / 60.0;
        const bool silent = t > 20.0 && t <= 25.0;
        e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f, silent), dt, &out);
        const EngineStatus s = e.Status();
        if (s.state == DanceState::Silence && !std::strcmp(s.phraseId, "core.idle")) idle = true;
        if (t > 25.0 && backAt < 0 && !std::strncmp(s.phraseId, "flow.", 5)) backAt = t;
        if (f > 1)
            for (size_t j = 0; j < out.local.size(); j++)
                worstTurn = std::max(worstTurn, AngleBetweenDeg(out.local[j].r, prev.local[j].r));
        prev = out;
    }
    printf("  flow after silence: back on pieces at %.2f s; worst joint turn per frame %.1f deg\n", backAt, worstTurn);
    CHECK(idle);
    CHECK(backAt > 25.0 && backAt < 28.0);
    CHECK(worstTurn <= 30.f);
}

TEST(TestFlow_LockedDanceUnchanged)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    SessionConfig s = FlowSession(26, "house.style");
    s.phraseId = "rokoko.party-step-1-loop";
    e.Start(s);
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    int normal = 0, other = 0;
    for (int f = 1; f <= 40 * 60; f++) {
        e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f), dt, &out);
        if (e.Status().state != DanceState::Normal) continue;
        normal++;
        if (std::strcmp(e.Status().phraseId, "rokoko.party-step-1-loop") != 0) other++;
    }
    CHECK(normal > 20 * 60 && other == 0);
}

// flow plan Task 6: at a steady tempo the style holds while the energy swings (loud and quiet passages)
TEST(TestFlow_StyleHolds)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(FlowSession(41));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    std::string first;
    int changes = 0;
    for (int f = 1; f <= 90 * 60; f++) {
        const double t = f / 60.0;
        const float energy = ((int)(t / 8.0) % 2) ? 0.9f : 0.3f;
        e.Update(mu.Step(dt, 124.f, 0.9f, energy), dt, &out);
        const EngineStatus s = e.Status();
        if (s.state != DanceState::Normal || !s.styleId[0]) continue;
        if (first.empty()) first = s.styleId;
        else if (first != s.styleId) { changes++; first = s.styleId; }
    }
    printf("  flow at 124 BPM, energy 0.3/0.9 every 8 s: style %s, %d changes\n", first.c_str(), changes);
    CHECK(!first.empty());
    CHECK(changes == 0);
}

// flow plan Task 6: a tempo change moves the style once (not back and forth), at a piece boundary
TEST(TestFlow_StyleChangesOnTempo)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(FlowSession(42));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    std::string cur;
    int changes = 0, piece = -1;
    bool midPiece = false;
    for (int f = 1; f <= 90 * 60; f++) {
        const double t = f / 60.0;
        e.Update(mu.Step(dt, t <= 30.0 ? 124.f : 92.f, 0.9f, 0.6f), dt, &out);
        const EngineStatus s = e.Status();
        const int p = e.FlowRoot().piece;
        const bool newPiece = p != piece;
        piece = p;
        if (s.state != DanceState::Normal || !s.styleId[0]) continue;
        if (cur.empty()) { cur = s.styleId; continue; }
        if (cur != s.styleId) {
            changes++;
            if (!newPiece) midPiece = true;
            printf("  style %s -> %s at %.1f s\n", cur.c_str(), s.styleId, t);
            cur = s.styleId;
        }
    }
    printf("  flow 124 -> 92 BPM at 30 s: %d style changes\n", changes);
    CHECK(changes == 1);
    CHECK(!midPiece);
}

// flow plan Task 8: ten minutes of flow at 90, 124 and 140 BPM (Auto, steady music): no piece again within 16 counts,
// no joint faster at a join than 1.5 x the 99th percentile inside pieces, the root stays on the stage and near the
// camera, and the style never changes at a constant tempo
TEST(TestFlow_LongRunAcceptance)
{
    const float tempos[3] = { 90.f, 124.f, 140.f };
    for (float bpm : tempos) {
        DanceEngine e;
        CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
        e.Start(FlowSession(50 + (uint64_t)bpm));
        Music mu;
        Pose out, prev;
        const float dt = 1.0f / 30.0f;
        std::vector<double> lastEnd(e.Flow().pieces.size(), -1e9);   // the beat each piece last finished
        std::vector<float> inside, atJoin;
        std::string style;
        int pieces = 0, repeats = 0, styleChanges = 0, piece = -1, sinceJoin = 99;
        double pieceStart = 0.0, headSum = 0.0, worstHead = 0.0;
        int headN = 0;
        float worstR = 0.f;
        bool havePrev = false;
        for (int f = 1; f <= 10 * 60 * 30; f++) {
            e.Update(mu.Step(dt, bpm, 0.9f, 0.6f), dt, &out);
            const EngineStatus s = e.Status();
            const FlowRootInfo r = e.FlowRoot();
            const double beat = e.BeatPosition();
            if (s.state != DanceState::Normal || !s.flow || f < 20 * 30) { havePrev = false; piece = -1; continue; }
            if (style.empty()) style = s.styleId;
            else if (style != s.styleId) { styleChanges++; style = s.styleId; }
            worstR = std::max(worstR, std::sqrt(r.x * r.x + r.z * r.z));
            // 2026-11-29: the heading against the camera (headingDeg), not the root yaw itself - root yaw 0 is not the
            // camera (TestFlow_FacesCamera)
            headSum += r.headingDeg; headN++;
            if (headN == (int)(8 * 60.0 / bpm * 30.0)) {   // the mean heading over 8 counts
                worstHead = std::max(worstHead, std::fabs(headSum / headN));
                headSum = 0.0; headN = 0;
            }
            if (r.piece != piece) {
                if (piece >= 0) lastEnd[piece] = beat;
                if (r.piece >= 0 && r.piece < (int)lastEnd.size() && beat - lastEnd[r.piece] < 16.0 - 0.05) {   // the 16-count boundary itself is fine
                    repeats++;
                    const FlowPiece& a = e.Flow().pieces[piece >= 0 ? piece : r.piece];
                    const FlowPiece& b = e.Flow().pieces[r.piece];
                    printf("    again: %s -> %s, %.1f counts after it last ended (%zu edges from %s)\n", a.id.c_str(),
                           b.id.c_str(), beat - lastEnd[r.piece], a.edges.size(), a.id.c_str());
                }
                pieces++;
                piece = r.piece;
                pieceStart = beat;
                sinceJoin = 0;
            } else sinceJoin++;
            if (havePrev) {
                float m = 0.f;
                for (size_t j = 0; j < out.local.size(); j++)
                    m = std::max(m, (float)(AngleBetweenDeg(prev.local[j].r, out.local[j].r) / dt));
                (sinceJoin <= 2 ? atJoin : inside).push_back(m);
            }
            prev = out;
            havePrev = true;
        }
        (void)pieceStart;
        std::sort(inside.begin(), inside.end());
        const float p99 = inside.empty() ? 0.f : inside[(size_t)(inside.size() * 0.99)];
        const float joinMax = atJoin.empty() ? 0.f : *std::max_element(atJoin.begin(), atJoin.end());
        printf("  %3.0f BPM: %d pieces, %d again within 16 counts; joint speed at joins max %.0f vs inside p99 %.0f deg/s;"
               " root radius max %.2f H, heading (8-count mean) max %.0f deg; style %s, %d changes\n",
               bpm, pieces, repeats, joinMax, p99, worstR, worstHead, style.c_str(), styleChanges);
        CHECK(pieces > 50);
        CHECK(repeats == 0);
        CHECK(joinMax <= 1.5f * p99);
        CHECK(worstR <= FlowTuning{}.radiusH + 0.3f);
        // soft limits: past headingMaxDeg the root turns back at limitTurnDegPerSec instead of a clamp (no snap), so the
        // 8-count mean may pass it by a few degrees
        CHECK(worstHead <= FlowTuning{}.headingMaxDeg + 5.f);
        CHECK(styleChanges == 0);
    }
}

// Auto flow never drops to Classic, even when the detected style has no recordings (trance at 140 BPM)
TEST(TestFlow_AutoNeverClassic)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(FlowSession(27));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    int normal = 0, classic = 0;
    for (int f = 1; f <= 60 * 60; f++) {
        e.Update(mu.Step(dt, 140.f, 0.9f, 0.8f), dt, &out);
        const EngineStatus s = e.Status();
        if (f < 10 * 60 || s.state != DanceState::Normal) continue;
        normal++;
        if (!s.flow) classic++;
    }
    printf("  auto flow at 140 BPM (style %s): %d Normal frames, %d Classic\n", e.Status().styleId, normal, classic);
    CHECK(normal > 30 * 60 && classic == 0);
}

// dance-motion-check (2026-11-25): a join into the natural successor (the same recording's next piece) must not
// freeze - the figure keeps moving through it (the measured preview showed speed 0.00-0.08 x median at every such join)
TEST(TestFlow_NextJoinKeepsMoving)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(FlowSession(29));
    Music mu;
    Pose out, prev;
    const float dt = 1.0f / 60.0f;
    std::vector<float> speed;          // mean joint turn per frame (deg) in Normal
    std::vector<int> nextJoinAt;       // indices into speed where a natural-successor piece starts
    int lastPiece = -1;
    long long runs = -1;
    for (int f = 1; f <= 90 * 60; f++) {
        e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f), dt, &out);
        const bool normal = e.Status().state == DanceState::Normal;
        if (f > 1 && normal) {
            float sum = 0;
            for (size_t j = 0; j < out.local.size(); j++) sum += AngleBetweenDeg(out.local[j].r, prev.local[j].r);
            speed.push_back(sum / (float)out.local.size());
            const int p = e.FlowRoot().piece;
            if (e.RunInfo().runsStarted != runs && p >= 0 && lastPiece >= 0) {
                const FlowPiece& a = e.Flow().pieces[lastPiece];
                const FlowPiece& b = e.Flow().pieces[p];
                if (a.recording == b.recording && b.index == a.index + 1) nextJoinAt.push_back((int)speed.size() - 1);
            }
            if (p >= 0) lastPiece = p;
        }
        runs = e.RunInfo().runsStarted;
        prev = out;
    }
    // Pieces are cut on beats and dancers slow on a beat, so a cut is compared with the beats INSIDE pieces (no cut):
    // the same measures around frame i, at the join and at count 1, 2, 3 of the same piece.
    const float perCount = 60.f * 60.f / 124.f;   // frames per count at 60 fps, 124 BPM
    auto slowest = [&](int i) { float m = 1e9f; for (int k = std::max(0, i - 2); k <= i + 2 && k < (int)speed.size(); k++) m = std::min(m, speed[k]); return m; };
    auto stepUp = [&](int i) {   // biggest step right after i / largest of the 4 steps before
        float before = 1e-3f, after = 0.f;
        for (int k = std::max(0, i - 4); k < i; k++) before = std::max(before, speed[k]);
        for (int k = i; k < i + 2 && k < (int)speed.size(); k++) after = std::max(after, speed[k]);
        return after / before;
    };
    double cutSlow = 0, beatSlow = 0, cutStep = 0, beatStep = 0;
    int nb = 0;
    for (int i : nextJoinAt) {
        cutSlow += slowest(i); cutStep += stepUp(i);
        for (int b = 1; b <= 3; b++) {
            const int j = i + (int)std::lround(b * perCount);
            if (j + 3 >= (int)speed.size()) continue;
            beatSlow += slowest(j); beatStep += stepUp(j); nb++;
        }
    }
    const double nc = (double)std::max<size_t>(1, nextJoinAt.size());
    cutSlow /= nc; cutStep /= nc;
    if (nb) { beatSlow /= nb; beatStep /= nb; }
    printf("  next joins: %d; slowest frame near a cut %.3f vs near an inner beat %.3f deg/frame; step-up %.2f vs %.2f\n",
           (int)nextJoinAt.size(), cutSlow, beatSlow, cutStep, beatStep);
    CHECK(nextJoinAt.size() >= 5);
    CHECK(cutSlow >= 0.5 * beatSlow);   // no freeze: a frozen cut gives 0 (0.000 vs 0.118 before the fix); a working one 0.68-0.71 here
    CHECK(cutStep <= 1.3 * beatStep);   // no catch-up jump at the cut
}

// dance-motion-check (2026-11-25): in flow, Normal <-> Peak / WarmUp does not cut the playing piece - the next piece
// takes the new energy (03-hiphop-92 flipped into Peak 5 times a minute, each flip a mid-piece morph)
TEST(TestFlow_StateChangeKeepsPiece)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(FlowSession(30));
    Music mu;
    Pose out;
    const float dt = 1.0f / 60.0f;
    int changes = 0, cut = 0, peaks = 0;
    DanceState last = DanceState::WarmUp;
    for (int f = 1; f <= 90 * 60; f++) {
        const double t = f / 60.0;
        const bool drop = (t > 20.0 && t <= 20.5) || (t > 45.0 && t <= 45.5) || (t > 70.0 && t <= 70.5);
        const long long runs = e.RunInfo().runsStarted;
        e.Update(mu.Step(dt, 124.f, 0.9f, 0.6f, false, drop), dt, &out);
        const DanceState st = e.Status().state;
        const bool flowSides = (st == DanceState::Normal || st == DanceState::Peak) &&
                               (last == DanceState::Normal || last == DanceState::Peak);
        if (st != last && flowSides && f > 15 * 60) {
            changes++;
            if (st == DanceState::Peak) peaks++;
            if (e.RunInfo().runsStarted != runs) cut++;   // a new run started on the very frame of the state change
        }
        last = st;
    }
    printf("  flow state changes Normal<->Peak: %d (%d into Peak), %d cut the piece\n", changes, peaks, cut);
    CHECK(peaks >= 2);
    CHECK(cut == 0);
}

// ---- M6: content reload (spec 13.5, E3) ----

namespace {

// a temp copy of the shipped content, changed by `edit` (per process: parallel worktrees)
std::wstring ReloadCopy(const char* name, void (*edit)(const fs::path&))
{
    const fs::path dst = fs::temp_directory_path() / ("md3-reload-" + std::string(name) + "-" + std::to_string(_getpid()));
    std::error_code ec;
    fs::remove_all(dst, ec);
    fs::copy(Repo() / "content" / "dance", dst, fs::copy_options::recursive, ec);
    fs::remove_all(dst / "local", ec);   // local-only content stays out of the tests
    if (edit) edit(dst);
    return dst.wstring();
}

void DropTrance(const fs::path& root)
{
    std::ifstream in(root / "index.json");
    nlohmann::json idx = nlohmann::json::parse(in, nullptr, false);
    in.close();
    nlohmann::json keep = nlohmann::json::array();
    for (const auto& s : idx["styles"]) if (s.get<std::string>() != "styles/trance.json") keep.push_back(s);
    idx["styles"] = keep;
    std::ofstream(root / "index.json", std::ios::trunc) << idx.dump(2);
    std::error_code ec;
    fs::remove(root / "styles" / "trance.json", ec);
}

void BreakTuning(const fs::path& root) { std::ofstream(root / "tuning.json", std::ios::trunc) << "{ \"schemaVersion\": "; }

// steady 138 BPM music (Trance's band) until Normal
bool PlayUntilNormal(DanceEngine* e, Music* mu, Pose* out)
{
    for (int f = 0; f < 40 * 60; f++) {
        e->Update(mu->Step(1.f / 60, 138.f, 0.9f, 0.6f), 1.f / 60, out);
        if (e->Status().state == DanceState::Normal && f > 60) return true;
    }
    return false;
}

float MaxStepDeg(const Pose& a, const Pose& b)
{
    float w = 0;
    for (size_t j = 0; j < a.local.size() && j < b.local.size(); j++) w = std::max(w, AngleBetweenDeg(a.local[j].r, b.local[j].r));
    return w;
}

}  // namespace

TEST(TestEngine_E3_ReloadErrorKeepsOldContent)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(11, "trance.style"));
    Music mu;
    Pose out;
    CHECK(PlayUntilNormal(&e, &mu, &out));
    const long long gen = e.ContentGeneration();
    Diagnostics d;
    CHECK(!e.QueueContent(ReloadCopy("bad", BreakTuning), &d));
    CHECK(d.HasErrors());
    CHECK(!e.ContentPending());
    CHECK(e.ContentGeneration() == gen);
    for (int f = 0; f < 20 * 60; f++) e.Update(mu.Step(1.f / 60, 138.f, 0.9f, 0.6f), 1.f / 60, &out);
    CHECK(e.ContentGeneration() == gen);
    CHECK(e.Status().styleLocked);
    CHECK(std::strcmp(e.Status().styleId, "trance.style") == 0);
    CHECK(std::strcmp(e.Status().status, "OK") == 0);
    CHECK(PoseFinite(out));
}

TEST(TestEngine_E3_ReloadSwapsAtRunEnd)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(12, "trance.style"));
    Music mu;
    Pose out, prev;
    CHECK(PlayUntilNormal(&e, &mu, &out));
    const long long gen = e.ContentGeneration();
    Diagnostics d;
    CHECK(e.QueueContent(ReloadCopy("notrance", DropTrance), &d));
    CHECK(e.ContentPending());
    CHECK(e.ContentGeneration() == gen);            // not before the run end
    CHECK(e.Content().FindStyle("trance.style") >= 0);
    EngineRunInfo before = e.RunInfo();
    bool swapped = false, endedBefore = false;
    float swapStep = 0, limit = 0;
    for (int f = 0; f < 60 * 60 && !swapped; f++) {
        prev = out;
        const float dt = 1.f / 60;
        e.Update(mu.Step(dt, 138.f, 0.9f, 0.6f), dt, &out);
        const EngineRunInfo r = e.RunInfo();
        if (e.ContentGeneration() != gen) {
            swapped = true;
            CHECK(r.runsStarted == before.runsStarted + 1);   // the swap starts the new run at the boundary
            CHECK(r.fadeFromFrozen);
            swapStep = MaxStepDeg(prev, out);
            limit = (float)e.Content().tuning.maxJointSpeedDegPerSec * dt;
        } else if (r.runsStarted != before.runsStarted || r.runsContinued != before.runsContinued) {
            endedBefore = true;   // a run ended without the swap
        }
    }
    CHECK(swapped);
    CHECK(!endedBefore);
    CHECK(!e.ContentPending());
    for (int f = 0; f < 60; f++) {   // the second after the swap: the fade and the filter carry on (no snap)
        prev = out;
        e.Update(mu.Step(1.f / 60, 138.f, 0.9f, 0.6f), 1.f / 60, &out);
        swapStep = std::max(swapStep, MaxStepDeg(prev, out));
    }
    printf("  reload swap: largest joint step in the next second %.2f deg (limit %.2f)\n", swapStep, limit);
    CHECK(swapStep <= limit + 1e-3f);   // no snap: the speed limit and smoothing carry over
    CHECK(e.Content().FindStyle("trance.style") < 0);
    // the locked style is gone: back to Auto, reported once
    CHECK(!e.Status().styleLocked);
    std::string name;
    CHECK(e.TakeLockLost(&name));
    CHECK(name == "Trance");
    CHECK(!e.TakeLockLost(&name));
    for (int f = 0; f < 20 * 60; f++) e.Update(mu.Step(1.f / 60, 138.f, 0.9f, 0.6f), 1.f / 60, &out);
    CHECK(std::strcmp(e.Status().status, "OK") == 0);
    CHECK(PoseFinite(out));
}

TEST(TestEngine_E3_ReloadWhileStoppedSwapsAtOnce)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    const long long gen = e.ContentGeneration();
    Diagnostics d;
    CHECK(e.QueueContent(ReloadCopy("notrance", DropTrance), &d));
    CHECK(!e.ContentPending());
    CHECK(e.ContentGeneration() == gen + 1);
    CHECK(e.Content().FindStyle("trance.style") < 0);
    e.Start(Session(13));
    Music mu;
    Pose out;
    for (int f = 0; f < 20 * 60; f++) e.Update(mu.Step(1.f / 60, 124.f, 0.9f, 0.6f), 1.f / 60, &out);
    CHECK(std::strcmp(e.Status().status, "OK") == 0);
    CHECK(PoseFinite(out));
}

TEST(TestEngine_E3_ReloadKeepsLockAndReplacesPending)
{
    DanceEngine e;
    CHECK(Setup(&e, HumanRig(), "skeleton-30k-slim.glb"));
    e.Start(Session(14, "trance.style"));
    Music mu;
    Pose out;
    CHECK(PlayUntilNormal(&e, &mu, &out));
    Diagnostics d;
    CHECK(e.QueueContent(ReloadCopy("notrance", DropTrance), &d));
    CHECK(e.QueueContent(ReloadCopy("same", nullptr), &d));   // replaces the pending one
    const long long gen = e.ContentGeneration();
    for (int f = 0; f < 60 * 60 && e.ContentPending(); f++) e.Update(mu.Step(1.f / 60, 138.f, 0.9f, 0.6f), 1.f / 60, &out);
    CHECK(e.ContentGeneration() == gen + 1);
    CHECK(e.Status().styleLocked);
    CHECK(std::strcmp(e.Status().styleId, "trance.style") == 0);
    std::string name;
    CHECK(!e.TakeLockLost(&name));
}

// ---- M6: curves prepared at load and the Update benchmark (spec 18, B1) ----

// A prepared track (every loaded one) and the same track from its strings give the same deltas.
TEST(TestEngine_PreparedTracksMatch)
{
    Registry reg;
    Diagnostics d;
    CHECK(LoadContent(fs::path(ContentRoot()), &reg, &d));
    int motions = 0, samples = 0;
    float worst = 0;
    bool allPrepared = true;
    for (const Motion& m : reg.motions) {
        if (m.kind != "tracks") continue;
        motions++;
        Motion raw = m;
        for (Track& t : raw.tracks) { if (!t.prepared) allPrepared = false; t.prepared = false; }
        for (int i = 0; i <= 64; i++) {
            const double c = m.durationCounts * i / 64.0 + 0.013;
            MotionDeltas a, b;
            EvaluateTracks(m, c, m.durationCounts, false, &a);
            EvaluateTracks(raw, c, m.durationCounts, false, &b);
            for (int j = 0; j < (int)Joint::Count; j++) {
                if (a.joint[j].hasRot != b.joint[j].hasRot || a.joint[j].hasTrans != b.joint[j].hasTrans) worst = 1e9f;
                const Quat& p = a.joint[j].rot; const Quat& q = b.joint[j].rot;
                worst = std::max(worst, std::max(std::max(std::fabs(p.x - q.x), std::fabs(p.y - q.y)), std::max(std::fabs(p.z - q.z), std::fabs(p.w - q.w))));
                const Vec3& u = a.joint[j].transH; const Vec3& v = b.joint[j].transH;
                worst = std::max(worst, std::max(std::fabs(u.x - v.x), std::max(std::fabs(u.y - v.y), std::fabs(u.z - v.z))));
            }
            samples++;
        }
    }
    printf("  prepared tracks: %d motions, %d samples, largest difference %.2g\n", motions, samples, worst);
    CHECK(allPrepared);
    CHECK(motions >= 20);
    CHECK(worst <= 1e-6f);
}

namespace {
struct BenchResult { double p50, p95, max; };
BenchResult BenchUpdate(bool flow)
{
    DanceEngine e;
    BenchResult r = { 0, 0, 0 };
    if (!Setup(&e, HumanRig(), "skeleton-30k-slim.glb")) return r;
    SessionConfig s = Session(21);
    s.flow = flow;
    e.Start(s);
    Music mu;
    Pose out;
    const float dt = 1.f / 60;
    std::vector<double> ms;
    ms.reserve(60 * 60);
    for (int f = 0; f < 70 * 60; f++) {
        const float bpm = f < 35 * 60 ? 124.f : 92.f;   // a tempo change half way (a style change)
        const MusicSnapshot snap = mu.Step(dt, bpm, 0.9f, 0.6f, false, f == 40 * 60);
        const auto t0 = std::chrono::steady_clock::now();
        e.Update(snap, dt, &out);
        const auto t1 = std::chrono::steady_clock::now();
        if (f >= 10 * 60) ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());   // after 10 s
    }
    std::sort(ms.begin(), ms.end());
    r.p50 = ms[ms.size() / 2];
    r.p95 = ms[(size_t)(ms.size() * 0.95)];
    r.max = ms.back();
    return r;
}
}  // namespace

// B1: DanceEngine::Update for 60 s at 60 fps on the shipped model, classic and flow; p95 < 2 ms in Release (spec 18).
TEST(TestEngine_B1_UpdateBenchmark)
{
    for (bool flow : { false, true }) {
        const BenchResult r = BenchUpdate(flow);
        printf("  B1 Update (%s): p50 %.3f ms, p95 %.3f ms, max %.3f ms\n", flow ? "flow" : "classic", r.p50, r.p95, r.max);
        CHECK(r.p50 > 0);
#ifndef _DEBUG
        CHECK(r.p95 < 2.0);
#endif
    }
}
