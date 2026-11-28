// test_content.cpp
//
// Phase 17 M1 Task 2: content diagnostics, field tables, index and tuning.

#include <process.h>   // _getpid: per-process temp names (parallel worktrees)
#include "../mini_test.h"
#include "dance/content_json.h"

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
    CHECK(t.layerBlendCounts == 0.5);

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
    fs::path root = fs::temp_directory_path() / ("dance-test-bom-" + std::to_string(_getpid()));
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
    fs::path root = fs::temp_directory_path() / ("dance-test-read-" + std::to_string(_getpid()));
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
    fs::path root = fs::temp_directory_path() / ("dance-test-index-" + std::to_string(_getpid()));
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

TEST(TestContent_ToTextEscapesControlChars)
{
    Diagnostics d;
    d.Add("CODE", "\t", "/p\x7f", std::string("a\nb\x01"));
    d.Add("X\r", "f", "", "ok");
    const std::string t = d.ToText();
    CHECK(t.find("a\\x0Ab\\x01") != std::string::npos);
    CHECK(t.find("\\x09") != std::string::npos);
    CHECK(t.find("\\x7F") != std::string::npos);
    CHECK(t.find("X\\x0D ") != std::string::npos);
    size_t nl = 0;
    for (char c : t) if (c == '\n') nl++;
    CHECK(nl == d.items.size());
    CHECK(t.find('\x01') == std::string::npos);
    CHECK(t.find('\r') == std::string::npos);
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

// 7.5: layerBlendCounts is 0..2; out of range gives OUT_OF_RANGE and keeps the default, missing gives 0.5.
TEST(TestContent_LayerBlendCountsRange)
{
    for (const char* bad : { "-0.1", "2.5" }) {
        Diagnostics d;
        Tuning t;
        CHECK(!ParseTuning(J(std::string("{\"schemaVersion\":\"3.1.0\",\"layerBlendCounts\":") + bad + "}"),
                           "tuning.json", &t, &d));
        CHECK(Count(d, "OUT_OF_RANGE", "/layerBlendCounts") == 1 && d.items.size() == 1);
        CHECK(t.layerBlendCounts == 0.5);
    }
    for (double good : { 0.0, 1.25, 2.0 }) {
        Diagnostics d;
        Tuning t;
        CHECK(ParseTuning(J("{\"schemaVersion\":\"3.1.0\",\"layerBlendCounts\":" + std::to_string(good) + "}"),
                          "tuning.json", &t, &d));
        CHECK(d.items.empty() && t.layerBlendCounts == good);
    }
    Diagnostics d;
    Tuning t;
    t.layerBlendCounts = 1.7;
    CHECK(ParseTuning(J("{\"schemaVersion\":\"3.1.0\"}"), "tuning.json", &t, &d));
    CHECK(t.layerBlendCounts == 0.5);
    Diagnostics dw;
    ParseTuning(J("{\"schemaVersion\":\"3.1.0\",\"layerBlendCounts\":\"x\"}"), "tuning.json", &t, &dw);
    CHECK(Count(dw, "WRONG_TYPE", "/layerBlendCounts") == 1 && t.layerBlendCounts == 0.5);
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

// M6: the rest of the style ranges, each at its JSON pointer
TEST(TestContent_StyleRangesMore)
{
    CHECK(StyleCount(StyleWith("bpmRange", "{\"min\":30,\"max\":120}"), "OUT_OF_RANGE", "/bpmRange/min") == 1);
    CHECK(StyleCount(StyleWith("bpmRange", "{\"min\":100,\"max\":230}"), "OUT_OF_RANGE", "/bpmRange/max") == 1);
    CHECK(StyleCount(StyleWith("bpmRange", "{\"min\":120,\"max\":120}"), "OUT_OF_RANGE", "/bpmRange") == 1);
    CHECK(StyleCount(StyleWith("countRates", "[0.75]"), "OUT_OF_RANGE", "/countRates/0") == 1);
    CHECK(StyleCount(StyleWith("phrasePool", "[{\"phrase\":\"house.a\",\"weight\":101}]"), "OUT_OF_RANGE", "/phrasePool/0/weight") == 1);
    CHECK(StyleCount(StyleWith("phrasePool", "[{\"phrase\":\"house.a\",\"weight\":1},{\"phrase\":\"house.a\",\"weight\":1}]"),
                     "OUT_OF_RANGE", "/phrasePool/1/phrase") == 1);
    CHECK(StyleCount(StyleWith("energy", "{\"target\":1.5,\"width\":0.3}"), "OUT_OF_RANGE", "/energy/target") == 1);
    CHECK(StyleCount(StyleWith("energy", "{\"target\":0.5,\"width\":0.01}"), "OUT_OF_RANGE", "/energy/width") == 1);
    CHECK(StyleCount(StyleWith("minConfidence", "1.5"), "OUT_OF_RANGE", "/minConfidence") == 1);
    CHECK(StyleCount(StyleWith("name", "\"\""), "OUT_OF_RANGE", "/name") == 1);
    CHECK(StyleCount(StyleWith("name", "\"0123456789012345678901234567890123\""), "OUT_OF_RANGE", "/name") == 1);
}

// M6: freeRunAfterSec must be more than 0
TEST(TestContent_FreeRunAfterSecMin)
{
    Diagnostics d;
    Tuning t;
    ParseTuning(J("{\"schemaVersion\":\"3.1.0\",\"timing\":{\"freeRunAfterSec\":0}}"), "tuning.json", &t, &d);
    CHECK(Count(d, "OUT_OF_RANGE", "/timing/freeRunAfterSec") == 1);
    Diagnostics d2;
    Tuning t2;
    ParseTuning(J("{\"schemaVersion\":\"3.1.0\",\"timing\":{\"freeRunAfterSec\":0.5}}"), "tuning.json", &t2, &d2);
    CHECK(Count(d2, "OUT_OF_RANGE", "/timing/freeRunAfterSec") == 0);
    CHECK(t2.timing.freeRunAfterSec == 0.5);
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

    // M6: the rest of the character ranges
    j = J(kDog);
    j["joints"]["Neck"]["limitsDeg"]["y"] = J("[-190,30]");
    CHECK(CharCount(j, "OUT_OF_RANGE", "/joints/Neck/limitsDeg/y") == 1);

    j = J(kDog);
    j["joints"]["Head"]["bone"] = J("\"dog_neck_01\"");   // two canonical joints on one bone
    CHECK(CharCount(j, "OUT_OF_RANGE", "/joints/Neck/bone") + CharCount(j, "OUT_OF_RANGE", "/joints/Head/bone") == 1);

    j = J(kDog);
    j["capabilities"] = J("[\"Head Isolation\"]");
    CHECK(CharCount(j, "OUT_OF_RANGE", "/capabilities/0") == 1);

    j = J(kDog);
    j["fallback"] = J("[\"Not An Id\"]");
    CHECK(CharCount(j, "OUT_OF_RANGE", "/fallback/0") == 1);

    j = J(kDog);
    j["neutral"] = J("{\"offsets\":{\"Wing\":[1,2,3]}}");
    CHECK(CharCount(j, "OUT_OF_RANGE", "/neutral/offsets/Wing") == 1);
}

// ================================================================================================
// Task 4: motions, phrases, layer rules, cross-references and the atomic loader
// ================================================================================================

namespace {

fs::path GoodRoot()
{
    return fs::path(__FILE__).parent_path() / "fixtures" / "content-good";
}

nlohmann::json ReadJ(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return nlohmann::json::parse(s);
}

nlohmann::json GoodJ(const char* rel) { return ReadJ(GoodRoot() / rel); }

bool Has(const Diagnostics& d, const char* code, const char* file, const char* pointer)
{
    for (const Diag& g : d.items)
        if (g.code == code && g.file == file && g.pointer == pointer) return true;
    return false;
}

int CountCode(const Diagnostics& d, const char* code)
{
    int n = 0;
    for (const Diag& g : d.items) if (g.code == code) n++;
    return n;
}

struct TempTree {
    fs::path dir;
    TempTree(const char* name)
    {
        dir = fs::temp_directory_path() / (std::string("md3-dance-") + name + "-" + std::to_string(_getpid()));
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
    }
    ~TempTree() { std::error_code ec; fs::remove_all(dir, ec); }
    void CopyGood() { fs::copy(GoodRoot(), dir, fs::copy_options::recursive); }
    nlohmann::json Read(const char* rel) { return ReadJ(dir / rel); }
    void Write(const char* rel, const nlohmann::json& j) { WriteFile(dir / rel, j.dump(1)); }
};

Diagnostics MotionDiag(const nlohmann::json& j, Motion* m = nullptr)
{
    Motion tmp; Diagnostics d;
    ParseMotion(j, "m.json", m ? m : &tmp, &d);
    return d;
}

Diagnostics PhraseDiag(const nlohmann::json& j, const Registry& reg, Phrase* p = nullptr)
{
    Phrase tmp; Diagnostics d;
    ParsePhrase(j, "p.json", p ? p : &tmp, &d);
    if (!d.HasErrors()) CheckPhraseLayers(p ? *p : tmp, "p.json", reg, &d);
    return d;
}

Registry LoadGood()
{
    Registry r; Diagnostics d;
    LoadContent(GoodRoot(), &r, &d);
    return r;
}

nlohmann::json PhraseOf(const std::string& layers, int len = 8)
{
    return J("{\"schemaVersion\":\"3.1.0\",\"id\":\"t.phrase\",\"lengthCounts\":" + std::to_string(len) +
             ",\"layers\":" + layers + "}");
}

}  // namespace

TEST(TestContent_MotionTracksExample)
{
    Motion m; Diagnostics d;
    CHECK(ParseMotion(GoodJ("motions/core/knee-bounce.json"), "k.json", &m, &d));
    CHECK(!d.HasErrors());
    CHECK(m.id == "core.knee-bounce" && m.kind == "tracks" && m.category == "groove");
    CHECK(m.tracks.size() == 5 && m.tracks[0].interpolation == "cubic");
    CHECK(m.tracks[4].joint == Joint::Hips && m.tracks[4].property == "translationH" && m.tracks[4].keyframes.size() == 3);
    CHECK(m.requiredJoints.size() == 4 && m.optionalJoints.size() == 1 && m.fallback.size() == 1);
    CHECK(m.intensityMin == 0.3f && m.intensityMax == 1.0f && m.durationCounts == 1.0f && m.loop);

    nlohmann::json j = GoodJ("motions/core/knee-bounce.json");
    j.erase("intensity");
    Motion m2; Diagnostics d2;
    CHECK(ParseMotion(j, "k.json", &m2, &d2) && m2.intensityMin == 0.3f && m2.intensityMax == 1.0f);
}

TEST(TestContent_MotionClipExample)
{
    Motion m; Diagnostics d;
    CHECK(ParseMotion(GoodJ("motions/core/idle-clip.json"), "c.json", &m, &d));
    CHECK(!d.HasErrors());
    CHECK(m.kind == "clip" && m.clip == "Idle_02" && m.clipBpm == 0);
    CHECK(m.rateMin == 0.8f && m.rateMax == 1.25f);
    CHECK(m.regions.size() == 6);
    CHECK(m.requiredJoints.size() == 1 && m.requiredJoints[0] == Joint::Hips);
    CHECK(m.inPlace);
    CHECK(MotionRegions(m).size() == 6);

    nlohmann::json j = GoodJ("motions/core/idle-clip.json");
    j["clipBpm"] = 10;
    CHECK(Has(MotionDiag(j), "OUT_OF_RANGE", "m.json", "/clipBpm"));
    j = GoodJ("motions/core/idle-clip.json");
    j["durationCounts"] = 1;
    CHECK(Has(MotionDiag(j), "UNKNOWN_FIELD", "m.json", "/durationCounts"));
    j = GoodJ("motions/core/head-nod.json");
    j["clip"] = "x";
    CHECK(Has(MotionDiag(j), "UNKNOWN_FIELD", "m.json", "/clip"));
    j = GoodJ("motions/core/head-nod.json");
    j.erase("tracks");
    CHECK(Has(MotionDiag(j), "MISSING_FIELD", "m.json", "/tracks"));
    j = GoodJ("motions/core/head-nod.json");
    j["kind"] = "blob";
    CHECK(Has(MotionDiag(j), "OUT_OF_RANGE", "m.json", "/kind"));

    Motion nod;
    Diagnostics dn;
    CHECK(ParseMotion(GoodJ("motions/core/head-nod.json"), "n.json", &nod, &dn));
    std::vector<Region> r = MotionRegions(nod);
    CHECK(r.size() == 1 && r[0] == Region::Head);
}

TEST(TestContent_Keyframes)
{
    const char* kp = "/tracks/0/keyframes";
    nlohmann::json j = GoodJ("motions/core/head-nod.json");
    CHECK(!MotionDiag(j).HasErrors());

    j["tracks"][0]["keyframes"][1]["count"] = 0;
    CHECK(Has(MotionDiag(j), "BAD_KEYFRAMES", "m.json", kp));

    j = GoodJ("motions/core/head-nod.json");
    j["tracks"][0]["keyframes"][0]["count"] = 0.25;
    CHECK(Has(MotionDiag(j), "BAD_KEYFRAMES", "m.json", kp));

    j = GoodJ("motions/core/head-nod.json");
    j["tracks"][0]["keyframes"][2]["count"] = 2;
    CHECK(Has(MotionDiag(j), "BAD_KEYFRAMES", "m.json", kp));

    j = GoodJ("motions/core/head-nod.json");
    j["tracks"][0]["keyframes"][2]["value"][0] = 10.001;
    CHECK(Has(MotionDiag(j), "BAD_KEYFRAMES", "m.json", kp));
    j["loop"] = false;   // not looping: first and last values may differ
    CHECK(!MotionDiag(j).HasErrors());

    j = GoodJ("motions/core/head-nod.json");
    j["tracks"][0]["keyframes"] = J("[{\"count\":0,\"value\":[1,0,0]}]");
    Diagnostics d = MotionDiag(j);
    CHECK(Has(d, "BAD_KEYFRAMES", "m.json", kp));
    CHECK(CountCode(d, "BAD_KEYFRAMES") == 1);
}

TEST(TestContent_TrackRules)
{
    nlohmann::json j = GoodJ("motions/core/head-nod.json");
    j["requiredJoints"] = J("[\"LeftHand\"]");
    j["optionalJoints"] = J("[]");
    j["tracks"] = J("[{\"joint\":\"LeftHand\",\"property\":\"translationH\",\"keyframes\":"
                    "[{\"count\":0,\"value\":[0,0,0]},{\"count\":1,\"value\":[0,0,0]}]}]");
    CHECK(Has(MotionDiag(j), "OUT_OF_RANGE", "m.json", "/tracks/0/property"));

    j = GoodJ("motions/core/head-nod.json");
    j["tracks"][0]["keyframes"][0]["value"][0] = 180.5;   // rotationDeg is within +-180 (any facing, 2026-11-10)
    j["tracks"][0]["keyframes"][2]["value"][0] = -180.5;
    Diagnostics d = MotionDiag(j);
    CHECK(Has(d, "OUT_OF_RANGE", "m.json", "/tracks/0/keyframes/0/value/0"));
    CHECK(Has(d, "OUT_OF_RANGE", "m.json", "/tracks/0/keyframes/2/value/0"));
    for (int a = 0; a < 3; a++) {   // 179 and -179 (also beyond the old +-90) on every axis are accepted
        j = GoodJ("motions/core/head-nod.json");
        j["tracks"][0]["keyframes"][0]["value"][a] = 179;
        j["tracks"][0]["keyframes"][1]["value"][a] = -179;
        j["tracks"][0]["keyframes"][2]["value"][a] = 179;
        CHECK(MotionDiag(j).items.empty());
    }

    j = GoodJ("motions/core/knee-bounce.json");
    j["tracks"][4]["keyframes"][0]["value"][1] = 1.2;   // spike (Rokoko): Hips translationH limit +-1 h
    j["tracks"][4]["keyframes"][2]["value"][1] = 1.2;
    CHECK(Has(MotionDiag(j), "OUT_OF_RANGE", "m.json", "/tracks/4/keyframes/0/value/1"));

    j = GoodJ("motions/core/head-nod.json");
    j["optionalJoints"] = J("[]");
    CHECK(Has(MotionDiag(j), "OUT_OF_RANGE", "m.json", "/tracks/1/joint"));

    j = GoodJ("motions/core/head-nod.json");
    j["optionalJoints"] = J("[\"Neck\",\"Head\"]");
    CHECK(Has(MotionDiag(j), "OUT_OF_RANGE", "m.json", "/optionalJoints/1"));

    j = GoodJ("motions/core/head-nod.json");
    j["tracks"].push_back(j["tracks"][0]);
    CHECK(Has(MotionDiag(j), "OUT_OF_RANGE", "m.json", "/tracks/2"));

    j = GoodJ("motions/core/head-nod.json");
    j["durationCounts"] = 100;
    CHECK(Has(MotionDiag(j), "OUT_OF_RANGE", "m.json", "/durationCounts"));
    j = GoodJ("motions/core/head-nod.json");
    j["tracks"][0]["interpolation"] = "spline";
    CHECK(Has(MotionDiag(j), "OUT_OF_RANGE", "m.json", "/tracks/0/interpolation"));
    j = GoodJ("motions/core/head-nod.json");
    j["tracks"][0]["keyframes"][0]["value"] = J("[1,2]");
    CHECK(Has(MotionDiag(j), "OUT_OF_RANGE", "m.json", "/tracks/0/keyframes/0/value"));
}

TEST(TestContent_PhraseExample)
{
    Phrase p; Diagnostics d;
    CHECK(ParsePhrase(GoodJ("phrases/house/basic-eight.json"), "p.json", &p, &d));
    CHECK(!d.HasErrors());
    CHECK(p.id == "house.basic-eight" && p.lengthCounts == 8 && p.layers.size() == 2);
    CHECK(p.intensity == 0.6f && p.energyTarget == 0.6f && p.energyWidth == 0.5f);
    CHECK(p.repeatMin == 2 && p.repeatMax == 4 && p.crossfadeCounts == 2.0f);
    CHECK(p.layers[0].role == "primary" && p.layers[0].weight == 1.0f && p.layers[0].start == 0 && p.layers[0].end == 8);
    CHECK(!p.layers[0].stretch && p.layers[0].regions.empty());
    CHECK(p.layers[1].role == "accent" && p.layers[1].weight == 0.25f && p.layers[1].start == 4 && p.layers[1].end == 8);

    Phrase q; Diagnostics dq;
    nlohmann::json j = PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"accent\"}]");
    CHECK(ParsePhrase(j, "q.json", &q, &dq) && q.layers[0].weight == 0.3f);
    CHECK(q.intensity == 0.5f && q.repeatMin == 1 && q.repeatMax == 2 && q.crossfadeCounts == 2.0f);

    nlohmann::json bad = PhraseOf("[]");
    Registry reg = LoadGood();
    CHECK(Has(PhraseDiag(bad, reg), "OUT_OF_RANGE", "p.json", "/layers"));
    bad = PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\"}]", 65);   // spike (Rokoko): 4..64
    CHECK(Has(PhraseDiag(bad, reg), "OUT_OF_RANGE", "p.json", "/lengthCounts"));
    bad = PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\"}]", 3);
    CHECK(Has(PhraseDiag(bad, reg), "OUT_OF_RANGE", "p.json", "/lengthCounts"));
}

