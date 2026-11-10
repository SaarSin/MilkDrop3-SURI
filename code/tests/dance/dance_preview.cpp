// dance_preview.cpp
//
// Phase 17 M3a Task 6: pose-preview exporter (`unit_tests.exe --dance-preview <out.json> [phrase id]`) and its test.
// Plays every phrase of every style of content/dance on the shipped model (skeleton-30k-slim.glb) through
// PoseComposer for 16 counts at the middle of the style's bpmRange (activity 0.65, intensityFactor from a
// MusicalClock driven by synthetic perfect beats) and writes the poses as JSON for docs/dance/preview/index.html.
// Without the planner (M4) the layers come straight from the phrase: count-in-phrase = fmod(beats, lengthCounts);
// a layer is active while start <= count < end; its ClipPlayer is started when the layer becomes active.
//
// M4 Task 7b: without a phrase id `--dance-preview <dir>/preview.json` also writes the engine clips to the sibling file
// <dir>/preview-engine-<n>.json (format 2, same top-level shape, one engine clip per file) and the list
// <dir>/preview-engines.json ({"files": [...]}); `--dance-preview-engine <dir>/preview-engines.json` writes only those. Each file must stay below 16,000,000 bytes (the exporter fails otherwise). Each phrase clip gets
// "kind":"phrase". An engine clip ("kind":"engine", "style" = locked style id or
// "auto", "styleName" = House / Hip-Hop / Chillout / Auto) is DanceEngine's output at 30 fps (simulated at 60 Hz) driven by synthetic
// MusicSnapshots (seed 1): per dance style 64 counts at mid BPM, energy 0.6, after a 25 s pre-roll; Auto = 110 s walk
// 124 > 90 > 70 BPM, 3 s silence, 124 BPM, 20 s at 140 BPM / energy 0.8 (Trance) and a drop. Extra field "timeline":[{"frame","state","phrase","fading"}]: an entry
// at frame 0 and at every change of state, phrase or fading ("phrase" is "" for the safe motion and the neutral pose).
// Extra field "beats":[t0, t1, ...]: seconds (3 decimals, from the start of the recorded clip) of the synthetic music's
// beats, i.e. where a drummer would hit (none in silent / bpm 0 segments).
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

#include <process.h>   // _getpid: per-process temp names (parallel worktrees)
#include "../mini_test.h"
#include "dance/bind.h"
#include "dance/compose.h"
#include "dance/content_json.h"
#include "dance/engine.h"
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

