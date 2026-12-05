// MGC HDRNet gain-table arithmetic ported from PhotonCamera's local implementation.
// No viewfinder matching or post-exposure adjustment is used in this strategy.
#include "pipeline/google_mgc_tone.h"
#include "pipeline/google_mgc_inference.h"
#include "common/sha256.h"
#include "pipeline/render_input.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <sstream>
#include <stdexcept>
namespace raw_isp::pipeline {
namespace {
constexpr float kHdrNetGainEpsilon = 1.0e-6f;
constexpr float kHdrNetLumaRed = 0.298828125f;
constexpr float kHdrNetLumaGreen = 0.5869140625f;
constexpr float kHdrNetLumaBlue = 0.1142578125f;
constexpr int kDehazeHistogramSize = 877;
constexpr int kHighlightHistogramSize = 5251;
constexpr float kDehazeSignalMax = 4095.0f;
constexpr int kDehazeQuantileSampleCount = 20;
constexpr int kHighlightQuantileSampleCount = 5;
constexpr float kDehazeQuantile = 0.001f;
constexpr float kDehazeQuantileLow = 0.1f;
constexpr float kDehazeQuantileHigh = 1.9f;
constexpr float kDehazeLevelLimit = 172.0f;
constexpr float kDehazePointLowScale = 0.6f;
constexpr float kDehazePointHighScale = 1.2f;
constexpr float kDehazeDamping = 0.98f;
constexpr float kHighlightQuantile = 0.993f;
constexpr float kHighlightTarget = 0.94f;
constexpr float kHighlightWindowMin = 0.01f;
constexpr float kHighlightWindowMax = 0.05f;
constexpr float kHighlightScaleMin = 0.78f;
constexpr float kHighlightScaleMax = 1.7f;
constexpr float kMinimumCurveInterval = 1.0e-6f;

struct AxisSample {
  int lower;
  int upper;
  float amount;
};

float Lerp(float first, float second, float amount) {
  return first + (second - first) * amount;
}

AxisSample MakeAxisSample(int output_index, int output_size, int source_size) {
  const float source_position =
      (static_cast<float>(output_index) + 0.5f) * source_size / output_size -
      0.5f;
  const float source_floor = std::floor(source_position);
  const int lower_unclamped = static_cast<int>(source_floor);
  return {
      std::clamp(lower_unclamped, 0, source_size - 1),
      std::clamp(lower_unclamped + 1, 0, source_size - 1),
      source_position - source_floor,
  };
}

AxisSample MakeNormalizedAxisSample(float coordinate, int source_size) {
  const float source_position =
      std::clamp(coordinate, 0.0f, 1.0f) * source_size - 0.5f;
  const float source_floor = std::floor(source_position);
  const int lower_unclamped = static_cast<int>(source_floor);
  return {
      std::clamp(lower_unclamped, 0, source_size - 1),
      std::clamp(lower_unclamped + 1, 0, source_size - 1),
      source_position - source_floor,
  };
}

struct RgbSample { float red,green,blue; };

RgbSample SampleModelRgb(const float* model_input, int input_width,
                         int input_channels, const AxisSample& sample_x,
                         const AxisSample& sample_y) {
  const auto channel_at = [&](int x, int y, int channel) {
    return model_input[
        (static_cast<size_t>(y) * input_width + x) * input_channels + channel];
  };
  const auto sample_channel = [&](int channel) {
    const float top =
        Lerp(channel_at(sample_x.lower, sample_y.lower, channel),
             channel_at(sample_x.upper, sample_y.lower, channel),
             sample_x.amount);
    const float bottom =
        Lerp(channel_at(sample_x.lower, sample_y.upper, channel),
             channel_at(sample_x.upper, sample_y.upper, channel),
             sample_x.amount);
    return Lerp(top, bottom, sample_y.amount);
  };
  return {sample_channel(0), sample_channel(1), sample_channel(2)};
}

float SampleCoefficient(const float* coefficients, int source_width,
                        int source_depth, int coefficient_count,
                        const AxisSample& sample_x,
                        const AxisSample& sample_y,
                        const AxisSample& sample_range, int component) {
  const auto value_at = [&](int x, int y, int depth) {
    const size_t index =
        ((static_cast<size_t>(y) * source_width + x) * source_depth + depth) *
            coefficient_count +
        component;
    return coefficients[index];
  };
  const auto spatial_value_at = [&](int depth) {
    const float top =
        Lerp(value_at(sample_x.lower, sample_y.lower, depth),
             value_at(sample_x.upper, sample_y.lower, depth),
             sample_x.amount);
    const float bottom =
        Lerp(value_at(sample_x.lower, sample_y.upper, depth),
             value_at(sample_x.upper, sample_y.upper, depth),
             sample_x.amount);
    return Lerp(top, bottom, sample_y.amount);
  };
  return Lerp(spatial_value_at(sample_range.lower),
              spatial_value_at(sample_range.upper), sample_range.amount);
}

float EvaluateGuide(float source_luma, const float* shifts,
                    const float* slopes, int guide_count) {
  float guide = 0.0f;
  for (int index = 0; index < guide_count; ++index) {
    guide += slopes[index] * std::max(source_luma - shifts[index], 0.0f);
  }
  return std::clamp(guide, 0.0f, 1.0f);
}







struct DehazeCurve {
  float haze_point_low = 0.0f;
  float haze_point_high = 0.0f;
  float highlight_scale = 1.0f;
  float quadratic_coefficient = 0.0f;
  float linear_slope = 1.0f;
  float shoulder_value = 0.0f;
  float detected_highlight_scale = 1.0f;
  int sampled_pixel_count = 1;
};

float RenderMaximumGain(float short_intensity, float render_max_gain,
                        float blend_threshold) {
  if (!(blend_threshold > 0.0f)) return render_max_gain;
  const float blend = std::clamp(
      short_intensity / blend_threshold, 0.0f, 1.0f);
  return Lerp(1.0f, render_max_gain, blend);
}

bool EvaluateHdrNetRgb(
    const float* coefficients, int source_grid_width, int source_grid_height,
    int source_grid_depth, int coefficient_count, const float* model_input, int input_width,
    int input_height, int input_channels, float source_u, float source_v, float hdr_ratio,
    float render_min_gain, float render_max_gain,
    float render_max_gain_blend_threshold, const float* guide_shifts,
    const float* guide_slopes, int guide_count, RgbSample* output) {
  if (output == nullptr) return false;
  const AxisSample input_x =
      MakeNormalizedAxisSample(source_u, input_width);
  const AxisSample input_y =
      MakeNormalizedAxisSample(source_v, input_height);
  const RgbSample short_rgb = SampleModelRgb(
      model_input, input_width, input_channels, input_x, input_y);
  const float short_intensity = std::clamp(
      short_rgb.red * kHdrNetLumaRed +
          short_rgb.green * kHdrNetLumaGreen +
          short_rgb.blue * kHdrNetLumaBlue,
      0.0f, 1.0f);
  const float guide = EvaluateGuide(
      short_intensity, guide_shifts, guide_slopes, guide_count);
  const AxisSample grid_x_sample =
      MakeNormalizedAxisSample(source_u, source_grid_width);
  const AxisSample grid_y_sample =
      MakeNormalizedAxisSample(source_v, source_grid_height);
  const AxisSample range_sample =
      MakeNormalizedAxisSample(guide, source_grid_depth);
  const float raw_scale = SampleCoefficient(
      coefficients, source_grid_width, source_grid_depth, coefficient_count,
      grid_x_sample, grid_y_sample, range_sample, 0);
  const float bias = SampleCoefficient(
      coefficients, source_grid_width, source_grid_depth, coefficient_count,
      grid_x_sample, grid_y_sample, range_sample, 1);
  const float scale = raw_scale * (hdr_ratio - 1.0f) + 1.0f;
  const float predicted_luma = scale * short_intensity + bias;
  if (!std::isfinite(predicted_luma)) return false;
  const float render_gain = std::clamp(
      predicted_luma / (short_intensity + kHdrNetGainEpsilon),
      render_min_gain,
      RenderMaximumGain(short_intensity, render_max_gain,
                        render_max_gain_blend_threshold));
  *output = {
      std::clamp(short_rgb.red * render_gain, 0.0f, 1.0f),
      std::clamp(short_rgb.green * render_gain, 0.0f, 1.0f),
      std::clamp(short_rgb.blue * render_gain, 0.0f, 1.0f),
  };
  return std::isfinite(output->red) && std::isfinite(output->green) &&
      std::isfinite(output->blue);
}

float HistogramQuantile(const std::vector<uint32_t>& cumulative,
                        float target) {
  if (cumulative.empty()) return 0.0f;
  const float bounded_target = std::clamp(
      target, 0.0f, static_cast<float>(cumulative.back()));
  const auto found = std::lower_bound(
      cumulative.begin(), cumulative.end(), bounded_target,
      [](uint32_t count, float requested) {
        return static_cast<float>(count) < requested;
      });
  const int index = found == cumulative.end()
                        ? static_cast<int>(cumulative.size()) - 1
                        : static_cast<int>(found - cumulative.begin());
  if (index == 0) return 0.0f;
  const float previous = static_cast<float>(cumulative[index - 1]);
  const float current = static_cast<float>(cumulative[index]);
  if (!(current > previous)) return static_cast<float>(index);
  const float fraction = std::clamp(
      (bounded_target - previous) / (current - previous), 0.0f, 1.0f);
  return static_cast<float>(index - 1) + fraction;
}

std::vector<uint32_t> CumulativeHistogram(
    const std::vector<uint32_t>& histogram) {
  std::vector<uint32_t> cumulative(histogram.size());
  uint32_t sum = 0;
  for (size_t index = 0; index < histogram.size(); ++index) {
    sum += histogram[index];
    cumulative[index] = sum;
  }
  return cumulative;
}

void AddDehazeHistogramSample(
    const RgbSample& rgb, std::vector<uint32_t>* haze_histogram,
    std::vector<uint32_t>* highlight_histogram, int* sample_count) {
  const int red = static_cast<int>(std::floor(
      std::clamp(rgb.red, 0.0f, 1.0f) * kDehazeSignalMax + 0.5f));
  const int green = static_cast<int>(std::floor(
      std::clamp(rgb.green, 0.0f, 1.0f) * kDehazeSignalMax + 0.5f));
  const int blue = static_cast<int>(std::floor(
      std::clamp(rgb.blue, 0.0f, 1.0f) * kDehazeSignalMax + 0.5f));
  const int minimum = std::min({red, green, blue});
  const int maximum = std::max({red, green, blue});
  const int haze_bin = std::clamp(
      red + green + blue, 0, kDehazeHistogramSize - 1);
  const int highlight_bin = std::clamp(
      maximum + (maximum - minimum) / 8,
      0, kHighlightHistogramSize - 1);
  ++(*haze_histogram)[static_cast<size_t>(haze_bin)];
  ++(*highlight_histogram)[static_cast<size_t>(highlight_bin)];
  ++(*sample_count);
}

DehazeCurve EstimateDehazeCurve(
    const std::vector<uint32_t>& haze_histogram,
    const std::vector<uint32_t>& highlight_histogram, int sample_count,
    float strength, float dynamic_highlight_strength) {
  DehazeCurve curve;
  curve.sampled_pixel_count = std::max(sample_count, 1);
  if (sample_count <= 0) return curve;
  const std::vector<uint32_t> cumulative_haze =
      CumulativeHistogram(haze_histogram);
  const std::vector<uint32_t> cumulative_highlight =
      CumulativeHistogram(highlight_histogram);

  const float distance_from_white = 1.0f - kHighlightQuantile;
  const float adaptive_window_mix =
      std::clamp(distance_from_white * 5.0f, 0.0f, 1.0f);
  const float maximum_half_window = kHighlightWindowMin +
      (kHighlightWindowMax - kHighlightWindowMin) * adaptive_window_mix;
  const float half_window = std::min(distance_from_white, maximum_half_window);
  float highlight_sum = 0.0f;
  for (int index = 0; index < kHighlightQuantileSampleCount; ++index) {
    const float position = static_cast<float>(index) /
        static_cast<float>(kHighlightQuantileSampleCount - 1);
    const float quantile_position =
        (kHighlightQuantile - half_window) + 2.0f * half_window * position;
    highlight_sum += HistogramQuantile(
        cumulative_highlight, quantile_position * sample_count) /
        kDehazeSignalMax;
  }
  const float mean_highlight =
      highlight_sum / kHighlightQuantileSampleCount;
  const float raw_highlight_scale = mean_highlight > 1.0e-6f
      ? kHighlightTarget / mean_highlight
      : kHighlightScaleMax;
  curve.detected_highlight_scale = std::clamp(
      raw_highlight_scale, kHighlightScaleMin, kHighlightScaleMax);
  curve.highlight_scale = 1.0f +
      (curve.detected_highlight_scale - 1.0f) * dynamic_highlight_strength;

  float haze_level_sum = 0.0f;
  for (int index = 0; index < kDehazeQuantileSampleCount; ++index) {
    const float position = static_cast<float>(index) /
        static_cast<float>(kDehazeQuantileSampleCount - 1);
    const float multiplier = kDehazeQuantileLow +
        (kDehazeQuantileHigh - kDehazeQuantileLow) * position;
    const float summed_rgb_bin = HistogramQuantile(
        cumulative_haze, kDehazeQuantile * multiplier * sample_count);
    haze_level_sum += std::min(summed_rgb_bin / 3.0f, kDehazeLevelLimit);
  }
  const float haze_level = haze_level_sum / kDehazeQuantileSampleCount;
  const float haze_base = curve.highlight_scale * haze_level *
      kDehazeDamping * strength;
  curve.haze_point_low = std::clamp(
      kDehazePointLowScale * haze_base / kDehazeSignalMax, 0.0f, 1.0f);
  curve.haze_point_high = std::clamp(
      kDehazePointHighScale * haze_base / kDehazeSignalMax,
      curve.haze_point_low, 1.0f);
  const float interval = curve.haze_point_high - curve.haze_point_low;
  if (interval > kMinimumCurveInterval) {
    curve.quadratic_coefficient = 1.0f /
        (interval * interval +
         2.0f * (1.0f - curve.haze_point_high) * interval);
    curve.shoulder_value =
        interval * interval * curve.quadratic_coefficient;
    curve.linear_slope = curve.haze_point_high < 1.0f
        ? (1.0f - curve.shoulder_value) /
              (1.0f - curve.haze_point_high)
        : 0.0f;
  }
  return curve;
}

float MappedDehazeLuminance(float input, const DehazeCurve& curve) {
  const float normalized = std::clamp(input, 0.0f, 1.0f);
  const float scaled = std::min(normalized * curve.highlight_scale, 1.0f);
  const float distance = std::max(scaled - curve.haze_point_low, 0.0f);
  const float mapped = scaled < curve.haze_point_high
      ? distance * distance * curve.quadratic_coefficient
      : curve.shoulder_value +
            (scaled - curve.haze_point_high) * curve.linear_slope;
  return std::clamp(mapped, 0.0f, 1.0f);
}

RgbSample ApplyDehaze(const RgbSample& rgb, const DehazeCurve& curve) {
  const float mean = (rgb.red + rgb.green + rgb.blue) / 3.0f;
  const float gain = MappedDehazeLuminance(mean, curve) /
      std::max(std::clamp(mean, 0.0f, 1.0f), 1.0e-6f);
  return {
      std::clamp(rgb.red * gain, 0.0f, 1.0f),
      std::clamp(rgb.green * gain, 0.0f, 1.0f),
      std::clamp(rgb.blue * gain, 0.0f, 1.0f),
  };
}

float HdrNetLuma(const RgbSample& rgb) {
  return rgb.red * kHdrNetLumaRed + rgb.green * kHdrNetLumaGreen + rgb.blue * kHdrNetLumaBlue;
}

float TableIntensity(const RgbSample& rgb, const float* weights) {
  return rgb.red * weights[0] + rgb.green * weights[1] + rgb.blue * weights[2] +
      std::min({rgb.red, rgb.green, rgb.blue}) * weights[3] +
      std::max({rgb.red, rgb.green, rgb.blue}) * weights[4];
}

RgbSample RgbForTableCoordinate(float coordinate, const RgbSample& cell_rgb,
                                float cell_coordinate, float weight_sum) {
  // A positive scalar table cannot reproduce a positive target from non-positive
  // source luma. Define black/signed-noise cells on the neutral axis instead.
  if (cell_coordinate <= kHdrNetGainEpsilon * weight_sum || HdrNetLuma(cell_rgb) <= kHdrNetGainEpsilon) {
    const float gray = coordinate / weight_sum;
    return {gray, gray, gray};
  }
  const float scale = coordinate / cell_coordinate;
  return {cell_rgb.red * scale, cell_rgb.green * scale, cell_rgb.blue * scale};
}

constexpr std::array<float,16> kGuideShifts{
 -0.016231587f,0.087645173f,0.046893604f,0.046908736f,0.164940223f,0.169144228f,0.164913952f,0.334212393f,
 0.360981315f,0.405426592f,0.502622545f,0.575052559f,0.885822535f,0.671997726f,0.769933939f,0.999969125f};
constexpr std::array<float,16> kGuideSlopes{
 2.254485607f,-0.186903119f,-0.379063636f,-0.270400405f,-0.319921762f,-0.316523373f,-0.369912237f,-0.101488806f,
 -0.077343300f,-0.076434754f,0.009167636f,-0.071477108f,-0.020303842f,0.119247116f,0.008830319f,0.051524382f};
constexpr std::array<float,5> kTableWeights{0.1495f,0.2935f,0.057f,0.125f,0.375f};
constexpr std::array<double,33> kStandardKnots{
 0,0.003959,0.018405,0.043836,0.073478,0.104864,0.13715,0.170288,0.204674,0.240396,0.277553,0.31608,
 0.355398,0.394413,0.432555,0.469181,0.505111,0.540626,0.575595,0.61008,0.644066,0.677381,0.710066,
 0.742155,0.773639,0.804525,0.834824,0.864424,0.893152,0.920521,0.947214,0.973732,1};
constexpr double kStandardGammaExponent = 0.45454543828964233;

std::array<double,4> StandardGammaSegment(int i) {
    const double y0=kStandardKnots[i],y1=kStandardKnots[i+1];
    double slope,quadratic,cubic;
    if(i==0) {const double next=(kStandardKnots[2]-y0)*.5;cubic=(y0+next-y1)*.5;quadratic=0;slope=next-3*cubic;}
    else if(i==31) {slope=(y1-kStandardKnots[i-1])*.5;cubic=(y0+slope-y1)*.5;quadratic=-3*cubic;}
    else {slope=(y1-kStandardKnots[i-1])*.5;const double next=(kStandardKnots[i+2]-y0)*.5;cubic=2*y0+slope+next-2*y1;quadratic=y1-slope-y0-cubic;}
    return {y0,slope,quadratic,cubic};
}

uint32_t ColorAt(uint32_t cfa,int x,int y) {
    constexpr std::array<std::array<uint32_t,4>,4> colors{{{{0,1,1,2}},{{1,0,2,1}},{{1,2,0,1}},{{2,1,1,0}}}};
    return colors.at(cfa).at((y&1)*2+(x&1));
}
float ReadSensor(const graphics::RawRenderInput& input,int x,int y) {
    const size_t index=static_cast<size_t>(y)*input.rowStride+static_cast<size_t>(x)*input.pixelStride;
    if(!input.rawBytes || index+1>=input.rawBytes->size())throw std::runtime_error("Google metering RAW bounds");
    uint16_t raw=static_cast<uint16_t>((*input.rawBytes)[index]|(uint16_t((*input.rawBytes)[index+1])<<8u));
    const int black=input.blackLevelPatternAvailable?input.blackLevelPattern[(y&1)*2+(x&1)]:input.blackLevel;
    return std::clamp(static_cast<float>(int(raw)-black)/std::max(1,input.whiteLevel-black),0.0f,1.0f);
}
float LscGain(const graphics::RawRenderInput& input,int channel,float u,float v) {
    // Camera2's map is the residual correction, including when hardware has
    // already applied partial LSC. Metering must use the same remaining gains.
    if(!input.lensShadingCorrectionEnabled)return 1;
    if(!input.lensShadingMapAvailable || !input.lensShadingMap)return 1;
    const int w=input.lensShadingMapWidth,h=input.lensShadingMapHeight;
    if(w<1||h<1||input.lensShadingMap->size()!=static_cast<size_t>(w)*h*4)throw std::runtime_error("Google LSC metadata mismatch");
    const float px=std::clamp(u,0.0f,1.0f)*(w-1),py=std::clamp(v,0.0f,1.0f)*(h-1);
    const int x=static_cast<int>(px),y=static_cast<int>(py),xx=std::min(x+1,w-1),yy=std::min(y+1,h-1);
    const auto value=[&](int a,int b){float f=(*input.lensShadingMap)[(b*w+a)*4+channel];if(!std::isfinite(f)||f<=0)throw std::runtime_error("invalid Google LSC gain");return f;};
    return Lerp(Lerp(value(x,y),value(xx,y),px-x),Lerp(value(x,yy),value(xx,yy),px-x),py-y);
}
std::array<float,3> MatrixRgb(const graphics::RawRenderInput& input,const std::array<float,3>& color,bool preClamp) {
    const std::array<float,3> wb{input.whiteBalanceR,.5f*(input.whiteBalanceGEven+input.whiteBalanceGOdd),input.whiteBalanceB};
    std::array<float,3> c=color,result{};
    for(size_t i=0;i<3;++i) {if(!std::isfinite(wb[i])||wb[i]<=0)throw std::runtime_error("Google WB invalid");c[i]*=wb[i];if(preClamp)c[i]=std::clamp(c[i],0.0f,1.0f);}
    for(size_t y=0;y<3;++y)for(size_t x=0;x<3;++x)result[y]+=(input.colorCorrectionMatrixAvailable?input.colorCorrectionMatrix[y*3+x]:(x==y?1.0f:0.0f))*c[x];
    return result;
}
std::vector<float> MeteringRgb(const graphics::RawRenderInput& input,float* safeUnderexposure) {

    if(input.width<128||input.height<128||input.cfaPattern>3)throw std::runtime_error("Google metering requires Bayer image >=128x128");
    std::vector<float> rgb(64u*64u*3u);
    *safeUnderexposure=std::numeric_limits<float>::max();
    for(int ty=0;ty<64;++ty)for(int tx=0;tx<64;++tx) {
        const int x0=tx*input.width/64,y0=ty*input.height/64,x1=(tx+1)*input.width/64,y1=(ty+1)*input.height/64;
        std::array<double,3> sums{};std::array<int,3> count{};
        for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x) {
            const auto c=ColorAt(input.cfaPattern,x,y);const float sensor=ReadSensor(input,x,y);
            sums[c]+=sensor;++count[c];
            if(sensor>=1.0f) {
                const int phase=c==0?0:c==2?3:((y&1)==0?1:2);
                const float wb=c==0?input.whiteBalanceR:c==2?input.whiteBalanceB:((y&1)==0?input.whiteBalanceGEven:input.whiteBalanceGOdd);
                *safeUnderexposure=std::min(*safeUnderexposure,std::max(1.0f,wb*LscGain(input,phase,float(x)/std::max(1,input.width-1),float(y)/std::max(1,input.height-1))));
            }
        }
        const float u=(tx+.5f)/64,v=(ty+.5f)/64;
        std::array<float,3> c{static_cast<float>(sums[0]/std::max(count[0],1))*LscGain(input,0,u,v),
            static_cast<float>(sums[1]/std::max(count[1],1))*.5f*(LscGain(input,1,u,v)+LscGain(input,2,u,v)),
            static_cast<float>(sums[2]/std::max(count[2],1))*LscGain(input,3,u,v)};
        c=MatrixRgb(input,c,true);
        for(int k=0;k<3;++k)rgb[(ty*64+tx)*3+k]=std::round(std::clamp(c[k],0.0f,1.0f)*32768.0f)/32768.0f;
    }
    for(float& x:rgb)x=std::min(x,32767.0f/32768.0f);
    return rgb;
}
std::vector<float> HdrInput(const graphics::RawRenderInput& input,const std::vector<float>& camera,float shortGain,float ratio,float* maximumIntensity) {
    if(camera.size()!=static_cast<size_t>(input.width)*input.height*3)throw std::runtime_error("Google HDRNet camera RGB shape mismatch");
    std::vector<float> output(192u*256u*4u);
    *maximumIntensity=0;
    for(int ty=0;ty<192;++ty)for(int tx=0;tx<256;++tx) {
        const int x0=tx*input.width/256,y0=ty*input.height/192;
        const int x1=std::min(input.width,std::max(x0+1,(tx+1)*input.width/256));
        const int y1=std::min(input.height,std::max(y0+1,(ty+1)*input.height/192));
        std::array<double,3> sum{};int count=0;
        for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x) {
            size_t i=(static_cast<size_t>(y)*input.width+x)*3;
            auto rgb=MatrixRgb(input,{camera[i]*shortGain,camera[i+1]*shortGain,camera[i+2]*shortGain},false);
            const RgbSample range{std::max(rgb[0],0.0f),std::max(rgb[1],0.0f),std::max(rgb[2],0.0f)};
            *maximumIntensity=std::max(*maximumIntensity,TableIntensity(range,kTableWeights.data()));
            for(int c=0;c<3;++c)sum[c]+=std::min(rgb[c],1.0f);
            ++count;
        }
        const size_t i=static_cast<size_t>(ty*256+tx)*4;
        for(int c=0;c<3;++c)output[i+c]=std::clamp(static_cast<float>(sum[c]/count),0.0f,1.0f);
        output[i+3]=std::min(12.0f,(output[i]*kHdrNetLumaRed+output[i+1]*kHdrNetLumaGreen+output[i+2]*kHdrNetLumaBlue)*ratio);
    }
    return output;
}
float RunAe(const AssetProvider* assets,const char* name,const std::vector<std::vector<float>>& inputs) {
    std::vector<float> output;std::string error;
    if(!google_mgc::Infer(assets,name,inputs,&output,&error)||output.size()!=1)throw std::runtime_error(std::string(name)+" inference: "+error);
    const float gain=static_cast<float>(std::exp(static_cast<double>(output[0]))-1e-6);
    if(!std::isfinite(gain)||gain<=0)throw std::runtime_error("invalid Google AE gain");
    return gain;
}
struct GoogleMgcMeteringTrace {
    float shortIdeal, longIdeal, portraitIdeal;
    double meteringMs, shortInferenceMs, longInferenceMs, portraitInferenceMs;
};

