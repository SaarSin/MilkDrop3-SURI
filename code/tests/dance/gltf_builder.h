// gltf_builder.h
//
// Test helper: builds a tiny rigged glTF 2.0 model in memory (JSON with a base64 data: buffer, or wrapped into a GLB
// container), with options to break it in the ways the loader must reject. Shared by test_figure_model.cpp and
// test_figure_session.cpp (moved from test_figure_model.cpp in phase 17 M5).
#pragma once

#include <limits>
#include <string>
#include <vector>
#include <stdio.h>
#include <string.h>

namespace gltf_test {

typedef std::vector<unsigned char> Bytes;

inline void Pad4(Bytes& b) { while (b.size() % 4) b.push_back(0); }
inline void PutF(Bytes& b, float f) { unsigned char t[4]; memcpy(t, &f, 4); b.insert(b.end(), t, t + 4); }
inline void PutU16(Bytes& b, unsigned short v) { b.push_back((unsigned char)(v & 255)); b.push_back((unsigned char)(v >> 8)); }

inline std::string Base64(const Bytes& in) {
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
inline std::string MakeGltf(const Opts& o, Bytes* bin) {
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

inline Bytes Glb(const std::string& json, const Bytes& bin) {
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

}  // namespace gltf_test
