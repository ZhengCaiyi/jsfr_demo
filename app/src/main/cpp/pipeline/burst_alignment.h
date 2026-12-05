#pragma once



#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace raw_isp::pipeline {

// Portable unpacked Bayer view. Strides are bytes, matching Android RAW plane
// metadata and the desktop replay manifest.
struct BurstAlignmentRawFrameView {
    const uint8_t *data = nullptr;
    size_t byteCount = 0;
    int32_t width = 0;
    int32_t height = 0;
    int32_t rowStride = 0;
    int32_t pixelStride = 2;
    uint32_t cfaPattern = 0;  // 0 RGGB, 1 GRBG, 2 GBRG, 3 BGGR.
    std::array<int32_t, 4> blackLevels{0, 0, 0, 0};
    int32_t whiteLevel = 65535;
};

namespace internal { struct AlignmentProxy; }
struct AlignmentScoreRequest { double dx = 0, dy = 0; bool fractional = false; };
struct AlignmentScoreResult { double correlation = -1, overlap = 0; };
using BurstAlignmentScorer = std::function<bool(const internal::AlignmentProxy &,
        const internal::AlignmentProxy &, const std::vector<AlignmentScoreRequest> &,
        int32_t stride, double border, std::vector<AlignmentScoreResult> *)>;

struct BurstAlignmentConfig {
    int32_t maxShiftRawPixels = 64;
    int32_t coarseGreenBlockSize = 8;
    int32_t coarseEvaluationStride = 1;
    int32_t fineEvaluationStride = 3;
    double roiBorderFraction = 0.10;
    double minimumCorrelation = 0.45;
    // Natural RAW is locally smooth, so adjacent ZNCC values can differ by
    // less than 0.001 even for a mathematically exact derived translation.
    double minimumPeakGap = 0.00001;
    int32_t fractionalEvaluationStride = 6;
    int32_t maximumWorkerCount = 1;
    double minimumOverlap = 0.70;
    double minimumTextureVariance = 1.0e-5;
    double maximumForwardBackwardErrorRaw = 0.35;
    bool enableSubpixelRefinement = true;
    bool rejectSearchBoundary = true;
    // Reuse the already scored fractional grid for the quadratic fit when the
    // Vulkan scorer succeeds. The fitted point is still measured directly.
    bool usePreparedFractionalHessian = false;
    // Research-only: score a sparse P4 fine grid, then refine the strongest
    // peaks. The dense search remains the production/validation oracle.
    bool hierarchicalFineSearch = false;
    bool profileStages = false;
    const internal::AlignmentProxy *preparedCoarseReference = nullptr;
    BurstAlignmentScorer batchScorer;
    // Optional full numerical audit; never enabled in normal photography.
    std::function<void(double)> scoreAudit;
};

// Mobile dry-run candidate. Default BurstAlignmentConfig remains the dense
// P4 validation oracle until this candidate passes oracle parity.
BurstAlignmentConfig MakeProductionBurstAlignmentConfig();

// Shift convention: target(refX + dx, refY + dy) samples the content at
// reference(refX, refY). Coordinates are full-resolution oriented RAW pixels.
struct BurstAlignmentStageProfile {
    int64_t textureUs = 0;
    int64_t blockUs = 0;
    int64_t coarseUs = 0;
    int64_t fineUs = 0;
    int64_t integerResidualUs = 0;
    int64_t fractionalUs = 0;
    int64_t fractionalResidualUs = 0;
};

struct BurstAlignmentShift {
    bool valid = false;
    int32_t dx = 0;
    int32_t dy = 0;
    double dxRaw = 0.0;
    double dyRaw = 0.0;
    bool subpixelValid = false;
    std::string subpixelRejectReason;
    double confidence = 0.0;
    double bestCorrelation = -1.0;
    double secondBestCorrelation = -1.0;
    double peakGap = 0.0;
    double overlapRatio = 0.0;
    double forwardBackwardErrorRaw = 0.0;
    double residualBefore = 1.0;
    double residualAfter = 1.0;
    double residualImprovement = 0.0;
    std::string rejectReason;
    BurstAlignmentStageProfile forwardStageProfile;
    BurstAlignmentStageProfile reverseStageProfile;
};

struct BurstAlignmentResult {
    bool success = false;
    std::string failureReason;
    std::vector<BurstAlignmentShift> shifts;
    std::vector<size_t> sourceFrameIndices;
    int64_t proxyBuildMs = 0;
    int64_t pairSearchMs = 0;
    bool motionFieldEnabled = false;
    int32_t motionTileSize = 0;
    int32_t motionTileColumns = 0;
    int32_t motionTileRows = 0;
};

BurstAlignmentResult EstimateBurstAlignment(
        const std::vector<BurstAlignmentRawFrameView> &frames,
        const BurstAlignmentConfig &config = {},
        const std::vector<size_t> *sourceFrameIndices = nullptr,
        const std::vector<internal::AlignmentProxy> *preparedProxies = nullptr);

std::vector<uint32_t> BuildBurstAlignmentMotionFieldWords(
        const BurstAlignmentResult &alignment,
        size_t frameCount);

std::string DescribeBurstAlignmentResult(const BurstAlignmentResult &alignment);

}  // namespace raw_isp::pipeline