void MeasureGoogleMgcExposureImpl(const AssetProvider* assets,
        const graphics::RawRenderInput& originalMetering, GoogleMgcExposure& exposure,
        GoogleMgcMeteringTrace* trace) {
    auto stageStart=std::chrono::steady_clock::now();
    const auto stageMs=[&stageStart]() {
        const auto now=std::chrono::steady_clock::now();
        const double ms=std::chrono::duration<double,std::milli>(now-stageStart).count();
        stageStart=now;
        return ms;
    };
    if(originalMetering.exposureTimeNs<=0||originalMetering.sensitivityIso<=0)throw std::runtime_error("Google AE requires captured shutter and ISO");
    auto meter=originalMetering;
    float safe;const auto rgb=MeteringRgb(meter,&safe);
    double sum=0;for(size_t i=0;i<rgb.size();i+=3)sum+=std::log(std::max({rgb[i],rgb[i+1],rgb[i+2]})+10.0/32768.0);
    const double brightness=std::exp(sum/4096)-10.0/32768.0;
    const double exposureMs=double(meter.exposureTimeNs)/1e6,overallGain=double(meter.sensitivityIso)/100.0,currentTet=exposureMs*overallGain;
    if(brightness<=0)throw std::runtime_error("Google AE has no positive scene signal");
    const float logScene=static_cast<float>(std::log(brightness/((17.61/14.6)*currentTet/1000)+1e-4));
    std::vector<float> combined(4096*9),color(4096*4),semantic(4096*5);
    for(size_t i=0;i<4096;++i) {
        for(size_t c=0;c<3;++c)combined[i*9+c]=color[i*4+c]=std::log(std::max(rgb[i*3+c],0.0f)+1e-6f);
        combined[i*9+3]=color[i*4+3]=logScene;
        combined[i*9+7]=semantic[i*5+3]=.05f;
    }
    const double meteringMs=stageMs();
    const float shortIdeal=RunAe(assets,"short",{combined});
    const double shortInferenceMs=stageMs();
    const float longIdeal=RunAe(assets,"long",{semantic,color});
    const double longInferenceMs=stageMs();
    const float portraitIdeal=RunAe(assets,"portrait",{combined});
    const double portraitInferenceMs=stageMs();
    const double minTet=std::max(.04,currentTet/(double(safe)*1.1));
    const double maxTet=std::max(currentTet,std::min(currentTet*26.5,exposureMs*102));
    double shortTet=std::clamp(currentTet*std::min({shortIdeal,longIdeal,portraitIdeal}),minTet,maxTet);
    double longTet=std::clamp(currentTet*longIdeal,minTet,maxTet);
    if(longTet/shortTet>9.8) {const double reduction=std::sqrt(longTet/shortTet/9.8);shortTet*=reduction;longTet/=reduction;}
    const double portraitTet=std::clamp(currentTet*portraitIdeal*(longTet/(currentTet*longIdeal)),minTet,maxTet);
    const double safeFloor=std::max(currentTet*shortIdeal,minTet);
    shortTet=std::min(shortTet,std::max(safeFloor,longTet/24));
    shortTet=std::min({shortTet,longTet,portraitTet});
    exposure={static_cast<float>(shortTet/currentTet),static_cast<float>(longTet/shortTet),logScene};
    if (trace) {
        *trace={shortIdeal,longIdeal,portraitIdeal,meteringMs,shortInferenceMs,longInferenceMs,portraitInferenceMs};
    }
}
} // namespace
bool MeasureGoogleMgcExposure(const AssetProvider* assets, const graphics::RawRenderInput& metering,
        GoogleMgcExposure& exposure, std::string& error) {
    try {
        MeasureGoogleMgcExposureImpl(assets,metering,exposure,nullptr);
        return true;
    } catch(const std::exception& e) {
        error=e.what();
        return false;
    }
}