void AppendNum(std::string* s, float v, int decimals = 4)
{
    char buf[48];
    int n = snprintf(buf, sizeof buf, "%.*f", decimals, (double)v);
    if (buf[0] == '-' && std::strspn(buf + 1, "0.") == std::strlen(buf + 1)) { s->append("0"); return; }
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

        std::string head = "{\"style\":"; AppendStr(&head, st.id);
        head.append(",\"styleName\":"); AppendStr(&head, st.name);
        head.append(",\"phrase\":"); AppendStr(&head, ph.id);
        WriteClip(head, rec, bpm, counts, frames, (float)(frames / (counts * 60.0 / bpm)), json, ",\"kind\":\"phrase\"");
    }

    // Writes one clip object: head is the opening "{" plus the identifying fields (no trailing comma); rec holds the
    // output poses; tail (may be empty) is extra fields such as ",\"timeline\":[...]" appended before the closing "}".
    void WriteClip(const std::string& head, const std::vector<std::vector<JointPose> >& rec, float bpm, int counts,
                   int frames, float fps, std::string* json, const std::string& extra, int rotDecimals = 3, float restDeg = 0.1f) const
    {
        const int n = (int)rig.joints.size();
        std::vector<int> moving;                           // joints whose rotation ever leaves the rest pose
        for (int j = 0; j < n; j++) {
            bool mv = false;
            for (int f = 0; f < frames && !mv; f++)
                if (AngleBetweenDeg(rig.joints[j].restR, rec[f][j].r) > restDeg) mv = true;
            if (mv) moving.push_back(j);
        }
        const int hips = bc.modelJoint[(int)Joint::Hips];

        json->append(head);
        json->append(",\"bpm\":"); AppendNum(json, bpm);
        json->append(",\"counts\":" + std::to_string(counts) + ",\"frames\":" + std::to_string(frames) + ",\"fps\":");
        AppendNum(json, fps);
        json->append(",\"joints\":[");
        for (size_t k = 0; k < moving.size(); k++) { if (k) json->push_back(','); AppendStr(json, rig.joints[moving[k]].name); }
        json->append("],\"rot\":[");
        for (int f = 0; f < frames; f++)
            for (size_t k = 0; k < moving.size(); k++) {
                const Quat& q = rec[f][moving[k]].r;
                if (f || k) json->push_back(',');
                AppendNum(json, q.x, rotDecimals); json->push_back(','); AppendNum(json, q.y, rotDecimals); json->push_back(',');
                AppendNum(json, q.z, rotDecimals); json->push_back(','); AppendNum(json, q.w, rotDecimals);
            }
        json->append("],\"hipsJoint\":");
        AppendStr(json, hips >= 0 ? rig.joints[hips].name : std::string());
        json->append(",\"hips\":[");
        for (int f = 0; f < frames; f++) {
            Vec3 t = hips >= 0 ? rec[f][hips].t : Vec3{ 0, 0, 0 };
            if (f) json->push_back(',');
            AppendNum(json, t.x); json->push_back(','); AppendNum(json, t.y); json->push_back(','); AppendNum(json, t.z);
        }
        json->append("]");
        json->append(extra);
        json->append("}");
    }

    // One step of the scripted music: seconds of audio at bpm (0 = none), with the given energy / silence / drop.
    struct Seg { double sec; float bpm; float energy; bool silent; bool drop; };

    // Runs a DanceEngine through the script (dt = 1/30 s) after an optional pre-roll of preRollSec of the first segment's
    // music (not recorded), records the output poses and the state/phrase/fading timeline, and appends one engine clip.
    // Returns false (with `error`) when the engine does not start.
    bool ExportEngine(const std::string& label, const SessionConfig& cfg, const std::vector<Seg>& script, double preRollSec,
                      int counts, std::string* json, std::string* seq)
    {
        DanceEngine eng;
        Diagnostics d;
        if (!eng.LoadContent((Repo() / "content" / "dance").wstring(), &d)) { error = "engine content: " + d.ToText(); return false; }
        CompatibilityReport rep = eng.RegisterCharacter(rig, nullptr, "skeleton-30k-slim.glb");
        if (rep.status != "OK") { error = "engine: model does not bind"; return false; }
        eng.Start(cfg);
        if (std::string(eng.Status().status) != "OK") { error = std::string("engine status ") + eng.Status().status; return false; }

        const double dt = 1.0 / 60.0;                       // simulated at 60 Hz, every 2nd frame recorded (30 fps)
        const int kStride = 2;
        long long stepNo = 0;
        long long recSteps = 0;                             // recorded simulation steps so far (beat times are relative to the first)
        double nextBeat = -1;                               // next beat number to emit (set at the first recorded step)
        std::vector<double> beatTimes;
        double beats = 0;
        Pose out;
        std::vector<std::vector<JointPose> > rec;
        std::string timeline = ",\"timeline\":[";
        int entries = 0;
        std::string lastState, lastPhrase;
        bool lastFading = false;
        double bpm0 = script.empty() ? 120 : script[0].bpm;

        auto stepSeg = [&](const Seg& g, bool record, bool firstOfSeg) {
            MusicSnapshot snap{};
            snap.bpm = g.bpm; snap.confidence = g.silent ? 0.0f : 0.9f; snap.energy = g.energy; snap.silent = g.silent;
            snap.drop = g.drop && firstOfSeg;
            const double before = beats;
            if (g.bpm > 0) beats += g.bpm / 60.0 * dt;
            if (record) {
                if (nextBeat < 0) nextBeat = std::ceil(before - 1e-9);
                if (g.bpm > 0 && !g.silent) {
                    while (nextBeat <= beats + 1e-9) {
                        beatTimes.push_back(std::max(0.0, recSteps * dt + (nextBeat - before) / (g.bpm / 60.0)));
                        nextBeat += 1;
                    }
                } else nextBeat = std::max(nextBeat, std::ceil(beats - 1e-9));
                recSteps++;
            }
            snap.beatPhase = (float)(beats - std::floor(beats));
            eng.Update(snap, (float)dt, &out);
            if (!record || (stepNo++ % kStride) != 0) return;
            EngineStatus st = eng.Status();
            std::string state = DanceStateName(st.state), phrase = st.phraseId ? st.phraseId : "";
            if (entries == 0 || state != lastState || phrase != lastPhrase || st.fading != lastFading) {
                if (entries++) timeline.push_back(',');
                timeline.append("{\"frame\":" + std::to_string(rec.size()) + ",\"state\":"); AppendStr(&timeline, state);
                timeline.append(",\"phrase\":"); AppendStr(&timeline, phrase);
                timeline.append(st.fading ? ",\"fading\":true}" : ",\"fading\":false}");
                if (seq && (seq->empty() || phrase != lastPhrase || state != lastState)) {
                    if (!seq->empty()) seq->append(" > ");
                    seq->append(state + ":" + phrase);
                }
                lastState = state; lastPhrase = phrase; lastFading = st.fading;
            }
            rec.push_back(out.local);
        };

        if (script.empty()) { error = "empty script"; return false; }
        Seg pre = script[0];
        pre.drop = false;
        for (int i = 0, np = (int)std::lround(preRollSec / dt); i < np; i++) stepSeg(pre, false, false);
        if (counts > 0) {                                  // fixed length: counts of the first segment's tempo
            const int frames = (int)std::lround(counts * 60.0 / bpm0 * 30.0);
            for (int f = 0; f < frames * kStride; f++) stepSeg(script[0], true, false);
        } else {
            for (const Seg& g : script)
                for (int i = 0, ns = (int)std::lround(g.sec / dt); i < ns; i++) stepSeg(g, true, i == 0);
        }
        timeline.append("]");
        const int frames = (int)rec.size();
        float bpmOut = (float)bpm0;
        int countsOut = counts;
        float fps = 30.0f;
        if (counts > 0) fps = (float)(frames / (counts * 60.0 / bpm0));
        else { double tot = 0; for (const Seg& g : script) tot += g.sec; countsOut = (int)std::lround(beats * 1.0); fps = (float)(frames / tot); bpmOut = (float)(beats * 60.0 / tot); }

        std::string head = "{\"kind\":\"engine\",\"style\":"; AppendStr(&head, cfg.styleId.empty() ? std::string("auto") : cfg.styleId);
        head.append(",\"styleName\":"); AppendStr(&head, label);
        timeline.append(",\"beats\":[");
        for (size_t i = 0; i < beatTimes.size(); i++) { if (i) timeline.push_back(','); AppendNum(&timeline, (float)beatTimes[i], 3); }
        timeline.append("]");
        WriteClip(head, rec, bpmOut, countsOut, frames, fps, json, timeline, 3, 0.5f);   // engine clips: joints within 0.5 deg of rest stay at rest
        return true;
    }

    // Appends the engine clips (comma separated, a leading comma when *json already holds clips) : one 64-count clip per dance
    // style (locked, mid BPM, energy 0.6, seed 1, after a 25 s pre-roll) and the 110 s Auto clip. Labels are listed in *seqs.
    bool ExportEngineClips(std::vector<std::string>* runs, std::vector<std::string>* seqs)
    {
        for (const Style& st : reg.styles) {
            if (st.role == "core") continue;
            SessionConfig cfg; cfg.styleId = st.id; cfg.seed = 1;
            std::vector<Seg> script{ { 1.0, 0.5f * (st.bpmMin + st.bpmMax), 0.6f, false, false } };
            std::string seq, clip;
            if (!ExportEngine(st.name, cfg, script, 25.0, 64, &clip, &seq)) return false;
            runs->push_back(clip);
            if (seqs) seqs->push_back(st.name + ": " + seq);
        }
        SessionConfig cfg; cfg.seed = 1;
        std::vector<Seg> script{
            { 22.0, 124, 0.6f, false, false }, { 15.0, 90, 0.6f, false, false }, { 15.0, 70, 0.5f, false, false },
            { 3.0, 0, 0.0f, true, false }, { 10.0, 124, 0.6f, false, false },
        { 20.0, 140, 0.8f, false, false }, { 25.0, 124, 0.9f, false, true } };
        std::string seq, clip;
        if (!ExportEngine("Auto", cfg, script, 0.0, 0, &clip, &seq)) return false;
        runs->push_back(clip);
        if (seqs) seqs->push_back("Auto: " + seq);
        return true;
    }
};

}  // namespace

