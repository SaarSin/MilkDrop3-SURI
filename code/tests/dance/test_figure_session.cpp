// test_figure_session.cpp
//
// Phase 17 M5 Task 5: FigureSession (figure/figure_session.*), the pure glue between the model, the content, the beat
// tracker, the engine and the skinning, plus LoadCharacterFile (dance/content.*). Covers the model search (plan ruling
// 3), the load order and its toasts (rulings 7, 8, 24), the frame order (architecture.md), the per-frame allocation
// rule (spec 3, 18), E4 (spec 16, 20) and Review Focus 1 to 5. Runs on the shipped model and content/dance, and on
// temp copies under %TEMP% (per-process names, removed by each test).

#include "../mini_test.h"
#include "alloc_count.h"
#include "gltf_builder.h"
#include "dance/beat_tracker.h"
#include "dance/content.h"
#include "dance/engine.h"
#include "figure/figure_model.h"
#include "figure/figure_session.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <process.h>   // _getpid: per-process temp names (parallel worktrees)
#include <string>
#include <vector>

using namespace dance;
using namespace gltf_test;
namespace fs = std::filesystem;

namespace {

fs::path Repo() { return fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path(); }
fs::path RepoModelFile() { return Repo() / "content" / "models" / "skeleton" / "skeleton-30k-slim.glb"; }

// The models folder the session searches holds only the shipped model, copied once to %TEMP%: an
// untracked .glb in the working tree's content/models (for example the original Meshy file, which
// sorts first) would otherwise be picked instead.
fs::path ShippedModels()
{
    struct Copy {
        fs::path d;
        Copy()
        {
            d = fs::temp_directory_path() / ("md3-figsess-models-" + std::to_string(_getpid()));
            std::error_code ec;
            fs::remove_all(d, ec);
            fs::create_directories(d / "skeleton", ec);
            fs::copy_file(RepoModelFile(), d / "skeleton" / "skeleton-30k-slim.glb", ec);
        }
        ~Copy() { std::error_code ec; fs::remove_all(d, ec); }
    };
    static const Copy copy;
    return copy.d;
}
fs::path ShippedContent() { return Repo() / "content" / "dance"; }
fs::path ShippedModelFile() { return ShippedModels() / "skeleton" / "skeleton-30k-slim.glb"; }

// A folder under %TEMP%, removed when the test ends.
struct TempDir {
    fs::path path;
    explicit TempDir(const char* name)
    {
        path = fs::temp_directory_path() / (std::string("md3-figsess-") + name + "-" + std::to_string(_getpid()));
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
};

bool WriteFile(const fs::path& p, const void* data, size_t n)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary);
    if (!f) return false;
    f.write((const char*)data, (std::streamsize)n);
    return (bool)f;
}
bool WriteText(const fs::path& p, const std::string& s) { return WriteFile(p, s.data(), s.size()); }

