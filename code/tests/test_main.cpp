// test_main.cpp

#include "mini_test.h"

#include <string.h>
#include <string>

TEST(Sanity) {
    CHECK(1 + 1 == 2);
}

// dance/dance_preview.cpp: `unit_tests.exe --dance-preview <out.json> [phrase id]` exports the pose preview
// instead of running the tests
int ExportDancePreview(const std::string& outPath, const std::string& onlyPhrase);
int ExportDancePreviewEngine(const std::string& outPath);
// dance/test_engine.cpp: `unit_tests.exe --write-golden` rewrites fixtures/snapshots/engine-120s.txt (PL2) instead of
// running the tests; only for an intended change of output
int WriteEngineGolden();
// dance/dance_probe.cpp (AIST spike branch): `unit_tests.exe --dance-probe` logs Hips yaw jumps of the AIST styles
int DanceProbe();
// dance/beat_replay.cpp (spike, diagnostics): `unit_tests.exe --beat-replay <figure-trace.csv> [soft recover lock]`
int BeatReplay(int argc, char** argv);
// dance/dance_preview.cpp (spike): `unit_tests.exe --dance-music <in.f32> <out.json> <log.csv> <label> <audio> [style]`
int ExportDanceMusic(int argc, char** argv);
// dance/dance_preview.cpp (diagnostics): `unit_tests.exe --dance-trace <figure-trace.csv> <out.json> <log.csv> <label> <seed> [flow]`
int ExportDanceTrace(int argc, char** argv);
namespace dance { void SetLocalContentEnabled(bool on); }

int main(int argc, char** argv) {
    if (argc >= 3 && strcmp(argv[1], "--dance-preview") == 0)
        return ExportDancePreview(argv[2], argc >= 4 ? argv[3] : std::string());
    if (argc >= 3 && strcmp(argv[1], "--dance-preview-engine") == 0)
        return ExportDancePreviewEngine(argv[2]);
    if (argc >= 2 && strcmp(argv[1], "--dance-probe") == 0)
        return DanceProbe();
    if (argc >= 2 && strcmp(argv[1], "--dance-music") == 0)
        return ExportDanceMusic(argc, argv);
    if (argc >= 2 && strcmp(argv[1], "--dance-trace") == 0)
        return ExportDanceTrace(argc, argv);
    if (argc >= 2 && strcmp(argv[1], "--beat-replay") == 0)
        return BeatReplay(argc, argv);
    if (argc >= 2 && strcmp(argv[1], "--write-golden") == 0)
        return WriteEngineGolden();
    // the tests check the shipped content only: local-only content (content/dance/local) stays out of them
    dance::SetLocalContentEnabled(false);
    return RunAllTests();
}
