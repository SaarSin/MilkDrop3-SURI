// test_content.cpp
//
// Phase 17 M1 Task 2: content diagnostics, field tables, index and tuning.

#include "../mini_test.h"
#include "dance/content.h"

#include <filesystem>
#include <fstream>
#include <string>

using namespace dance;
namespace fs = std::filesystem;

namespace {

nlohmann::json J(const std::string& t)
{
    return nlohmann::json::parse(t);
}

int Count(const Diagnostics& d, const char* code, const char* pointer)
{
    int n = 0;
    for (const Diag& g : d.items)
        if (g.code == code && g.pointer == pointer) n++;
    return n;
}

void WriteFile(const fs::path& p, const std::string& s)
{
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << s;
}

const char* kIndexBody = "\"tuning\":\"tuning.json\",\"styles\":[\"s.json\"],\"phrases\":[\"p.json\"],\"motions\":[\"m.json\"]";

}  // namespace

TEST(TestContent_SchemaVersion)
{
    Diagnostics d;
    CHECK(CheckSchemaVersion(J("{\"schemaVersion\":\"3.1.0\"}"), "a.json", &d));
    CHECK(CheckSchemaVersion(J("{\"schemaVersion\":\"3.0.4\"}"), "a.json", &d));
    CHECK(!d.HasErrors());

    Diagnostics d2;
    CHECK(!CheckSchemaVersion(J("{\"schemaVersion\":\"3.2.0\"}"), "a.json", &d2));
    CHECK(Count(d2, "UNSUPPORTED_VERSION", "/schemaVersion") == 1);

    Diagnostics d3;
    CHECK(!CheckSchemaVersion(J("{\"schemaVersion\":\"2.9.0\"}"), "a.json", &d3));
    CHECK(Count(d3, "UNSUPPORTED_VERSION", "/schemaVersion") == 1);

    Diagnostics d4;
    CHECK(!CheckSchemaVersion(J("{}"), "a.json", &d4));
    CHECK(Count(d4, "MISSING_FIELD", "/schemaVersion") == 1);

    Diagnostics d5;
    CHECK(!CheckSchemaVersion(J("{\"schemaVersion\":3.1}"), "a.json", &d5));
    CHECK(Count(d5, "WRONG_TYPE", "/schemaVersion") == 1);
}

TEST(TestContent_UnknownField)
{
    Diagnostics d;
    ContentIndex idx;
    nlohmann::json j = J(std::string("{\"schemaVersion\":\"3.1.0\",") + kIndexBody + ",\"extra\":1}");
    ParseIndex(j, "index.json", &idx, &d);
    CHECK(d.items.size() == 1);
    CHECK(Count(d, "UNKNOWN_FIELD", "/extra") == 1);
}

TEST(TestContent_WalkerMissingAndWrongType)
{
    Diagnostics d;
    ContentIndex idx;
    ParseIndex(J("{\"schemaVersion\":\"3.1.0\",\"styles\":[\"s.json\",5],\"phrases\":\"x\",\"motions\":[\"m.json\"]}"),
               "index.json", &idx, &d);
    CHECK(Count(d, "MISSING_FIELD", "/tuning") == 1);
    CHECK(Count(d, "WRONG_TYPE", "/styles/1") == 1);
    CHECK(Count(d, "WRONG_TYPE", "/phrases") == 1);
}

