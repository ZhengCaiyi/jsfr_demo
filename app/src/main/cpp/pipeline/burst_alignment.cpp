#include "pipeline/burst_alignment.h"
#include "pipeline/alignment_proxy_internal.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <optional>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace raw_isp::pipeline {
namespace {

using Plane = internal::AlignmentProxy;

struct Candidate {
    int32_t dx = 0;  // Green-plane pixels; multiply by two for RAW pixels.
    int32_t dy = 0;
    double correlation = -1.0;
    double overlap = 0.0;
};

double TextureVariance(const Plane &plane, double borderFraction, int32_t stride) {
    const int32_t bx = std::max(1, static_cast<int32_t>(plane.width * borderFraction));
    const int32_t by = std::max(1, static_cast<int32_t>(plane.height * borderFraction));
    double sum = 0.0, sum2 = 0.0;
    uint64_t count = 0;
    for (int32_t y = by; y < plane.height - by; y += std::max(1, stride)) {
        for (int32_t x = bx; x < plane.width - bx; x += std::max(1, stride)) {
            const double value = plane.values[static_cast<size_t>(y) * plane.width + x];
            sum += value;
            sum2 += value * value;
            ++count;
        }
    }
    return count > 0 ? std::max(0.0, sum2 / count - (sum / count) * (sum / count)) : 0.0;
}

Candidate Correlate(const Plane &reference, const Plane &target, int32_t dx, int32_t dy,
                    int32_t stride, double borderFraction) {
    Candidate result{dx, dy, -1.0, 0.0};
    const int32_t bx = std::max(1, static_cast<int32_t>(reference.width * borderFraction));
    const int32_t by = std::max(1, static_cast<int32_t>(reference.height * borderFraction));
    const int32_t x0 = std::max(bx, -dx);
    const int32_t y0 = std::max(by, -dy);
    const int32_t x1 = std::min(reference.width - bx, target.width - dx);
    const int32_t y1 = std::min(reference.height - by, target.height - dy);
    if (x1 - x0 < 8 || y1 - y0 < 8) return result;
    double a = 0.0, b = 0.0, aa = 0.0, bb = 0.0, ab = 0.0;
    uint64_t count = 0;
    for (int32_t y = y0; y < y1; y += std::max(1, stride)) {
        for (int32_t x = x0; x < x1; x += std::max(1, stride)) {
            const double va = reference.values[static_cast<size_t>(y) * reference.width + x];
            const double vb = target.values[static_cast<size_t>(y + dy) * target.width + x + dx];
            a += va; b += vb; aa += va * va; bb += vb * vb; ab += va * vb; ++count;
        }
    }
    if (count < 16) return result;
    const double n = static_cast<double>(count);
    const double denominator = std::sqrt(std::max(0.0, aa - a * a / n) *
                                         std::max(0.0, bb - b * b / n));
    if (denominator > 1.0e-12) result.correlation = (ab - a * b / n) / denominator;
    result.overlap = static_cast<double>((x1 - x0) * (y1 - y0)) /
            std::max(1, (reference.width - 2 * bx) * (reference.height - 2 * by));
    return result;
}

Candidate CorrelateFractional(const Plane &reference, const Plane &target,
                              double dx, double dy, int32_t stride,
                              double borderFraction) {
    Candidate result{};
    result.correlation = -1.0;
    const int32_t bx = std::max(1, static_cast<int32_t>(reference.width * borderFraction));
    const int32_t by = std::max(1, static_cast<int32_t>(reference.height * borderFraction));
    const int32_t x0 = std::max(bx, static_cast<int32_t>(std::ceil(-dx)));
    const int32_t y0 = std::max(by, static_cast<int32_t>(std::ceil(-dy)));
    const int32_t x1 = std::min(reference.width - bx,
                                static_cast<int32_t>(std::floor(target.width - 1 - dx)) + 1);
    const int32_t y1 = std::min(reference.height - by,
                                static_cast<int32_t>(std::floor(target.height - 1 - dy)) + 1);
    if (x1 - x0 < 8 || y1 - y0 < 8) return result;
    double a = 0.0, b = 0.0, aa = 0.0, bb = 0.0, ab = 0.0;
    uint64_t count = 0;
    // The 49 search-grid candidates use exactly representable quarter-pixel
    // offsets. Their floor and interpolation weights are constant across x;
    // retain the original arithmetic for the continuous Hessian-fit check.
    const bool quarterDx = dx * 4.0 == std::floor(dx * 4.0);
    const int32_t integerDx = static_cast<int32_t>(std::floor(dx));
    const double fractionDx = dx - integerDx;
    for (int32_t y = y0; y < y1; y += std::max(1, stride)) {
        const double ty = y + dy;
        const int32_t iy = static_cast<int32_t>(std::floor(ty));
        const double fy = ty - iy;
        const size_t row0 = static_cast<size_t>(iy) * target.width;
        const size_t row1 = static_cast<size_t>(iy + 1) * target.width;
        const auto accumulate = [&](int32_t x, int32_t ix, double fx) {
            const double top = (1.0 - fx) * target.values[row0 + ix] +
                               fx * target.values[row0 + ix + 1];
            const double bottom = (1.0 - fx) * target.values[row1 + ix] +
                                  fx * target.values[row1 + ix + 1];
            const double vb = (1.0 - fy) * top + fy * bottom;
            const double va = reference.values[static_cast<size_t>(y) * reference.width + x];
            a += va; b += vb; aa += va * va; bb += vb * vb; ab += va * vb; ++count;
        };
        if (quarterDx) {
            for (int32_t x = x0; x < x1; x += std::max(1, stride)) {
                accumulate(x, x + integerDx, fractionDx);
            }
        } else {
            for (int32_t x = x0; x < x1; x += std::max(1, stride)) {
                const double tx = x + dx;
                const int32_t ix = static_cast<int32_t>(std::floor(tx));
                accumulate(x, ix, tx - ix);
            }
        }
    }
    if (count < 16) return result;
    const double n = static_cast<double>(count);
    const double denominator = std::sqrt(std::max(0.0, aa - a * a / n) *
                                         std::max(0.0, bb - b * b / n));
    if (denominator > 1.0e-12) result.correlation = (ab - a * b / n) / denominator;
    result.overlap = static_cast<double>((x1 - x0) * (y1 - y0)) /
            std::max(1, (reference.width - 2 * bx) * (reference.height - 2 * by));
    return result;
}

template <typename Function>
void ParallelFor(size_t count, int32_t maximumWorkerCount, Function function);

bool ScoreGpuBatch(const Plane &reference, const Plane &target,
        const std::vector<AlignmentScoreRequest> &requests, int stride,
        const BurstAlignmentConfig &config, std::vector<Candidate> *out) {
    if (!config.batchScorer) return false;
    std::vector<AlignmentScoreResult> scores;
    if (!config.batchScorer(reference, target, requests, stride, config.roiBorderFraction, &scores) ||
            scores.size() != requests.size()) return false;
    out->resize(scores.size());
    double best = -2;
    for (size_t i = 0; i < scores.size(); ++i) {
        if (!std::isfinite(scores[i].correlation) || !std::isfinite(scores[i].overlap)) return false;
        (*out)[i] = {int32_t(requests[i].dx), int32_t(requests[i].dy), scores[i].correlation, scores[i].overlap};
        best = std::max(best, scores[i].correlation);
    }
    // Float32 is used for the search, with exact CPU checks around contenders.
    // Also retain the exact runner-up used by ambiguity/confidence gates.
    size_t winner = 0;
    for (size_t i = 1; i < scores.size(); ++i) if (scores[i].correlation > scores[winner].correlation) winner = i;
    double second = -2;
    for (size_t i = 0; i < scores.size(); ++i)
        if (std::abs(requests[i].dx - requests[winner].dx) > 1 ||
                std::abs(requests[i].dy - requests[winner].dy) > 1)
            second = std::max(second, scores[i].correlation);
    for (size_t i = 0; i < scores.size(); ++i) {
        const auto &r = requests[i];
        if (config.scoreAudit || scores[i].correlation >= best - 2e-6 ||
                (!r.fractional && scores[i].correlation >= second - 2e-6)) {
            const auto exact = r.fractional ? CorrelateFractional(reference, target, r.dx, r.dy, stride, config.roiBorderFraction) :
                    Correlate(reference, target, int32_t(r.dx), int32_t(r.dy), stride, config.roiBorderFraction);
            if (config.scoreAudit) config.scoreAudit(std::abs(exact.correlation - scores[i].correlation));
            if (std::abs(exact.correlation - scores[i].correlation) > 2e-6) return false;
            (*out)[i] = exact;
        }
    }
    return true;
}

bool RefineFractional(const Plane &reference, const Plane &target, const Candidate &integerBest,
                      const BurstAlignmentConfig &config, double *dx, double *dy,
                      double *correlation, std::string *reason) {
    constexpr double step = 0.25;
    double bestX = integerBest.dx;
    double bestY = integerBest.dy;
    double bestCorrelation = -1.0;
    std::array<double, 49> grid{};
    std::vector<AlignmentScoreRequest> requests;
    for (int oy = -3; oy <= 3; ++oy) for (int ox = -3; ox <= 3; ++ox)
        requests.push_back({integerBest.dx + ox * step, integerBest.dy + oy * step, true});
    std::vector<Candidate> scores;
    const bool gpuGrid = ScoreGpuBatch(reference, target, requests, config.fractionalEvaluationStride, config, &scores);
    if (gpuGrid) for (size_t i = 0; i < grid.size(); ++i) grid[i] = scores[i].correlation;
    else ParallelFor(grid.size(), config.maximumWorkerCount, [&](size_t index) {
        const int ox = static_cast<int>(index % 7u) - 3;
        const int oy = static_cast<int>(index / 7u) - 3;
        grid[index] = CorrelateFractional(
                reference, target, integerBest.dx + ox * step,
                integerBest.dy + oy * step, config.fractionalEvaluationStride,
                config.roiBorderFraction).correlation;
    });
    int bestOffsetX = 0, bestOffsetY = 0;
    // Scan in the original order so equal scores retain the same winner.
    for (int oy = -3; oy <= 3; ++oy) {
        for (int ox = -3; ox <= 3; ++ox) {
            const double x = integerBest.dx + ox * step;
            const double y = integerBest.dy + oy * step;
            const double score = grid[static_cast<size_t>((oy + 3) * 7 + ox + 3)];
            if (score > bestCorrelation) {
                bestCorrelation = score;
                bestX = x;
                bestY = y;
                bestOffsetX = ox;
                bestOffsetY = oy;
            }
        }
    }
    double f[3][3]{};
    for (int oy = -1; oy <= 1; ++oy) {
        for (int ox = -1; ox <= 1; ++ox) {
            const int gx = bestOffsetX + ox;
            const int gy = bestOffsetY + oy;
            f[oy + 1][ox + 1] = (!gpuGrid ||
                    (config.usePreparedFractionalHessian && !config.scoreAudit)) &&
                    gx >= -3 && gx <= 3 && gy >= -3 && gy <= 3
                    ? grid[static_cast<size_t>((gy + 3) * 7 + gx + 3)]
                    : CorrelateFractional(
                    reference, target, bestX + ox * step, bestY + oy * step,
                    config.fractionalEvaluationStride, config.roiBorderFraction).correlation;
            if (!std::isfinite(f[oy + 1][ox + 1]) || f[oy + 1][ox + 1] <= -1.0) {
                *reason = "fractional_neighborhood_unavailable";
                return false;
            }
        }
    }
    const double gx = 0.5 * (f[1][2] - f[1][0]);
    const double gy = 0.5 * (f[2][1] - f[0][1]);
    const double hxx = f[1][2] - 2.0 * f[1][1] + f[1][0];
    const double hyy = f[2][1] - 2.0 * f[1][1] + f[0][1];
    const double hxy = 0.25 * (f[2][2] - f[0][2] - f[2][0] + f[0][0]);
    const double determinant = hxx * hyy - hxy * hxy;
    if (!(hxx < -1.0e-12 && hyy < -1.0e-12 && determinant > 1.0e-14)) {
        *reason = "fractional_hessian_not_negative_definite";
        return false;
    }
    const double deltaX = (-hyy * gx + hxy * gy) / determinant;
    const double deltaY = (hxy * gx - hxx * gy) / determinant;
    if (!std::isfinite(deltaX) || !std::isfinite(deltaY) ||
        std::abs(deltaX) > 1.0 || std::abs(deltaY) > 1.0) {
        *reason = "fractional_fit_out_of_range";
        return false;
    }
    const double fittedX = bestX + step * deltaX;
    const double fittedY = bestY + step * deltaY;
    const Candidate fitted = CorrelateFractional(
            reference, target, fittedX, fittedY, config.fractionalEvaluationStride,
            config.roiBorderFraction);
    // A quadratic is only a local approximation. Never replace the measured
    // best grid point with a fitted point whose measured ZNCC is worse.
    if (fitted.correlation >= bestCorrelation) {
        *dx = fittedX;
        *dy = fittedY;
        *correlation = fitted.correlation;
    } else {
        *dx = bestX;
        *dy = bestY;
        *correlation = bestCorrelation;
    }
    return true;
}

double CandidateCorrelation(const std::vector<Candidate> &candidates, int32_t dx, int32_t dy) {
    for (const Candidate &candidate : candidates) {
        if (candidate.dx == dx && candidate.dy == dy) return candidate.correlation;
    }
    return -1.0;
}

bool FitSubpixelPeak(const std::vector<Candidate> &candidates, const Candidate &best,
                     double *deltaX, double *deltaY, std::string *reason) {
    double f[3][3]{};
    for (int oy = -1; oy <= 1; ++oy) {
        for (int ox = -1; ox <= 1; ++ox) {
            f[oy + 1][ox + 1] = CandidateCorrelation(candidates, best.dx + ox, best.dy + oy);
            if (!std::isfinite(f[oy + 1][ox + 1]) || f[oy + 1][ox + 1] <= -1.0) {
                *reason = "subpixel_neighborhood_unavailable";
                return false;
            }
        }
    }
    const double gx = 0.5 * (f[1][2] - f[1][0]);
    const double gy = 0.5 * (f[2][1] - f[0][1]);
    const double hxx = f[1][2] - 2.0 * f[1][1] + f[1][0];
    const double hyy = f[2][1] - 2.0 * f[1][1] + f[0][1];
    const double hxy = 0.25 * (f[2][2] - f[0][2] - f[2][0] + f[0][0]);
    const double determinant = hxx * hyy - hxy * hxy;
    if (!(hxx < -1.0e-12 && hyy < -1.0e-12 && determinant > 1.0e-14)) {
        *reason = "subpixel_hessian_not_negative_definite";
        return false;
    }
    *deltaX = (-hyy * gx + hxy * gy) / determinant;
    *deltaY = (hxy * gx - hxx * gy) / determinant;
    if (!std::isfinite(*deltaX) || !std::isfinite(*deltaY)) {
        *reason = "subpixel_non_finite";
        return false;
    }
    if (std::abs(*deltaX) > 1.0 || std::abs(*deltaY) > 1.0) {
        *reason = "subpixel_offset_out_of_range";
        return false;
    }
    return true;
}

bool Better(const Candidate &a, const Candidate &b) {
    if (a.correlation != b.correlation) return a.correlation > b.correlation;
    const int da = std::abs(a.dx) + std::abs(a.dy);
    const int db = std::abs(b.dx) + std::abs(b.dy);
    if (da != db) return da < db;
    if (a.dy != b.dy) return a.dy < b.dy;
    return a.dx < b.dx;
}

template <typename Function>
void ParallelFor(size_t count, int32_t maximumWorkerCount, Function function) {
    const int32_t hardwareWorkers = static_cast<int32_t>(std::max(
            1u, std::thread::hardware_concurrency()));
    const int32_t workers = std::min({maximumWorkerCount, hardwareWorkers,
                                      static_cast<int32_t>(count)});
    if (workers <= 1) {
        for (size_t index = 0; index < count; ++index) function(index);
        return;
    }
    std::vector<std::thread> threads;
    threads.reserve(static_cast<size_t>(workers));
    for (int32_t worker = 0; worker < workers; ++worker) {
        threads.emplace_back([&, worker]() {
            for (size_t index = static_cast<size_t>(worker); index < count;
                 index += static_cast<size_t>(workers)) {
                function(index);
            }
        });
    }
    for (auto &thread : threads) thread.join();
}

BurstAlignmentShift EstimatePair(const Plane &ref, const Plane &target,
                                 const Plane &coarseRef, const Plane &coarseTarget,
                                 const BurstAlignmentConfig &config) {
    BurstAlignmentShift result{};
    auto stageStart = std::chrono::steady_clock::now();
    const auto mark = [&](int64_t *value) {
        if (!config.profileStages) return;
        const auto now = std::chrono::steady_clock::now();
        *value = std::chrono::duration_cast<std::chrono::microseconds>(now - stageStart).count();
        stageStart = now;
    };
    if (ref.width != target.width || ref.height != target.height) {
        result.rejectReason = "dimension_mismatch";
        return result;
    }
    // An odd sampling stride avoids aliasing common periodic patterns onto a
    // constant lattice during the texture pre-check.
    if (TextureVariance(ref, config.roiBorderFraction, 3) < config.minimumTextureVariance) {
        result.rejectReason = "insufficient_texture";
        return result;
    }
    mark(&result.forwardStageProfile.textureUs);
    const int32_t block = std::max(1, config.coarseGreenBlockSize);
    const int32_t acceptedMaxGreen = std::max(0, config.maxShiftRawPixels);
    // Search one coarse cell beyond the accepted range. This makes an exact
    // configured boundary measurable while still exposing out-of-range peaks.
    const int32_t searchMaxGreen = acceptedMaxGreen + block;
    const int32_t maxCoarse = (searchMaxGreen + block - 1) / block;
    std::vector<Candidate> coarseCandidates(
            static_cast<size_t>(2 * maxCoarse + 1) * (2 * maxCoarse + 1));
    std::vector<AlignmentScoreRequest> coarseRequests;
    for (int dy = -maxCoarse; dy <= maxCoarse; ++dy) for (int dx = -maxCoarse; dx <= maxCoarse; ++dx)
        coarseRequests.push_back({double(dx), double(dy), false});
    if (!ScoreGpuBatch(coarseRef, coarseTarget, coarseRequests, config.coarseEvaluationStride, config, &coarseCandidates))
    ParallelFor(coarseCandidates.size(), config.maximumWorkerCount, [&](size_t index) {
        const int32_t side = 2 * maxCoarse + 1;
        const int32_t dy = static_cast<int32_t>(index / side) - maxCoarse;
        const int32_t dx = static_cast<int32_t>(index % side) - maxCoarse;
        coarseCandidates[index] = Correlate(coarseRef, coarseTarget, dx, dy,
                                             config.coarseEvaluationStride,
                                             config.roiBorderFraction);
    });
    Candidate coarseBest{};
    coarseBest.correlation = -2.0;
    for (const Candidate &candidate : coarseCandidates) {
        if (Better(candidate, coarseBest)) coarseBest = candidate;
    }
    mark(&result.forwardStageProfile.coarseUs);
    const int32_t centerX = coarseBest.dx * block;
    const int32_t centerY = coarseBest.dy * block;
    std::vector<std::pair<int32_t, int32_t>> fineCoordinates;
    const int32_t refinementRadius = block + 1;  // one-pixel guard for 3x3 peak fit.
    for (int32_t dy = std::max(-searchMaxGreen, centerY - refinementRadius);
         dy <= std::min(searchMaxGreen, centerY + refinementRadius); ++dy) {
        for (int32_t dx = std::max(-searchMaxGreen, centerX - refinementRadius);
             dx <= std::min(searchMaxGreen, centerX + refinementRadius); ++dx) {
            fineCoordinates.emplace_back(dx, dy);
        }
    }
    if (fineCoordinates.empty()) {
        result.rejectReason = "correlation_unavailable";
        return result;
    }
    const auto scoreFine = [&](const std::vector<std::pair<int32_t, int32_t>> &coordinates) {
        std::vector<Candidate> scored(coordinates.size());
        if (coordinates.empty()) return scored;
        std::vector<AlignmentScoreRequest> requests;
        requests.reserve(coordinates.size());
        for (const auto &xy : coordinates)
            requests.push_back({double(xy.first), double(xy.second), false});
        if (!ScoreGpuBatch(ref, target, requests, config.fineEvaluationStride,
                           config, &scored)) {
            ParallelFor(scored.size(), config.maximumWorkerCount, [&](size_t index) {
                scored[index] = Correlate(ref, target, coordinates[index].first,
                                           coordinates[index].second,
                                           config.fineEvaluationStride,
                                           config.roiBorderFraction);
            });
        }
        return scored;
    };
    std::vector<Candidate> fine;
    if (config.hierarchicalFineSearch && config.batchScorer && !config.scoreAudit &&
        fineCoordinates.size() > 64u) {
        const int32_t left = fineCoordinates.front().first;
        const int32_t top = fineCoordinates.front().second;
        std::vector<std::pair<int32_t, int32_t>> sparseCoordinates;
        std::vector<bool> selected(fineCoordinates.size(), false);
        for (size_t i = 0; i < fineCoordinates.size(); ++i) {
            const auto [x, y] = fineCoordinates[i];
            if (((x - left) & 1) == 0 && ((y - top) & 1) == 0) {
                selected[i] = true;
                sparseCoordinates.push_back(fineCoordinates[i]);
            }
        }
        auto sparse = scoreFine(sparseCoordinates);
        // Refine several distinct peaks so repeated structures still compete
        // for the ambiguity gate; preserve the original full-window bounds.
        std::vector<size_t> ranked(sparse.size());
        for (size_t i = 0; i < ranked.size(); ++i) ranked[i] = i;
        std::stable_sort(ranked.begin(), ranked.end(), [&](size_t a, size_t b) {
            return Better(sparse[a], sparse[b]);
        });
        const size_t peakCount = std::min<size_t>(8, ranked.size());
        for (size_t k = 0; k < peakCount; ++k) {
            const Candidate &peak = sparse[ranked[k]];
            for (size_t i = 0; i < fineCoordinates.size(); ++i) {
                const auto [x, y] = fineCoordinates[i];
                if (std::abs(x - peak.dx) <= 1 && std::abs(y - peak.dy) <= 1)
                    selected[i] = true;
            }
        }
        std::vector<std::pair<int32_t, int32_t>> extraCoordinates;
        for (size_t i = 0; i < fineCoordinates.size(); ++i) {
            if (!selected[i]) continue;
            const auto &xy = fineCoordinates[i];
            if (std::find(sparseCoordinates.begin(), sparseCoordinates.end(), xy) ==
                sparseCoordinates.end()) extraCoordinates.push_back(xy);
        }
        auto extras = scoreFine(extraCoordinates);
        fine = std::move(sparse);
        fine.insert(fine.end(), extras.begin(), extras.end());
        // A newly discovered winner can sit on the edge of the first
        // refinement. Complete its 3x3 neighborhood before fitting subpixels.
        const Candidate provisional = *std::max_element(fine.begin(), fine.end(),
                [](const Candidate &a, const Candidate &b) { return Better(b, a); });
        std::vector<std::pair<int32_t, int32_t>> neighborhood;
        for (const auto &xy : fineCoordinates) {
            if (std::abs(xy.first - provisional.dx) > 1 ||
                std::abs(xy.second - provisional.dy) > 1) continue;
            const bool seen = std::any_of(fine.begin(), fine.end(), [&](const Candidate &item) {
                return item.dx == xy.first && item.dy == xy.second;
            });
            if (!seen) neighborhood.push_back(xy);
        }
        auto neighbors = scoreFine(neighborhood);
        fine.insert(fine.end(), neighbors.begin(), neighbors.end());
    } else {
        fine = scoreFine(fineCoordinates);
    }
    const Candidate best = *std::max_element(fine.begin(), fine.end(),
            [](const Candidate &a, const Candidate &b) { return Better(b, a); });
    double second = -1.0;
    for (const Candidate &candidate : fine) {
        if (std::abs(candidate.dx - best.dx) <= 1 && std::abs(candidate.dy - best.dy) <= 1) continue;
        second = std::max(second, candidate.correlation);
    }
    mark(&result.forwardStageProfile.fineUs);
    result.dx = best.dx;
    result.dy = best.dy;
    result.dxRaw = best.dx;
    result.dyRaw = best.dy;
    result.bestCorrelation = std::clamp(best.correlation, -1.0, 1.0);
    result.secondBestCorrelation = std::clamp(second, -1.0, 1.0);
    result.peakGap = result.bestCorrelation - result.secondBestCorrelation;
    result.overlapRatio = std::clamp(best.overlap, 0.0, 1.0);
    const Candidate unaligned = Correlate(ref, target, 0, 0,
                                          config.fineEvaluationStride,
                                          config.roiBorderFraction);
    mark(&result.forwardStageProfile.integerResidualUs);
    result.residualBefore = 0.5 * (1.0 - std::clamp(unaligned.correlation, -1.0, 1.0));
    result.residualAfter = 0.5 * (1.0 - result.bestCorrelation);
    result.residualImprovement = result.residualBefore > 1.0e-12
            ? (result.residualBefore - result.residualAfter) / result.residualBefore : 0.0;
    if (best.correlation < config.minimumCorrelation) result.rejectReason = "low_correlation";
    else if (result.peakGap < config.minimumPeakGap) result.rejectReason = "ambiguous_peak";
    else if (best.overlap < config.minimumOverlap) result.rejectReason = "insufficient_overlap";
    else if (config.rejectSearchBoundary &&
             (std::abs(result.dx) > config.maxShiftRawPixels ||
              std::abs(result.dy) > config.maxShiftRawPixels)) {
        result.rejectReason = "search_boundary_peak";
    } else {
        if (config.enableSubpixelRefinement) {
            double deltaX = 0.0, deltaY = 0.0;
            if (!FitSubpixelPeak(fine, best, &deltaX, &deltaY,
                                 &result.subpixelRejectReason)) {
                result.rejectReason = "subpixel_fit_invalid";
                return result;
            }
            result.dxRaw += deltaX;
            result.dyRaw += deltaY;
            double refinedCorrelation = result.bestCorrelation;
            if (!RefineFractional(ref, target, best, config, &result.dxRaw,
                                  &result.dyRaw, &refinedCorrelation,
                                  &result.subpixelRejectReason)) {
                result.rejectReason = "subpixel_fit_invalid";
                return result;
            }
            mark(&result.forwardStageProfile.fractionalUs);
            const Candidate unalignedFractional = CorrelateFractional(
                    ref, target, 0.0, 0.0, config.fractionalEvaluationStride,
                    config.roiBorderFraction);
            mark(&result.forwardStageProfile.fractionalResidualUs);
            result.residualBefore = 0.5 * (1.0 - std::clamp(
                    unalignedFractional.correlation, -1.0, 1.0));
            result.residualAfter = 0.5 * (1.0 - std::clamp(refinedCorrelation, -1.0, 1.0));
            result.residualImprovement = result.residualBefore > 1.0e-12
                    ? (result.residualBefore - result.residualAfter) /
                      result.residualBefore : 0.0;
            result.subpixelValid = true;
        }
        result.valid = true;
        const double quality = std::clamp((best.correlation - config.minimumCorrelation) /
                                          (1.0 - config.minimumCorrelation), 0.0, 1.0);
        // Real Google bursts have broad but stable ZNCC peaks: P4.3 smoke data
        // places useful unique peaks around 0.005-0.010, while deterministic
        // periodic ambiguity remains exactly zero.
        const double uniqueness = std::clamp(result.peakGap / 0.01, 0.0, 1.0);
        result.confidence = quality * uniqueness * result.overlapRatio;
    }
    return result;
}

}  // namespace