// Writes a finished clip list to path; fails (non-zero) when the file reaches 16,000,000 bytes.
static int WritePreviewJson(const std::string& path, const std::string& json, int clips)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) { fprintf(stderr, "dance-preview: cannot write %s\n", path.c_str()); return 4; }
    size_t w = fwrite(json.data(), 1, json.size(), f);
    fclose(f);
    if (w != json.size()) return 4;
    printf("dance-preview: %d clips, %zu bytes (%.2f MB) -> %s\n", clips, json.size(), json.size() / 1048576.0, path.c_str());
    if (json.size() >= 16000000) { fprintf(stderr, "dance-preview: %s is %zu bytes, the limit is 16,000,000\n", path.c_str(), json.size()); return 6; }
    return 0;
}

// Exports the phrase clips (every phrase of every style, or just the phrase with that id) to phrasePath and/or the engine
// clips ("kind":"engine" with a timeline and beats) to enginePath (format 2 when engine clips are written; phrase clips get
// "kind":"phrase"). Returns 0 on success.
static int ExportPreviewFiles(const std::string& phrasePath, const std::string& enginePath, const std::string& onlyPhrase)
{
    Exporter ex;
    if (!ex.Init()) { fprintf(stderr, "dance-preview: %s\n", ex.error.c_str()); return 2; }
    const char* tail = ",\"model\":\"skeleton-30k-slim.glb\",\"activity\":0.65,\"clips\":[";
    if (!phrasePath.empty()) {
        std::string json = std::string("{\"format\":") + (enginePath.empty() ? "1" : "2") + tail;
        int clips = 0;
        for (const Style& st : ex.reg.styles)
            for (const PoolEntry& pe : st.phrasePool) {
                if (!onlyPhrase.empty() && pe.phrase != onlyPhrase) continue;
                int pi = ex.reg.FindPhrase(pe.phrase);
                if (pi < 0 || !ex.bc.phraseUsable[pi]) continue;
                if (ex.reg.phrases[pi].lengthCounts <= 0) { fprintf(stderr, "dance-preview: skipping %s (lengthCounts <= 0)\n", pe.phrase.c_str()); continue; }
                if (clips++) json.push_back(',');
                ex.ExportPhrase(st, ex.reg.phrases[pi], &json);
            }
        json.append("]}\n");
        if (clips == 0) { fprintf(stderr, "dance-preview: no phrase exported\n"); return 3; }
        int rc = WritePreviewJson(phrasePath, json, clips);
        if (rc) return rc;
    }
    if (!enginePath.empty()) {
        // One file per engine run (preview-engine-<n>.json next to enginePath) plus the list file enginePath
        // (preview-engines.json), so that no single file nears the 16,000,000-byte limit.
        std::vector<std::string> runs, seqs;
        if (!ex.ExportEngineClips(&runs, &seqs)) { fprintf(stderr, "dance-preview: %s\n", ex.error.c_str()); return 5; }
        for (const std::string& q : seqs) printf("dance-preview: engine %s\n", q.c_str());
        const fs::path dir = fs::path(enginePath).parent_path();
        std::string list = "{\"files\":[";
        for (size_t i = 0; i < runs.size(); i++) {
            const std::string name = "preview-engine-" + std::to_string(i) + ".json";
            std::string json = std::string("{\"format\":2") + tail + runs[i] + "]}\n";
            int rc = WritePreviewJson((dir / name).string(), json, 1);
            if (rc) return rc;
            if (i) list.push_back(',');
            list.append("\"" + name + "\"");
        }
        list.append("]}\n");
        int rc = WritePreviewJson(enginePath, list, (int)runs.size());
        if (rc) return rc;
    }
    return 0;
}