TEST(TestContent_TuningDefaults)
{
    Diagnostics d;
    Tuning t;
    CHECK(ParseTuning(J("{\"schemaVersion\":\"3.1.0\"}"), "tuning.json", &t, &d));
    CHECK(!d.HasErrors());
    CHECK(t.activityLevels.low == 0.35 && t.activityLevels.medium == 0.65 && t.activityLevels.high == 0.9);
    CHECK(t.fade.minSec == 1.2 && t.fade.maxSec == 3.0);
    CHECK(t.stateFadeSec == 2.0);
    CHECK(t.minRunSec == 8.0);
    CHECK(t.styleHoldCounts == 16);
    CHECK(t.styleSwitchRatio == 1.25);
    CHECK(t.timing.lockConf == 0.8 && t.timing.softConf == 0.5 && t.timing.freeRunAfterSec == 4);
    CHECK(t.timing.recoverConf == 0.6 && t.timing.recoverSec == 2 && t.timing.freeRunBpm == 90);
    CHECK(t.warmup.seconds == 6 && t.warmup.lowEnergy == 0.35 && t.warmup.maxSeconds == 20);
    CHECK(t.peakSeconds == 6);
    CHECK(t.smoothingSec == 0.12);
    CHECK(t.maxJointSpeedDegPerSec == 720);
    CHECK(t.accentMaxDeg == 15);
    CHECK(t.accentMaxH == 0.02);
    CHECK(t.latencyMs == 0);

    Diagnostics d2;
    Tuning t2;
    CHECK(!ParseTuning(J("{\"schemaVersion\":\"3.1.0\",\"fade\":{\"minSec\":3,\"maxSec\":1}}"), "tuning.json", &t2, &d2));
    CHECK(Count(d2, "OUT_OF_RANGE", "/fade") == 1);
    CHECK(d2.items.size() == 1);

    Diagnostics d3;
    Tuning t3;
    ParseTuning(J("{\"schemaVersion\":\"3.1.0\",\"smoothingSec\":2}"), "tuning.json", &t3, &d3);
    CHECK(Count(d3, "OUT_OF_RANGE", "/smoothingSec") == 1);
    CHECK(t3.smoothingSec == 0.12);

    Diagnostics d4;
    Tuning t4;
    CHECK(ParseTuning(J("{\"schemaVersion\":\"3.1.0\",\"timing\":{\"lockConf\":0.9},\"styleHoldCounts\":32}"), "t.json", &t4, &d4));
    CHECK(t4.timing.lockConf == 0.9 && t4.timing.softConf == 0.5 && t4.styleHoldCounts == 32);

    Diagnostics d5;
    Tuning t5;
    ParseTuning(J("{\"schemaVersion\":\"3.1.0\",\"styleHoldCounts\":2.5}"), "t.json", &t5, &d5);
    CHECK(Count(d5, "WRONG_TYPE", "/styleHoldCounts") == 1);
}

TEST(TestContent_ParseErrorAndDepth)
{
    Diagnostics d;
    nlohmann::json j;
    CHECK(!ParseJsonText("{bad", "a.json", &j, &d));
    CHECK(Count(d, "PARSE_ERROR", "") == 1);

    std::string deep17 = std::string(17, '[') + std::string(17, ']');
    Diagnostics d2;
    CHECK(!ParseJsonText(deep17, "a.json", &j, &d2));
    CHECK(Count(d2, "TOO_LARGE", "") == 1);

    std::string deep16 = std::string(16, '[') + std::string(16, ']');
    Diagnostics d3;
    CHECK(ParseJsonText(deep16, "a.json", &j, &d3));
    CHECK(!d3.HasErrors());

    // brackets inside strings do not count
    Diagnostics d4;
    CHECK(ParseJsonText("{\"a\":\"[[[[[[[[[[[[[[[[[[[[\"}", "a.json", &j, &d4));

    std::string big(1024 * 1024 + 1, ' ');
    Diagnostics d5;
    CHECK(!ParseJsonText(big, "a.json", &j, &d5));
    CHECK(Count(d5, "TOO_LARGE", "") == 1);
}

TEST(TestContent_BomAccepted)
{
    fs::path root = fs::temp_directory_path() / "dance-test-bom";
    fs::remove_all(root);
    std::string body = std::string("\xEF\xBB\xBF{\"schemaVersion\":\"3.1.0\",") + kIndexBody + "}";
    WriteFile(root / "index.json", body);

    Diagnostics d;
    std::string text;
    CHECK(ReadContentFile(root, "index.json", &text, &d));
    nlohmann::json j;
    CHECK(ParseJsonText(text, "index.json", &j, &d));
    ContentIndex idx;
    CHECK(ParseIndex(j, "index.json", &idx, &d));
    CHECK(!d.HasErrors());
    CHECK(idx.styles.size() == 1 && idx.styles[0] == "s.json");
    fs::remove_all(root);
}

