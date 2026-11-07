// dance_preview.cpp
//
// Phase 17 M3a Task 6: pose-preview exporter (`unit_tests.exe --dance-preview <out.json> [phrase id]`) and its test.
// Plays every phrase of every style of content/dance on the shipped model (skeleton-30k-slim.glb) through
// PoseComposer for 16 counts at the middle of the style's bpmRange (activity 0.65, intensityFactor from a
// MusicalClock driven by synthetic perfect beats) and writes the poses as JSON for docs/dance/preview/index.html.
// Without the planner (M4) the layers come straight from the phrase: count-in-phrase = fmod(beats, lengthCounts);
// a layer is active while start <= count < end; its ClipPlayer is started when the layer becomes active.
//
// preview.json format (format 1), numbers rounded to 4 decimals:
//   { "format": 1, "model": "skeleton-30k-slim.glb", "activity": 0.65,
//     "clips": [ {
//        "style": "house.style", "styleName": "House",      // registry id and display name
//        "phrase": "house.basic-eight",                     // registry phrase id
//        "bpm": 122.5, "counts": 16,                        // tempo; length in counts: max(16, phrase length) rounded up
//                                                           // to a whole number of phrases
//        "frames": 245, "fps": 30.0,                        // duration = frames/fps = counts*60/bpm, so the clip
//                                                           // loops seamlessly (fps is ~30, not exactly 30)
//        "joints": ["mixamorig:Hips", ...],                 // model joint names, listed once per clip: only the
//                                                           // joints whose rotation ever differs from the rest
//                                                           // pose by more than 0.1 degrees; the others stay at rest
//        "rot": [x,y,z,w, ...],                             // frames * joints.length * 4: per frame, per listed joint,
//                                                           // the local rotation quaternion [x,y,z,w]
//        "hipsJoint": "mixamorig:Hips",                     // the joint that also translates
//        "hips": [x,y,z, ...] } ] }                         // frames * 3: its local translation (model units)

#include "../mini_test.h"
#include "dance/bind.h"
#include "dance/compose.h"
#include "dance/content_json.h"
#include "dance/music.h"
#include "dance/musical_clock.h"
#include "figure/figure_model.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using namespace dance;
namespace fs = std::filesystem;

namespace {

fs::path Repo() { return fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path(); }

void AppendNum(std::string* s, float v)
{
    char buf[48];
    int n = snprintf(buf, sizeof buf, "%.4f", (double)v);
    if (std::strcmp(buf, "-0.0000") == 0) { s->append("0"); return; }
    // trim trailing zeros ("0.5000" -> "0.5", "1.0000" -> "1")
    while (n > 1 && buf[n - 1] == '0') n--;
    if (n > 1 && buf[n - 1] == '.') n--;
    s->append(buf, n);
}

void AppendStr(std::string* s, const std::string& v)
{
    s->push_back('"');
    for (char c : v) {
        if (c == '"' || c == '\\') { s->push_back('\\'); s->push_back(c); }
        else if ((unsigned char)c < 0x20) s->push_back(' ');
        else s->push_back(c);
    }
    s->push_back('"');
}

unsigned MotionMask(const Motion& m)
{
    unsigned mask = 0;
    for (Region r : MotionRegions(m)) mask |= RegionBit(r);
    return mask;
}

struct Lay {
    int motion = -1;
    ActiveLayer a{};
    Layer src;
    ClipPlayer player;
    bool active = false;
    float clipDur = 0;
};

struct Exporter {
    Registry reg;
    RigModel rig;
    BoundCharacter bc;
    std::string error;

    bool Init()
    {
        Diagnostics d;
        if (!LoadContent(Repo() / "content" / "dance", &reg, &d)) { error = "content/dance: " + d.ToText(); return false; }
        FigureModel m; std::string err;
        fs::path p = Repo() / "content" / "models" / "skeleton" / "skeleton-30k-slim.glb";
        if (!LoadFigureFile(p.wstring(), &m, &err)) { error = "model: " + err; return false; }
        MakeRigModel(m, &rig);
        DescriptorChoice ch = ChooseDescriptor(rig, "skeleton-30k-slim.glb", nullptr, reg);
        CompatibilityReport rep = BindCharacter(rig, ch.desc, reg, &bc);
        if (rep.status != "OK") { error = "model does not bind"; return false; }
        return true;
    }

