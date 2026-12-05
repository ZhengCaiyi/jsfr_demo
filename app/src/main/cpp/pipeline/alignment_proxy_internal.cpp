#include "pipeline/alignment_proxy_internal.h"

#include <algorithm>
#include <atomic>
#include <cstring>

namespace raw_isp::pipeline::internal {
namespace {

uint32_t ColorAt(uint32_t cfa, int32_t x, int32_t y) {
    static constexpr uint32_t patterns[4][4] = {
            {0, 1, 1, 2}, {1, 0, 2, 1}, {1, 2, 0, 1}, {2, 1, 1, 0}};
    return patterns[cfa][static_cast<size_t>((y & 1) * 2 + (x & 1))];
}

uint16_t ReadRaw(const BurstAlignmentRawFrameView &frame, int32_t x, int32_t y) {
    uint16_t value = 0;
    std::memcpy(&value, frame.data + static_cast<size_t>(y) * frame.rowStride +
            static_cast<size_t>(x) * frame.pixelStride, sizeof(value));
    return value;
}

double Normalized(const BurstAlignmentRawFrameView &frame, int32_t x, int32_t y) {
    const size_t parity = static_cast<size_t>((y & 1) * 2 + (x & 1));
    const double black = frame.blackLevels[parity];
    const double range = frame.whiteLevel - black;
    return std::clamp((ReadRaw(frame, x, y) - black) / range, 0.0, 1.0);
}

}  // namespace

uint64_t NextAlignmentProxyIdentity() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

AlignmentProxy BuildAlignmentBlockAverageProxy(
        const AlignmentProxy &source, int32_t block) {
    block = std::max(1, block);
    AlignmentProxy out{source.width / block, source.height / block, {}};
    out.identity = NextAlignmentProxyIdentity();
    out.sourceIdentity = source.identity;
    out.values.resize(static_cast<size_t>(out.width) * out.height);
    for (int32_t y = 0; y < out.height; ++y) {
        for (int32_t x = 0; x < out.width; ++x) {
            double sum = 0.0;
            for (int32_t by = 0; by < block; ++by) {
                for (int32_t bx = 0; bx < block; ++bx) {
                    sum += source.values[static_cast<size_t>(y * block + by) * source.width +
                            x * block + bx];
                }
            }
            out.values[static_cast<size_t>(y) * out.width + x] =
                    static_cast<float>(sum / (block * block));
        }
    }
    return out;
}

bool ValidateAlignmentFrame(
        const BurstAlignmentRawFrameView &frame,
        std::string *reason) {
    if (reason == nullptr) return false;
    reason->clear();
    if (frame.data == nullptr) *reason = "data_null";
    else if (frame.width < 32 || frame.height < 32) *reason = "dimensions_too_small";
    else if ((frame.width & 1) != 0 || (frame.height & 1) != 0) *reason = "dimensions_not_even";
    else if (frame.pixelStride < 2) *reason = "pixel_stride_too_small";
    else if (frame.rowStride < frame.width * frame.pixelStride) *reason = "row_stride_too_small";
    else if (frame.byteCount < static_cast<size_t>(frame.rowStride) * frame.height) *reason = "buffer_too_small";
    else if (frame.cfaPattern > 3u) *reason = "unsupported_cfa";
    else {
        for (int32_t black : frame.blackLevels) {
            if (frame.whiteLevel <= black) {
                *reason = "invalid_black_white_range";
                break;
            }
        }
    }
    return reason->empty();
}

AlignmentProxy BuildAlignmentGreenProxy(
        const BurstAlignmentRawFrameView &frame) {
    // This is the bit-for-bit P4 proxy implementation extracted for P5 reuse.
    AlignmentProxy plane{frame.width, frame.height, {}};
    plane.identity = NextAlignmentProxyIdentity();
    plane.values.resize(static_cast<size_t>(plane.width) * plane.height);
    for (int32_t y = 0; y < plane.height; ++y) {
        for (int32_t x = 0; x < plane.width; ++x) {
            double value = 0.0;
            if (ColorAt(frame.cfaPattern, x, y) == 1u) {
                value = Normalized(frame, x, y);
            } else {
                static constexpr int32_t offsets[4][2] = {
                        {-1, 0}, {1, 0}, {0, -1}, {0, 1}};
                int count = 0;
                for (const auto &offset : offsets) {
                    const int32_t sx = x + offset[0];
                    const int32_t sy = y + offset[1];
                    if (sx >= 0 && sx < frame.width && sy >= 0 && sy < frame.height &&
                        ColorAt(frame.cfaPattern, sx, sy) == 1u) {
                        value += Normalized(frame, sx, sy);
                        ++count;
                    }
                }
                value /= std::max(1, count);
            }
            plane.values[static_cast<size_t>(y) * plane.width + x] = static_cast<float>(value);
        }
    }
    std::vector<float> horizontal(plane.values.size());
    for (int pass = 0; pass < 2; ++pass) {
        for (int32_t y = 0; y < plane.height; ++y) {
            for (int32_t x = 0; x < plane.width; ++x) {
                const int32_t left = std::max(0, x - 1);
                const int32_t right = std::min(plane.width - 1, x + 1);
                horizontal[static_cast<size_t>(y) * plane.width + x] =
                        0.25f * (plane.values[static_cast<size_t>(y) * plane.width + left] +
                                 2.0f * plane.values[static_cast<size_t>(y) * plane.width + x] +
                                 plane.values[static_cast<size_t>(y) * plane.width + right]);
            }
        }
        for (int32_t y = 0; y < plane.height; ++y) {
            const int32_t top = std::max(0, y - 1);
            const int32_t bottom = std::min(plane.height - 1, y + 1);
            for (int32_t x = 0; x < plane.width; ++x) {
                plane.values[static_cast<size_t>(y) * plane.width + x] =
                        0.25f * (horizontal[static_cast<size_t>(top) * plane.width + x] +
                                 2.0f * horizontal[static_cast<size_t>(y) * plane.width + x] +
                                 horizontal[static_cast<size_t>(bottom) * plane.width + x]);
            }
        }
    }
    return plane;
}

}  // namespace raw_isp::pipeline::internal
