// test_figure_model.cpp
//
// Phase 17 M3a: tests for the figure model loader (figure/figure_model.*), ported from phase 16. The glTF data is built in
// memory (JSON + base64 data: buffer, or wrapped into a GLB container); only the shipped-model tests read a file.
// Phase 17 M5 adds the CPU skinning tests (SkinMesh), ported from phase 16.

#include "../mini_test.h"
#include "figure/figure_model.h"
#include "dance/rig.h"
#include "dance/pose.h"
#include "alloc_count.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <limits>
#include <vector>
#include <math.h>
#include <string.h>
#include <stdio.h>

using namespace dance;
namespace fs = std::filesystem;

static bool Near(float a, float b, float eps = 1e-4f) { return fabsf(a - b) <= eps; }

namespace {

typedef std::vector<unsigned char> Bytes;

void Pad4(Bytes& b) { while (b.size() % 4) b.push_back(0); }
void PutF(Bytes& b, float f) { unsigned char t[4]; memcpy(t, &f, 4); b.insert(b.end(), t, t + 4); }
void PutU16(Bytes& b, unsigned short v) { b.push_back((unsigned char)(v & 255)); b.push_back((unsigned char)(v >> 8)); }

std::string Base64(const Bytes& in) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < in.size(); i += 3) {
        unsigned v = in[i] << 16;
        if (i + 1 < in.size()) v |= in[i + 1] << 8;
        if (i + 2 < in.size()) v |= in[i + 2];
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        out += (i + 1 < in.size()) ? tbl[(v >> 6) & 63] : '=';
        out += (i + 2 < in.size()) ? tbl[v & 63] : '=';
    }
    return out;
}

struct Opts {
    bool meshes = true;      // include a mesh
    bool joints = true;      // include JOINTS_0 / WEIGHTS_0
    bool glb = false;        // GLB container instead of a data: URI
    bool skin = true;        // mesh node references the skin
    int jointIndexBad = 0;   // vertex 0 refers to joint 7 (3 joints exist)
    bool cubic = false;      // CUBICSPLINE sampler
    bool required = false;   // extensionsRequired
    bool armature = false;   // root joint hangs under a non-joint node (scale 2, translation 1,0,0)
    int poison = 0;          // 1 NaN rotation key value, 2 Inf key time, 3 NaN inverse bind matrix,
                             // 4 NaN vertex position, 5 zero-length rotation key
};