TEST(TestContent_LayerRules)
{
    Registry reg = LoadGood();
    CHECK(reg.motions.size() == 5);

    // two primaries covering core over 0..8
    Diagnostics d = PhraseDiag(PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\"},{\"motion\":\"house.jacking\",\"role\":\"primary\"}]"), reg);
    CHECK(Has(d, "LAYER_CONFLICT", "p.json", "/layers/1") && CountCode(d, "LAYER_CONFLICT") == 1);

    // two accents overlapping at count 4
    d = PhraseDiag(PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\"},"
                            "{\"motion\":\"core.head-nod\",\"role\":\"accent\",\"start\":0,\"end\":6},"
                            "{\"motion\":\"house.jacking\",\"role\":\"accent\",\"start\":4,\"end\":8}]"), reg);
    CHECK(Has(d, "LAYER_CONFLICT", "p.json", "/layers/2") && CountCode(d, "LAYER_CONFLICT") == 1);

    // primary only on 0..4 of 8: a gap at 4
    d = PhraseDiag(PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\",\"start\":0,\"end\":4}]"), reg);
    CHECK(Has(d, "LAYER_CONFLICT", "p.json", "/layers") && CountCode(d, "LAYER_CONFLICT") == 1);

    // accent weight 0.6
    d = PhraseDiag(PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\"},{\"motion\":\"core.head-nod\",\"role\":\"accent\",\"weight\":0.6}]"), reg);
    CHECK(Has(d, "OUT_OF_RANGE", "p.json", "/layers/1/weight"));

    // end 9 in an 8-count phrase
    d = PhraseDiag(PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\",\"end\":9}]"), reg);
    CHECK(Has(d, "OUT_OF_RANGE", "p.json", "/layers/0/end"));

    // not a multiple of 0.25
    d = PhraseDiag(PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\",\"end\":7.9}]"), reg);
    CHECK(Has(d, "OUT_OF_RANGE", "p.json", "/layers/0/end"));

    // accent on a region no primary covers: valid
    d = PhraseDiag(PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\"},{\"motion\":\"core.head-nod\",\"role\":\"accent\",\"weight\":0.3}]"), reg);
    CHECK(!d.HasErrors());

    // two primaries on disjoint regions: valid
    d = PhraseDiag(PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\"},{\"motion\":\"core.head-nod\",\"role\":\"primary\"}]"), reg);
    CHECK(!d.HasErrors());

    // regions not a subset of the regions of the motion
    d = PhraseDiag(PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\",\"regions\":[\"leftArm\"]}]"), reg);
    CHECK(Has(d, "LAYER_RANGE", "p.json", "/layers/0/regions"));

    // a valid explicit subset
    d = PhraseDiag(PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\",\"regions\":[\"core\"]}]"), reg);
    CHECK(!d.HasErrors());

    // cycle must divide end - start unless stretch
    const char* cyc = "[{\"motion\":\"core.sway\",\"role\":\"primary\"},{\"motion\":\"house.jacking\",\"role\":\"accent\",\"start\":4,\"end\":5%s}]";
    char buf[512];
    snprintf(buf, sizeof(buf), cyc, "");
    d = PhraseDiag(PhraseOf(buf), reg);
    CHECK(Has(d, "LAYER_RANGE", "p.json", "/layers/1"));
    snprintf(buf, sizeof(buf), cyc, ",\"stretch\":true");
    d = PhraseDiag(PhraseOf(buf), reg);
    CHECK(!d.HasErrors());

    // ruling I2 (M3a): a clip motion cannot be an accent; as a primary it is fine
    d = PhraseDiag(PhraseOf("[{\"motion\":\"core.sway\",\"role\":\"primary\"},{\"motion\":\"core.idle-clip\",\"role\":\"accent\",\"weight\":0.3}]"), reg);
    CHECK(Has(d, "OUT_OF_RANGE", "p.json", "/layers/1/motion") && CountCode(d, "OUT_OF_RANGE") == 1);
    CHECK(d.ToText().find("clip motions cannot be accents") != std::string::npos);
    d = PhraseDiag(PhraseOf("[{\"motion\":\"core.idle-clip\",\"role\":\"primary\"}]"), reg);
    CHECK(!d.HasErrors());

    // an unknown motion in a layer is not a layer error here (LoadContent reports the reference)
    d = PhraseDiag(PhraseOf("[{\"motion\":\"core.nope\",\"role\":\"primary\"}]"), reg);
    CHECK(!d.HasErrors());
}