TEST(TestContent_BackslashPathRejected)
{
    const char* bad[] = { "styles\\house.json", "../x.json", "/abs.json", "C:/x.json", "styles/house.txt" };
    Diagnostics d;
    ContentIndex idx;
    std::string list;
    for (int i = 0; i < 5; i++) {
        if (i) list += ",";
        nlohmann::json s = bad[i];
        list += s.dump();
    }
    nlohmann::json j = J("{\"schemaVersion\":\"3.1.0\",\"tuning\":\"tuning.json\",\"styles\":[" + list +
                         "],\"phrases\":[\"p.json\"],\"motions\":[\"m.json\"]}");
    ParseIndex(j, "index.json", &idx, &d);
    for (int i = 0; i < 5; i++)
        CHECK(Count(d, "PATH_OUTSIDE_ROOT", ("/styles/" + std::to_string(i)).c_str()) == 1);
    CHECK(d.items.size() == 5);
    CHECK(IsValidContentPath("styles/house.json"));
    CHECK(!IsValidContentPath("a/../b.json"));
}

TEST(TestContent_ReadFileGuards)
{
    fs::path root = fs::temp_directory_path() / "dance-test-read";
    fs::remove_all(root);
    WriteFile(root / "ok.json", "{}");
    WriteFile(root / "big.json", std::string(1024 * 1024 + 1, ' '));
    Diagnostics d;
    std::string t;
    CHECK(ReadContentFile(root, "ok.json", &t, &d) && t == "{}");
    CHECK(!ReadContentFile(root, "../ok.json", &t, &d));
    CHECK(Count(d, "PATH_OUTSIDE_ROOT", "") == 1);
    CHECK(!ReadContentFile(root, "big.json", &t, &d));
    CHECK(Count(d, "TOO_LARGE", "") == 1);
    fs::remove_all(root);
}

TEST(TestContent_IndexComplete)
{
    fs::path root = fs::temp_directory_path() / "dance-test-index";
    fs::remove_all(root);
    WriteFile(root / "index.json", "{}");
    WriteFile(root / "tuning.json", "{}");
    WriteFile(root / "s.json", "{}");
    WriteFile(root / "sub" / "extra.json", "{}");
    WriteFile(root / "notes.txt", "ignored");

    ContentIndex idx;
    idx.tuning = "tuning.json";
    idx.styles = { "s.json", "s.json", "gone.json" };

    Diagnostics d;
    CheckIndexComplete(root, idx, &d);
    CHECK(d.items.size() == 3);
    bool extra = false;
    for (const Diag& g : d.items)
        if (g.code == "INDEX_MISMATCH" && g.file == "sub/extra.json") extra = true;
    CHECK(extra);
    CHECK(Count(d, "INDEX_MISMATCH", "/styles/1") == 1);
    CHECK(Count(d, "INDEX_MISMATCH", "/styles/2") == 1);

    // a complete index is clean
    WriteFile(root / "sub" / "extra.json", "{}");
    idx.styles = { "s.json", "sub/extra.json" };
    Diagnostics d2;
    CheckIndexComplete(root, idx, &d2);
    CHECK(!d2.HasErrors());
    fs::remove_all(root);
}

TEST(TestContent_DiagText)
{
    Diagnostics d;
    d.Add("OUT_OF_RANGE", "a/b.json", "/x/0", "too big");
    CHECK(d.ToText() == "OUT_OF_RANGE a/b.json#/x/0 too big\n");

    Diagnostics s;
    s.Add("B", "z.json", "/a", "m");
    s.Add("B", "a.json", "/b", "m");
    s.Add("A", "a.json", "/b", "m");
    s.Add("C", "a.json", "/a", "m");
    s.Sort();
    CHECK(s.items[0].code == "C" && s.items[1].code == "A" && s.items[2].code == "B" && s.items[3].file == "z.json");
}