    // Appends one clip object to *json.
    void ExportPhrase(const Style& st, const Phrase& ph, std::string* json) const
    {
        const float bpm = 0.5f * (st.bpmMin + st.bpmMax);
        // whole phrases: at least 16 counts, rounded up to a multiple of the phrase length (the loop seam is a phrase boundary)
        const int len = ph.lengthCounts;
        const int counts = len >= 16 ? len : ((16 + len - 1) / len) * len;
        const int frames = (int)std::lround(counts * 60.0 / bpm * 30.0);
        const double dt = counts * 60.0 / bpm / frames;      // the recorded frames span exactly 16 counts
        const int n = (int)rig.joints.size();

        std::vector<std::unique_ptr<Lay> > lays;             // stable addresses: ActiveLayer::clip points into them
        for (const Layer& l : ph.layers) {
            int mi = reg.FindMotion(l.motion);
            if (mi < 0 || !bc.motionUsable[mi] || (int)lays.size() >= kMaxComposeLayers) continue;
            std::unique_ptr<Lay> L(new Lay);
            L->motion = mi; L->src = l;
            L->a.motion = mi; L->a.accent = (l.role == "accent"); L->a.weight = l.weight;
            unsigned mask = 0;
            for (Region r : l.regions) mask |= RegionBit(r);
            L->a.regionMask = mask ? mask : MotionMask(reg.motions[mi]);
            L->a.count = 0; L->a.clip = nullptr; L->a.span = l.end - l.start; L->a.stretch = l.stretch;
            if (reg.motions[mi].kind == "clip" && bc.motionClip[mi] >= 0) {
                L->clipDur = rig.clips[bc.motionClip[mi]].duration;
                L->a.clip = &L->player;
            }
            lays.push_back(std::move(L));
        }

        PoseComposer pc;
        pc.Bind(rig, bc, reg.tuning);
        pc.ResetFilter();
        MusicalClock clock(reg.tuning.timing);
        clock.Reset();

        // pre-roll (whole phrases) so the clock's intensity factor and the composer's filters have settled
        const double prerollBeats = std::ceil(6.0 * bpm / 60.0 / counts) * counts;
        const double frameDt = 1.0 / 30.0;
        double beats = 0;
        std::vector<ActiveLayer> act;
        Pose out;
        std::vector<std::vector<JointPose> > rec;
        rec.reserve(frames);

        auto step = [&](double stepDt, bool record) {
            beats += bpm / 60.0 * stepDt;
            MusicSnapshot snap{};
            snap.bpm = bpm; snap.confidence = 0.9f; snap.energy = 0.65f; snap.silent = false; snap.drop = false;
            snap.beatPhase = (float)(beats - std::floor(beats));
            clock.Update(snap, (float)stepDt);
            const double c = std::fmod(beats, (double)ph.lengthCounts);
            act.clear();
            for (auto& L : lays) {
                bool on = c >= L->src.start && c < L->src.end;
                if (on && !L->active && L->clipDur > 0) L->player.Start();
                L->active = on;
                if (!on) continue;
                if (L->clipDur > 0) {
                    const Motion& m = reg.motions[L->motion];
                    L->player.Advance((float)stepDt, clock.SmoothedBpm(), m.clipBpm, m.rateMin, m.rateMax, L->clipDur);
                }
                L->a.count = c - L->src.start;
                act.push_back(L->a);
            }
            pc.Compose(reg, act.data(), (int)act.size(), 0.65f, clock.IntensityFactorSmoothed(), (float)stepDt, &out);
            if (record) rec.push_back(out.local);
        };

        while (beats < prerollBeats - 1e-9)                // end the pre-roll exactly on the block boundary
            step(std::min(frameDt, (prerollBeats - beats) * 60.0 / bpm), false);
        for (int f = 0; f < frames; f++) step(dt, true);

        std::vector<int> moving;                           // joints whose rotation ever leaves the rest pose
        for (int j = 0; j < n; j++) {
            bool mv = false;
            for (int f = 0; f < frames && !mv; f++)
                if (AngleBetweenDeg(rig.joints[j].restR, rec[f][j].r) > 0.1f) mv = true;
            if (mv) moving.push_back(j);
        }
        const int hips = bc.modelJoint[(int)Joint::Hips];

        json->append("{\"style\":"); AppendStr(json, st.id);
        json->append(",\"styleName\":"); AppendStr(json, st.name);
        json->append(",\"phrase\":"); AppendStr(json, ph.id);
        json->append(",\"bpm\":"); AppendNum(json, bpm);
        json->append(",\"counts\":" + std::to_string(counts) + ",\"frames\":" + std::to_string(frames) + ",\"fps\":");
        AppendNum(json, (float)(frames / (counts * 60.0 / bpm)));
        json->append(",\"joints\":[");
        for (size_t k = 0; k < moving.size(); k++) { if (k) json->push_back(','); AppendStr(json, rig.joints[moving[k]].name); }
        json->append("],\"rot\":[");
        for (int f = 0; f < frames; f++)
            for (size_t k = 0; k < moving.size(); k++) {
                const Quat& q = rec[f][moving[k]].r;
                if (f || k) json->push_back(',');
                AppendNum(json, q.x); json->push_back(','); AppendNum(json, q.y); json->push_back(',');
                AppendNum(json, q.z); json->push_back(','); AppendNum(json, q.w);
            }
        json->append("],\"hipsJoint\":");
        AppendStr(json, hips >= 0 ? rig.joints[hips].name : std::string());
        json->append(",\"hips\":[");
        for (int f = 0; f < frames; f++) {
            Vec3 t = hips >= 0 ? rec[f][hips].t : Vec3{ 0, 0, 0 };
            if (f) json->push_back(',');
            AppendNum(json, t.x); json->push_back(','); AppendNum(json, t.y); json->push_back(','); AppendNum(json, t.z);
        }
        json->append("]}");
    }
};

}  // namespace

