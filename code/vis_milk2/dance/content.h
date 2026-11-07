// content.h
//
// Phase 17 M1: dance content plumbing. Diagnostics, the KnownFields tables that drive the generic
// JSON validator, safe file reading, the content index and the tuning profile (spec 4.1, 4.2, 4.8, 13.5).
// json_fwd.hpp is not part of the single-header vendored nlohmann, so this header includes <nlohmann/json.hpp>.
#pragma once

#include <nlohmann/json.hpp>
#include <filesystem>
#include <string>
#include <vector>

namespace dance {

enum class EntityKind : int { Index, Tuning, Style, Motion, Phrase, Character };

struct Diag { std::string code, file, pointer, message; };

struct Diagnostics {
    std::vector<Diag> items;
    void Add(const char* code, const std::string& file, const std::string& pointer, const std::string& message);
    bool HasErrors() const;
    void Sort();                    // by file, then pointer, then code (stable)
    std::string ToText() const;     // one line per item: "CODE file#pointer message"
};

// One known JSON member. pointer is a JSON-pointer pattern with "*" matching any array index or object key,
// e.g. "/tracks/*/keyframes/*/count". type is one of "string","number","integer","bool","array","object".
// When several patterns match a node, the one with the fewest "*" wins.
struct FieldSpec { const char* pointer; const char* type; bool required; };

// The ONLY source the validator uses for UNKNOWN_FIELD / MISSING_FIELD / WRONG_TYPE.
const std::vector<FieldSpec>& KnownFields(EntityKind k);

// The generic walker: checks a whole document against KnownFields(k). Adds UNKNOWN_FIELD, MISSING_FIELD,
// WRONG_TYPE and NONFINITE. Does not descend into a node that is unknown or of the wrong type.
void ValidateFields(EntityKind k, const nlohmann::json& j, const std::string& file, Diagnostics* d);

// Parses text (UTF-8, optional BOM). PARSE_ERROR on bad JSON; TOO_LARGE if depth > 16 or text > 1 MB.
bool ParseJsonText(const std::string& text, const std::string& file, nlohmann::json* out, Diagnostics* d);

// rel must be relative, use '/', have no '..', no drive, no leading '/', end in ".json"; else PATH_OUTSIDE_ROOT.
bool IsValidContentPath(const std::string& rel);
bool ReadContentFile(const std::filesystem::path& root, const std::string& rel, std::string* text, Diagnostics* d);

struct ContentIndex { std::string schemaVersion, tuning; std::vector<std::string> styles, phrases, motions, characters; };

struct ActivityLevels { double low = 0.35, medium = 0.65, high = 0.9; };
struct FadeTuning { double minSec = 1.2, maxSec = 3.0; };
struct TimingTuning { double lockConf = 0.8, softConf = 0.5, freeRunAfterSec = 4, recoverConf = 0.6, recoverSec = 2, freeRunBpm = 90; };
struct WarmupTuning { double seconds = 6, lowEnergy = 0.35, maxSeconds = 20; };

struct Tuning {
    ActivityLevels activityLevels;
    FadeTuning fade;
    double stateFadeSec = 2.0;
    double minRunSec = 8.0;
    int styleHoldCounts = 16;
    double styleSwitchRatio = 1.25;
    TimingTuning timing;
    WarmupTuning warmup;
    double peakSeconds = 6;
    double smoothingSec = 0.12;
    double maxJointSpeedDegPerSec = 720;
    double accentMaxDeg = 15;
    double accentMaxH = 0.02;
    double latencyMs = 0;
};

// Both return true when this call added no diagnostics. *out is always filled (defaults for bad or missing values).
bool ParseIndex(const nlohmann::json& j, const std::string& file, ContentIndex* out, Diagnostics* d);
bool ParseTuning(const nlohmann::json& j, const std::string& file, Tuning* out, Diagnostics* d);

// Every *.json under root except index.json listed exactly once; INDEX_MISMATCH per offending path.
void CheckIndexComplete(const std::filesystem::path& root, const ContentIndex& idx, Diagnostics* d);
bool CheckSchemaVersion(const nlohmann::json& j, const std::string& file, Diagnostics* d);   // 4.1 rules

}  // namespace dance
