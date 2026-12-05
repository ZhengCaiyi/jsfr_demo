#include "raw_burst.h"
#include "pipeline/burst_alignment.h"
#include <cmath>
#include <algorithm>
namespace sr_demo {
std::vector<Shift> AlignTranslations(const std::vector<Frame>& frames,const Calibration& c){
 std::vector<raw_isp::pipeline::BurstAlignmentRawFrameView> views;std::vector<size_t> slots;
 for(size_t k=0;k<frames.size();k++){
  const auto& f=frames[k];if(std::abs(double(f.iso)/frames[0].iso-1)>.02||std::abs(double(f.exposure)/frames[0].exposure-1)>.02)continue;
  raw_isp::pipeline::BurstAlignmentRawFrameView view{f.raw.data(),f.raw.size(),c.width,c.height,c.width*2,2,uint32_t(c.cfa),{},c.white};
  for(int p=0;p<4;p++)view.blackLevels[p]=int(std::lround(f.black[p]));views.push_back(view);slots.push_back(k);
 }
 std::vector<Shift> out(frames.size());if(views.empty())return out;
 auto config=raw_isp::pipeline::MakeProductionBurstAlignmentConfig();config.maxShiftRawPixels=64;config.maximumWorkerCount=12;
 auto result=raw_isp::pipeline::EstimateBurstAlignment(views,config);
 for(size_t k=0;k<result.shifts.size();k++){const auto& s=result.shifts[k];out[slots[k]]={float(s.dxRaw),float(s.dyRaw),s.valid&&s.subpixelValid};}
 return out;
}
}