TEST(TestContent_KnownFieldsTuning)
{
    const std::vector<FieldSpec>& f = KnownFields(EntityKind::Tuning);
    bool lock = false, ver = false;
    for (const FieldSpec& s : f) {
        if (std::string(s.pointer) == "/timing/lockConf") lock = std::string(s.type) == "number" && !s.required;
        if (std::string(s.pointer) == "/schemaVersion") ver = std::string(s.type) == "string" && s.required;
    }
    CHECK(lock);
    CHECK(ver);
}

// ---- Task 3: styles and characters ----------------------------------------------------------------

namespace {

const char* kHouse =
    "{ \"schemaVersion\": \"3.1.0\", \"id\": \"house.style\", \"name\": \"House\","
    "  \"bpmRange\": { \"min\": 115, \"max\": 130 }, \"countRates\": [1, 0.5],"
    "  \"energy\": { \"target\": 0.6, \"width\": 0.5 }, \"minConfidence\": 0.5,"
    "  \"phrasePool\": [ { \"phrase\": \"house.basic-eight\", \"weight\": 4 } ] }";

// Style with one field replaced (key -> raw JSON text), for the range tests.
std::string StyleWith(const std::string& key, const std::string& raw)
{
    nlohmann::json j = J(kHouse);
    j[key] = J(raw);
    return j.dump();
}

int StyleCount(const std::string& text, const char* code, const char* pointer)
{
    Style s; Diagnostics d;
    ParseStyle(J(text), "s.json", &s, &d);
    return Count(d, code, pointer);
}

const char* kDog =
    "{ \"schemaVersion\": \"3.1.0\", \"id\": \"char.dog-head\","
    "  \"match\": { \"file\": \"dog.glb\" },"
    "  \"joints\": {"
    "    \"Neck\": { \"bone\": \"dog_neck_01\", \"limitsDeg\": { \"x\": [-20, 20], \"y\": [-30, 30], \"z\": [-10, 10] } },"
    "    \"Head\": { \"bone\": \"dog_head\",    \"limitsDeg\": { \"x\": [-18, 18], \"y\": [-25, 25], \"z\": [-12, 12] } } },"
    "  \"capabilities\": [\"head-isolation\"], \"fallback\": [\"core.head-nod\"] }";

int CharCount(const nlohmann::json& j, const char* code, const char* pointer)
{
    Character c; Diagnostics d;
    ParseCharacter(j, "c.json", &c, &d);
    return Count(d, code, pointer);
}

}  // namespace

TEST(TestContent_StyleExample)
{
    Style s; Diagnostics d;
    CHECK(ParseStyle(J(kHouse), "styles/house.json", &s, &d));
    CHECK(!d.HasErrors());
    CHECK(s.id == "house.style" && s.name == "House" && s.role == "dance");
    CHECK(s.bpmMin == 115 && s.bpmMax == 130);
    CHECK(s.countRates.size() == 2 && s.countRates[1] == 0.5f);
    CHECK(s.phrasePool.size() == 1 && s.phrasePool[0].weight == 4);

    // defaults
    nlohmann::json j = J(kHouse);
    j.erase("countRates"); j.erase("energy"); j.erase("minConfidence");
    Style t; Diagnostics d2;
    CHECK(ParseStyle(j, "s.json", &t, &d2));
    CHECK(t.countRates.size() == 1 && t.countRates[0] == 1.0f);
    CHECK(t.role == "dance" && t.energyTarget == 0.5f && t.energyWidth == 1.0f && t.minConfidence == 0);
}

TEST(TestContent_StyleRanges)
{
    CHECK(StyleCount(StyleWith("bpmRange", "{\"min\":130,\"max\":120}"), "OUT_OF_RANGE", "/bpmRange") == 1);
    CHECK(StyleCount(StyleWith("countRates", "[1,3]"), "OUT_OF_RANGE", "/countRates/1") == 1);
    CHECK(StyleCount(StyleWith("countRates", "[1,1]"), "OUT_OF_RANGE", "/countRates/1") == 1);
    CHECK(StyleCount(StyleWith("phrasePool", "[{\"phrase\":\"house.a\",\"weight\":0}]"), "OUT_OF_RANGE", "/phrasePool/0/weight") == 1);
    CHECK(StyleCount(StyleWith("phrasePool", "[]"), "OUT_OF_RANGE", "/phrasePool") == 1);
    CHECK(StyleCount(StyleWith("role", "\"x\""), "OUT_OF_RANGE", "/role") == 1);
    CHECK(StyleCount(StyleWith("extra", "1"), "UNKNOWN_FIELD", "/extra") == 1);
}

