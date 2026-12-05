#pragma once

#include <cstdint>
#include <string>
#include <vector>

#ifdef __ANDROID__
struct AAssetManager;
#endif

namespace raw_isp {

struct AssetProvider {
    void *context = nullptr;
    std::vector<uint8_t> (*read)(void *context, const char *assetName) = nullptr;
};

std::vector<uint8_t> ReadAssetBytes(const AssetProvider *provider, const char *assetName);

#ifdef __ANDROID__
AssetProvider MakeAndroidAssetProvider(AAssetManager *assetManager);
#endif

}  // namespace raw_isp