TEST(TestContent_LoadGood)
{
    Registry r; Diagnostics d;
    CHECK(LoadContent(GoodRoot(), &r, &d));
    CHECK(!d.HasErrors());
    CHECK(r.styles.size() == 2 && r.styles[0].id == "core.style" && r.styles[1].id == "house.style");
    CHECK(r.phrases.size() == 2 && r.phrases[0].id == "core.idle-breathe" && r.phrases[1].id == "house.basic-eight");
    CHECK(r.motions.size() == 5 && r.motions[0].id == "core.knee-bounce" && r.motions[1].id == "core.sway" &&
          r.motions[2].id == "core.head-nod" && r.motions[3].id == "house.jacking" && r.motions[4].id == "core.idle-clip");
    CHECK(r.characters.size() == 1 && r.characters[0].id == "char.dog-head");
    CHECK(r.FindStyle("house.style") == 1 && r.FindPhrase("core.idle-breathe") == 0 && r.FindMotion("core.idle-clip") == 4);
    CHECK(r.FindCharacter("char.dog-head") == 0 && r.FindMotion("nope.nope") == -1 && r.FindStyle("") == -1);
    CHECK(r.tuning.fade.maxSec == 3.0);
    CHECK(r.index.motions.size() == 5);
    // the dog test relies on head-nod using only Neck and Head
    const Motion& nod = r.motions[2];
    CHECK(nod.tracks.size() == 2 && nod.requiredJoints.size() == 1 && nod.optionalJoints.size() == 1 && nod.durationCounts == 1.0f);
}

