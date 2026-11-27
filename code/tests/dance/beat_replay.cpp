// beat_replay.cpp
//
// SURI (spike, diagnostics): `unit_tests.exe --beat-replay <figure-trace.csv> [softConf recoverConf lockConf]`
// feeds a recorded figure trace (FigureSession::WriteTrace: the per-frame bass / mid / treb levels and dt) through a
// fresh BeatTracker and MusicalClock and prints one line per second: the recorded tracker values, the replayed ones
// (they match once the replay has its own 8 s of history), and the clock's timing mode. Then the share of time in each
// mode and the confidence percentiles. Optional thresholds replace the tuning's, to try a change on the same music.

#include "dance/beat_tracker.h"
#include "dance/musical_clock.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace dance;

namespace {

struct Row { double t; float bass, mid, treb, dt, bpm, conf; int mode; };

bool ReadTrace(const char* path, std::vector<Row>* out)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path, "r") != 0 || !f) return false;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == 't' || line[0] == '#' || line[0] == '\n') continue;
        double v[13] = {};
        int n = 0;
        char* p = line;
        while (n < 13 && *p) {
            v[n++] = strtod(p, &p);
            if (*p == ',') p++;
        }
        if (n < 13) continue;
        out->push_back(Row{ v[0], (float)v[1], (float)v[2], (float)v[3], (float)v[4], (float)v[5], (float)v[6], (int)v[11] });
    }
    fclose(f);
    return !out->empty();
}

const char* ModeShort(int m) { return m == 0 ? "locked" : m == 1 ? "soft" : m == 2 ? "held" : m == 3 ? "FREE" : "?"; }

}  // namespace

int BeatReplay(int argc, char** argv)
{
    if (argc < 3) { printf("usage: unit_tests --beat-replay <figure-trace.csv> [softConf recoverConf lockConf]\n"); return 2; }
    std::vector<Row> rows;
    if (!ReadTrace(argv[2], &rows)) { printf("cannot read %s\n", argv[2]); return 1; }
    TimingTuning tt;
    if (argc >= 6) { tt.softConf = atof(argv[3]); tt.recoverConf = atof(argv[4]); tt.lockConf = atof(argv[5]); }
    printf("trace %s: %zu frames, %.1f s; thresholds soft %.2f recover %.2f lock %.2f (free-run after %.0f s below soft)\n",
           argv[2], rows.size(), rows.back().t - rows.front().t, tt.softConf, tt.recoverConf, tt.lockConf, tt.freeRunAfterSec);
    BeatTracker tr;
    MusicalClock clk(tt);
    double modeSec[4] = {}, total = 0;
    std::vector<float> confs;
    // the song's dominant tempo: the median of the recorded tracker tempo where the recorded confidence >= 0.5
    std::vector<float> sure;
    for (const Row& r : rows) if (r.conf >= 0.5f && r.bpm > 0) sure.push_back(r.bpm);
    std::sort(sure.begin(), sure.end());
    const float dominant = sure.empty() ? 0.f : sure[sure.size() / 2];
    double onTempo = 0, wrongTempo = 0;   // seconds the clock runs within 3 % of the dominant tempo / elsewhere (not free-run)
    double nextPrint = rows.front().t;
    float cMin = 1, cMax = 0, rMin = 1, rMax = 0;
    for (const Row& r : rows) {
        tr.Add(r.bass, r.mid, r.treb, r.dt);
        const MusicSnapshot s = tr.Snapshot(0.f);
        clk.Update(s, r.dt);
        const int m = (int)clk.Mode();
        if (r.dt > 0 && r.dt < 0.25f) {
            modeSec[m] += r.dt; total += r.dt;
            if (m != 3 && dominant > 0) {
                if (std::fabs(clk.SmoothedBpm() / dominant - 1.f) <= 0.03f) onTempo += r.dt; else wrongTempo += r.dt;
            }
        }
        confs.push_back(s.confidence);
        cMin = std::min(cMin, s.confidence); cMax = std::max(cMax, s.confidence);
        rMin = std::min(rMin, r.conf); rMax = std::max(rMax, r.conf);
        if (r.t >= nextPrint) {
            printf("  t %6.1f  recorded: bpm %6.1f conf %.2f..%.2f %-6s | replay: bpm %6.1f conf %.2f..%.2f -> %-6s clock %5.1f\n",
                   r.t - rows.front().t, r.bpm, rMin, rMax, ModeShort(r.mode), s.bpm, cMin, cMax, ModeShort(m),
                   clk.SmoothedBpm());
            nextPrint += 1.0;
            cMin = rMin = 1; cMax = rMax = 0;
        }
    }
    std::vector<float> c = confs;
    std::sort(c.begin(), c.end());
    auto pct = [&](double q) { return c.empty() ? 0.f : c[(size_t)(q * (c.size() - 1))]; };
    printf("time in mode: locked %.0f%%, soft %.0f%%, held %.0f%%, free-run %.0f%%\n", 100 * modeSec[0] / total,
           100 * modeSec[1] / total, 100 * modeSec[2] / total, 100 * modeSec[3] / total);
    printf("dominant tempo %.1f BPM: the clock is on it %.0f%% of the time, on another tempo %.0f%%, free-run %.0f%%\n",
           dominant, 100 * onTempo / total, 100 * wrongTempo / total, 100 * modeSec[3] / total);
    printf("replayed confidence percentiles: p10 %.2f p25 %.2f p50 %.2f p75 %.2f p90 %.2f\n", pct(0.1), pct(0.25), pct(0.5),
           pct(0.75), pct(0.9));
    return 0;
}
