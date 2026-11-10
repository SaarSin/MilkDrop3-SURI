// figure_session.cpp
//
// Phase 17 M5: see figure_session.h.

#include "figure/figure_session.h"

#include "dance/bind.h"
#include <cmath>
#include <cstring>

namespace dance {

namespace fs = std::filesystem;

const float FigureSession::kGlowFadeSec = 0.5f;

namespace {

const char* kContentErrors = "dance content has errors (see dance-errors.txt)";

wchar_t FoldAscii(wchar_t c) { return (c >= L'A' && c <= L'Z') ? (wchar_t)(c - L'A' + L'a') : c; }

// Ordinal comparison without case (ASCII letters only, so the order never depends on a locale).
bool LessNoCase(const std::wstring& a, const std::wstring& b)
{
    const size_t n = a.size() < b.size() ? a.size() : b.size();
    for (size_t i = 0; i < n; i++) {
        const wchar_t x = FoldAscii(a[i]), y = FoldAscii(b[i]);
        if (x != y) return x < y;
    }
    return a.size() < b.size();
}

bool IsGlb(const fs::path& p)
{
    const std::wstring e = p.extension().wstring();
    return e.size() == 4 && e[0] == L'.' && FoldAscii(e[1]) == L'g' && FoldAscii(e[2]) == L'l' && FoldAscii(e[3]) == L'b';
}

// 13.1-style sanitising for the glow fade-in (the engine and the tracker sanitise their own copy of dt).
float SafeDt(float dt)
{
    if (!(dt > 0.f) || !std::isfinite(dt)) return 0.f;
    return dt > 0.25f ? 0.25f : dt;
}

const std::string& Empty()
{
    static const std::string e;
    return e;
}

}  // namespace

bool FindFigureModel(const fs::path& modelsDir, fs::path* out)
{
    try {
        std::error_code ec;
        if (!fs::is_directory(modelsDir, ec)) return false;
        bool found = false;
        fs::path best;
        std::wstring bestKey;
        fs::recursive_directory_iterator it(modelsDir, fs::directory_options::skip_permission_denied, ec), end;
        if (ec) return false;
        for (; it != end; it.increment(ec)) {
            if (ec) break;
            const fs::path& p = it->path();
            if (!IsGlb(p)) continue;
            std::error_code fe;
            if (!it->is_regular_file(fe) || fe) continue;   // a directory named *.glb is skipped
            const std::wstring key = p.lexically_relative(modelsDir).generic_wstring();
            if (!found || LessNoCase(key, bestKey)) {
                found = true;
                best = p;
                bestKey = key;
            }
        }
        if (found && out) *out = best;
        return found;
    } catch (...) {
        return false;
    }
}

FigureSession::FigureSession()
{
    placement_.scale = 1.f;
    placement_.offset[0] = placement_.offset[1] = placement_.offset[2] = 0.f;
}

void FigureSession::Clear()
{
    engine_.Stop();
    started_ = false;
    loaded_ = false;
    model_ = FigureModel();
    order_.clear();
    danceStyles_.clear();
    pose_.local.clear();
    globals_.clear();
    pos_.clear();
    nrm_.clear();
    glow_ = 0.f;
    noDancePending_ = noDanceTaken_ = false;
    // rig_ stays until the next RegisterCharacter replaces the engine's pointer to it; clearing it here would leave
    // the engine pointing at an empty rig, which is harmless (it is stopped) but needless.
}

FigureLoadResult FigureSession::Load(const fs::path& modelsDir, const fs::path& contentDir)
{
    if (loaded_) return cached_;
    FigureLoadResult r;
    try {
        r = LoadImpl(modelsDir, contentDir);
    } catch (...) {
        r = FigureLoadResult();
        r.ok = false;
        r.toast = "the figure could not be loaded";
    }
    loadCount_++;
    if (!r.ok) {
        try { Clear(); } catch (...) {}
        return r;
    }
    loaded_ = true;
    cached_ = r;
    return r;
}

FigureLoadResult FigureSession::LoadImpl(const fs::path& modelsDir, const fs::path& contentDir)
{
    FigureLoadResult r;
    Clear();

    // 1. the model file
    fs::path modelPath;
    if (!FindFigureModel(modelsDir, &modelPath)) {
        r.toast = "no model";
        return r;
    }
    r.log.push_back("Figure: model " + modelPath.u8string());

    // 2. the model (the loader catches its own exceptions; this catch is the last guard of spec 16)
    std::string err;
    bool ok = false;
    try {
        ok = LoadFigureFile(modelPath.wstring(), &model_, &err);
    } catch (...) {
        ok = false;
        err.clear();
    }
    if (!ok) {
        r.toast = err.empty() ? "the model could not be loaded" : err;
        r.log.push_back("Figure: the model could not be loaded: " + r.toast);
        return r;
    }

    // 3. the rig
    MakeRigModel(model_, &rig_);
    order_ = ParentFirstOrder(rig_);

    // 4. the content
    Diagnostics diag;
    if (!engine_.LoadContent(contentDir.wstring(), &diag)) {
        if (diag.items.empty()) diag.Add("PARSE_ERROR", "", "", "the dance content could not be loaded");
        r.toast = kContentErrors;
        r.errorsText = diag.ToText();
        r.log.push_back("Figure: dance content has errors");
        return r;
    }
    const Registry& reg = engine_.Content();

    // 5. the sidecar (5.2 step 1): errors are reported like content errors (plan ruling 8)
    Character sidecar;
    bool hasSidecar = false;
    const fs::path sidecarPath = modelPath.parent_path() / fs::path(modelPath.stem().wstring() + L".dance.json");
    std::error_code ec;
    if (fs::exists(sidecarPath, ec)) {
        Diagnostics sd;
        if (LoadCharacterFile(sidecarPath, &sidecar, &sd)) {
            // the cross-file check of a content character file: its fallback motions must exist
            const std::string name = sidecarPath.filename().u8string();
            for (size_t k = 0; k < sidecar.fallback.size(); k++)
                if (reg.FindMotion(sidecar.fallback[k]) < 0)
                    sd.Add("UNKNOWN_REFERENCE", name, "/fallback/" + std::to_string(k),
                           "unknown motion \"" + sidecar.fallback[k] + "\"");
        }
        if (sd.HasErrors()) {
            sd.Sort();
            r.toast = kContentErrors;
            r.errorsText = sd.ToText();
            r.log.push_back("Figure: the sidecar " + sidecarPath.u8string() + " has errors");
            return r;
        }
        hasSidecar = true;
    }

    // 6. the character
    const std::string fileName = modelPath.filename().u8string();
    const Character* sc = hasSidecar ? &sidecar : nullptr;
    const DescriptorChoice choice = ChooseDescriptor(rig_, fileName, sc, reg);
    r.log.push_back("Figure: descriptor " + choice.source + (choice.desc.id.empty() ? "" : " (" + choice.desc.id + ")"));
    const CompatibilityReport rep = engine_.RegisterCharacter(rig_, sc, fileName);
    int usable = 0;
    for (const MotionCheck& m : rep.motions) if (m.usable) usable++;
    r.log.push_back("Figure: usable motions " + std::to_string(usable) + " of " + std::to_string(rep.motions.size()));
    for (const std::string& w : rep.warnings) r.log.push_back("Figure: warning " + w);
    if (rep.status != "OK") {
        r.toast = "this model cannot be posed";
        r.log.push_back("Figure: " + rep.status);
        return r;
    }

    // 7. every per-frame buffer
    for (size_t i = 0; i < reg.styles.size(); i++)
        if (reg.styles[i].role != "core") danceStyles_.push_back((int)i);
    pose_ = RestPose(rig_);
    globals_.assign(rig_.joints.size(), Mat4Identity());
    pos_.assign(model_.vertices.size() * 3, 0.f);
    nrm_.assign(model_.vertices.size() * 3, 0.f);
    placement_ = PlaceFigure(model_.boundsMin, model_.boundsMax);
    Skin();   // the rest pose, so the buffers hold a valid mesh before the first Update
    r.ok = true;
    return r;
}

void FigureSession::Start(const std::string& styleId, uint64_t seed, float activity)
{
    if (!loaded_) return;
    tracker_.Reset();
    colour_ = ColourSmoother();
    glow_ = 0.f;
    noDancePending_ = noDanceTaken_ = false;
    SessionConfig s;
    s.styleId = styleId;
    s.seed = seed;
    s.activity = activity;
    engine_.Start(s);
    started_ = true;
    CheckNoDance();
}

void FigureSession::Stop()
{
    engine_.Stop();
    started_ = false;
}

void FigureSession::CheckNoDance()
{
    if (noDancePending_ || noDanceTaken_) return;
    if (std::strcmp(engine_.Status().status, "NO_ELIGIBLE_CONTENT") == 0) noDancePending_ = true;
}

void FigureSession::Update(const FigureFrameInput& in)
{
    if (!loaded_ || !started_) return;
    // the frame order (architecture.md): Add -> one Snapshot(latencyMs) -> Update; the snapshot means "now"
    tracker_.Add(in.bass, in.mid, in.treb, in.dtSec);
    const MusicSnapshot snap = tracker_.Snapshot((float)engine_.Content().tuning.latencyMs);
    engine_.Update(snap, in.dtSec, &pose_);

    const float dt = SafeDt(in.dtSec);
    colour_.Step(in.wave, in.bassRel, dt);
    if (dt > 0.f) {
        glow_ += dt / kGlowFadeSec;
        if (glow_ > 1.f) glow_ = 1.f;
    }
    CheckNoDance();
}

void FigureSession::Skin()
{
    if (!loaded_) return;
    SkinMesh(model_, rig_, order_, pose_, &globals_, &pos_, &nrm_);
}

void FigureSession::Colour(float out[3]) const
{
    FigureNeonColour(colour_.rgb[0], colour_.rgb[1], colour_.rgb[2], colour_.bass, out);
}

FigureCardInfo FigureSession::Card() const
{
    const EngineStatus st = engine_.Status();
    FigureCardInfo c;
    c.state = st.state;
    c.mode = st.mode;
    c.styleName = st.styleName ? st.styleName : "";
    const char* ph = st.phraseId ? st.phraseId : "";
    const char* dot = std::strchr(ph, '.');
    c.phrase = dot ? dot + 1 : ph;
    c.bpm = std::isfinite(st.bpm) ? st.bpm : 0.f;
    c.locked = st.styleLocked;
    return c;
}

const std::string& FigureSession::DanceStyleId(int i) const
{
    if (i < 0 || i >= (int)danceStyles_.size()) return Empty();
    return engine_.Content().styles[danceStyles_[i]].id;
}

const std::string& FigureSession::DanceStyleName(int i) const
{
    if (i < 0 || i >= (int)danceStyles_.size()) return Empty();
    return engine_.Content().styles[danceStyles_[i]].name;
}

void FigureSession::SetStyle(const std::string& id) { engine_.SetStyle(id); }

void FigureSession::SetActivity(float a) { engine_.SetActivity(a); }

bool FigureSession::TakeNoDanceToast()
{
    if (!noDancePending_ || noDanceTaken_) return false;
    noDanceTaken_ = true;
    return true;
}

} // namespace dance