TEST(TestContent_CrossRefs)
{
    {
        TempTree t("xref-pool");
        t.CopyGood();
        nlohmann::json s = t.Read("styles/house.json");
        s["phrasePool"][0]["phrase"] = "house.nope";
        t.Write("styles/house.json", s);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(Has(d, "UNKNOWN_REFERENCE", "styles/house.json", "/phrasePool/0/phrase"));
    }
    {
        TempTree t("xref-dup");
        t.CopyGood();
        nlohmann::json m = t.Read("motions/core/head-nod.json");
        m["id"] = "core.sway";
        t.Write("motions/core/head-nod.json", m);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(Has(d, "DUPLICATE_ID", "motions/core/head-nod.json", "/id"));
    }
    {
        TempTree t("xref-dup-types");
        t.CopyGood();
        nlohmann::json m = t.Read("characters/dog-head.json");
        m["id"] = "house.style";
        t.Write("characters/dog-head.json", m);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(Has(d, "DUPLICATE_ID", "characters/dog-head.json", "/id"));
    }
    {
        TempTree t("xref-cycle");
        t.CopyGood();   // knee-bounce.fallback = [sway]
        nlohmann::json b = t.Read("motions/core/sway.json");
        b["fallback"] = J("[\"core.knee-bounce\"]");
        t.Write("motions/core/sway.json", b);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(CountCode(d, "FALLBACK_CYCLE") == 1);
        CHECK(Has(d, "FALLBACK_CYCLE", "motions/core/sway.json", "/fallback/0"));
    }
    {
        TempTree t("xref-style-cycle");
        t.CopyGood();
        nlohmann::json s = t.Read("styles/house.json");
        s["fallbackStyle"] = "house.style";
        t.Write("styles/house.json", s);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(CountCode(d, "FALLBACK_CYCLE") == 1);
    }
    {
        TempTree t("xref-fallback-style");
        t.CopyGood();
        nlohmann::json s = t.Read("styles/house.json");
        s["fallbackStyle"] = "core.style";   // must be a dance style
        t.Write("styles/house.json", s);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(Has(d, "UNKNOWN_REFERENCE", "styles/house.json", "/fallbackStyle"));
    }
    {
        TempTree t("xref-motion-fallback");
        t.CopyGood();
        nlohmann::json m = t.Read("motions/core/knee-bounce.json");
        m["fallback"] = J("[\"core.swayy\"]");
        t.Write("motions/core/knee-bounce.json", m);
        nlohmann::json c = t.Read("characters/dog-head.json");
        c["fallback"] = J("[\"core.nope\"]");
        t.Write("characters/dog-head.json", c);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(Has(d, "UNKNOWN_REFERENCE", "motions/core/knee-bounce.json", "/fallback/0"));
        CHECK(Has(d, "UNKNOWN_REFERENCE", "characters/dog-head.json", "/fallback/0"));
    }
    {
        TempTree t("xref-no-core");
        t.CopyGood();
        nlohmann::json s = t.Read("styles/core.json");
        s["role"] = "dance";
        t.Write("styles/core.json", s);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(Has(d, "OUT_OF_RANGE", "index.json", "/styles"));
    }
    {
        TempTree t("xref-two-core");
        t.CopyGood();
        nlohmann::json s = t.Read("styles/house.json");
        s["role"] = "core";
        t.Write("styles/house.json", s);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(Has(d, "OUT_OF_RANGE", "index.json", "/styles"));
    }
    {
        TempTree t("xref-reserved");
        t.CopyGood();
        nlohmann::json s = t.Read("styles/house.json");
        s["phrasePool"].push_back(J("{\"phrase\":\"core.idle-breathe\",\"weight\":1}"));
        t.Write("styles/house.json", s);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(Has(d, "OUT_OF_RANGE", "styles/house.json", "/phrasePool/1/phrase"));
    }
    {
        TempTree t("xref-layer-motion");
        t.CopyGood();
        nlohmann::json p = t.Read("phrases/house/basic-eight.json");
        p["layers"][1]["motion"] = "core.nope";
        t.Write("phrases/house/basic-eight.json", p);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(Has(d, "UNKNOWN_REFERENCE", "phrases/house/basic-eight.json", "/layers/1/motion"));
    }
    {
        TempTree t("xref-clip-accent");   // ruling I2, through LoadContent
        t.CopyGood();
        nlohmann::json p = t.Read("phrases/house/basic-eight.json");
        p["layers"][1]["motion"] = "core.idle-clip";
        t.Write("phrases/house/basic-eight.json", p);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(Has(d, "OUT_OF_RANGE", "phrases/house/basic-eight.json", "/layers/1/motion"));
    }
    {
        TempTree t("xref-layer-rules-in-load");
        t.CopyGood();
        nlohmann::json p = t.Read("phrases/house/basic-eight.json");
        p["layers"][1]["role"] = "primary";
        p["layers"][1]["motion"] = "core.sway";
        p["layers"][1].erase("weight");
        t.Write("phrases/house/basic-eight.json", p);
        Registry r; Diagnostics d;
        CHECK(!LoadContent(t.dir, &r, &d));
        CHECK(Has(d, "LAYER_CONFLICT", "phrases/house/basic-eight.json", "/layers/1"));
    }
}