// Layout of the buffer (offsets are 4-aligned): 0 pos(36) 36 joints(12) 48 weights(48) 96 indices(8)
// 104 ibm(192) 296 times(8) 304 values(32) [cubic: 3 x 32 -> values at 304, 96 bytes]
std::string MakeGltf(const Opts& o, Bytes* bin) {
    Bytes b;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    float pos[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    if (o.poison == 4) pos[4] = nan;
    for (float f : pos) PutF(b, f);                       // 0..36
    unsigned char jn[12] = { 0, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0 };
    if (o.jointIndexBad) jn[0] = 7;
    b.insert(b.end(), jn, jn + 12);                       // 36..48
    float w[12] = { 2, 0, 0, 0,   0.5f, 0.5f, 0, 0,   0, 0, 0, 0 };   // unnormalised, all-zero
    if (o.jointIndexBad) { w[0] = 1; }
    for (float f : w) PutF(b, f);                         // 48..96
    PutU16(b, 0); PutU16(b, 1); PutU16(b, 2); PutU16(b, 0);   // 96..104 (last is padding)
    for (int j = 0; j < 3; j++)                           // 104..296
        for (int k = 0; k < 16; k++)
            PutF(b, (o.poison == 3 && j == 1 && k == 0) ? nan : (k % 5 == 0) ? 1.0f : (k == 13 ? -(float)j : 0.0f));
    PutF(b, 0.0f); PutF(b, o.poison == 2 ? std::numeric_limits<float>::infinity() : 1.5f);   // times 296..304
    size_t keys = 2;
    float rot[2][4] = { { 0, 0, 0, 1 }, { 0, 0.70710678f, 0, 0.70710678f } };
    if (o.poison == 1) rot[0][1] = nan;
    if (o.poison == 5) rot[1][0] = rot[1][1] = rot[1][2] = rot[1][3] = 0.0f;
    if (o.cubic) {
        for (size_t k = 0; k < keys; k++) {
            for (int c = 0; c < 4; c++) PutF(b, 9.0f);    // in tangent (must be ignored)
            for (int c = 0; c < 4; c++) PutF(b, rot[k][c]);
            for (int c = 0; c < 4; c++) PutF(b, 9.0f);    // out tangent
        }
    } else {
        for (size_t k = 0; k < keys; k++) for (int c = 0; c < 4; c++) PutF(b, rot[k][c]);
    }
    Pad4(b);

    char buf[256];
    std::string j = "{\"asset\":{\"version\":\"2.0\"},";
    if (o.required) j += "\"extensionsRequired\":[\"KHR_draco_mesh_compression\"],\"extensionsUsed\":[\"KHR_draco_mesh_compression\"],";
    snprintf(buf, sizeof(buf), "\"buffers\":[{\"byteLength\":%u", (unsigned)b.size());
    j += buf;
    if (!o.glb) j += ",\"uri\":\"data:application/octet-stream;base64," + Base64(b) + "\"";
    j += "}],";
    j += "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":36,\"byteLength\":12},"
         "{\"buffer\":0,\"byteOffset\":48,\"byteLength\":48},{\"buffer\":0,\"byteOffset\":96,\"byteLength\":6},"
         "{\"buffer\":0,\"byteOffset\":104,\"byteLength\":192},{\"buffer\":0,\"byteOffset\":296,\"byteLength\":8},";
    snprintf(buf, sizeof(buf), "{\"buffer\":0,\"byteOffset\":304,\"byteLength\":%d}],", o.cubic ? 96 : 32);
    j += buf;
    j += "\"accessors\":["
         "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,1,0]},"
         "{\"bufferView\":1,\"componentType\":5121,\"count\":3,\"type\":\"VEC4\"},"
         "{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"},"
         "{\"bufferView\":3,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"},"
         "{\"bufferView\":4,\"componentType\":5126,\"count\":3,\"type\":\"MAT4\"},"
         "{\"bufferView\":5,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\",\"min\":[0],\"max\":[1.5]},";
    snprintf(buf, sizeof(buf), "{\"bufferView\":6,\"componentType\":5126,\"count\":%d,\"type\":\"VEC4\"}],", o.cubic ? 6 : 2);
    j += buf;
    if (o.meshes) {
        j += "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0";
        if (o.joints) j += ",\"JOINTS_0\":1,\"WEIGHTS_0\":2";
        j += "},\"indices\":3}]}],";
    }
    j += "\"skins\":[{\"inverseBindMatrices\":4,\"joints\":[0,1,2]}],";
    j += "\"nodes\":[{\"name\":\"root\",\"children\":[1],\"translation\":[0,1,0]},"
         "{\"name\":\"mid\",\"children\":[2],\"translation\":[0,1,0]},"
         "{\"name\":\"tip\",\"translation\":[0,1,0]},"
         "{\"name\":\"mesh\"";
    if (o.meshes) j += ",\"mesh\":0";
    if (o.meshes && o.skin) j += ",\"skin\":0";
    j += "}";
    if (o.armature) j += ",{\"name\":\"Armature\",\"children\":[0],\"translation\":[1,0,0],\"scale\":[2,2,2]}";
    j += "],";
    j += "\"animations\":[{\"name\":\"Wave\",\"samplers\":[{\"input\":5,\"output\":6,\"interpolation\":\"";
    j += o.cubic ? "CUBICSPLINE" : "LINEAR";
    j += "\"}],\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"rotation\"}}]}],";
    j += o.armature ? "\"scenes\":[{\"nodes\":[4,3]}],\"scene\":0}" : "\"scenes\":[{\"nodes\":[0,3]}],\"scene\":0}";
    if (bin) *bin = b;
    return j;
}

Bytes Glb(const std::string& json, const Bytes& bin) {
    Bytes j(json.begin(), json.end());
    while (j.size() % 4) j.push_back(' ');
    Bytes b = bin;
    Pad4(b);
    Bytes out;
    auto u32 = [&](unsigned v) { for (int i = 0; i < 4; i++) out.push_back((unsigned char)(v >> (8 * i))); };
    u32(0x46546C67); u32(2); u32((unsigned)(12 + 8 + j.size() + 8 + b.size()));
    u32((unsigned)j.size()); u32(0x4E4F534A); out.insert(out.end(), j.begin(), j.end());
    u32((unsigned)b.size()); u32(0x004E4942); out.insert(out.end(), b.begin(), b.end());
    return out;
}

bool LoadJson(const Opts& o, FigureModel* m, std::string* err) {
    Opts p = o; p.glb = false;
    std::string j = MakeGltf(p, nullptr);
    return LoadFigureGlb(j.data(), j.size(), m, err);
}

void CheckMinimal(const FigureModel& m) {
    CHECK(m.vertices.size() == 3);
    CHECK(m.indices.size() == 3);
    CHECK(m.joints.size() == 3);
    CHECK(m.joints[0].parent == -1);
    CHECK(m.joints[1].parent == 0);
    CHECK(m.joints[2].parent == 1);
    CHECK(m.joints[1].name == "mid");
    CHECK(Near(m.joints[1].restT[1], 1.0f));
    CHECK(Near(m.joints[1].restR[3], 1.0f));
    CHECK(Near(m.joints[1].restS[0], 1.0f));
    CHECK(Near(m.joints[2].inverseBind[13], -2.0f));
    CHECK(m.clips.size() == 1);
    if (m.clips.size() != 1) return;
    CHECK(m.clips[0].name == "Wave");
    CHECK(Near(m.clips[0].duration, 1.5f));
    CHECK(m.clips[0].tracks.size() == 1);
    if (m.clips[0].tracks.size() == 1) {
        const RigTrack& t = m.clips[0].tracks[0];
        CHECK(t.joint == 1);
        CHECK(t.path == RigTrack::R);
        CHECK(t.times.size() == 2 && t.values.size() == 8);
        if (t.values.size() == 8) CHECK(Near(t.values[5], 0.70710678f));
    }
    for (size_t v = 0; v < m.vertices.size(); v++) {
        float s = 0;
        for (int k = 0; k < 4; k++) s += m.vertices[v].weight[k];
        CHECK(Near(s, 1.0f));
    }
    CHECK(Near(m.vertices[0].weight[0], 1.0f));      // 2 -> 1
    CHECK(Near(m.vertices[1].weight[1], 0.5f));
    CHECK(Near(m.vertices[2].weight[0], 1.0f));      // all-zero -> joint 0
    CHECK(m.vertices[2].joint[0] == 0);
    CHECK(Near(m.vertices[0].nrm[2], 1.0f));         // generated normal
    CHECK(Near(m.boundsMin[0], 0) && Near(m.boundsMax[0], 1) && Near(m.boundsMax[1], 1));
}

}  // namespace

