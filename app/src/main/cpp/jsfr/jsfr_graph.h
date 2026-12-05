#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace raw_isp::jsfr {
struct GraphTiming {
  double validateMs=0,uploadMs=0,encodeMs=0,waitMs=0,readbackMs=0;
  std::vector<double> stageGpuMs;
  std::vector<uint32_t> stagePipelines;
};
// A frozen, original Fast K14 shader graph. No Python or downloaded code runs
// in the app. Storage and pipelines belong to this synchronous request.
class Graph {
 public:
  explicit Graph(const std::vector<uint8_t>& archive,bool profile=false);
  ~Graph();
  Graph(const Graph&) = delete;
  Graph& operator=(const Graph&) = delete;
  int nativeSize() const;
  uint64_t workspaceBytes() const;
  std::string deviceName() const;
  const GraphTiming& timing() const;
  // Fourteen actual, black-subtracted RAW tiles, NCHW float32. Flow is
  // reference-to-source dx/dy in native pixels. Output is planar linear RGB.
  std::vector<float> run(const std::vector<float>& raw,
                         const std::vector<float>& flow,
                         const std::array<uint32_t,4>& cfa);
 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};
}
