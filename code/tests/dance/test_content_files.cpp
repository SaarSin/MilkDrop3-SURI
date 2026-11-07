// test_content_files.cpp
//
// Phase 17 M1 Task 6: acceptance tests C1-C4 (spec section 20) against the files on disk:
// the shipped content (content/dance), the per-error-code fixtures (content-bad) and the JSON Schema
// documentation files (docs/dance/schemas).
//
// C4 rule (schema vs validator). A schema file is documentation, but the validator tables (KnownFields) are the
// truth, so the test compares them:
//   * Schema pointers: walk "properties" (key), "items" (*) and "additionalProperties" (*) objects. A "$ref" to
//     "#/$defs/<name>" is followed. Each pointer has the schema's "type" and a "required" flag (the key is in the
//     parent's "required" list; items and additionalProperties are never required).
//   * A schema pointer maps to the validator entry that matches it with the fewest "*" (a "*" in the table matches
//     any key or index, so /limitsDeg/x/* maps to /limitsDeg/*/*).
//   * Every schema pointer must map to a validator entry with the same type, and every validator entry must be
//     the target of at least one schema pointer. "boolean" in the schema is "bool" in the table.
//   * Required flags, single-table kinds (Index, Tuning, Style, Phrase, Character): the schema flag equals the table.
//   * Motion (one file format, three tables): the property set is compared with the UNION of Motion, MotionTracks
//     and MotionClip. Top-level/unconditional "required" must equal "required in all three tables" for every
//     pointer that exists in all three. Kind-specific requirements are expressed with allOf: [{if: kind const K,
//     then: {required: [...]}}] on top-level members; for K = tracks / clip, (unconditional required OR conditional
//     required) must equal the required flag in MotionTracks / MotionClip for every pointer that exists in that table.
//   * The test prints the first difference it finds.

#include "../mini_test.h"
#include "dance/content_json.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace dance;
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

fs::path RepoRoot()
{
    fs::path p = fs::path(__FILE__);
    if (p.is_relative()) p = fs::absolute(p);
    fs::path r = p.parent_path().parent_path().parent_path().parent_path();   // code/tests/dance/<file> -> repo
    if (fs::exists(r / "docs" / "dance")) return r;
    for (fs::path c = fs::current_path(); !c.empty(); c = c.parent_path()) {
        if (fs::exists(c / "docs" / "dance")) return c;
        if (c == c.parent_path()) break;
    }
    return r;
}

fs::path FixtureRoot() { return RepoRoot() / "code" / "tests" / "dance" / "fixtures"; }

std::string ReadAll(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

void WriteAll(const fs::path& p, const std::string& s)
{
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << s;
}

std::string Line(const Diag& g) { return g.code + " " + g.file + "#" + g.pointer; }

// A unique temporary directory, removed in the destructor.
struct TempTree {
    fs::path path;
    explicit TempTree(const char* test)
    {
        static int counter = 0;
        long long t = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / (std::string("md3-") + test + "-" + std::to_string(++counter) + "-" + std::to_string(t));
        fs::create_directories(path);
    }
    ~TempTree() { std::error_code ec; fs::remove_all(path, ec); }
};

void CopyTree(const fs::path& from, const fs::path& to)
{
    fs::create_directories(to);
    fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
}

std::string FirstLine(std::string s)
{
    size_t e = s.find_first_of("\r\n");
    if (e != std::string::npos) s.resize(e);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    return s;
}

std::vector<std::string> RelFiles(const fs::path& root)
{
    std::vector<std::string> v;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file()) v.push_back(it->path().lexically_relative(root).generic_u8string());
    std::sort(v.begin(), v.end());
    return v;
}

// ---- C4 comparison ------------------------------------------------------------------------------

struct SchemaPtr { std::string ptr, type; bool required; };