TEST(TestFigure_RootParent) {
    FigureModel m; std::string err;
    CHECK(LoadJson(Opts(), &m, &err));
    CHECK(m.joints.size() == 3);
    for (const FigureJoint& j : m.joints)
        for (int k = 0; k < 16; k++) CHECK(Near(j.rootParent[k], (k % 5 == 0) ? 1.0f : 0.0f));
    Opts o; o.armature = true;
    FigureModel a;
    CHECK(LoadJson(o, &a, &err));
    CHECK(a.joints.size() == 3 && a.joints[0].parent == -1);
    if (a.joints.size() != 3) return;
    CHECK(Near(a.joints[0].rootParent[0], 2.0f) && Near(a.joints[0].rootParent[5], 2.0f));
    CHECK(Near(a.joints[0].rootParent[12], 1.0f) && Near(a.joints[0].rootParent[15], 1.0f));
    for (int k = 0; k < 16; k++) CHECK(Near(a.joints[1].rootParent[k], (k % 5 == 0) ? 1.0f : 0.0f));   // parent is a joint
}

TEST(TestFigure_LoadMinimal) {
    FigureModel m; std::string err;
    CHECK(LoadJson(Opts(), &m, &err));
    CheckMinimal(m);
}

TEST(TestFigure_LoadGlbContainer) {
    Opts o; o.glb = true;
    Bytes bin;
    std::string j = MakeGltf(o, &bin);
    Bytes g = Glb(j, bin);
    FigureModel m; std::string err;
    CHECK(LoadFigureGlb(g.data(), g.size(), &m, &err));
    CheckMinimal(m);
}

TEST(TestFigure_CubicSplineUsesValues) {
    Opts o; o.cubic = true;
    FigureModel m; std::string err;
    CHECK(LoadJson(o, &m, &err));
    CHECK(m.clips.size() == 1 && m.clips[0].tracks.size() == 1);
    if (m.clips.size() == 1 && m.clips[0].tracks.size() == 1) {
        const RigTrack& t = m.clips[0].tracks[0];
        CHECK(t.values.size() == 8);
        if (t.values.size() == 8) { CHECK(Near(t.values[3], 1.0f)); CHECK(Near(t.values[5], 0.70710678f)); }
    }
}

TEST(TestFigure_LoadRejectsBadInput) {
    FigureModel m; std::string err;
    CHECK(!LoadFigureGlb(nullptr, 0, &m, &err));
    CHECK(!err.empty());

    err.clear();
    unsigned char one[1] = { 0 };
    CHECK(!LoadFigureGlb(one, 0, &m, &err));
    CHECK(!err.empty());

    err.clear();
    unsigned char hdr[8] = { 'g', 'l', 'T', 'F', 2, 0, 0, 0 };   // truncated GLB header
    CHECK(!LoadFigureGlb(hdr, sizeof(hdr), &m, &err));
    CHECK(!err.empty());

    err.clear();
    Opts o; o.glb = true;
    Bytes bin; std::string j = MakeGltf(o, &bin);
    Bytes g = Glb(j, bin);
    CHECK(!LoadFigureGlb(g.data(), g.size() / 2, &m, &err));   // truncated body
    CHECK(!err.empty());

    err.clear();
    const char junk[] = "this is not a model at all";
    CHECK(!LoadFigureGlb(junk, sizeof(junk), &m, &err));
    CHECK(!err.empty());

    Opts nm; nm.meshes = false;
    err.clear();
    CHECK(!LoadJson(nm, &m, &err));
    CHECK(!err.empty());

    Opts nj; nj.joints = false;
    err.clear();
    CHECK(!LoadJson(nj, &m, &err));
    CHECK(!err.empty());

    Opts ns; ns.skin = false;
    err.clear();
    CHECK(!LoadJson(ns, &m, &err));
    CHECK(!err.empty());

    Opts bad; bad.jointIndexBad = 1;
    err.clear();
    CHECK(!LoadJson(bad, &m, &err));
    CHECK(!err.empty());

    Opts rq; rq.required = true;
    err.clear();
    CHECK(!LoadJson(rq, &m, &err));
    CHECK(!err.empty());
    CHECK(m.vertices.empty());
}

