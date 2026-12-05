#pragma once
#include "raw_burst.h"
#include "common/asset_provider.h"
#include <functional>
namespace sr_demo {
struct Result {int width=0,height=0;std::vector<uint32_t> argb;std::string report;};
Result Process(const raw_isp::AssetProvider&,const std::vector<Frame>&,const Calibration&,int mode,const std::function<void(int)>&);
}