// Exports every phrase of every style (onlyPhrase empty) or just the phrase with that id. Returns 0 on success.
int ExportDancePreview(const std::string& outPath, const std::string& onlyPhrase)
{
    Exporter ex;
    if (!ex.Init()) { fprintf(stderr, "dance-preview: %s\n", ex.error.c_str()); return 2; }
    std::string json = "{\"format\":1,\"model\":\"skeleton-30k-slim.glb\",\"activity\":0.65,\"clips\":[";
    int clips = 0;
    for (const Style& st : ex.reg.styles) {
        for (const PoolEntry& pe : st.phrasePool) {
            if (!onlyPhrase.empty() && pe.phrase != onlyPhrase) continue;
            int pi = ex.reg.FindPhrase(pe.phrase);
            if (pi < 0 || !ex.bc.phraseUsable[pi]) continue;
            if (ex.reg.phrases[pi].lengthCounts <= 0) { fprintf(stderr, "dance-preview: skipping %s (lengthCounts <= 0)\n", pe.phrase.c_str()); continue; }
            if (clips++) json.push_back(',');
            ex.ExportPhrase(st, ex.reg.phrases[pi], &json);
        }
    }
    json.append("]}\n");
    if (clips == 0) { fprintf(stderr, "dance-preview: no phrase exported\n"); return 3; }
    FILE* f = fopen(outPath.c_str(), "wb");
    if (!f) { fprintf(stderr, "dance-preview: cannot write %s\n", outPath.c_str()); return 4; }
    size_t w = fwrite(json.data(), 1, json.size(), f);
    fclose(f);
    if (w != json.size()) return 4;
    printf("dance-preview: %d clips, %.2f MB -> %s\n", clips, json.size() / 1048576.0, outPath.c_str());
    return 0;
}

TEST(TestPreview_ExportSmall)
{
    fs::path tmp = fs::temp_directory_path() / "dance-preview-test.json";
    std::string path = tmp.string();
    CHECK(ExportDancePreview(path, "house.basic-eight") == 0);
    FILE* f = fopen(path.c_str(), "rb");
    CHECK(f != nullptr);
    if (!f) return;
    std::string text;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
    fclose(f);
    std::remove(path.c_str());

    nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    CHECK(!j.is_discarded());
    if (j.is_discarded()) return;
    CHECK(j["format"] == 1);
    CHECK(j["clips"].is_array() && j["clips"].size() == 1);
    if (!j["clips"].is_array() || j["clips"].size() != 1) return;
    const nlohmann::json& c = j["clips"][0];
    CHECK(c["phrase"] == "house.basic-eight");
    CHECK(c["counts"] == 16);
    const double bpm = c["bpm"].get<double>();
    CHECK(bpm > 100 && bpm < 140);
    const int frames = c["frames"].get<int>();
    const double expect = c["counts"].get<double>() / (bpm / 60.0) * 30.0;
    CHECK(std::fabs(frames - expect) <= 1.0);
    const size_t jn = c["joints"].size();
    CHECK(jn > 0);
    CHECK(c["rot"].size() == (size_t)frames * jn * 4);
    CHECK(c["hips"].size() == (size_t)frames * 3);
    bool allUnit = true;
    for (size_t i = 0; i + 3 < c["rot"].size(); i += 4) {
        double x = c["rot"][i], y = c["rot"][i + 1], z = c["rot"][i + 2], w = c["rot"][i + 3];
        double len = std::sqrt(x * x + y * y + z * z + w * w);
        if (!std::isfinite(len) || std::fabs(len - 1.0) > 1e-3) allUnit = false;
    }
    CHECK(allUnit);
}

TEST(TestPreview_LongPhrase)
{
    Exporter ex;
    CHECK(ex.Init());
    if (!ex.error.empty()) return;
    int si = ex.reg.FindStyle("house.style");
    int pi = ex.reg.FindPhrase("house.basic-eight");
    CHECK(si >= 0 && pi >= 0);
    if (si < 0 || pi < 0) return;
    Phrase ph = ex.reg.phrases[pi];
    ph.lengthCounts = 32;
    std::string json;
    ex.ExportPhrase(ex.reg.styles[si], ph, &json);
    nlohmann::json c = nlohmann::json::parse(json, nullptr, false);
    CHECK(!c.is_discarded());
    if (c.is_discarded()) return;
    CHECK(c["counts"] == 32);
    const double bpm = c["bpm"].get<double>();
    CHECK(std::fabs(c["frames"].get<int>() - 32.0 / (bpm / 60.0) * 30.0) <= 1.0);
}
