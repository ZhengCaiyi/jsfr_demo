#pragma once
#include "raw_burst.h"
#include "common/asset_provider.h"
#include "pipeline/google_mgc_tone.h"
namespace sr_demo {
std::vector<float> DecodeRawGpu(const raw_isp::AssetProvider&,const std::vector<uint8_t>&,int,int,const Calibration&,const std::array<float,4>&);
std::vector<uint32_t> FinishGpu(const raw_isp::AssetProvider&,const std::vector<float>&,int,int,const Calibration&,const raw_isp::pipeline::GoogleMgcToneData&,bool cached);
}