TEST(TestContent_LoadMissingListedFile)
{
    TempTree t("missing");
    t.CopyGood();
    fs::remove(t.dir / "motions/core/sway.json");
    Registry r; Diagnostics d;
    CHECK(!LoadContent(t.dir, &r, &d));
    CHECK(Has(d, "INDEX_MISMATCH", "index.json", "/motions/1"));
    CHECK(CountCode(d, "INDEX_MISMATCH") == 1);
    CHECK(CountCode(d, "PARSE_ERROR") == 0);
}

TEST(TestContent_LoadAtomic)
{
    Registry r;
    Diagnostics d0;
    CHECK(LoadContent(GoodRoot(), &r, &d0));

    TempTree t("atomic");
    t.CopyGood();
    nlohmann::json s = t.Read("styles/house.json");
    s["phrasePool"][0]["phrase"] = "house.nope";
    t.Write("styles/house.json", s);
    Diagnostics d;
    CHECK(!LoadContent(t.dir, &r, &d));
    CHECK(d.HasErrors());
    CHECK(r.styles.size() == 2 && r.phrases.size() == 2 && r.motions.size() == 5 && r.characters.size() == 1);
    CHECK(r.styles[1].id == "house.style" && r.motions[4].id == "core.idle-clip" && r.styles[1].phrasePool[0].phrase == "house.basic-eight");
}