TEST(TestContent_IdPattern)
{
    CHECK(IsValidId("core.knee-bounce"));
    CHECK(IsValidId("house.style"));
    CHECK(!IsValidId("house"));
    CHECK(!IsValidId("House.Style"));
    CHECK(!IsValidId("a..b"));
    CHECK(!IsValidId("a-.b"));
    CHECK(!IsValidId(std::string(65, 'a')));
    const char* bad[] = { "House.Style", "house", "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D.\xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D" };
    for (const char* id : bad) {
        nlohmann::json j = J(kHouse);
        j["id"] = id;
        CHECK(StyleCount(j.dump(), "OUT_OF_RANGE", "/id") == 1);
    }
    nlohmann::json j = J(kHouse);
    j["id"] = "a." + std::string(63, 'b');   // 65 characters
    CHECK(StyleCount(j.dump(), "OUT_OF_RANGE", "/id") == 1);
}

TEST(TestContent_CharacterExample)
{
    Character c; Diagnostics d;
    CHECK(ParseCharacter(J(kDog), "characters/dog-head.json", &c, &d));
    CHECK(!d.HasErrors());
    CHECK(c.id == "char.dog-head" && c.matchFile == "dog.glb");
    for (int i = 0; i < (int)Joint::Count; i++)
        CHECK(c.hasJoint[i] == (i == (int)Joint::Neck || i == (int)Joint::Head));
    const JointEntry& n = c.joints[(int)Joint::Neck];
    CHECK(n.bone == "dog_neck_01" && n.hasLimits);
    CHECK(n.limits.lo[0] == -20 && n.limits.hi[0] == 20 && n.limits.hi[1] == 30);
    CHECK(n.rotationCorrection.w == 1.0f);
    CHECK(c.capabilities.size() == 1 && c.fallback.size() == 1 && c.neutralTime == 0);
}

TEST(TestContent_CharacterRanges)
{
    nlohmann::json j = J(kDog);
    j["joints"]["Tail"] = J("{\"bone\":\"t\"}");
    CHECK(CharCount(j, "OUT_OF_RANGE", "/joints/Tail") == 1);

    j = J(kDog);
    j["joints"]["Neck"]["limitsDeg"]["x"] = J("[5,10]");
    CHECK(CharCount(j, "OUT_OF_RANGE", "/joints/Neck/limitsDeg/x") == 1);

    j = J(kDog);
    j["joints"]["Neck"]["rotationCorrection"] = J("[0,0,0,2]");
    CHECK(CharCount(j, "OUT_OF_RANGE", "/joints/Neck/rotationCorrection") == 1);

    j = J(kDog);
    j["joints"] = J("{}");
    CHECK(CharCount(j, "OUT_OF_RANGE", "/joints") == 1);

    j = J(kDog);
    j["neutral"] = J("{\"clip\":\"idle\",\"time\":-1}");
    CHECK(CharCount(j, "OUT_OF_RANGE", "/neutral/time") == 1);

    j = J(kDog);
    j["neutral"] = J("{\"offsets\":{\"Head\":[1,2,3]}}");
    Character c; Diagnostics d;
    CHECK(ParseCharacter(j, "c.json", &c, &d) && c.hasNeutralOffset[(int)Joint::Head] && c.neutralOffsetDeg[(int)Joint::Head].z == 3);

    j = J(kDog);
    j["joints"]["Neck"].erase("bone");
    CHECK(CharCount(j, "MISSING_FIELD", "/joints/Neck/bone") == 1);
}
