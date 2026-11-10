// dance_probe.cpp
//
// AIST spike branch only: `unit_tests.exe --dance-probe` runs DanceEngine locked to the AIST styles for 60 s (after a
// 25 s pre-roll) at mid BPM with several frame-time patterns and music confidences, logs the Hips facing yaw of every
// frame (unwrapped) and flags any frame where it changes by more than 30 degrees, with the run state. Then it traces
// the Hips track of the flagged motion through EvaluateTracks and the 7.4 composition at that count.

#include "../mini_test.h"
#include "dance/bind.h"
#include "dance/compose.h"
#include "dance/content_json.h"
#include "dance/engine.h"
#include "dance/motion.h"
#include "dance/music.h"
#include "figure/figure_model.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

using namespace dance;
namespace fs = std::filesystem;

namespace {

fs::path ProbeRepo() { return fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path(); }

const double kPi = 3.14159265358979323846;

double YawDeg(const Quat& q)
{
    const Vec3 f = Rotate(q, Vec3{ 0, 0, 1 });
    return std::atan2((double)f.x, (double)f.z) * 180.0 / kPi;
}

struct ProbeResult { int flags; double maxStep; double range; };

ProbeResult RunProbe(const RigModel& rig, int hips, const char* style, float bpm, int dtMode, float conf, bool verbose)
{
    DanceEngine eng;
    Diagnostics d;
    eng.LoadContent((ProbeRepo() / "content" / "dance").wstring(), &d);
    eng.RegisterCharacter(rig, nullptr, "skeleton-30k-slim.glb");
    SessionConfig cfg; cfg.styleId = style; cfg.seed = 1;
    eng.Start(cfg);
    unsigned rnd = 12345u;
    auto nextDt = [&]() -> double {
        if (dtMode == 0) return 1.0 / 60.0;
        if (dtMode == 1) return 1.0 / 144.0;
        rnd = rnd * 1664525u + 1013904223u;
        const double u = (rnd >> 8) / 16777216.0;
        return 1.0 / 240.0 + u * (1.0 / 30.0 - 1.0 / 240.0);
    };
    double beats = 0, t = 0, prevYaw = 0, unwrapped = 0, lo = 1e9, hi = -1e9, maxStep = 0;
    bool have = false;
    int flags = 0;
    Pose out;
    while (t < 85.0) {
        const double dt = nextDt();
        beats += bpm / 60.0 * dt;
        t += dt;
        MusicSnapshot snap{};
        snap.bpm = bpm; snap.confidence = conf; snap.energy = 0.65f; snap.silent = false; snap.drop = false;
        snap.beatPhase = (float)(beats - std::floor(beats));
        eng.Update(snap, (float)dt, &out);
        if (t < 25.0 || (int)out.local.size() <= hips) continue;
        const double y = YawDeg(out.local[hips].r);
        if (have) {
            double dy = std::fmod(y - prevYaw + 540.0, 360.0) - 180.0;
            unwrapped += dy;
            if (std::fabs(dy) > maxStep) maxStep = std::fabs(dy);
            if (std::fabs(dy) > 30.0) {
                flags++;
                if (verbose && flags <= 12) {
                    const EngineStatus st = eng.Status();
                    const EngineRunInfo ri = eng.RunInfo();
                    const double c = std::fmod((eng.BeatPosition() - ri.startBeat) * ri.countRate, (double)ri.lengthCounts);
                    printf("    FLAG t=%.4f dt=%.4f yaw %+.1f -> %+.1f (step %+.1f)  count-in-phrase %.3f  phrase %s  "
                           "fading %d  mode %s\n", t, dt, prevYaw, y, dy, c, st.phraseId, st.fading ? 1 : 0,
                           TimingModeName(st.mode));
                }
            }
        } else {
            unwrapped = y;
        }
        lo = std::min(lo, unwrapped); hi = std::max(hi, unwrapped);
        prevYaw = y; have = true;
    }
    return ProbeResult{ flags, maxStep, hi - lo };
}

// The Hips track of `motionId` at count c: the key quaternions, EvaluateTracks' delta, and the 7.4 primary composition
// slerp(R_N, delta (x) R_N, e) for a few weights e.
void TraceHips(const Registry& reg, const char* motionId)
{
    const int mi = reg.FindMotion(motionId);
    if (mi < 0) return;
    const Motion& m = reg.motions[mi];
    printf("  trace %s (Hips rotationDeg, composed against an identity neutral):\n", motionId);
    MotionDeltas md;
    double prevDy = 0, prevE[3] = { 0, 0, 0 };
    bool have = false;
    for (double c = 0; c < m.durationCounts; c += 1.0 / 64.0) {
        EvaluateTracks(m, c, 8.f, false, &md);
        const Quat dq = md.joint[(int)Joint::Hips].rot;
        const double dy = YawDeg(dq);
        double e[3];
        const float ws[3] = { 1.0f, 0.8f, 0.5f };
        for (int k = 0; k < 3; k++) e[k] = YawDeg(Slerp(QuatIdentity(), dq, ws[k]));
        if (have) {
            const double sd = std::fabs(std::fmod(dy - prevDy + 540.0, 360.0) - 180.0);
            double se[3];
            for (int k = 0; k < 3; k++) se[k] = std::fabs(std::fmod(e[k] - prevE[k] + 540.0, 360.0) - 180.0);
            if (sd > 30 || se[0] > 30 || se[1] > 30 || se[2] > 30)
                printf("    count %.4f: delta yaw %+.1f (step %.1f) | composed e=1 %+.1f (step %.1f)  e=0.8 %+.1f (step %.1f)  "
                       "e=0.5 %+.1f (step %.1f)\n", c, dy, sd, e[0], se[0], e[1], se[1], e[2], se[2]);
        }
        prevDy = dy; for (int k = 0; k < 3; k++) prevE[k] = e[k];
        have = true;
    }
}

}  // namespace