json ResolveRef(const json& root, const json& n)
{
    if (n.is_object() && n.contains("$ref") && n["$ref"].is_string()) {
        std::string r = n["$ref"].get<std::string>();
        const std::string pre = "#/$defs/";
        if (r.compare(0, pre.size(), pre) == 0 && root.contains("$defs") && root["$defs"].contains(r.substr(pre.size())))
            return root["$defs"][r.substr(pre.size())];
    }
    return n;
}

void Collect(const json& root, const json& node, const std::string& ptr, bool required, std::vector<SchemaPtr>* out, std::string* problem)
{
    json n = ResolveRef(root, node);
    if (!n.is_object()) { if (problem->empty()) *problem = "schema node at " + ptr + " is not an object"; return; }
    std::string type = n.contains("type") && n["type"].is_string() ? n["type"].get<std::string>() : "";
    if (type == "boolean") type = "bool";
    if (!ptr.empty()) out->push_back({ ptr, type, required });
    if (n.contains("properties") && n["properties"].is_object()) {
        if (!(n.contains("additionalProperties") && n["additionalProperties"] == false) && problem->empty())
            *problem = "object at '" + ptr + "' has properties but not additionalProperties:false";
        std::set<std::string> req;
        if (n.contains("required") && n["required"].is_array())
            for (const json& r : n["required"]) if (r.is_string()) req.insert(r.get<std::string>());
        for (auto it = n["properties"].begin(); it != n["properties"].end(); ++it)
            Collect(root, it.value(), ptr + "/" + it.key(), req.count(it.key()) > 0, out, problem);
    }
    if (n.contains("additionalProperties") && n["additionalProperties"].is_object())
        Collect(root, n["additionalProperties"], ptr + "/*", false, out, problem);
    if (n.contains("items") && n["items"].is_object())
        Collect(root, n["items"], ptr + "/*", false, out, problem);
}

int Stars(const std::string& p) { return (int)std::count(p.begin(), p.end(), '*'); }

std::vector<std::string> Segs(const std::string& p)
{
    std::vector<std::string> v;
    std::string cur;
    for (size_t i = 1; i <= p.size(); i++) {
        if (i == p.size() || p[i] == '/') { v.push_back(cur); cur.clear(); }
        else cur += p[i];
    }
    return v;
}

bool PatternMatches(const std::string& pattern, const std::string& ptr)
{
    std::vector<std::string> a = Segs(pattern), b = Segs(ptr);
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (a[i] != "*" && a[i] != b[i]) return false;
    return true;
}

const FieldSpec* BestIn(const std::vector<FieldSpec>& table, const std::string& ptr)
{
    const FieldSpec* best = nullptr;
    for (const FieldSpec& f : table)
        if (PatternMatches(f.pointer, ptr) && (!best || Stars(f.pointer) < Stars(best->pointer))) best = &f;
    return best;
}

