// test_vendor.cpp
//
// Phase 17 M0: checks that the vendored libraries (cgltf, nlohmann/json) build and work.
// CGLTF_IMPLEMENTATION is defined once, in figure/figure_model.cpp.

#include "../mini_test.h"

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
