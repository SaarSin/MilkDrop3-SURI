// content.h
//
// Phase 17 M1: dance content plumbing. Diagnostics, the KnownFields tables that drive the generic
// JSON validator, safe file reading, the content index and the tuning profile (spec 4.1, 4.2, 4.8, 13.5).
// json_fwd.hpp is not part of the single-header vendored nlohmann, so this header includes <nlohmann/json.hpp>.
#pragma once

#include "dance/pose.h"
#include "dance/quat.h"
#include "dance/rig.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <string>
#include <vector>

namespace dance {

// Motion is the kind-agnostic table (used when "kind" is missing or unknown); MotionTracks and MotionClip add the
// per-kind required members and reject the other kind's members (appended so existing values keep their numbers).
enum class EntityKind : int { Index, Tuning, Style, Motion, Phrase, Character, MotionTracks, MotionClip };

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

// ---- styles and characters (spec 4.3, 4.7) -------------------------------------------------------

struct PoolEntry { std::string phrase; float weight; };
struct Style {
    std::string id, name, fallbackStyle, role;
    float bpmMin = 0, bpmMax = 0;
    std::vector<float> countRates;
    float energyTarget = 0.5f, energyWidth = 1.0f, minConfidence = 0;
    std::vector<PoolEntry> phrasePool;
};
struct JointEntry { std::string bone; bool hasLimits; LimitsDeg limits; Quat rotationCorrection; };
struct Character {
    std::string id, matchJointPrefix, matchFile;
    bool hasJoint[(int)Joint::Count];
    JointEntry joints[(int)Joint::Count];
    std::string neutralClip;
    float neutralTime;
    bool hasNeutralOffset[(int)Joint::Count];
    Vec3 neutralOffsetDeg[(int)Joint::Count];
    std::vector<std::string> capabilities, fallback;
    Character();
};

// Same contract as ParseIndex: walker first, then value checks; *out is always filled (defaults for bad values).
bool ParseStyle(const nlohmann::json& j, const std::string& file, Style* out, Diagnostics* d);
bool ParseCharacter(const nlohmann::json& j, const std::string& file, Character* out, Diagnostics* d);
bool IsValidId(const std::string& id);   // 4.1 pattern, at most 64 characters
bool IsValidTag(const std::string& tag); // ^[a-z0-9-]{1,32}$

// ---- motions, phrases, registry (spec 4.4-4.6, 7.2, 13.5) ---------------------------------------

struct Key { float count; Vec3 value; };
struct Track { Joint joint; std::string property;   /* "rotationDeg" | "translationH" */
               std::string interpolation; std::vector<Key> keyframes; };
struct Motion { std::string id, kind /* "tracks"|"clip" */, category; std::vector<std::string> tags, fallback;
                float intensityMin, intensityMax;
                // tracks
                float durationCounts; bool loop; std::vector<Joint> requiredJoints, optionalJoints; std::vector<Track> tracks;
                // clip
                std::string clip; float clipBpm, rateMin, rateMax; std::vector<Region> regions; bool inPlace; };
// regions empty = not given (all regions the motion touches).
struct Layer { std::string motion, role; float start, end, weight; std::vector<Region> regions; bool stretch; };
struct Phrase { std::string id; int lengthCounts; std::vector<std::string> tags; float intensity, energyTarget,
                energyWidth; int repeatMin, repeatMax; float crossfadeCounts; std::vector<Layer> layers; };
struct Registry {
    ContentIndex index; Tuning tuning;
    std::vector<Style> styles; std::vector<Phrase> phrases; std::vector<Motion> motions; std::vector<Character> characters;
    int FindStyle(const std::string& id) const;  int FindPhrase(const std::string& id) const;
    int FindMotion(const std::string& id) const; int FindCharacter(const std::string& id) const;   // -1 if absent
};

// Same contract as ParseStyle: walker first, then value checks; *out is always filled (defaults for bad values).
bool ParseMotion(const nlohmann::json& j, const std::string& file, Motion* out, Diagnostics* d);
bool ParsePhrase(const nlohmann::json& j, const std::string& file, Phrase* out, Diagnostics* d);
std::vector<Region> MotionRegions(const Motion& m);   // tracks: the regions of its track joints; clip: its regions

// Layer rules of 7.2 plus the region-subset and cycle checks of 4.6, for one phrase against a registry's motions.
// LAYER_CONFLICT / LAYER_RANGE at /layers/<i>. A layer whose motion is unknown is skipped for region/cycle checks
// (UNKNOWN_REFERENCE is LoadContent's job) but still counts as covering every count.
void CheckPhraseLayers(const Phrase& p, const std::string& file, const Registry& reg, Diagnostics* d);

// Reads index.json, every listed file, validates all (per file + cross-file), sorts diagnostics.
// On any error: returns false, *out untouched. Lists stay in index order (= content order, 4.1).
bool LoadContent(const std::filesystem::path& root, Registry* out, Diagnostics* d);

}  // namespace dance
