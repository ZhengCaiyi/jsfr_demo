#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>
namespace sr_demo {
struct Frame {
 std::vector<uint8_t> raw;
 int64_t timestamp=0,exposure=0;int iso=100;
 std::array<float,4> black{};
};
struct Calibration {
 int width=0,height=0,cfa=0,white=16383,lensWidth=0,lensHeight=0;
 std::array<float,4> wb{1,1,1,1};
 std::array<float,9> matrix{1,0,0,0,1,0,0,0,1};
 std::vector<float> lens;
};
struct Shift {float x=0,y=0;bool valid=false;};
std::vector<Shift> AlignTranslations(const std::vector<Frame>&,const Calibration&);
inline constexpr int pattern[4][4]={{0,1,1,2},{1,0,2,1},{1,2,0,1},{2,1,1,0}};
}
