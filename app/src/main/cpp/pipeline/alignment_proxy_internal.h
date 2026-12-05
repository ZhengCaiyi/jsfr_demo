#pragma once

#include "pipeline/burst_alignment.h"

#include <cstdint>
#include <string>
#include <vector>

namespace raw_isp::pipeline::internal {

struct AlignmentProxy {
    int32_t width = 0;
    int32_t height = 0;
    std::vector<float> values;
    uint64_t identity = 0; // Immutable builder generation; 0 disables GPU upload reuse.
    uint64_t sourceIdentity = 0; // Nonzero for a derived proxy; guards stale reuse.
};

// Original score oracle for verifying coordinate reuse, valid patch inputs only.
double CorrelateLocalTileForValidation(const AlignmentProxy &, const AlignmentProxy &,
    int32_t centerX, int32_t centerY, int32_t half, double dx, double dy,
    int32_t step, int32_t phaseX, int32_t phaseY, bool legacy);

// Valid-patch oracle for the FP64 observability gate and boundary fallback.
double LocalGradientEnergyForValidation(const AlignmentProxy &, int32_t x, int32_t y,
    int32_t half, int32_t step, double threshold, bool legacy);

uint64_t NextAlignmentProxyIdentity();
AlignmentProxy BuildAlignmentObservabilityProxy(const AlignmentProxy &, int32_t radius);

bool ValidateAlignmentFrame(
        const BurstAlignmentRawFrameView &frame,
        std::string *reason);

AlignmentProxy BuildAlignmentGreenProxy(
        const BurstAlignmentRawFrameView &frame);

// The P4 coarse reference can be shared by streamed target pairs. This is a
// fixed-size reference cache, independent of burst frame count.
AlignmentProxy BuildAlignmentBlockAverageProxy(
        const AlignmentProxy &source, int32_t block);

}  // namespace raw_isp::pipeline::internal