// `--dance-preview <dir>/preview.json [phrase id]`: the phrase clips; with no phrase id the engine clips too, in the sibling
// files preview-engine-<n>.json (one per engine run) and the list preview-engines.json.
int ExportDancePreview(const std::string& outPath, const std::string& onlyPhrase)
{
    std::string enginePath;
    if (onlyPhrase.empty()) enginePath = (fs::path(outPath).parent_path() / "preview-engines.json").string();
    return ExportPreviewFiles(outPath, enginePath, onlyPhrase);
}

// `--dance-preview-engine <dir>/preview-engines.json`: only the engine clips, as preview-engine-<n>.json next to the
// list file. The viewer looks for the list under that exact name, so <out> must be named preview-engines.json.
int ExportDancePreviewEngine(const std::string& outPath)
{
    return ExportPreviewFiles(std::string(), outPath, std::string());
}

TEST(TestPreview_ExportSmall)
{
    fs::path tmp = fs::temp_directory_path() / ("dance-preview-test-" + std::to_string(_getpid()) + ".json");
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
        if (!std::isfinite(len) || std::fabs(len - 1.0) > 3e-3) allUnit = false;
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

TEST(TestPreview_EngineExport)
{
    fs::path dir = fs::temp_directory_path() / ("dance-preview-engine-test-" + std::to_string(_getpid()));
    std::error_code ec;
    fs::remove_all(dir, ec);   // no stale files from an earlier run
    fs::create_directories(dir);
    struct RemoveDir {   // removes the temp dir on every return path
        fs::path p;
        ~RemoveDir() { std::error_code e; fs::remove_all(p, e); }
    } cleanup{ dir };
    auto slurp = [](const fs::path& p) {
        std::string text;
        if (FILE* f = fopen(p.string().c_str(), "rb")) {
            char buf[65536]; size_t n;
            while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
            fclose(f);
        }
        return text;
    };
    CHECK(ExportDancePreviewEngine((dir / "preview-engines.json").string()) == 0);
    nlohmann::json list = nlohmann::json::parse(slurp(dir / "preview-engines.json"), nullptr, false);
    CHECK(!list.is_discarded() && list["files"].is_array());
    if (list.is_discarded() || !list["files"].is_array()) return;
    nlohmann::json j;
    j["clips"] = nlohmann::json::array();
    j["format"] = 2;
    for (const nlohmann::json& fn : list["files"]) {
        std::string text = slurp(dir / fn.get<std::string>());
        CHECK(text.size() < 16000000);
        nlohmann::json one = nlohmann::json::parse(text, nullptr, false);
        CHECK(!one.is_discarded());
        if (one.is_discarded()) return;
        CHECK(one["format"] == 2 && one["clips"].size() == 1);
        for (const nlohmann::json& c : one["clips"]) j["clips"].push_back(c);
    }
    CHECK(j["format"] == 2);
    int engineClips = 0;
    bool house = false, auto_ = false;
    for (const nlohmann::json& c : j["clips"]) {
        if (c["kind"] != "engine") continue;
        engineClips++;
        const nlohmann::json& tl = c["timeline"];
        CHECK(tl.is_array() && !tl.empty());
        if (!tl.is_array() || tl.empty()) continue;
        CHECK(tl[0]["frame"] == 0);
        int prev = -1; bool sorted = true;
        std::vector<std::string> phrases; bool silence = false, peak = false;
        for (const nlohmann::json& e : tl) {
            int fr = e["frame"].get<int>();
            if (fr <= prev) sorted = false;
            prev = fr;
            std::string ph = e["phrase"].get<std::string>(), stt = e["state"].get<std::string>();
            if (!ph.empty() && std::find(phrases.begin(), phrases.end(), ph) == phrases.end()) phrases.push_back(ph);
            if (stt == "Silence") silence = true;
            if (stt == "Peak") peak = true;
        }
        CHECK(sorted);
        CHECK(c["fps"].get<double>() > 29.0 && c["fps"].get<double>() < 31.0);
        const nlohmann::json& bt = c["beats"];
        CHECK(bt.is_array() && bt.size() > 8);
        bool beatsSorted = true;
        for (size_t i = 1; i < bt.size(); i++) if (bt[i].get<double>() <= bt[i - 1].get<double>()) beatsSorted = false;
        CHECK(beatsSorted);
        CHECK(c["rot"].size() == (size_t)c["frames"].get<int>() * c["joints"].size() * 4);
        if (c["styleName"] == "House") { house = true; CHECK(phrases.size() >= 2); }
        if (c["styleName"] == "Auto") { auto_ = true; CHECK(silence); CHECK(peak); CHECK(c["frames"].get<int>() == 3300); }
        else CHECK(c["counts"] == 64);
    }
    Exporter ex;
    CHECK(ex.Init());
    int dance = 0;
    for (const Style& st : ex.reg.styles) if (st.role != "core") dance++;
    CHECK(engineClips == dance + 1);
    CHECK(house && auto_);
}