// Crafted files: accessors without a bufferView read as zeros, so a tiny file can claim a huge
// count. The loader must reject it from the counts alone (nothing big may be allocated).
TEST(TestFigure_RejectsHugeVertexCount) {
    std::string j = MakeGltf(Opts(), nullptr);
    const char* a0 = "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"";
    const char* a1 = "{\"bufferView\":1,\"componentType\":5121,\"count\":3,\"type\":\"VEC4\"";
    const char* a2 = "{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"";
    const char* n0 = "{\"componentType\":5126,\"count\":100000000,\"type\":\"VEC3\"";
    const char* n1 = "{\"componentType\":5121,\"count\":100000000,\"type\":\"VEC4\"";
    const char* n2 = "{\"componentType\":5126,\"count\":100000000,\"type\":\"VEC4\"";
    size_t p0 = j.find(a0), p1 = j.find(a1), p2 = j.find(a2);
    CHECK(p0 != std::string::npos && p1 != std::string::npos && p2 != std::string::npos);
    if (p0 == std::string::npos || p1 == std::string::npos || p2 == std::string::npos) return;
    j.replace(p2, strlen(a2), n2);
    j.replace(p1, strlen(a1), n1);
    j.replace(p0, strlen(a0), n0);
    FigureModel m; std::string err;
    CHECK(!LoadFigureGlb(j.data(), j.size(), &m, &err));
    CHECK(err.find("too many vertices") != std::string::npos);
    CHECK(m.vertices.empty());
}

TEST(TestFigure_RejectsHugeKeyCount) {
    std::string j = MakeGltf(Opts(), nullptr);
    const char* a = "{\"bufferView\":5,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\",\"min\":[0],\"max\":[1.5]}";
    const char* n = "{\"componentType\":5126,\"count\":100000000,\"type\":\"SCALAR\",\"min\":[0],\"max\":[1.5]}";
    size_t p = j.find(a);
    CHECK(p != std::string::npos);
    if (p == std::string::npos) return;
    j.replace(p, strlen(a), n);
    // cgltf_validate wants the sampler output to match the input count, so make it huge too
    const char* o = "{\"bufferView\":6,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"}";
    const char* on = "{\"componentType\":5126,\"count\":100000000,\"type\":\"VEC4\"}";
    size_t q = j.find(o);
    CHECK(q != std::string::npos);
    if (q == std::string::npos) return;
    j.replace(q, strlen(o), on);
    FigureModel m; std::string err;
    CHECK(!LoadFigureGlb(j.data(), j.size(), &m, &err));
    CHECK(err.find("too many keyframes") != std::string::npos);
    CHECK(m.vertices.empty());
}

// LoadFigureGlb passes gltf_path = nullptr to cgltf, so a buffer that points at a file (a uri
// without data:) cannot be loaded: a model can't make the app read other files.
TEST(TestFigure_RejectsBufferFileReference) {
    std::string j = MakeGltf(Opts(), nullptr);
    size_t p = j.find("\"uri\":\"data:");
    CHECK(p != std::string::npos);
    if (p == std::string::npos) return;
    size_t e = j.find('"', p + 7);
    j.replace(p, e + 1 - p, "\"uri\":\"secret.bin\"");
    FigureModel m; std::string err;
    CHECK(!LoadFigureGlb(j.data(), j.size(), &m, &err));
    CHECK(!err.empty());
    CHECK(m.vertices.empty());
}

TEST(TestFigure_FindClip) {
    FigureModel m; std::string err;
    CHECK(LoadJson(Opts(), &m, &err));
    CHECK(FindClip(m, "Wave") == 0);
    CHECK(FindClip(m, "Missing") == -1);
    CHECK(FindClip(m, nullptr) == -1);
}


// ---- The shipped model and the fixture rig ------------------------------------------------------

namespace {

fs::path RepoRoot() { return fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path(); }

nlohmann::json LoadFixture()
{
    std::ifstream f(fs::path(__FILE__).parent_path() / "fixtures" / "rigs" / "meshy-skeleton-67.json", std::ios::binary);
    return nlohmann::json::parse(f);
}

bool LoadShipped(FigureModel* m, std::string* err)
{
    fs::path p = RepoRoot() / "content" / "models" / "skeleton" / "skeleton-30k-slim.glb";
    return LoadFigureFile(p.wstring(), m, err);
}

} // namespace

TEST(TestFigure_ShippedModel)
{
    FigureModel m; std::string err;
    CHECK(LoadShipped(&m, &err));
    if (m.joints.empty()) return;
    nlohmann::json fx = LoadFixture();
    CHECK(m.joints.size() == 67);
    CHECK(fx["joints"].size() == m.joints.size());
    for (size_t i = 0; i < m.joints.size() && i < fx["joints"].size(); i++)
        CHECK(m.joints[i].name == fx["joints"][i]["name"].get<std::string>());
    CHECK(m.clips.size() == 6);
    CHECK(fx["clips"].size() == m.clips.size());
    for (size_t i = 0; i < m.clips.size() && i < fx["clips"].size(); i++) {
        CHECK(m.clips[i].name == fx["clips"][i]["name"].get<std::string>());
        CHECK(Near(m.clips[i].duration, fx["clips"][i]["duration"].get<float>(), 1e-4f));
    }
    RigModel rig;
    MakeRigModel(m, &rig);
    CHECK(Near(rig.height, 1.70f, 0.01f));
    CHECK(rig.clips.size() == m.clips.size());
    for (const RigClip& c : rig.clips) {
        bool hasR = false;
        for (const RigTrack& t : c.tracks) if (t.path == RigTrack::R) hasR = true;
        CHECK(hasR);
        CHECK(!c.animatedJoints.empty());
    }
}