TEST(TestContent_AllErrorsSorted)
{
    TempTree t("sorted");
    t.CopyGood();
    nlohmann::json s = t.Read("styles/house.json");
    s["phrasePool"][0]["phrase"] = "house.nope";
    t.Write("styles/house.json", s);
    nlohmann::json p = t.Read("phrases/house/basic-eight.json");
    p["layers"][1]["motion"] = "core.nope";
    p["layers"][0]["motion"] = "house.nope";
    t.Write("phrases/house/basic-eight.json", p);
    Registry r; Diagnostics d;
    CHECK(!LoadContent(t.dir, &r, &d));
    CHECK(d.items.size() == 3);
    if (d.items.size() == 3) {
        CHECK(d.items[0].file == "phrases/house/basic-eight.json" && d.items[0].pointer == "/layers/0/motion");
        CHECK(d.items[1].file == "phrases/house/basic-eight.json" && d.items[1].pointer == "/layers/1/motion");
        CHECK(d.items[2].file == "styles/house.json" && d.items[2].pointer == "/phrasePool/0/phrase");
    }
}

TEST(TestContent_IndexCap)
{
    TempTree t("cap");
    WriteFile(t.dir / "index.json", "{}");
    for (int i = 0; i < 2000; i++) WriteFile(t.dir / ("f" + std::to_string(i) + ".json"), "{}");
    ContentIndex idx;
    Diagnostics d;
    CheckIndexComplete(t.dir, idx, &d);
    CHECK(CountCode(d, "TOO_LARGE") == 1);
    CHECK(d.items.size() == 1);   // enumeration stopped at the cap, no per-file noise

    fs::remove(t.dir / "f0.json");   // 1999 + index.json = 2000: allowed
    Diagnostics d2;
    CheckIndexComplete(t.dir, idx, &d2);
    CHECK(CountCode(d2, "TOO_LARGE") == 0);
}

