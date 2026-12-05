#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace raw_isp::jsfr {
struct ClassicInput {
  int width=0,height=0,frames=10;
  uint32_t cfaInfo=0;
  float workWhite=16383,lutLimit=0;
  std::array<float,4> black{},outputGain{};
  std::vector<uint16_t> raw;
  std::vector<float> mesh;
  std::vector<int32_t> table;
};
struct ClassicOutput {
  std::vector<uint8_t> bayer;
  uint64_t workspaceBytes=0,holes=0;
  double initializeMs=0,uploadMs=0,inferenceMs=0,waitMs=0;
  int stripeRows=144;int stripes=0;
  std::string device;
};
// Classic base reconstruction. Mesh entries are reference-to-source offsets
// in 2x coordinates, sampled every 64 output pixels. No learned network.
ClassicOutput RunClassicGraph(const ClassicInput&,std::string shader,
    const std::function<void(size_t,size_t)>& progress={});
void ConfigureClassicTables(ClassicInput&,const std::vector<uint8_t>& archive,
    int iso,int white,int cfa,const std::array<float,4>& rgbgWhiteBalance);
}