TEST(TestFigure_RigMatchesFixture)
{
    FigureModel m; std::string err;
    CHECK(LoadShipped(&m, &err));
    if (m.joints.empty()) return;
    nlohmann::json fx = LoadFixture();
    RigModel rig;
    MakeRigModel(m, &rig);
    CHECK(rig.joints.size() == fx["joints"].size());
    for (size_t i = 0; i < rig.joints.size() && i < fx["joints"].size(); i++) {
        const auto& e = fx["joints"][i];
        const RigJoint& r = rig.joints[i];
        CHECK(r.parent == e["parent"].get<int>());
        CHECK(Near(r.restT.x, e["t"][0].get<float>(), 1e-5f) && Near(r.restT.y, e["t"][1].get<float>(), 1e-5f) && Near(r.restT.z, e["t"][2].get<float>(), 1e-5f));
        CHECK(Near(r.restR.x, e["r"][0].get<float>(), 1e-5f) && Near(r.restR.y, e["r"][1].get<float>(), 1e-5f) &&
              Near(r.restR.z, e["r"][2].get<float>(), 1e-5f) && Near(r.restR.w, e["r"][3].get<float>(), 1e-5f));
        CHECK(Near(r.restS.x, e["s"][0].get<float>(), 1e-5f) && Near(r.restS.y, e["s"][1].get<float>(), 1e-5f) && Near(r.restS.z, e["s"][2].get<float>(), 1e-5f));
    }
    for (int k = 0; k < 16; k++) CHECK(Near(rig.rootAncestors.m[k], fx["rootAncestors"][k].get<float>(), 1e-5f));
}

TEST(TestFigure_FileErrors)
{
    FigureModel m; std::string err;
    CHECK(!LoadFigureFile(L"Z:/no/such/model.glb", &m, &err));
    CHECK(!err.empty());
}

// Crafted file: every triangle primitive has zero vertices. Must fail cleanly, not read vertices[0].
TEST(TestFigure_RejectsEmptyMesh)
{
    std::string j = MakeGltf(Opts(), nullptr);
    const char* from[] = {
        "{\"bufferView\":0,\"componentType\":5126,\"count\":3,",
        "{\"bufferView\":1,\"componentType\":5121,\"count\":3,",
        "{\"bufferView\":2,\"componentType\":5126,\"count\":3," };
    for (const char* f : from) {
        size_t p = j.find(f);
        CHECK(p != std::string::npos);
        if (p == std::string::npos) return;
        std::string r = f;
        r.replace(r.find("\"count\":3"), 9, "\"count\":0");
        j.replace(p, strlen(f), r);
    }
    const char* idx = ",\"indices\":3";   // drop the indices: non-indexed, so nothing is out of range
    size_t ip = j.find(idx);
    CHECK(ip != std::string::npos);
    if (ip == std::string::npos) return;
    j.erase(ip, strlen(idx));
    FigureModel m; std::string err;
    CHECK(!LoadFigureGlb(j.data(), j.size(), &m, &err));
    CHECK(!err.empty());   // cgltf_validate rejects zero-count attributes first; the loader check is a second line of defence
    CHECK(m.vertices.empty());
}

TEST(TestFigure_RejectsTwoArmatures)
{
    Opts o; o.armature = true;
    std::string j = MakeGltf(o, nullptr);
    const char* a = "{\"name\":\"root\",\"children\":[1],\"translation\":[0,1,0]}";
    size_t p = j.find(a);
    CHECK(p != std::string::npos);
    if (p == std::string::npos) return;
    j.replace(p, strlen(a), "{\"name\":\"root\",\"translation\":[0,1,0]}");
    const char* b = "\"scale\":[2,2,2]}";
    p = j.find(b);
    CHECK(p != std::string::npos);
    if (p == std::string::npos) return;
    j.insert(p + strlen(b), ",{\"name\":\"Armature2\",\"children\":[1],\"translation\":[5,0,0]}");
    const char* c = "\"nodes\":[4,3]";
    p = j.find(c);
    CHECK(p != std::string::npos);
    if (p == std::string::npos) return;
    j.replace(p, strlen(c), "\"nodes\":[4,5,3]");
    FigureModel m; std::string err;
    CHECK(!LoadFigureGlb(j.data(), j.size(), &m, &err));
    CHECK(err == "model has joints under more than one armature");
    CHECK(m.vertices.empty());
}