// Returns "" when the schema agrees with the tables, else the first difference.
// tables.size() == 1: ordinary kind. tables.size() == 3: Motion, MotionTracks, MotionClip (see the file comment).
std::string CompareSchema(const json& schema, const std::vector<const std::vector<FieldSpec>*>& tables)
{
    if (!schema.is_object()) return "schema is not an object";
    if (!schema.contains("$schema") || schema["$schema"] != "https://json-schema.org/draft/2020-12/schema")
        return "$schema is not the Draft 2020-12 URI";
    if (!schema.contains("$id") || !schema["$id"].is_string() || schema["$id"].get<std::string>().empty())
        return "$id is missing";

    std::vector<SchemaPtr> S;
    std::string problem;
    Collect(schema, schema, "", false, &S, &problem);
    if (!problem.empty()) return problem;

    // conditional requirements (top-level members only): kind -> pointers
    std::map<std::string, std::set<std::string> > cond;
    if (schema.contains("allOf") && schema["allOf"].is_array()) {
        for (const json& c : schema["allOf"]) {
            if (!c.is_object() || !c.contains("if") || !c.contains("then")) return "allOf entry without if/then";
            const json& kind = c["if"]["properties"]["kind"];
            if (!kind.contains("const")) return "allOf if-clause has no kind const";
            std::string k = kind["const"].get<std::string>();
            if (c["then"].contains("required"))
                for (const json& r : c["then"]["required"]) cond[k].insert("/" + r.get<std::string>());
        }
    }
    for (auto& kv : cond)
        for (const std::string& p : kv.second) {
            bool found = false;
            for (const SchemaPtr& s : S) found = found || s.ptr == p;
            if (!found) return "conditional required " + p + " (kind " + kv.first + ") is not a schema property";
        }

    // properties and types against the union of the tables
    std::set<std::string> covered;
    for (const SchemaPtr& s : S) {
        const FieldSpec* best = nullptr;
        for (const auto* t : tables) {
            const FieldSpec* b = BestIn(*t, s.ptr);
            if (b && (!best || Stars(b->pointer) < Stars(best->pointer))) best = b;
        }
        if (!best) return "schema has " + s.ptr + " but the validator does not know it";
        if (s.type != best->type) return "type of " + s.ptr + ": schema '" + s.type + "', validator '" + best->type + "'";
        covered.insert(best->pointer);
    }
    for (const auto* t : tables)
        for (const FieldSpec& f : *t)
            if (!covered.count(f.pointer)) return std::string("validator knows ") + f.pointer + " but the schema lacks it";

    // required flags
    if (tables.size() == 1) {
        for (const SchemaPtr& s : S) {
            const FieldSpec* t = BestIn(*tables[0], s.ptr);
            if (t->required != s.required)
                return "required of " + s.ptr + ": schema " + (s.required ? "yes" : "no") + ", validator " + (t->required ? "yes" : "no");
        }
    } else {
        const char* kinds[3] = { "", "tracks", "clip" };
        for (const SchemaPtr& s : S) {
            const FieldSpec* t0 = BestIn(*tables[0], s.ptr);
            const FieldSpec* t1 = BestIn(*tables[1], s.ptr);
            const FieldSpec* t2 = BestIn(*tables[2], s.ptr);
            if (t0 && t1 && t2) {
                bool all = t0->required && t1->required && t2->required;
                if (s.required != all)
                    return "unconditional required of " + s.ptr + ": schema " + (s.required ? "yes" : "no") +
                           ", validator (required in all three tables) " + (all ? "yes" : "no");
            }
            for (int i = 1; i <= 2; i++) {
                const FieldSpec* t = i == 1 ? t1 : t2;
                if (!t) continue;
                bool eff = s.required || (cond.count(kinds[i]) && cond[kinds[i]].count(s.ptr));
                if (eff != t->required)
                    return std::string("required of ") + s.ptr + " for kind " + kinds[i] + ": schema " + (eff ? "yes" : "no") +
                           ", validator " + (t->required ? "yes" : "no");
            }
        }
    }
    return "";
}

struct SchemaCase { const char* file; std::vector<EntityKind> kinds; };

std::vector<SchemaCase> SchemaCases()
{
    return {
        { "index.schema.json", { EntityKind::Index } },
        { "tuning.schema.json", { EntityKind::Tuning } },
        { "style.schema.json", { EntityKind::Style } },
        { "motion.schema.json", { EntityKind::Motion, EntityKind::MotionTracks, EntityKind::MotionClip } },
        { "phrase.schema.json", { EntityKind::Phrase } },
        { "character.schema.json", { EntityKind::Character } },
    };
}

std::vector<const std::vector<FieldSpec>*> Tables(const SchemaCase& c)
{
    std::vector<const std::vector<FieldSpec>*> t;
    for (EntityKind k : c.kinds) t.push_back(&KnownFields(k));
    return t;
}

json LoadSchema(const char* file)
{
    std::string text = ReadAll(RepoRoot() / "docs" / "dance" / "schemas" / file);
    return json::parse(text, nullptr, false);
}

}  // namespace