const std::array<std::array<float,4>,32>& GoogleMgcStandardGammaSegments() {
    static const auto segments = [] {
        std::array<std::array<float,4>,32> result{};
        for (size_t i=0;i<result.size();++i) {
            const auto segment=StandardGammaSegment(static_cast<int>(i));
            std::copy(segment.begin(),segment.end(),result[i].begin());
        }
        return result;
    }();
    return segments;
}

bool PrepareGoogleMgcTone(const AssetProvider* assets,const graphics::RawRenderInput& source,
    const graphics::RawRenderInput& originalMetering,const std::vector<float>& camera,
    std::shared_ptr<const GoogleMgcToneData>* result,std::string* error) {
    try {
        const auto start=std::chrono::steady_clock::now();
        auto stageStart=start;
        const auto stageMs=[&stageStart]() {
            const auto now=std::chrono::steady_clock::now();
            const double ms=std::chrono::duration<double,std::milli>(now-stageStart).count();
            stageStart=now;
            return ms;
        };
        if(!result||!error)return false;
        GoogleMgcExposure exposure;
        GoogleMgcMeteringTrace meteringTrace;
        MeasureGoogleMgcExposureImpl(assets,originalMetering,exposure,&meteringTrace);
        stageMs();
        auto data=std::make_shared<GoogleMgcToneData>();
        data->shortGain=exposure.shortGain;
        data->hdrRatio=exposure.hdrRatio;
        data->logSceneBrightness=exposure.logSceneBrightness;
        float maximumIntensity;const auto hdrInput=HdrInput(source,camera,data->shortGain,data->hdrRatio,&maximumIntensity);
        const double hdrInputMs=stageMs();
        std::vector<float> coefficients;std::string inferenceError;
        if(!google_mgc::Infer(assets,"hdrnet_original",{hdrInput},&coefficients,&inferenceError)||coefficients.size()!=3072)throw std::runtime_error("HDRNet inference: "+inferenceError);
        const double hdrNetInferenceMs=stageMs();
        std::vector<uint32_t> haze(kDehazeHistogramSize),highlight(kHighlightHistogramSize);int count=0;
        for(int y=0;y<192;++y)for(int x=0;x<256;++x) {
            RgbSample rendered;
            if(!EvaluateHdrNetRgb(coefficients.data(),16,12,8,2,hdrInput.data(),256,192,4,(x+.5f)/256,(y+.5f)/192,data->hdrRatio,.03f,30,0,kGuideShifts.data(),kGuideSlopes.data(),16,&rendered))throw std::runtime_error("Google HDRNet evaluation failed");
            AddDehazeHistogramSample(rendered,&haze,&highlight,&count);
        }
        const auto dehaze=EstimateDehazeCurve(haze,highlight,count,1,1);
        const double outputCurveMs=stageMs();
        const double required=std::max(257.0,std::ceil(double(maximumIntensity)*257)+1);
        const int n=static_cast<int>(std::min(required,4096.0));
        const float rangeScale=required<=4096?257.0f/n:(n-1.0f)/n/std::max(maximumIntensity,1e-6f);
        data->shaderData.resize(4u+64u*48u*n);
        data->shaderData[0]=float(n);data->shaderData[1]=data->shortGain*rangeScale;data->shaderData[2]=64;data->shaderData[3]=48;
        for(int y=0;y<48;++y)for(int x=0;x<64;++x) {
            const auto xs=MakeAxisSample(x,64,16),ys=MakeAxisSample(y,48,12);
            const auto cell=SampleModelRgb(hdrInput.data(),256,4,MakeAxisSample(x,64,256),MakeAxisSample(y,48,192));
            const float cellCoord=TableIntensity(cell,kTableWeights.data());
            for(int point=0;point<n;++point) {
                const float coordinate=float(point==0?1:point)/(n*rangeScale);
                const auto s=RgbForTableCoordinate(coordinate,cell,cellCoord,1);
                const float luma=HdrNetLuma(s),intensity=std::clamp(luma,0.0f,1.0f);
                const float guide=EvaluateGuide(intensity,kGuideShifts.data(),kGuideSlopes.data(),16);
                const auto rs=MakeNormalizedAxisSample(guide,8);
                const float scale=SampleCoefficient(coefficients.data(),16,8,2,xs,ys,rs,0)*(data->hdrRatio-1)+1;
                const float bias=SampleCoefficient(coefficients.data(),16,8,2,xs,ys,rs,1);
                const float gain=std::clamp((scale*intensity+bias)/(intensity+1e-6f),.03f,30.0f);
                const auto mapped=ApplyDehaze({std::clamp(s.red*gain,0.0f,1.0f),std::clamp(s.green*gain,0.0f,1.0f),std::clamp(s.blue*gain,0.0f,1.0f)},dehaze);
                const float mappedLuma=HdrNetLuma(mapped);
                const float target=mappedLuma;
                const float tableGain=std::clamp(target/std::max(luma/data->shortGain,1e-12f),1.0f/4096,4096.0f);
                if(!std::isfinite(tableGain))throw std::runtime_error("non-finite Google table gain");
                data->shaderData[4+(y*64+x)*n+point]=tableGain;
            }
        }
        std::ostringstream trace;
        trace<<"{\"strategy\":\"google_mgc_hdrnet_v1\",\"viewfinderMatching\":false,\"inputExposureEv\":0,\"postExposureEv\":0,\"referenceIso\":100,\"sensorSensitivity\":17.61,\"semanticInputs\":\"missing_face_portrait_skin_zero_saliency_0.05\",\"logSceneBrightness\":"<<exposure.logSceneBrightness
            <<",\"modelSelection\":\""<<"google_mgc_original"<<"\",\"idealGains\":["<<meteringTrace.shortIdeal<<","<<meteringTrace.longIdeal<<","<<meteringTrace.portraitIdeal<<"],\"finalShortGain\":"<<data->shortGain<<",\"hdrRatio\":"<<data->hdrRatio<<",\"tablePoints\":"<<n<<",\"tableMaximumIntensity\":"<<maximumIntensity
            <<",\"dehazeLow\":"<<dehaze.haze_point_low<<",\"dehazeHigh\":"<<dehaze.haze_point_high<<",\"highlightScale\":"<<dehaze.highlight_scale
            <<",\"stageMs\":{\"metering\":"<<meteringTrace.meteringMs<<",\"shortInference\":"<<meteringTrace.shortInferenceMs
            <<",\"longInference\":"<<meteringTrace.longInferenceMs<<",\"portraitInference\":"<<meteringTrace.portraitInferenceMs
            <<",\"hdrInput\":"<<hdrInputMs<<",\"hdrNetInference\":"<<hdrNetInferenceMs
            <<",\"dehazeAndOutputCurve\":"<<outputCurveMs<<",\"gainTable\":"<<stageMs()<<"}"
            <<",\"elapsedMs\":"<<std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count()<<"}";
        data->traceJson=trace.str();*result=std::move(data);return true;
    } catch(const std::exception& e) {if(error)*error=e.what();return false;}
}
} // namespace raw_isp::pipeline
