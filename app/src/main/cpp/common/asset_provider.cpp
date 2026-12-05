#include "common/asset_provider.h"

#ifdef __ANDROID__
#include <android/asset_manager.h>
#endif

#include <fstream>

namespace raw_isp {
namespace {

#ifdef __ANDROID__
std::vector<uint8_t> ReadAndroidAsset(void *context, const char *assetName) {
    std::vector<uint8_t> bytes;
    auto *assetManager = static_cast<AAssetManager *>(context);
    if (assetManager == nullptr || assetName == nullptr) {
        return bytes;
    }
    AAsset *asset = AAssetManager_open(assetManager, assetName, AASSET_MODE_BUFFER);
    if (asset == nullptr) {
        return bytes;
    }
    const off_t length = AAsset_getLength(asset);
    if (length > 0) {
        bytes.resize(static_cast<size_t>(length));
        const int readBytes = AAsset_read(asset, bytes.data(), bytes.size());
        if (readBytes != static_cast<int>(bytes.size())) {
            bytes.clear();
        }
    }
    AAsset_close(asset);
    return bytes;
}
#endif

}  // namespace

std::vector<uint8_t> ReadAssetBytes(const AssetProvider *provider, const char *assetName) {
    if (provider == nullptr || provider->read == nullptr || assetName == nullptr) {
        return {};
    }
    return provider->read(provider->context, assetName);
}

#ifdef __ANDROID__
AssetProvider MakeAndroidAssetProvider(AAssetManager *assetManager) {
    return AssetProvider{assetManager, ReadAndroidAsset};
}
#endif

}  // namespace raw_isp