// 13.1 (review I1): non-finite data in the file is corrupt data; the whole model is rejected so nothing non-finite
// can reach the neutral pose, the composer or the skinning. Binary accessors (NaN/Inf bytes) and JSON (1e999 = Inf).
TEST(TestFigure_RejectsNonFiniteData)
{
    const char* want[6] = { nullptr, "model has non-finite keyframes", "model has non-finite keyframes",
                            "model has non-finite inverse bind matrices", "model has non-finite vertex positions",
                            "model has non-finite keyframes" };
    for (int poison = 1; poison <= 5; poison++) {
        Opts o; o.poison = poison;
        FigureModel m; std::string err;
        CHECK(!LoadJson(o, &m, &err));
        CHECK(err == want[poison]);
        CHECK(m.vertices.empty() && m.joints.empty() && m.clips.empty());
    }
    const char* restCases[3][2] = {
        { "{\"name\":\"mid\",\"children\":[2],\"translation\":[0,1,0]}", "{\"name\":\"mid\",\"children\":[2],\"translation\":[0,1e999,0]}" },
        { "{\"name\":\"mid\",\"children\":[2],\"translation\":[0,1,0]}", "{\"name\":\"mid\",\"children\":[2],\"rotation\":[0,0,0,0]}" },
        { "{\"name\":\"tip\",\"translation\":[0,1,0]}", "{\"name\":\"tip\",\"matrix\":[1,0,0,0,0,1,0,0,0,0,1,0,0,-1e999,0,1]}" } };
    for (int c = 0; c < 3; c++) {
        std::string j = MakeGltf(Opts(), nullptr);
        size_t p = j.find(restCases[c][0]);
        CHECK(p != std::string::npos);
        if (p == std::string::npos) continue;
        j.replace(p, strlen(restCases[c][0]), restCases[c][1]);
        FigureModel m; std::string err;
        CHECK(!LoadFigureGlb(j.data(), j.size(), &m, &err));
        CHECK(err == "model has a non-finite joint transform");
        CHECK(m.joints.empty());
    }
    // a non-unit rest rotation is normalised, not rejected
    {
        std::string j = MakeGltf(Opts(), nullptr);
        const char* a = "{\"name\":\"mid\",\"children\":[2],\"translation\":[0,1,0]}";
        size_t p = j.find(a);
        CHECK(p != std::string::npos);
        if (p == std::string::npos) return;
        j.replace(p, strlen(a), "{\"name\":\"mid\",\"children\":[2],\"rotation\":[0,0,0,2]}");
        FigureModel m; std::string err;
        CHECK(LoadFigureGlb(j.data(), j.size(), &m, &err));
        CHECK(m.joints.size() == 3 && Near(m.joints[1].restR[3], 1.0f));
    }
}

// Review M8: keyframe memory is capped over all channels of the file (2M floats), not only per sampler. Every
// channel below shares one 100,000-key accessor (no bufferView: reads as zeros), 4 floats per key: five channels
// are exactly at the cap and load, six are over it and are rejected before the sixth is allocated.
TEST(TestFigure_RejectsHugeTotalKeyCount)
{
    const char* paths[6][2] = { { "0", "translation" }, { "1", "translation" }, { "2", "translation" },
                                { "0", "scale" }, { "1", "scale" }, { "2", "scale" } };
    for (int channels = 5; channels <= 6; channels++) {
        std::string j = MakeGltf(Opts(), nullptr);
        const char* lastAcc = "{\"bufferView\":6,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"}";
        size_t p = j.find(lastAcc);
        CHECK(p != std::string::npos);
        if (p == std::string::npos) return;
        j.insert(p + strlen(lastAcc), ",{\"componentType\":5126,\"count\":100000,\"type\":\"SCALAR\",\"min\":[0],\"max\":[0]}"
                                      ",{\"componentType\":5126,\"count\":100000,\"type\":\"VEC3\"}");
        const char* anim = "\"samplers\":[{\"input\":5,\"output\":6,\"interpolation\":\"LINEAR\"}],"
                           "\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"rotation\"}}]";
        size_t q = j.find(anim);
        CHECK(q != std::string::npos);
        if (q == std::string::npos) return;
        std::string a = "\"samplers\":[{\"input\":7,\"output\":8,\"interpolation\":\"LINEAR\"}],\"channels\":[";
        for (int c = 0; c < channels; c++) {
            if (c) a += ",";
            a += std::string("{\"sampler\":0,\"target\":{\"node\":") + paths[c][0] + ",\"path\":\"" + paths[c][1] + "\"}}";
        }
        a += "]";
        j.replace(q, strlen(anim), a);
        FigureModel m; std::string err;
        const bool ok = LoadFigureGlb(j.data(), j.size(), &m, &err);
        if (channels == 5) {
            CHECK(ok);
            CHECK(m.clips.size() == 1 && m.clips[0].tracks.size() == 5);
        } else {
            CHECK(!ok);
            CHECK(err == "model has too many keyframes in total");
            CHECK(m.clips.empty());
        }
    }
}

// ---- Phase 17 M5: CPU skinning (ported from phase 16's TestFigure_Skin*) -------------------------------------------

namespace {

// Column-major 4x4 (glTF convention): element (row r, col c) is m[c * 4 + r]; C = A * B.
void Mul(const float* A, const float* B, float* C) {
    float t[16];
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += A[k * 4 + r] * B[c * 4 + k];
            t[c * 4 + r] = s;
        }
    memcpy(C, t, sizeof(t));
}

void Identity(float* m) { for (int k = 0; k < 16; k++) m[k] = (k % 5 == 0) ? 1.0f : 0.0f; }