std::vector<unsigned char> ReadBytes(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return std::vector<unsigned char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

bool CopyContent(const fs::path& dst)
{
    std::error_code ec;
    fs::copy(ShippedContent(), dst, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    return !ec;
}

bool StartsWith(const std::string& s, const char* p) { return s.compare(0, std::strlen(p), p) == 0; }
bool Contains(const std::string& s, const char* p) { return s.find(p) != std::string::npos; }

// The 124 BPM synthetic levels (the click train of test_beat.cpp): one loud frame per beat, quiet in between.
struct Levels {
    double bpm, fps, t = 0;
    long lastBeat = -1;
    Levels(double b = 124.0, double f = 60.0) : bpm(b), fps(f) {}
    FigureFrameInput Next(float dt = -1.f, bool silent = false)
    {
        if (dt < 0.f) dt = (float)(1.0 / fps);
        t += (double)dt;
        const long beat = (long)std::floor(t * bpm / 60.0);
        const bool click = beat != lastBeat;
        lastBeat = beat;
        FigureFrameInput in;
        if (silent) { in.bass = in.mid = in.treb = 0.f; }
        else if (click) { in.bass = 1.0f; in.mid = 0.6f; in.treb = 0.4f; }
        else { in.bass = 0.1f; in.mid = 0.1f; in.treb = 0.05f; }
        in.dtSec = dt;
        in.wave[0] = 0.2f; in.wave[1] = 0.6f; in.wave[2] = 1.0f;
        in.bassRel = click ? 1.4f : 0.9f;
        return in;
    }
};

bool AllFinite(const std::vector<float>& v)
{
    for (float x : v) if (!std::isfinite(x)) return false;
    return true;
}

bool SameBytes(const Pose& a, const Pose& b)
{
    return a.local.size() == b.local.size() &&
           (a.local.empty() || std::memcmp(a.local.data(), b.local.data(), a.local.size() * sizeof(JointPose)) == 0);
}

bool LogHas(const FigureLoadResult& r, const char* text)
{
    for (const std::string& l : r.log) if (Contains(l, text)) return true;
    return false;
}

// A MakeGltf model as a .glb file whose joints are renamed; clips = false drops the animation.
std::string TinyModel(const char* root, const char* mid, const char* tip, bool clips)
{
    Opts o;
    o.glb = true;
    Bytes bin;
    std::string j = MakeGltf(o, &bin);
    auto rename = [&](const char* from, const char* to) {
        const std::string f = std::string("\"name\":\"") + from + "\"";
        const size_t p = j.find(f);
        if (p != std::string::npos) j.replace(p, f.size(), std::string("\"name\":\"") + to + "\"");
    };
    rename("root", root);
    rename("mid", mid);
    rename("tip", tip);
    if (!clips) {
        const size_t a = j.find("\"animations\":");
        const size_t b = j.find("\"scenes\":");
        if (a != std::string::npos && b != std::string::npos && a < b) j.erase(a, b - a);
    }
    const Bytes g = Glb(j, bin);
    return std::string(g.begin(), g.end());
}

}  // namespace

// ---- LoadCharacterFile (5.2 step 1) ---------------------------------------------------------------

TEST(TestFigureSession_LoadCharacterFile)
{
    TempDir tmp("charfile");
    Character c; Diagnostics d;
    CHECK(WriteText(tmp.path / "ok.dance.json",
        "{\"schemaVersion\":\"3.1.0\",\"id\":\"char.mine\",\"joints\":{\"Head\":{\"bone\":\"mixamorig:Head\"}},"
        "\"fallback\":[\"core.head-nod\"]}"));
    CHECK(LoadCharacterFile(tmp.path / "ok.dance.json", &c, &d));
    CHECK(d.items.empty());
    CHECK(c.id == "char.mine");
    CHECK(c.hasJoint[(int)Joint::Head] && c.joints[(int)Joint::Head].bone == "mixamorig:Head");

    Character u; Diagnostics du;
    u.id = "untouched";
    CHECK(WriteText(tmp.path / "bad.dance.json", "{\"schemaVersion\":\"3.1.0\",\"id\":\"char.bad\",\"joints\":{\"Head\":{\"bone\":\"h\"}},\"color\":1}"));
    CHECK(!LoadCharacterFile(tmp.path / "bad.dance.json", &u, &du));
    CHECK(u.id == "untouched");
    CHECK(du.items.size() == 1 && du.items[0].code == "UNKNOWN_FIELD" && du.items[0].file == "bad.dance.json");

    Diagnostics dp;
    CHECK(WriteText(tmp.path / "parse.dance.json", "{ broken"));
    CHECK(!LoadCharacterFile(tmp.path / "parse.dance.json", &u, &dp));
    CHECK(!dp.items.empty() && dp.items[0].code == "PARSE_ERROR");

    Diagnostics dl;
    std::string big = "{\"schemaVersion\":\"3.1.0\",\"id\":\"char.big\",\"joints\":{\"Head\":{\"bone\":\"h\"}}}";
    big.append(1100 * 1024, ' ');
    CHECK(WriteText(tmp.path / "big.dance.json", big));
    CHECK(!LoadCharacterFile(tmp.path / "big.dance.json", &u, &dl));
    CHECK(!dl.items.empty() && dl.items[0].code == "TOO_LARGE");

    Diagnostics dm;
    CHECK(!LoadCharacterFile(tmp.path / "missing.dance.json", &u, &dm));
    CHECK(!dm.items.empty());
}

// ---- loading ----------------------------------------------------------------------------------------

TEST(TestFigureSession_LoadShipped)
{
    FigureSession s;
    const FigureLoadResult r = s.Load(ShippedModels(), ShippedContent());
    CHECK(r.ok);
    if (!r.ok) { printf("  toast: %s\n%s", r.toast.c_str(), r.errorsText.c_str()); return; }
    CHECK(s.Loaded());
    CHECK(r.toast.empty() && r.errorsText.empty());
    CHECK(LogHas(r, "descriptor mixamo"));
    CHECK(LogHas(r, "skeleton-30k-slim.glb"));
    CHECK(LogHas(r, "usable motions"));
    const char* ids[7] = { "house.style", "hiphop.style", "chillout.style", "trance.style", "deephouse.style",
                           "aistpop.style", "aisthouse.style" };
    CHECK(s.DanceStyleCount() == 7);
    for (int i = 0; i < 7 && i < s.DanceStyleCount(); i++) CHECK(s.DanceStyleId(i) == ids[i]);
    CHECK(s.DanceStyleName(0) == "House");
    CHECK(s.DanceStyleId(7).empty() && s.DanceStyleName(-1).empty());
    // SURI (spike): the dances of a style (its pool order) and their menu names
    CHECK(s.DanceCount(0) == 13 && s.DanceCount(1) == 17 && s.DanceCount(-1) == 0 && s.DanceCount(7) == 0);
    CHECK(s.DanceId(0, 0) == "house.basic-eight" && s.DanceName(0, 0) == "Basic eight");   // derived from the id
    CHECK(s.DanceId(0, 5) == "rokoko.party-full" && s.DanceName(0, 5) == "NPC Dancing Party (full dance)");
    CHECK(s.DanceId(0, 13).empty() && s.DanceName(0, 13).empty());
    const FigurePlacement p = s.Placement();
    CHECK(std::isfinite(p.scale) && p.scale > 0.f);
    for (int k = 0; k < 3; k++) CHECK(std::isfinite(p.offset[k]));
    CHECK(s.Positions().size() == s.Model().vertices.size() * 3 && !s.Positions().empty());
    CHECK(s.Normals().size() == s.Positions().size());
    CHECK(AllFinite(s.Positions()));
    CHECK(s.LoadCount() == 1);
    // ruling 24: a second Load returns the cached result
    const FigureLoadResult r2 = s.Load(ShippedModels(), ShippedContent());
    CHECK(r2.ok && s.LoadCount() == 1 && r2.log == r.log);
}

// Frame order (architecture.md): tracker.Add -> one Snapshot(latencyMs) -> engine.Update, dt passed unchanged.
TEST(TestFigureSession_FrameOrderMatchesEngine)
{
    FigureSession s;
    CHECK(s.Load(ShippedModels(), ShippedContent()).ok);
    if (!s.Loaded()) return;
    RigModel rig;
    MakeRigModel(s.Model(), &rig);
    DanceEngine e;
    Diagnostics d;
    CHECK(e.LoadContent(ShippedContent().wstring(), &d));
    CHECK(e.RegisterCharacter(rig, nullptr, "skeleton-30k-slim.glb").status == "OK");
    SessionConfig cfg;
    cfg.styleId = ""; cfg.seed = 7; cfg.activity = 0.65f;
    cfg.flow = s.Flow();   // the session's dance mode (flow by default)
    e.Start(cfg);
    s.Start("", 7, 0.65f);
    BeatTracker bt;
    Pose hand;
    const float latency = (float)s.TuningProfile().latencyMs;
    Levels lv;
    int differ = 0;
    const int frames = 30 * 60;
    for (int f = 0; f < frames; f++) {
        const FigureFrameInput in = lv.Next();
        s.Update(in);
        bt.Add(in.bass, in.mid, in.treb, in.dtSec);
        const MusicSnapshot snap = bt.Snapshot(latency);
        e.Update(snap, in.dtSec, &hand);
        if (!SameBytes(s.LastPose(), hand)) differ++;
    }
    CHECK(differ == 0);
    CHECK(s.Card().bpm > 100.f);   // the tracker really drove the session
}

TEST(TestFigureSession_UpdateNoAllocation)
{
    FigureSession s;
    CHECK(s.Load(ShippedModels(), ShippedContent()).ok);
    if (!s.Loaded()) return;
    s.Start("", 11, 0.65f);
    Levels lv;
    const int frames = 2 * 60 * 60;
    g_testNewCount = 0;
    g_testCountNew = true;
    bool finite = true;
    for (int f = 0; f < frames; f++) {
        const bool silent = f >= 50 * 60 && f < 60 * 60;   // 10 s of silence in the middle: state changes
        s.Update(lv.Next(-1.f, silent));
        s.Skin();
        if ((f % 600) == 0 && !AllFinite(s.Positions())) finite = false;
    }
    g_testCountNew = false;
    CHECK(g_testNewCount == 0);
    if (g_testNewCount) printf("  allocations: %ld\n", g_testNewCount);
    CHECK(finite);
}

// Review Focus 1: the figure flips off and on quickly. No reload, a clean new session, no allocation after the first
// Start.
TEST(TestFigureSession_StopStartNoReload)
{
    FigureSession s;
    CHECK(s.Load(ShippedModels(), ShippedContent()).ok);
    if (!s.Loaded()) return;
    const std::string autoStyle, house = "house.style";
    s.Start(autoStyle, 1, 0.65f);
    Levels lv;
    long allocs = 0;
    bool finite = true;
    for (int cycle = 0; cycle < 20; cycle++) {
        g_testNewCount = 0;
        g_testCountNew = true;
        s.Stop();
        s.Start((cycle % 2) ? house : autoStyle, (uint64_t)cycle + 2, 0.65f);
        CHECK(s.Glow() == 0.f);
        for (int f = 0; f < 60; f++) { s.Update(lv.Next()); s.Skin(); }
        g_testCountNew = false;
        allocs += g_testNewCount;
        if (!AllFinite(s.Positions())) finite = false;
        // the plugin's turn-on calls Load again: served from the cache
        CHECK(s.Load(ShippedModels(), ShippedContent()).ok);
    }
    CHECK(allocs == 0);
    if (allocs) printf("  allocations: %ld\n", allocs);
    CHECK(s.LoadCount() == 1);
    CHECK(finite);
}

// Review Focus 2: broken content at turn-on: one toast, a readable dance-errors.txt, the figure off, a retry later.
TEST(TestFigureSession_BadContentReported)
{
    TempDir tmp("badcontent");
    const fs::path content = tmp.path / "dance";
    CHECK(CopyContent(content));
    CHECK(WriteText(content / "styles" / "house.json", "{ \"schemaVersion\": \"3.1.0\", broken"));
    FigureSession s;
    const FigureLoadResult r = s.Load(ShippedModels(), content);
    CHECK(!r.ok);
    CHECK(r.toast == "dance content has errors (see dance-errors.txt)");
    CHECK(StartsWith(r.errorsText, "PARSE_ERROR"));
    CHECK(Contains(r.errorsText, "styles/house.json"));
    CHECK(!s.Loaded());
    s.Start("", 1, 0.65f);   // nothing to start
    s.Update(Levels().Next());
    CHECK(!s.Started());
    // the next toggle tries again
    const FigureLoadResult r2 = s.Load(ShippedModels(), ShippedContent());
    CHECK(r2.ok && s.Loaded() && s.LoadCount() == 2);
}

// Review Focus 2 (ruling 8): a sidecar with errors is reported like content errors.
TEST(TestFigureSession_BadSidecarReported)
{
    TempDir tmp("badsidecar");
    const fs::path models = tmp.path / "models";
    std::error_code ec;
    fs::create_directories(models / "skeleton", ec);
    fs::copy_file(ShippedModelFile(), models / "skeleton" / "skeleton-30k-slim.glb", ec);
    CHECK(!ec);
    const fs::path sidecar = models / "skeleton" / "skeleton-30k-slim.dance.json";
    const std::string good =
        "{\"schemaVersion\":\"3.1.0\",\"id\":\"char.skeleton\",\"joints\":{"
        "\"Hips\":{\"bone\":\"mixamorig:Hips\"},\"Spine\":{\"bone\":\"mixamorig:Spine\"},\"Head\":{\"bone\":\"mixamorig:Head\"}},"
        "\"fallback\":[\"core.sway\"]";
    CHECK(WriteText(sidecar, good + ",\"glow\":2}"));
    FigureSession s;
    const FigureLoadResult r = s.Load(models, ShippedContent());
    CHECK(!r.ok);
    CHECK(r.toast == "dance content has errors (see dance-errors.txt)");
    CHECK(StartsWith(r.errorsText, "UNKNOWN_FIELD"));
    CHECK(Contains(r.errorsText, "skeleton-30k-slim.dance.json"));

    // an unknown fallback motion: the cross-file check of a content character
    CHECK(WriteText(sidecar, "{\"schemaVersion\":\"3.1.0\",\"id\":\"char.skeleton\",\"joints\":{\"Head\":{\"bone\":\"Head\"}},"
                             "\"fallback\":[\"core.swayy\"]}"));
    const FigureLoadResult r2 = s.Load(models, ShippedContent());
    CHECK(!r2.ok && StartsWith(r2.errorsText, "UNKNOWN_REFERENCE"));

    // fixed: the sidecar wins (5.2 step 1)
    CHECK(WriteText(sidecar, good + "}"));
    const FigureLoadResult r3 = s.Load(models, ShippedContent());
    CHECK(r3.ok);
    CHECK(LogHas(r3, "descriptor sidecar"));
}

// SURI (dancer): the shipped dancer loads with the shipped content, binds as Mixamo with its Idle_02 neutral, and
// dances (finite, moving vertices).
TEST(TestFigureSession_LoadDancer)
{
    TempDir tmp("dancer");
    const fs::path models = tmp.path / "models";
    std::error_code ec;
    fs::create_directories(models / "dancer", ec);
    fs::copy_file(Repo() / "content" / "models" / "dancer" / "dancer-30k-slim.glb", models / "dancer" / "dancer-30k-slim.glb", ec);
    CHECK(!ec);
    FigureSession s;
    const FigureLoadResult r = s.Load(models / "dancer", ShippedContent());
    CHECK(r.ok);
    if (!r.ok) { printf("  toast: %s\n%s", r.toast.c_str(), r.errorsText.c_str()); return; }
    CHECK(LogHas(r, "descriptor mixamo"));
    CHECK(LogHas(r, "dancer-30k-slim.glb"));
    CHECK(s.DanceStyleCount() == 7);
    s.Start(std::string(), 7, 0.5f);
    std::vector<float> first;
    for (int f = 0; f < 240; f++) {
        FigureFrameInput in = {};
        in.bass = (f % 30 < 3) ? 2.f : 0.6f; in.mid = 0.8f; in.treb = 0.7f; in.dtSec = 1.f / 60.f; in.bassRel = 1.f;
        s.Update(in);
        if (f == 0) { s.Skin(); first = s.Positions(); }
    }
    s.Skin();
    CHECK(AllFinite(s.Positions()));
    CHECK(s.Positions().size() == first.size() && !first.empty());
    float moved = 0.f;
    for (size_t i = 0; i < first.size() && i < s.Positions().size(); i++) { const float d = std::fabs(first[i] - s.Positions()[i]); if (d > moved) moved = d; }
    CHECK(moved > 1e-3f);
}

// SURI (dancer): the characters are the models\ subfolders that hold a model; the saved choice, else skeleton,
// else the first; a missing choice falls back; with no subfolders the models folder itself is searched.
TEST(TestFigureSession_Characters)
{
    TempDir tmp("chars");
    const fs::path root = tmp.path / "models";
    std::error_code ec;
    CHECK(WriteText(root / "Skeleton" / "s.glb", "x"));
    CHECK(WriteText(root / "dancer" / "deep" / "d.GLB", "x"));
    CHECK(WriteText(root / "robot" / "notes.txt", "x"));   // no model: not a character
    fs::create_directories(root / "box.glb", ec);           // a directory named *.glb: not a character
    CHECK(WriteText(root / "loose.glb", "x"));              // a model straight in models\ is not a character
    const std::vector<std::wstring> names = ListFigureCharacters(root);
    CHECK(names.size() == 2);
    if (names.size() == 2) CHECK(names[0] == L"dancer" && names[1] == L"Skeleton");
    CHECK(ChooseFigureCharacter(names, L"") == 1);          // the default: skeleton, without case
    CHECK(ChooseFigureCharacter(names, L"DANCER") == 0);
    CHECK(ChooseFigureCharacter(names, L"gone") == 1);
    CHECK(ChooseFigureCharacter({ L"a", L"b" }, L"") == 0);
    CHECK(ChooseFigureCharacter({}, L"dancer") == -1);
    CHECK(FigureCharacterDir(root, L"dancer") == root / "dancer");
    CHECK(FigureCharacterDir(root, L"") == root / "Skeleton");
    const fs::path flat = tmp.path / "flat";
    CHECK(WriteText(flat / "only.glb", "x"));
    CHECK(ListFigureCharacters(flat).empty());
    CHECK(FigureCharacterDir(flat, L"dancer") == flat);
    CHECK(ListFigureCharacters(tmp.path / "missing").empty());
    CHECK(FigureCharacterLabel(L"dancer") == L"Dancer" && FigureCharacterLabel(L"Skeleton") == L"Skeleton");
    CHECK(FigureCharacterLabel(L"") == L"");
}

// Review Focus 4 (ruling 3): odd model folders.
TEST(TestFigureSession_ModelSearch)
{
    TempDir tmp("search");
    const fs::path root = tmp.path / "models";
    std::error_code ec;
    CHECK(WriteText(root / "b" / "Z.GLB", "x"));
    CHECK(WriteText(root / "a" / "y.glb", "x"));
    fs::create_directories(root / "a.glb", ec);   // a directory sorting before a/y.glb ('.' < '/'): skipped
    fs::path found;
    CHECK(FindFigureModel(root, &found));
    CHECK(found.lexically_relative(root).generic_wstring() == L"a/y.glb");

    // without case: "B/x.glb" sorts after "a/y.glb" although 'B' < 'a' as bytes
    const fs::path root2 = tmp.path / "models2";
    CHECK(WriteText(root2 / "B" / "x.glb", "x"));
    CHECK(WriteText(root2 / "a" / "y.glb", "x"));
    CHECK(FindFigureModel(root2, &found));
    CHECK(found.lexically_relative(root2).generic_wstring() == L"a/y.glb");

    // capitals only, and a non-ASCII folder
    const fs::path root3 = tmp.path / "models3";
    const fs::path uni = root3 / fs::path(L"\u00e4\u6a21\u578b") / "Figure.GLB";
    CHECK(WriteText(uni, "x"));
    CHECK(FindFigureModel(root3, &found));
    CHECK(found == uni);

    // only a directory named c.glb, an empty folder, a missing folder
    const fs::path dirOnly = tmp.path / "models4";
    fs::create_directories(dirOnly / "c.glb", ec);
    CHECK(!FindFigureModel(dirOnly, &found));
    const fs::path empty = tmp.path / "empty";
    fs::create_directories(empty, ec);
    CHECK(!FindFigureModel(empty, &found));
    CHECK(!FindFigureModel(tmp.path / "missing", &found));
    FigureSession s;
    const FigureLoadResult r = s.Load(empty, ShippedContent());
    CHECK(!r.ok && r.toast == "no model" && r.errorsText.empty());

    // a non-ASCII path loads end to end
    const fs::path uniModel = tmp.path / fs::path(L"m\u00f6dels") / fs::path(L"\u00e4") / "skeleton-30k-slim.glb";
    fs::create_directories(uniModel.parent_path(), ec);
    fs::copy_file(ShippedModelFile(), uniModel, ec);
    FigureSession su;
    CHECK(su.Load(uniModel.parent_path().parent_path(), ShippedContent()).ok);
}

// E4 (spec 16, 20): crafted inputs are rejected without a crash.
TEST(TestFigureSession_E4_CraftedInputs)
{
    TempDir tmp("e4");
    // a huge vertex count (accessors without a bufferView claim 100 million entries)
    {
        Opts o; o.glb = true;
        Bytes bin;
        std::string j = MakeGltf(o, &bin);
        const char* a0 = "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"";
        const char* n0 = "{\"componentType\":5126,\"count\":100000000,\"type\":\"VEC3\"";
        const size_t p = j.find(a0);
        CHECK(p != std::string::npos);
        if (p != std::string::npos) j.replace(p, std::strlen(a0), n0);
        const Bytes g = Glb(j, bin);
        const fs::path models = tmp.path / "huge";
        CHECK(WriteFile(models / "crafted.glb", g.data(), g.size()));
        FigureSession s;
        const FigureLoadResult r = s.Load(models, ShippedContent());
        CHECK(!r.ok && !r.toast.empty());
    }
    // an out-of-range accessor
    {
        Opts o; o.glb = true;
        Bytes bin;
        std::string j = MakeGltf(o, &bin);
        const size_t p = j.find("\"POSITION\":0");
        CHECK(p != std::string::npos);
        if (p != std::string::npos) j.replace(p, 12, "\"POSITION\":99");
        const Bytes g = Glb(j, bin);
        const fs::path models = tmp.path / "range";
        CHECK(WriteFile(models / "crafted.glb", g.data(), g.size()));
        FigureSession s;
        const FigureLoadResult r = s.Load(models, ShippedContent());
        CHECK(!r.ok && !r.toast.empty());
    }
    // a tuning.json over 1 MB
    {
        const fs::path content = tmp.path / "dance";
        CHECK(CopyContent(content));
        const std::vector<unsigned char> t = ReadBytes(ShippedContent() / "tuning.json");
        std::string text(t.begin(), t.end());
        text.append(1100 * 1024, ' ');
        CHECK(WriteText(content / "tuning.json", text));
        FigureSession s;
        const FigureLoadResult r = s.Load(ShippedModels(), content);
        CHECK(!r.ok);
        CHECK(r.toast == "dance content has errors (see dance-errors.txt)");
        CHECK(Contains(r.errorsText, "TOO_LARGE"));
    }
}

// E4: 100 seeded mutations (byte flips and truncations, seed 1) of the shipped model bytes.
TEST(TestFigureSession_E4_MutatedModel)
{
    const std::vector<unsigned char> orig = ReadBytes(ShippedModelFile());
    CHECK(orig.size() > 1000);
    if (orig.size() <= 1000) return;
    uint64_t state = 1;   // splitmix64, seed 1
    auto next = [&state]() {
        uint64_t z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    };
    int loaded = 0, rejected = 0, bad = 0;
    std::vector<unsigned char> m;
    for (int i = 0; i < 100; i++) {
        m = orig;
        const uint64_t kind = next() % 4;
        if (kind == 0) {
            m.resize((size_t)(next() % m.size()));   // truncation
        } else {
            // byte flips: half of the mutations aim at the header and the JSON chunk
            const size_t span = (kind == 1) ? (m.size() < 8192 ? m.size() : 8192) : m.size();
            const int flips = 1 + (int)(next() % 16);
            for (int k = 0; k < flips; k++) m[(size_t)(next() % span)] ^= (unsigned char)(1 + next() % 255);
        }
        FigureModel fm; std::string err;
        const bool ok = LoadFigureGlb(m.data(), m.size(), &fm, &err);
        if (ok) loaded++;
        else if (!err.empty()) rejected++;
        else bad++;
    }
    CHECK(bad == 0);
    CHECK(loaded + rejected == 100);
    printf("  mutations: %d loaded, %d rejected\n", loaded, rejected);
}

TEST(TestFigureSession_RigUnsupported)
{
    TempDir tmp("rig");
    const std::string g = TinyModel("TailRoot", "TailMid", "Tail", false);
    CHECK(WriteText(tmp.path / "tail.glb", g));
    FigureSession s;
    const FigureLoadResult r = s.Load(tmp.path, ShippedContent());
    CHECK(!r.ok);
    CHECK(r.toast == "this model cannot be posed");
    CHECK(r.errorsText.empty());
    CHECK(!s.Loaded());
}

// 13.2 step 4, ruling 7: a model whose only mapped joint has no usable motion stays on in the neutral pose, with
// one toast per session.
TEST(TestFigureSession_NoDanceToastOnce)
{
    TempDir tmp("nodance");
    const std::string g = TinyModel("root", "mid", "LeftHand", true);
    CHECK(WriteText(tmp.path / "hand.glb", g));
    FigureSession s;
    const FigureLoadResult r = s.Load(tmp.path, ShippedContent());
    CHECK(r.ok);
    if (!r.ok) { printf("  toast: %s\n", r.toast.c_str()); return; }
    CHECK(LogHas(r, "descriptor generic"));
    CHECK(!s.TakeNoDanceToast());   // not started
    s.Start("", 3, 0.65f);
    CHECK(s.TakeNoDanceToast());
    CHECK(!s.TakeNoDanceToast());
    Levels lv;
    for (int f = 0; f < 120; f++) { s.Update(lv.Next()); s.Skin(); }
    CHECK(!s.TakeNoDanceToast());
    CHECK(AllFinite(s.Positions()));
    s.Stop();
    s.Start("", 4, 0.65f);
    CHECK(s.TakeNoDanceToast());
    CHECK(!s.TakeNoDanceToast());
}

// Review Focus 3: one 1 s frame mid-dance.
TEST(TestFigureSession_HitchFrameFinite)
{
    FigureSession s;
    CHECK(s.Load(ShippedModels(), ShippedContent()).ok);
    if (!s.Loaded()) return;
    s.Start("", 5, 0.65f);
    const double limit = s.TuningProfile().maxJointSpeedDegPerSec * 1.01;
    Levels lv;
    Pose prev;          // empty until the first frame: the rest pose before Start is not the dance
    double worst = 0;   // the largest per-frame rotation as a share of the (1 % widened) limit
    int worstFrame = -1;
    bool finite = true;
    const int frames = 30 * 60;
    for (int f = 0; f < frames; f++) {
        const bool hitch = f == 20 * 60;
        const FigureFrameInput in = lv.Next(hitch ? 1.0f : -1.f);
        s.Update(in);
        if (hitch || f % 60 == 0) {
            s.Skin();
            if (!AllFinite(s.Positions()) || !AllFinite(s.Normals())) finite = false;
        }
        const Pose& p = s.LastPose();
        const double dt = in.dtSec > 0.25f ? 0.25 : (double)in.dtSec;   // the engine clamps dt (13.1)
        for (size_t j = 0; j < p.local.size() && j < prev.local.size(); j++) {
            const double r = AngleBetweenDeg(prev.local[j].r, p.local[j].r) / (limit * dt);
            if (r > worst) { worst = r; worstFrame = f; }
        }
        prev = p;
    }
    CHECK(finite);
    CHECK(worst <= 1.0);
    printf("  worst rotation step: %.3f of the limit (frame %d; the hitch is frame %d)\n", worst, worstFrame, 20 * 60);
}

// Review Focus 5: no audio (all-zero levels): Silence, finite output, the glow fades in.
TEST(TestFigureSession_NoAudioRestsInSilence)
{
    FigureSession s;
    CHECK(s.Load(ShippedModels(), ShippedContent()).ok);
    if (!s.Loaded()) return;
    s.Start("", 9, 0.65f);
    CHECK(s.Glow() == 0.f);
    bool finite = true, glowEarly = false;
    float glowAtHalf = 0.f;
    const float dt = 1.0f / 60.0f;
    for (int f = 1; f <= 60 * 60; f++) {
        FigureFrameInput in;
        in.bass = in.mid = in.treb = 0.f;
        in.dtSec = dt;
        in.wave[0] = in.wave[1] = in.wave[2] = 0.f;
        in.bassRel = 0.f;
        s.Update(in);
        if (f % 30 == 0) { s.Skin(); if (!AllFinite(s.Positions())) finite = false; }
        float c[3];
        s.Colour(c);
        for (int k = 0; k < 3; k++) if (!std::isfinite(c[k])) finite = false;
        if (!std::isfinite(s.Glow())) finite = false;
        if (f == 15 && s.Glow() >= 1.f) glowEarly = true;   // 0.25 s: still fading in
        if (f == 31) glowAtHalf = s.Glow();                  // just past 0.5 s
    }
    CHECK(finite);
    CHECK(!glowEarly);
    CHECK(glowAtHalf == 1.f);
    CHECK(s.Glow() == 1.f);
    const FigureCardInfo c = s.Card();
    CHECK(c.state == DanceState::Silence);
    CHECK(std::isfinite(c.bpm));
    float col[3];
    s.Colour(col);
    // a dark wave colour turns cyan at full brightness (the quiet bass may turn its hue a little)
    const float mx = col[0] > col[1] ? (col[0] > col[2] ? col[0] : col[2]) : (col[1] > col[2] ? col[1] : col[2]);
    CHECK(mx > 0.99f && mx <= 1.0001f);
}

// flow plan Task 7: a session dances flow by default (the card says so); SetFlow(false) switches to Classic at the
// next plan without a restart, SetFlow(true) back
TEST(TestFigureSession_FlowDefault)
{
    FigureSession s;
    CHECK(s.Load(ShippedModels(), ShippedContent()).ok);
    if (!s.Loaded()) return;
    CHECK(s.Flow());
    s.Start("", 17, 0.65f);
    Levels lv;
    int flowFrames[3] = {}, normal[3] = {};
    for (int f = 0; f < 120 * 60; f++) {
        const int phase = f < 40 * 60 ? 0 : f < 80 * 60 ? 1 : 2;
        if (f == 40 * 60) s.SetFlow(false);
        if (f == 80 * 60) s.SetFlow(true);
        s.Update(lv.Next());
        if (f % 30) continue;
        const FigureCardInfo c = s.Card();
        if (c.state != DanceState::Normal) continue;
        // a switch takes effect at the next plan: leave the first 10 s of each phase out
        if ((f % (40 * 60)) < 10 * 60) continue;
        normal[phase]++;
        if (c.flow) flowFrames[phase]++;
    }
    printf("  flow / Normal samples: flow on %d/%d, off %d/%d, on again %d/%d\n", flowFrames[0], normal[0],
           flowFrames[1], normal[1], flowFrames[2], normal[2]);
    CHECK(normal[0] > 0 && normal[1] > 0 && normal[2] > 0);
    CHECK(flowFrames[0] == normal[0]);
    CHECK(flowFrames[1] == 0);
    CHECK(flowFrames[2] == normal[2]);
    CHECK(s.Flow());
}

// Ruling 13: the card's phrase has no style prefix.
TEST(TestFigureSession_CardPhraseShort)
{
    FigureSession s;
    CHECK(s.Load(ShippedModels(), ShippedContent()).ok);
    if (!s.Loaded()) return;
    s.Start("", 13, 0.65f);
    Levels lv;
    int normal = 0, withPhrase = 0;
    bool dotted = false, badStyle = false, badBpm = false;
    for (int f = 0; f < 90 * 60; f++) {
        s.Update(lv.Next());
        if (f % 30) continue;
        const FigureCardInfo c = s.Card();
        if (c.state != DanceState::Normal) continue;
        normal++;
        if (c.phrase.find('.') != std::string::npos) dotted = true;
        if (!c.phrase.empty()) withPhrase++;
        bool known = false;
        for (int i = 0; i < s.DanceStyleCount(); i++) if (c.styleName == s.DanceStyleName(i)) known = true;
        if (!known && !badStyle) printf("  card style not a dance style: \"%s\" (phrase %s)\n", c.styleName.c_str(), c.phrase.c_str());
        if (!known) badStyle = true;
        if (std::fabs(c.bpm - 124.f) > 3.f) badBpm = true;
        CHECK(!c.locked);
    }
    CHECK(normal > 0);
    CHECK(withPhrase > 0);
    CHECK(!dotted);
    CHECK(!badStyle);
    CHECK(!badBpm);
}

// ---- M6: View > Figure > Reload dance content (spec 13.5) ----

namespace {
bool DropTranceStyle(const fs::path& content)
{
    const fs::path idx = content / "index.json";
    const std::vector<unsigned char> b = ReadBytes(idx);
    std::string s(b.begin(), b.end());
    const std::string entry = "\"styles/trance.json\", ";
    const size_t at = s.find(entry);
    if (at == std::string::npos) return false;
    s.erase(at, entry.size());
    std::error_code ec;
    fs::remove(content / "styles" / "trance.json", ec);
    return WriteText(idx, s);
}
int StyleIndex(const FigureSession& s, const char* id)
{
    for (int i = 0; i < s.DanceStyleCount(); i++) if (s.DanceStyleId(i) == id) return i;
    return -1;
}
}  // namespace

TEST(TestFigureSession_ReloadErrorKeepsContent)
{
    TempDir tmp("reloadbad");
    const fs::path content = tmp.path / "dance";
    CHECK(CopyContent(content));
    FigureSession s;
    CHECK(s.Load(ShippedModels(), content).ok);
    const int styles = s.DanceStyleCount();
    s.Start("", 1, 0.65f);
    Levels lv;
    for (int f = 0; f < 120; f++) s.Update(lv.Next());
    CHECK(WriteText(content / "styles" / "house.json", "{ \"schemaVersion\": \"3.1.0\", broken"));
    const FigureLoadResult r = s.Reload(ShippedModels(), content);
    CHECK(!r.ok);
    CHECK(r.toast == "dance content has errors (see dance-errors.txt)");
    CHECK(StartsWith(r.errorsText, "PARSE_ERROR"));
    CHECK(Contains(r.errorsText, "styles/house.json"));
    CHECK(s.Loaded() && s.Started());
    for (int f = 0; f < 30 * 60; f++) s.Update(lv.Next());
    CHECK(s.DanceStyleCount() == styles);
    CHECK(AllFinite(s.Positions()));
}

TEST(TestFigureSession_ReloadSwapsWhileDancing)
{
    TempDir tmp("reloadswap");
    const fs::path content = tmp.path / "dance";
    CHECK(CopyContent(content));
    FigureSession s;
    CHECK(s.Load(ShippedModels(), content).ok);
    const int styles = s.DanceStyleCount();
    CHECK(StyleIndex(s, "trance.style") >= 0);
    s.Start("trance.style", 2, 0.65f);
    Levels lv(138.0);
    for (int f = 0; f < 20 * 60; f++) s.Update(lv.Next());
    CHECK(DropTranceStyle(content));
    const FigureLoadResult r = s.Reload(ShippedModels(), content);
    CHECK(r.ok);
    CHECK(r.toast == "dance content reloaded");
    CHECK(s.DanceStyleCount() == styles);   // the old content dances on until the run end
    std::string lost;
    int f = 0;
    for (; f < 120 * 60 && s.DanceStyleCount() == styles; f++) s.Update(lv.Next());
    printf("  reload swapped after %.1f s\n", f / 60.0);
    CHECK(s.DanceStyleCount() == styles - 1);
    CHECK(StyleIndex(s, "trance.style") < 0);
    CHECK(s.TakeLockLost(&lost));
    CHECK(lost == "Trance");
    CHECK(!s.TakeLockLost(&lost));
    for (int k = 0; k < 10 * 60; k++) s.Update(lv.Next());
    s.Skin();
    CHECK(AllFinite(s.Positions()));
    CHECK(s.LoadCount() == 1);   // the model was not loaded again
}

TEST(TestFigureSession_ReloadStoppedOrNotLoaded)
{
    TempDir tmp("reloadstopped");
    const fs::path content = tmp.path / "dance";
    CHECK(CopyContent(content));
    FigureSession s;
    const FigureLoadResult first = s.Reload(ShippedModels(), content);   // not loaded yet: a full Load
    CHECK(first.ok && s.Loaded() && s.LoadCount() == 1);
    const int styles = s.DanceStyleCount();
    CHECK(DropTranceStyle(content));
    const FigureLoadResult r = s.Reload(ShippedModels(), content);
    CHECK(r.ok);
    CHECK(s.DanceStyleCount() == styles - 1);   // stopped: at once
    std::string lost;
    CHECK(!s.TakeLockLost(&lost));
    s.Start("", 3, 0.65f);
    Levels lv;
    for (int f = 0; f < 10 * 60; f++) s.Update(lv.Next());
    CHECK(s.Started());
}

// M6 (spec 18, B1): the session frame (tracker + engine) and the CPU skinning, measured separately; reported only
// (the skin runs once per preset step, at most 60 times a second)
TEST(TestFigureSession_B1_FrameAndSkinTimes)
{
    FigureSession s;
    if (!s.Load(ShippedModels(), ShippedContent()).ok) { CHECK(false); return; }
    s.Start("", 4, 0.65f);
    Levels lv;
    std::vector<double> upd, skin;
    for (int f = 0; f < 40 * 60; f++) {
        const FigureFrameInput in = lv.Next();
        const auto t0 = std::chrono::steady_clock::now();
        s.Update(in);
        const auto t1 = std::chrono::steady_clock::now();
        s.Skin();
        const auto t2 = std::chrono::steady_clock::now();
        if (f < 10 * 60) continue;
        upd.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
        skin.push_back(std::chrono::duration<double, std::milli>(t2 - t1).count());
    }
    std::sort(upd.begin(), upd.end());
    std::sort(skin.begin(), skin.end());
    printf("  B1 session Update: p50 %.3f ms, p95 %.3f ms; Skin (%d vertices): p50 %.3f ms, p95 %.3f ms\n",
           upd[upd.size() / 2], upd[(size_t)(upd.size() * 0.95)], (int)(s.Positions().size() / 3),
           skin[skin.size() / 2], skin[(size_t)(skin.size() * 0.95)]);
    CHECK(AllFinite(s.Positions()));
}