BurstAlignmentConfig MakeProductionBurstAlignmentConfig() {
    BurstAlignmentConfig config{};
    // Whole-frame ZNCC still evaluates tens of thousands of samples per
    // candidate at 12 MP. Odd strides reduce CFA/periodic lattice aliasing.
    config.coarseEvaluationStride = 5;
    config.fineEvaluationStride = 5;
    config.fractionalEvaluationStride = 3;
    config.maximumWorkerCount = 12;
    return config;
}

BurstAlignmentResult EstimateBurstAlignment(
        const std::vector<BurstAlignmentRawFrameView> &frames,
        const BurstAlignmentConfig &config,
        const std::vector<size_t> *sourceFrameIndices,
        const std::vector<internal::AlignmentProxy> *preparedProxies) {
    BurstAlignmentResult result{};
    if (frames.empty()) {
        result.failureReason = "no_frames";
        return result;
    }
    std::vector<internal::AlignmentProxy> ownedProxies;
    const auto &planes = preparedProxies ? *preparedProxies : ownedProxies;
    if (preparedProxies && preparedProxies->size() != frames.size()) {
        result.failureReason = "prepared_proxy_count_mismatch";
        return result;
    }
    const auto proxyStart = std::chrono::steady_clock::now();
    ownedProxies.reserve(preparedProxies ? 0 : frames.size());
    for (size_t i = 0; i < frames.size(); ++i) {
        std::string reason;
        if (!internal::ValidateAlignmentFrame(frames[i], &reason)) {
            result.failureReason = "frame_" + std::to_string(i) + ":" + reason;
            return result;
        }
        if (frames[i].width != frames[0].width || frames[i].height != frames[0].height ||
            frames[i].cfaPattern != frames[0].cfaPattern) {
            result.failureReason = "frame_" + std::to_string(i) + ":inconsistent_geometry_or_cfa";
            return result;
        }
        if (preparedProxies) {
            const auto &proxy = (*preparedProxies)[i];
            if (proxy.width != frames[i].width || proxy.height != frames[i].height ||
                    proxy.values.size() != size_t(proxy.width) * proxy.height) {
                result.failureReason = "prepared_proxy_geometry_mismatch";
                return result;
            }
        } else ownedProxies.push_back(internal::BuildAlignmentGreenProxy(frames[i]));
    }
    result.proxyBuildMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - proxyStart).count();
    const auto pairStart = std::chrono::steady_clock::now();
    const int32_t coarseBlock = std::max(1, config.coarseGreenBlockSize);
    std::optional<Plane> ownedCoarseReference;
    if (config.preparedCoarseReference) {
        const auto &coarse = *config.preparedCoarseReference;
        if (coarse.width != planes[0].width / coarseBlock ||
                coarse.height != planes[0].height / coarseBlock ||
                coarse.values.size() != size_t(coarse.width) * coarse.height ||
                (planes[0].identity != 0 &&
                 coarse.sourceIdentity != planes[0].identity)) {
            result.failureReason = "prepared_coarse_proxy_geometry_mismatch";
            return result;
        }
    } else {
        ownedCoarseReference = internal::BuildAlignmentBlockAverageProxy(
                planes[0], coarseBlock);
    }
    const Plane &coarseReference = config.preparedCoarseReference
            ? *config.preparedCoarseReference : *ownedCoarseReference;
    result.shifts.resize(frames.size());
    result.shifts[0].valid = true;
    result.shifts[0].bestCorrelation = 1.0;
    result.shifts[0].secondBestCorrelation = 0.0;
    result.shifts[0].peakGap = 1.0;
    result.shifts[0].overlapRatio = 1.0;
    result.shifts[0].confidence = 1.0;
    result.shifts[0].subpixelValid = true;
    const size_t pairCount = planes.size() - 1u;
    const size_t workerCount = std::min<size_t>(
            {pairCount, 3u, std::max(1u, std::thread::hardware_concurrency()),
             static_cast<size_t>(std::max(1, config.maximumWorkerCount))});
    BurstAlignmentConfig pairConfig = config;
    if (workerCount > 1u) {
        pairConfig.maximumWorkerCount = std::max(
                1, config.maximumWorkerCount / static_cast<int32_t>(workerCount));
    }
    const auto estimateFrame = [&](size_t i) {
        const auto coarseStart = std::chrono::steady_clock::now();
        const Plane coarseTarget = internal::BuildAlignmentBlockAverageProxy(
                planes[i], coarseBlock);
        const auto coarsePrepUs = pairConfig.profileStages
                ? std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - coarseStart).count() : 0;
        result.shifts[i] = EstimatePair(planes[0], planes[i], coarseReference,
                                        coarseTarget, pairConfig);
        if (pairConfig.profileStages) {
            result.shifts[i].forwardStageProfile.blockUs = coarsePrepUs;
        }
        if (result.shifts[i].valid) {
            const BurstAlignmentShift reverse =
                    EstimatePair(planes[i], planes[0], coarseTarget,
                                 coarseReference, pairConfig);
            result.shifts[i].reverseStageProfile = reverse.forwardStageProfile;
            if (!reverse.valid) {
                result.shifts[i].valid = false;
                result.shifts[i].rejectReason = "forward_backward_inconsistent";
            } else {
                result.shifts[i].forwardBackwardErrorRaw = std::hypot(
                        result.shifts[i].dxRaw + reverse.dxRaw,
                        result.shifts[i].dyRaw + reverse.dyRaw);
                if (result.shifts[i].forwardBackwardErrorRaw >
                    config.maximumForwardBackwardErrorRaw) {
                    result.shifts[i].valid = false;
                    result.shifts[i].rejectReason = "forward_backward_inconsistent";
                } else {
                    const double fbScore = std::clamp(
                            1.0 - result.shifts[i].forwardBackwardErrorRaw /
                            config.maximumForwardBackwardErrorRaw, 0.0, 1.0);
                    result.shifts[i].confidence *= fbScore;
                }
            }
        }
    };
    if (workerCount <= 1u) {
        for (size_t i = 1; i < planes.size(); ++i) estimateFrame(i);
    } else {
        std::atomic<size_t> nextFrame{1u};
        std::vector<std::thread> workers;
        workers.reserve(workerCount);
        for (size_t worker = 0; worker < workerCount; ++worker) {
            workers.emplace_back([&] {
                for (size_t i = nextFrame.fetch_add(1u);
                     i < planes.size(); i = nextFrame.fetch_add(1u)) {
                    estimateFrame(i);
                }
            });
        }
        for (auto &worker : workers) worker.join();
    }
    if (sourceFrameIndices != nullptr && sourceFrameIndices->size() == frames.size()) {
        result.sourceFrameIndices = *sourceFrameIndices;
    } else {
        result.sourceFrameIndices.resize(frames.size());
        for (size_t i = 0; i < frames.size(); ++i) result.sourceFrameIndices[i] = i;
    }
    result.success = std::all_of(result.shifts.begin(), result.shifts.end(),
                                 [](const auto &shift) { return shift.valid; });
    result.pairSearchMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - pairStart).count();
    if (!result.success) result.failureReason = "one_or_more_frames_rejected";
    return result;
}