TEST(TestContent_CharacterDuplicateBone)
{
    // Head comes first in the file, Neck first in canonical order: the error lands on the second one (Head).
    nlohmann::json j = J(kDog);
    j["joints"]["Head"]["bone"] = "dog_neck_01";
    Character c; Diagnostics d;
    CHECK(!ParseCharacter(j, "c.json", &c, &d));
    CHECK(Count(d, "OUT_OF_RANGE", "/joints/Head/bone") == 1);
    CHECK(Count(d, "OUT_OF_RANGE", "/joints/Neck/bone") == 0);
    bool names = false;
    for (const Diag& g : d.items)
        if (g.pointer == "/joints/Head/bone" && g.message.find("Neck") != std::string::npos && g.message.find("Head") != std::string::npos) names = true;
    CHECK(names);

    // two different bones are still fine
    Character c2; Diagnostics d2;
    CHECK(ParseCharacter(J(kDog), "c.json", &c2, &d2));
}

TEST(TestContent_IndexListsItself)
{
    TempTree t("self");
    t.CopyGood();
    nlohmann::json idx = t.Read("index.json");
    idx["motions"].push_back("index.json");
    t.Write("index.json", idx);
    Registry r; Diagnostics d;
    CHECK(!LoadContent(t.dir, &r, &d));
    CHECK(Has(d, "INDEX_MISMATCH", "index.json", "/motions/5"));
    CHECK(CountCode(d, "INDEX_MISMATCH") == 1);
}

TEST(TestContent_UnicodeFileName)
{
    TempTree t("unicode");
    t.CopyGood();
    WriteFile(t.dir / fs::u8path(u8"\u05e8\u05d9-\u65e5\u672c.json"), "{}");
    Registry r; Diagnostics d;
    bool threw = false, ok = true;
    try { ok = LoadContent(t.dir, &r, &d); } catch (...) { threw = true; }
    CHECK(!threw);
    CHECK(!ok);
    int mismatches = 0;
    for (const Diag& g : d.items)
        if (g.code == "INDEX_MISMATCH" && g.message.find("not listed") != std::string::npos) mismatches++;
    CHECK(mismatches == 1);
    CHECK(CountCode(d, "INDEX_MISMATCH") == 1);
}
