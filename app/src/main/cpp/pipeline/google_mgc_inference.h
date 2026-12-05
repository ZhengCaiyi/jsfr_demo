#pragma once
#include "common/asset_provider.h"
#include <string>
#include <vector>

namespace raw_isp::pipeline::google_mgc {
// Fixed, exported MGC graphs. Fails on malformed inputs/assets; never substitutes
// another exposure model. Supports float operators and hybrid int8 FC weights.
bool Infer(const AssetProvider* assets, const std::string& model,
           const std::vector<std::vector<float>>& inputs,
           std::vector<float>* output, std::string* error);
}
