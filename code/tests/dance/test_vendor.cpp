// test_vendor.cpp
//
// Phase 17 M0: checks that the vendored libraries (cgltf, nlohmann/json) build and work.
// This is the only translation unit that defines CGLTF_IMPLEMENTATION in M0.
// In M1 the define moves to figure/figure_model.cpp and this file drops it.

// cgltf uses fopen/strncpy; silence the CRT deprecation warnings for this TU.
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "../mini_test.h"

#define CGLTF_IMPLEMENTATION
#include <cgltf/cgltf.h>
#include <nlohmann/json.hpp>

#include <string>

TEST(TestVendor_JsonParses)
{
    nlohmann::json j = nlohmann::json::parse(R"({"a":[1,2.5,"x"]})");
    CHECK(j["a"][1] == 2.5);

    const std::string bad = "{bad";
    nlohmann::json d = nlohmann::json::parse(bad, nullptr, false);
    CHECK(d.is_discarded());
}

TEST(TestVendor_CgltfParses)
{
    static const char kGltf[] = "{\"asset\":{\"version\":\"2.0\"}}";
    cgltf_options options = {};
    cgltf_data *data = nullptr;
    cgltf_result r = cgltf_parse(&options, kGltf, sizeof(kGltf) - 1, &data);
    CHECK(r == cgltf_result_success);
    if (data) cgltf_free(data);
}