TEST(TestContentFiles_SpecC1)
{
    fs::path shipped = RepoRoot() / "content" / "dance";
    fs::path good = FixtureRoot() / "content-good";

    Registry r1;  Diagnostics d1;
    CHECK(LoadContent(shipped, &r1, &d1));
    if (d1.HasErrors()) printf("  content/dance: %s", d1.ToText().c_str());
    CHECK(d1.items.empty());

    Registry r2;  Diagnostics d2;
    CHECK(LoadContent(good, &r2, &d2));
    if (d2.HasErrors()) printf("  content-good: %s", d2.ToText().c_str());
    CHECK(d2.items.empty());

    std::vector<std::string> a = RelFiles(shipped), b = RelFiles(good);
    CHECK(!b.empty());
    if (a != b) printf("  content/dance and content-good list different files\n");
    CHECK(a == b);
    for (const std::string& f : b) {
        if (!fs::exists(shipped / f)) continue;
        if (ReadAll(shipped / f) != ReadAll(good / f)) {
            printf("  content/dance/%s differs from content-good\n", f.c_str());
            CHECK(false);
        }
    }
}

TEST(TestContentFiles_SpecC2)
{
    const char* codes[] = { "PARSE_ERROR", "UNSUPPORTED_VERSION", "UNKNOWN_FIELD", "MISSING_FIELD", "WRONG_TYPE", "OUT_OF_RANGE",
                            "DUPLICATE_ID", "UNKNOWN_REFERENCE", "FALLBACK_CYCLE", "BAD_KEYFRAMES", "LAYER_CONFLICT",
                            "LAYER_RANGE", "PATH_OUTSIDE_ROOT", "INDEX_MISMATCH" };
    fs::path bad = FixtureRoot() / "content-bad";
    for (const char* code : codes) {
        fs::path dir = bad / code;
        if (!fs::is_directory(dir)) { printf("  missing fixture folder %s\n", code); CHECK(false); continue; }
        std::string expect = FirstLine(ReadAll(dir / "expect.txt"));
        if (expect.compare(0, strlen(code) + 1, std::string(code) + " ") != 0) {
            printf("  %s/expect.txt does not start with the code: '%s'\n", code, expect.c_str());
            CHECK(false);
        }
        Registry reg;  Diagnostics d;
        bool ok = LoadContent(dir, &reg, &d);
        std::string got = d.items.size() == 1 ? Line(d.items[0]) : "";
        if (ok || d.items.size() != 1 || got != expect) {
            printf("  %s: ok=%d items=%d expected '%s'\n%s", code, ok ? 1 : 0, (int)d.items.size(), expect.c_str(), d.ToText().c_str());
        }
        CHECK(!ok);
        CHECK(d.items.size() == 1);
        CHECK(got == expect);
    }

    // every folder in content-bad is one of the codes above
    size_t folders = 0;
    { std::error_code ec; for (fs::directory_iterator it(bad, ec), end; !ec && it != end; it.increment(ec)) if (it->is_directory()) folders++; }
    CHECK(folders == sizeof(codes) / sizeof(codes[0]));

    // TOO_LARGE: a 1.1 MB (valid JSON, padded with spaces) tuning file in a temporary copy
    TempTree tmp("c2-too-large");
    CopyTree(FixtureRoot() / "content-good", tmp.path);
    WriteAll(tmp.path / "tuning.json", "{\"schemaVersion\":\"3.1.0\"}" + std::string(1100 * 1024, ' '));
    Registry reg;  Diagnostics d;
    CHECK(!LoadContent(tmp.path, &reg, &d));
    if (d.items.size() != 1 || Line(d.items[0]) != "TOO_LARGE tuning.json#") printf("%s", d.ToText().c_str());
    CHECK(d.items.size() == 1);
    CHECK(!d.items.empty() && Line(d.items[0]) == "TOO_LARGE tuning.json#");
}

