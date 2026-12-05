#pragma once
#include <array>
#include <cstdint>
#include <vector>
namespace raw_isp::graphics {
struct RawRenderInput {
 int width=0,height=0,rowStride=0,pixelStride=2,blackLevel=0,whiteLevel=65535;
 uint32_t cfaPattern=0;
 bool blackLevelPatternAvailable=true,colorCorrectionMatrixAvailable=true;
 std::array<int32_t,4> blackLevelPattern{};
 const std::vector<uint8_t>* rawBytes=nullptr;
 float whiteBalanceR=1,whiteBalanceGEven=1,whiteBalanceGOdd=1,whiteBalanceB=1;
 std::array<float,9> colorCorrectionMatrix{1,0,0,0,1,0,0,0,1};
 bool lensShadingCorrectionEnabled=true,lensShadingMapAvailable=false;
 int lensShadingMapWidth=0,lensShadingMapHeight=0;
 const std::vector<float>* lensShadingMap=nullptr;
 int64_t exposureTimeNs=0;
 int sensitivityIso=100;
};
}