std::vector<uint32_t> BuildBurstAlignmentMotionFieldWords(
        const BurstAlignmentResult &alignment, size_t frameCount) {
    (void)alignment;
    (void)frameCount;
    return {};  // P4.1 is global translation only; local fields begin at P5.
}

std::string DescribeBurstAlignmentResult(const BurstAlignmentResult &alignment) {
    std::ostringstream out;
    out << "burstAlignmentVersion=p4.2_cfa_safe_subpixel_v1\n"
        << "burstAlignmentSuccess=" << (alignment.success ? 1 : 0) << "\n"
        << "burstAlignmentFailureReason=" << alignment.failureReason << "\n";
    out << std::fixed << std::setprecision(6);
    for (size_t i = 0; i < alignment.shifts.size(); ++i) {
        const auto &s = alignment.shifts[i];
        out << "burstAlignmentFrame" << i << "=" << (s.valid ? "valid" : "rejected")
            << ",sourceIndex="
            << (i < alignment.sourceFrameIndices.size()
                    ? static_cast<int64_t>(alignment.sourceFrameIndices[i])
                    : static_cast<int64_t>(i))
            << ",dx=" << s.dx << ",dy=" << s.dy
            << ",dxRaw=" << s.dxRaw << ",dyRaw=" << s.dyRaw
            << ",subpixelValid=" << (s.subpixelValid ? 1 : 0)
            << ",subpixelReason=" << s.subpixelRejectReason
            << ",confidence=" << s.confidence
            << ",correlation=" << s.bestCorrelation
            << ",second=" << s.secondBestCorrelation
            << ",peakGap=" << s.peakGap
            << ",overlap=" << s.overlapRatio
            << ",forwardBackwardError=" << s.forwardBackwardErrorRaw
            << ",residualBefore=" << s.residualBefore
            << ",residualAfter=" << s.residualAfter
            << ",residualImprovement=" << s.residualImprovement
            << ",reason=" << s.rejectReason << "\n";
        const auto stageLine = [&](const char *direction,
                                   const BurstAlignmentStageProfile &p) {
            out << "p4Stage" << direction << "Frame" << i
                << "=textureUs=" << p.textureUs
                << " blockUs=" << p.blockUs
                << " coarseUs=" << p.coarseUs
                << " fineUs=" << p.fineUs
                << " integerResidualUs=" << p.integerResidualUs
                << " fractionalUs=" << p.fractionalUs
                << " fractionalResidualUs=" << p.fractionalResidualUs << "\n";
        };
        if (s.forwardStageProfile.textureUs)
            stageLine("Forward", s.forwardStageProfile);
        if (s.reverseStageProfile.textureUs)
            stageLine("Reverse", s.reverseStageProfile);
    }
    return out.str();
}

}  // namespace raw_isp::pipeline