TEST(TestContentFiles_SpecC3)
{
    {   // a file that index.json does not list
        TempTree tmp("c3-unlisted");
        CopyTree(FixtureRoot() / "content-good", tmp.path);
        WriteAll(tmp.path / "styles" / "extra.json", "{}");
        Registry reg;  Diagnostics d;
        CHECK(!LoadContent(tmp.path, &reg, &d));
        bool found = false;
        for (const Diag& g : d.items) found = found || Line(g) == "INDEX_MISMATCH styles/extra.json#";
        CHECK(found);
    }
    {   // a file listed twice
        TempTree tmp("c3-duplicate");
        CopyTree(FixtureRoot() / "content-good", tmp.path);
        std::string idx = ReadAll(tmp.path / "index.json");
        size_t p = idx.find("\"styles/core.json\"");
        CHECK(p != std::string::npos);
        if (p != std::string::npos) idx.insert(p, "\"styles/core.json\", ");
        WriteAll(tmp.path / "index.json", idx);
        Registry reg;  Diagnostics d;
        CHECK(!LoadContent(tmp.path, &reg, &d));
        bool found = false;
        for (const Diag& g : d.items) found = found || (g.code == "INDEX_MISMATCH" && g.file == "index.json" && g.pointer == "/styles/1");
        if (!found) printf("%s", d.ToText().c_str());
        CHECK(found);
    }
}

TEST(TestContentFiles_SpecC4)
{
    for (const SchemaCase& c : SchemaCases()) {
        json schema = LoadSchema(c.file);
        if (schema.is_discarded()) { printf("  %s: missing or not valid JSON\n", c.file); CHECK(false); continue; }
        std::string diff = CompareSchema(schema, Tables(c));
        if (!diff.empty()) printf("  %s: %s\n", c.file, diff.c_str());
        CHECK(diff.empty());
    }
}

TEST(TestContentFiles_SpecC4_DetectsDifferences)
{
    SchemaCase tuning = SchemaCases()[1], style = SchemaCases()[2], motion = SchemaCases()[3];
    json t = LoadSchema(tuning.file), s = LoadSchema(style.file), m = LoadSchema(motion.file);
    if (t.is_discarded() || s.is_discarded() || m.is_discarded()) { CHECK(false); return; }

    {   // a field the validator knows but the schema lacks
        json x = t;
        x["properties"].erase("latencyMs");
        CHECK(CompareSchema(x, Tables(tuning)).find("latencyMs") != std::string::npos);
    }
    {   // a field the schema has but the validator does not know
        json x = t;
        x["properties"]["bogus"] = { { "type", "number" } };
        CHECK(!CompareSchema(x, Tables(tuning)).empty());
    }
    {   // a wrong type
        json x = t;
        x["properties"]["styleHoldCounts"]["type"] = "number";
        CHECK(CompareSchema(x, Tables(tuning)).find("styleHoldCounts") != std::string::npos);
    }
    {   // a required flag the schema forgot
        json x = s;
        json req = json::array();
        for (const json& r : x["required"]) if (r != "name") req.push_back(r);
        x["required"] = req;
        CHECK(CompareSchema(x, Tables(style)).find("/name") != std::string::npos);
    }
    {   // a kind-specific requirement the schema forgot
        json x = m;
        for (json& c : x["allOf"]) {
            if (c["if"]["properties"]["kind"]["const"] == "clip") {
                json req = json::array();
                for (const json& r : c["then"]["required"]) if (r != "clipBpm") req.push_back(r);
                c["then"]["required"] = req;
            }
        }
        CHECK(CompareSchema(x, Tables(motion)).find("clipBpm") != std::string::npos);
    }
}

// NONFINITE cannot be written in a file: the JSON parser rejects 1e999 as a PARSE_ERROR, so the code has no
// content-bad folder. It is reachable only for an in-memory document, which this test builds.
TEST(TestContentFiles_SpecC2_Nonfinite)
{
    json j = { { "schemaVersion", "3.1.0" }, { "latencyMs", std::numeric_limits<double>::infinity() } };
    Diagnostics d;
    ValidateFields(EntityKind::Tuning, j, "tuning.json", &d);
    CHECK(d.items.size() == 1);
    CHECK(!d.items.empty() && Line(d.items[0]) == "NONFINITE tuning.json#/latencyMs");
}