// Inverse of an affine matrix (last row 0 0 0 1).
void InvAffine(const float* m, float* o) {
    float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    float r[9] = { (e * i - f * h), -(b * i - c * h), (b * f - c * e),
                   -(d * i - f * g), (a * i - c * g), -(a * f - c * d),
                   (d * h - e * g), -(a * h - b * g), (a * e - b * d) };   // row-major adjugate
    Identity(o);
    for (int rr = 0; rr < 3; rr++)
        for (int cc = 0; cc < 3; cc++) o[cc * 4 + rr] = r[rr * 3 + cc] / det;
    for (int rr = 0; rr < 3; rr++)
        o[12 + rr] = -(o[0 + rr] * m[12] + o[4 + rr] * m[13] + o[8 + rr] * m[14]);
}

void Translate(float x, float y, float z, float* m) { Identity(m); m[12] = x; m[13] = y; m[14] = z; }

// Chain A -> B -> C, joint world positions (0,0,0), (0,1,0), (0,2,0); one vertex per joint.
// `order` maps chain position (0 = A, 1 = B, 2 = C) to the joint index. `rootParent` (may be null)
// is the world matrix of the non-joint ancestor of A.
FigureModel MakeRig(const int order[3], const float* rootParent) {
    FigureModel m;
    m.joints.resize(3);
    float P[16]; Identity(P);
    if (rootParent) memcpy(P, rootParent, sizeof(P));
    for (int pos = 0; pos < 3; pos++) {
        FigureJoint& j = m.joints[order[pos]];
        j.parent = pos == 0 ? -1 : order[pos - 1];
        if (pos == 0) memcpy(j.rootParent, P, sizeof(P)); else Identity(j.rootParent);
        j.restT[0] = 0; j.restT[1] = pos == 0 ? 0.0f : 1.0f; j.restT[2] = 0;
        j.restR[0] = j.restR[1] = j.restR[2] = 0; j.restR[3] = 1;
        j.restS[0] = j.restS[1] = j.restS[2] = 1;
        float w[16], t[16];
        Translate(0, (float)pos, 0, t);
        Mul(P, t, w);
        InvAffine(w, j.inverseBind);
        j.name = "j";
        FigureVertex v;
        v.pos[0] = 0.1f; v.pos[1] = (float)pos; v.pos[2] = 0.2f;
        v.nrm[0] = 0; v.nrm[1] = 1; v.nrm[2] = 0;
        v.uv[0] = v.uv[1] = 0;
        v.joint[0] = (unsigned char)order[pos]; v.joint[1] = v.joint[2] = v.joint[3] = 0;
        v.weight[0] = 1; v.weight[1] = v.weight[2] = v.weight[3] = 0;
        m.vertices.push_back(v);
    }
    m.indices = { 0, 1, 2 };
    m.boundsMin[0] = 0.1f; m.boundsMin[1] = 0; m.boundsMin[2] = 0.2f;
    m.boundsMax[0] = 0.1f; m.boundsMax[1] = 2; m.boundsMax[2] = 0.2f;
    return m;
}

const int kNatural[3] = { 0, 1, 2 };
const int kChildFirst[3] = { 2, 1, 0 };   // A = joint 2, B = joint 1, C = joint 0

// Everything SkinMesh needs, sized once like FigureSession::Load does.
struct SkinRig {
    RigModel rig;
    std::vector<int> order;
    Pose pose;
    std::vector<Mat4> globals;
    std::vector<float> pos, nrm;
    explicit SkinRig(const FigureModel& m) {
        MakeRigModel(m, &rig);
        order = ParentFirstOrder(rig);
        pose = RestPose(rig);
        globals.resize(m.joints.size());
        pos.resize(m.vertices.size() * 3);
        nrm.resize(m.vertices.size() * 3);
    }
    bool Skin(const FigureModel& m) { return SkinMesh(m, rig, order, pose, &globals, &pos, &nrm); }
};

}  // namespace

TEST(TestFigure_SkinBindPoseIsIdentity)
{
    // Root parent: uniform scale 0.01, 90 degrees about Z, translation (5, -3, 2) (column-major).
    float P[16]; Identity(P);
    P[0] = 0.0f;  P[1] = 0.01f; P[4] = -0.01f; P[5] = 0.0f; P[10] = 0.01f;
    P[12] = 5; P[13] = -3; P[14] = 2;
    for (int variant = 0; variant < 4; variant++) {
        const int* ord = (variant & 1) ? kChildFirst : kNatural;
        FigureModel m = MakeRig(ord, (variant & 2) ? P : nullptr);
        SkinRig s(m);
        CHECK(s.Skin(m));
        for (int v = 0; v < 3; v++) {
            CHECK(Near(s.pos[v * 3 + 0], m.vertices[v].pos[0]));
            CHECK(Near(s.pos[v * 3 + 1], m.vertices[v].pos[1]));
            CHECK(Near(s.pos[v * 3 + 2], m.vertices[v].pos[2]));
            CHECK(Near(s.nrm[v * 3 + 0], 0.0f) && Near(s.nrm[v * 3 + 1], 1.0f) && Near(s.nrm[v * 3 + 2], 0.0f));
        }
    }

    // The shipped model: the rest pose gives the bind vertices.
    FigureModel m; std::string err;
    CHECK(LoadShipped(&m, &err));
    if (m.vertices.empty()) return;
    SkinRig s(m);
    CHECK(s.Skin(m));
    float worstP = 0, worstN = 0;
    for (size_t v = 0; v < m.vertices.size(); v++)
        for (int c = 0; c < 3; c++) {
            const float dp = fabsf(s.pos[v * 3 + c] - m.vertices[v].pos[c]);
            const float dn = fabsf(s.nrm[v * 3 + c] - m.vertices[v].nrm[c]);
            if (!(dp <= worstP)) worstP = dp;   // NaN counts as worst
            if (!(dn <= worstN)) worstN = dn;
        }
    CHECK(worstP <= 1e-4f);
    CHECK(worstN <= 1e-3f);
    if (!(worstP <= 1e-4f) || !(worstN <= 1e-3f)) printf("  shipped bind pose: worst position %g, normal %g\n", worstP, worstN);
}

