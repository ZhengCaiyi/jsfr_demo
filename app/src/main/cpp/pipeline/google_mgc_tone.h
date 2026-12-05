#pragma once
#include "common/asset_provider.h"
#include <array>
#include <memory>
#include <string>
#include <vector>
namespace raw_isp::graphics { struct RawRenderInput; }
namespace raw_isp::pipeline {
struct GoogleMgcExposure {
    float shortGain=1.0f;
    float hdrRatio=1.0f;
    float logSceneBrightness=0.0f;
};
bool MeasureGoogleMgcExposure(const AssetProvider*, const graphics::RawRenderInput&,
    GoogleMgcExposure&, std::string& error);

// Coefficients in ascending degree order for each of the 32 gamma segments.
const std::array<std::array<float,4>,32>& GoogleMgcStandardGammaSegments();

struct GoogleMgcToneData {
    // Header [N, intensityScale, 64, 48], then cell-major float gain curves.
    // Uploaded after RAW and optional sensor confidence; no extra shader ABI.
    std::vector<float> shaderData;
    float shortGain=1.0f, hdrRatio=1.0f, logSceneBrightness=0.0f;
    std::string traceJson;
};
bool PrepareGoogleMgcTone(const AssetProvider* assets,
    const graphics::RawRenderInput& source,
    const graphics::RawRenderInput& originalMetering,
    const std::vector<float>& cameraLinearRgb,
    std::shared_ptr<const GoogleMgcToneData>* result,std::string* error);
}