int DanceProbe()
{
    FigureModel fm; std::string err;
    if (!LoadFigureFile((ProbeRepo() / "content" / "models" / "skeleton" / "skeleton-30k-slim.glb").wstring(), &fm, &err)) {
        fprintf(stderr, "probe: model: %s\n", err.c_str());
        return 2;
    }
    RigModel rig;
    MakeRigModel(fm, &rig);
    int hips = -1;
    for (size_t i = 0; i < rig.joints.size(); i++) if (rig.joints[i].name == "mixamorig:Hips") hips = (int)i;
    Registry reg; Diagnostics d;
    LoadContent(ProbeRepo() / "content" / "dance", &reg, &d);
    const char* styles[2] = { "aistpop.style", "aisthouse.style" };
    const float bpms[2] = { 90.f, 132.5f };
    const char* dtNames[3] = { "dt 1/60", "dt 1/144", "dt jitter 1/240..1/30" };
    const float confs[3] = { 0.9f, 0.65f, 0.3f };
    const char* confNames[3] = { "conf 0.9 (locked)", "conf 0.65 (soft, intensity x0.8)", "conf 0.3 (held, free-run)" };
    for (int s = 0; s < 2; s++)
        for (int c = 0; c < 3; c++)
            for (int m = 0; m < 3; m++) {
                const bool verbose = (m == 0);
                if (verbose) printf("%s, %s, %s:\n", styles[s], confNames[c], dtNames[m]);
                const ProbeResult r = RunProbe(rig, hips, styles[s], bpms[s], m, confs[c], verbose);
                printf("  %-16s %-34s %-22s frames with |yaw step| > 30: %4d  max step %6.1f  unwrapped range %7.1f\n",
                       styles[s], confNames[c], dtNames[m], r.flags, r.maxStep, r.range);
            }
    TraceHips(reg, "aisthouse.groove-1");
    TraceHips(reg, "aistpop.hit-1");
    return 0;
}