TEST(TestFigure_SkinFollowsJoint)
{
    const float h = 0.70710678f;
    for (int variant = 0; variant < 2; variant++) {
        const int* ord = variant ? kChildFirst : kNatural;
        FigureModel m = MakeRig(ord, nullptr);
        SkinRig s(m);
        s.pose.local[ord[1]].r = Quat{ 0, 0, h, h };   // joint B: 90 degrees about Z
        CHECK(s.Skin(m));
        // A (root) is unchanged. B's vertex is offset (0.1,0,0.2) from the pivot (0,1,0) -> (0,0.1,0.2).
        // C's vertex is offset (0.1,1,0.2) from the pivot -> (-1,0.1,0.2).
        CHECK(Near(s.pos[0], 0.1f) && Near(s.pos[1], 0.0f) && Near(s.pos[2], 0.2f));
        CHECK(Near(s.pos[3], 0.0f) && Near(s.pos[4], 1.1f) && Near(s.pos[5], 0.2f));
        CHECK(Near(s.pos[6], -1.0f) && Near(s.pos[7], 1.1f) && Near(s.pos[8], 0.2f));
        CHECK(Near(s.nrm[6], -1.0f) && Near(s.nrm[7], 0.0f) && Near(s.nrm[8], 0.0f));
    }
}

TEST(TestFigure_SkinBlendsTwoJoints)
{
    FigureModel m = MakeRig(kNatural, nullptr);
    FigureVertex& v = m.vertices[2];                          // half on C (joint 2), half on B (joint 1)
    v.joint[1] = 1; v.weight[0] = 0.5f; v.weight[1] = 0.5f;
    SkinRig s(m);
    s.pose.local[2].t.x = 2.0f;                               // C slides +2 in x
    CHECK(s.Skin(m));
    CHECK(Near(s.pos[6], 0.1f + 1.0f) && Near(s.pos[7], 2.0f) && Near(s.pos[8], 0.2f));
}

TEST(TestFigure_SkinWrongSizesNoWrite)
{
    FigureModel m = MakeRig(kNatural, nullptr);
    const float kMark = 123.0f;
    auto marked = [&](const std::vector<float>& b) { for (float f : b) if (f != kMark) return false; return true; };
    for (int bad = 0; bad < 9; bad++) {
        SkinRig s(m);
        std::fill(s.pos.begin(), s.pos.end(), kMark);
        std::fill(s.nrm.begin(), s.nrm.end(), kMark);
        Mat4 gm; for (float& f : gm.m) f = kMark;
        std::fill(s.globals.begin(), s.globals.end(), gm);
        bool nullOut = false;
        switch (bad) {
        case 0: s.globals.resize(2); break;
        case 1: s.pos.push_back(kMark); break;
        case 2: s.nrm.resize(6); break;
        case 3: s.pose.local.resize(2); break;
        case 4: s.order.pop_back(); break;
        case 5: s.rig.joints.pop_back(); break;
        case 6: nullOut = true; CHECK(!SkinMesh(m, s.rig, s.order, s.pose, nullptr, &s.pos, &s.nrm)); break;
        case 7: nullOut = true; CHECK(!SkinMesh(m, s.rig, s.order, s.pose, &s.globals, nullptr, &s.nrm)); break;
        case 8: nullOut = true; CHECK(!SkinMesh(m, s.rig, s.order, s.pose, &s.globals, &s.pos, nullptr)); break;
        }
        if (!nullOut) CHECK(!s.Skin(m));
        CHECK(marked(s.pos));
        CHECK(marked(s.nrm));
        for (const Mat4& g : s.globals) for (float f : g.m) CHECK(f == kMark);
    }
}

TEST(TestFigure_SkinNoAllocation)
{
    FigureModel m = MakeRig(kNatural, nullptr);
    SkinRig s(m);
    const Mat4* g0 = s.globals.data();
    const float* p0 = s.pos.data();
    const float* n0 = s.nrm.data();
    const long c0 = g_testNewCount;
    g_testCountNew = true;
    bool ok = true;
    for (int i = 0; i < 100; i++) {
        s.pose.local[1].r = Quat{ 0, 0, sinf(0.01f * i), cosf(0.01f * i) };
        ok = s.Skin(m) && ok;
    }
    g_testCountNew = false;
    CHECK(ok);
    CHECK(g_testNewCount == c0);
    CHECK(s.globals.data() == g0 && s.pos.data() == p0 && s.nrm.data() == n0);
}
