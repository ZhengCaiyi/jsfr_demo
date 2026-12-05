#include "classic_graph.h"
#include <webgpu/wgpu.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <memory>
#include <stdexcept>

namespace raw_isp::jsfr {
namespace {
using Clock=std::chrono::steady_clock;
double Ms(Clock::time_point a){return std::chrono::duration<double,std::milli>(Clock::now()-a).count();}
std::string String(WGPUStringView v){return v.data?std::string(v.data,v.length==WGPU_STRLEN?std::strlen(v.data):v.length):"";}
struct Gpu {
  WGPUInstance instance=nullptr;WGPUAdapter adapter=nullptr;WGPUDevice device=nullptr;WGPUQueue queue=nullptr;
  WGPUBindGroupLayout layout=nullptr;WGPUPipelineLayout pipelineLayout=nullptr;WGPUBindGroup bind=nullptr;
  std::vector<WGPUBuffer> buffers;std::vector<WGPUComputePipeline> pipelines;
  uint64_t bytes=0;std::mutex mutex;std::string error;
  void clearFrame(){
    if(device)wgpuDevicePoll(device,true,nullptr);
    if(bind){wgpuBindGroupRelease(bind);bind=nullptr;}
    for(auto b:buffers){wgpuBufferDestroy(b);wgpuBufferRelease(b);}buffers.clear();bytes=0;
  }
  ~Gpu(){
    clearFrame();
    for(auto p:pipelines)wgpuComputePipelineRelease(p);
    if(pipelineLayout)wgpuPipelineLayoutRelease(pipelineLayout);
    if(layout)wgpuBindGroupLayoutRelease(layout);
    if(queue)wgpuQueueRelease(queue);if(device)wgpuDeviceRelease(device);
    if(adapter)wgpuAdapterRelease(adapter);if(instance)wgpuInstanceRelease(instance);
  }
  void check(){std::lock_guard<std::mutex> lock(mutex);if(!error.empty())throw std::runtime_error(error);}
  void initialize(){
    WGPUInstanceExtras extra{};extra.chain.sType=static_cast<WGPUSType>(WGPUSType_InstanceExtras);
#if defined(__ANDROID__)
    extra.backends=WGPUInstanceBackend_Vulkan;
#else
    extra.backends=WGPUInstanceBackend_All;
#endif
    auto id=WGPU_INSTANCE_DESCRIPTOR_INIT;id.nextInChain=&extra.chain;instance=wgpuCreateInstance(&id);
    if(!instance)throw std::runtime_error("classic_instance_failed");
    auto opts=WGPU_REQUEST_ADAPTER_OPTIONS_INIT;opts.powerPreference=WGPUPowerPreference_HighPerformance;
    auto ac=WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;ac.mode=WGPUCallbackMode_AllowSpontaneous;ac.userdata1=this;
    ac.callback=[](WGPURequestAdapterStatus s,WGPUAdapter a,WGPUStringView m,void* u,void*){
      auto& g=*static_cast<Gpu*>(u);g.adapter=a;if(s!=WGPURequestAdapterStatus_Success)g.error=String(m);};
    wgpuInstanceRequestAdapter(instance,&opts,ac);check();if(!adapter)throw std::runtime_error("classic_adapter_failed");
    auto limits=WGPU_LIMITS_INIT;wgpuAdapterGetLimits(adapter,&limits);
    if(limits.maxStorageBuffersPerShaderStage<11)throw std::runtime_error("classic_requires_11_storage_bindings");
    auto required=WGPU_LIMITS_INIT;required.maxStorageBuffersPerShaderStage=11;
    auto dd=WGPU_DEVICE_DESCRIPTOR_INIT;dd.requiredLimits=&required;
    dd.uncapturedErrorCallbackInfo.userdata1=this;
    dd.uncapturedErrorCallbackInfo.callback=[](WGPUDevice const*,WGPUErrorType,WGPUStringView m,void* u,void*){
      auto& g=*static_cast<Gpu*>(u);std::lock_guard<std::mutex> lock(g.mutex);g.error="classic_gpu: "+String(m);};
    auto dc=WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;dc.mode=WGPUCallbackMode_AllowSpontaneous;dc.userdata1=this;
    dc.callback=[](WGPURequestDeviceStatus s,WGPUDevice d,WGPUStringView m,void* u,void*){
      auto& g=*static_cast<Gpu*>(u);g.device=d;if(s!=WGPURequestDeviceStatus_Success)g.error=String(m);};
    wgpuAdapterRequestDevice(adapter,&dd,dc);check();if(!device)throw std::runtime_error("classic_device_failed");
    queue=wgpuDeviceGetQueue(device);
  }
  WGPUBuffer buffer(size_t size,WGPUBufferUsage usage){
    auto d=WGPU_BUFFER_DESCRIPTOR_INIT;d.size=(size+3)&~size_t(3);d.usage=usage;
    auto b=wgpuDeviceCreateBuffer(device,&d);check();if(!b)throw std::runtime_error("classic_buffer_failed");
    buffers.push_back(b);bytes+=d.size;return b;
  }
};
struct Uniform {
  uint32_t w,h,n,flags,gx,gy,first,rows,start,count;
  float limit;uint32_t cfa;
  std::array<float,4> span,black,gain;
};
static_assert(sizeof(Uniform)==96);
}

ClassicOutput RunClassicGraph(const ClassicInput& in,std::string shader,const std::function<void(size_t,size_t)>& progress){
  const auto started=Clock::now();
  if(in.width<32||in.height<32||(in.width&1)||(in.height&1)||in.frames!=10||
      uint64_t(in.width)*in.height>24'000'000)throw std::runtime_error("classic_invalid_geometry_or_frames");
  const int w=in.width,h=in.height,ow=2*w,oh=2*h,gx=ow/64+2,gy=oh/64+2;
  const size_t halfBytes=size_t(in.frames/2)*w*h*2;
  if(in.raw.size()!=size_t(in.frames)*w*h||in.mesh.size()!=size_t(in.frames)*gx*gy*2||in.table.size()!=size_t(352+in.frames))
    throw std::runtime_error("classic_input_size_mismatch");
  // A 12MP ten-frame RAW burst exceeds the 128MiB storage-binding limit.
  // Split it into two resident packed-u16 buffers, preserving every sample.
  if(halfBytes>128u*1024*1024)throw std::runtime_error("classic_raw_binding_limit");
  const std::string old="return f32(pick16(raw[i>>1u],i));";
  const auto pos=shader.find(old);if(pos==std::string::npos)throw std::runtime_error("classic_shader_version");
  shader.replace(pos,old.size(),"let split=p.h*p.w*(p.n/2u); if(i>=split){return f32(pick16(raw_second[(i-split)>>1u],i));} return f32(pick16(raw[i>>1u],i));");
  shader="@group(0) @binding(11) var<storage,read> raw_second:array<u32>;\n"+shader;
  // Reuse compiled kernels, but release frame-sized allocations after every
  // reconstruction so the subsequent 50MP ISP does not overlap their peak.
  static std::mutex cacheMutex;static std::unique_ptr<Gpu> cached;static std::string sourceKey;
  std::lock_guard<std::mutex> cacheLock(cacheMutex);
  bool healthy=true;if(cached){std::lock_guard<std::mutex> lock(cached->mutex);healthy=cached->error.empty();}
  if(!healthy||sourceKey!=shader){cached.reset();sourceKey=shader;}
  if(!cached){auto candidate=std::make_unique<Gpu>();candidate->initialize();cached=std::move(candidate);}
  Gpu& g=*cached;struct ReleaseFrame{Gpu& gpu;~ReleaseFrame(){gpu.clearFrame();}} release{g};ClassicOutput out;
  auto info=WGPU_ADAPTER_INFO_INIT;wgpuAdapterGetInfo(g.adapter,&info);out.device=String(info.device);wgpuAdapterInfoFreeMembers(info);
  constexpr int halo=24;
  const int stripe=std::min(576,(int((128u*1024*1024)/(size_t(ow)*16))-2*halo)/16*16);
  if(stripe<16)throw std::runtime_error("classic_stripe_binding_limit");out.stripeRows=stripe;
  const size_t scratchBytes=size_t(ow)*(stripe+2*halo)*16,resultBytes=size_t(ow)*stripe*4;
  std::array<WGPUBuffer,12> b{};
  b[0]=g.buffer(sizeof(Uniform),WGPUBufferUsage_Uniform|WGPUBufferUsage_CopyDst);
  b[1]=g.buffer(halfBytes,WGPUBufferUsage_Storage|WGPUBufferUsage_CopyDst);
  b[2]=g.buffer(in.mesh.size()*4,WGPUBufferUsage_Storage|WGPUBufferUsage_CopyDst);
  b[3]=g.buffer(4,WGPUBufferUsage_Storage);
  b[4]=g.buffer(in.table.size()*4,WGPUBufferUsage_Storage|WGPUBufferUsage_CopyDst);
  for(int i=5;i<=9;++i)b[i]=g.buffer(scratchBytes,WGPUBufferUsage_Storage);
  b[10]=g.buffer(resultBytes,WGPUBufferUsage_Storage|WGPUBufferUsage_CopySrc);
  b[11]=g.buffer(halfBytes,WGPUBufferUsage_Storage|WGPUBufferUsage_CopyDst);
  auto readback=g.buffer(resultBytes,WGPUBufferUsage_CopyDst|WGPUBufferUsage_MapRead);
  if(!g.layout){
  std::array<WGPUBindGroupLayoutEntry,12> entries;
  for(size_t i=0;i<entries.size();++i){entries[i]=WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;entries[i].binding=uint32_t(i);entries[i].visibility=WGPUShaderStage_Compute;
    entries[i].buffer.type=i==0?WGPUBufferBindingType_Uniform:(i<5||i==11?WGPUBufferBindingType_ReadOnlyStorage:WGPUBufferBindingType_Storage);}
  auto ld=WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;ld.entryCount=entries.size();ld.entries=entries.data();g.layout=wgpuDeviceCreateBindGroupLayout(g.device,&ld);g.check();
  auto pl=WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;pl.bindGroupLayoutCount=1;pl.bindGroupLayouts=&g.layout;g.pipelineLayout=wgpuDeviceCreatePipelineLayout(g.device,&pl);g.check();
  auto source=WGPU_SHADER_SOURCE_WGSL_INIT;source.code={shader.data(),shader.size()};
  auto sd=WGPU_SHADER_MODULE_DESCRIPTOR_INIT;sd.nextInChain=&source.chain;auto module=wgpuDeviceCreateShaderModule(g.device,&sd);g.check();
  const char* names[]={"pass1_project","pass2_recenter","pass_phase_input","pass4b_prelpf","pass4c_hpf1","pass_stage6_mix","pass_green_detail","pass_green_phase","pass5_finish"};
  for(const auto* name:names){auto pd=WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;pd.layout=g.pipelineLayout;pd.compute.module=module;pd.compute.entryPoint={name,std::strlen(name)};
    auto p=wgpuDeviceCreateComputePipeline(g.device,&pd);g.check();if(!p)throw std::runtime_error("classic_pipeline_failed");g.pipelines.push_back(p);}
  wgpuShaderModuleRelease(module);
  }
  std::array<WGPUBindGroupEntry,12> resources;
  for(size_t i=0;i<b.size();++i){resources[i]=WGPU_BIND_GROUP_ENTRY_INIT;resources[i].binding=uint32_t(i);resources[i].buffer=b[i];resources[i].size=wgpuBufferGetSize(b[i]);}
  auto bd=WGPU_BIND_GROUP_DESCRIPTOR_INIT;bd.layout=g.layout;bd.entryCount=resources.size();bd.entries=resources.data();g.bind=wgpuDeviceCreateBindGroup(g.device,&bd);g.check();
  out.initializeMs=Ms(started);
  auto phase=Clock::now();
  wgpuQueueWriteBuffer(g.queue,b[1],0,in.raw.data(),halfBytes);
  wgpuQueueWriteBuffer(g.queue,b[11],0,reinterpret_cast<const uint8_t*>(in.raw.data())+halfBytes,halfBytes);
  wgpuQueueWriteBuffer(g.queue,b[2],0,in.mesh.data(),in.mesh.size()*4);
  wgpuQueueWriteBuffer(g.queue,b[4],0,in.table.data(),in.table.size()*4);
  out.uploadMs=Ms(phase);phase=Clock::now();out.bayer.resize(size_t(ow)*oh*2);
  // Red-first processing uses an initial short band for vertically flipped CFA.
  std::vector<std::array<int,2>> bands;int y=0;
  if((in.cfaInfo&2u)&&oh%stripe){bands.push_back({0,oh%stripe});y=oh%stripe;}
  for(;y<oh;y+=stripe)bands.push_back({y,std::min(oh,y+stripe)});
  for(const auto& band:bands){
    const int start=band[0],end=band[1],lo=std::max(0,start-halo),hi=std::min(oh,end+halo),count=end-start;
    Uniform u{uint32_t(w),uint32_t(h),uint32_t(in.frames),0,uint32_t(gx),uint32_t(gy),uint32_t(lo),uint32_t(hi-lo),uint32_t(start),uint32_t(count),in.lutLimit,in.cfaInfo,
      {in.workWhite,in.workWhite,in.workWhite,0},in.black,in.outputGain};
    wgpuQueueWriteBuffer(g.queue,b[0],0,&u,sizeof(u));
    auto enc=wgpuDeviceCreateCommandEncoder(g.device,nullptr);
    for(size_t i=0;i<g.pipelines.size();++i){auto pass=wgpuCommandEncoderBeginComputePass(enc,nullptr);
      wgpuComputePassEncoderSetPipeline(pass,g.pipelines[i]);wgpuComputePassEncoderSetBindGroup(pass,0,g.bind,0,nullptr);
      wgpuComputePassEncoderDispatchWorkgroups(pass,uint32_t((ow+15)/16),uint32_t(((i+1==g.pipelines.size()?count:hi-lo)+7)/8),1);
      wgpuComputePassEncoderEnd(pass);wgpuComputePassEncoderRelease(pass);}
    const size_t bytes=size_t(ow)*count*4;
    wgpuCommandEncoderCopyBufferToBuffer(enc,b[10],0,readback,0,bytes);
    auto cmd=wgpuCommandEncoderFinish(enc,nullptr);wgpuCommandEncoderRelease(enc);wgpuQueueSubmit(g.queue,1,&cmd);wgpuCommandBufferRelease(cmd);g.check();
    struct Map{std::atomic<bool> done{false};WGPUMapAsyncStatus status{};} mapped;
    auto cb=WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;cb.mode=WGPUCallbackMode_AllowSpontaneous;cb.userdata1=&mapped;
    cb.callback=[](WGPUMapAsyncStatus s,WGPUStringView,void* v,void*){auto& m=*static_cast<Map*>(v);m.status=s;m.done.store(true,std::memory_order_release);};
    const auto wait=Clock::now();wgpuBufferMapAsync(readback,WGPUMapMode_Read,0,bytes,cb);wgpuDevicePoll(g.device,true,nullptr);out.waitMs+=Ms(wait);g.check();
    if(!mapped.done.load(std::memory_order_acquire)||mapped.status!=WGPUMapAsyncStatus_Success)throw std::runtime_error("classic_map_failed");
    const auto* pixels=static_cast<const uint32_t*>(wgpuBufferGetConstMappedRange(readback,0,bytes));
    if(!pixels)throw std::runtime_error("classic_readback_unavailable");
    size_t i=0;uint64_t holes=0;auto* dst=out.bayer.data()+size_t(start)*ow*2;const size_t n=size_t(ow)*count;
#if defined(__aarch64__)
    for(;i+8<=n;i+=8){const auto v=vld2q_u16(reinterpret_cast<const uint16_t*>(pixels+i));vst1q_u16(reinterpret_cast<uint16_t*>(dst)+i,v.val[0]);holes+=vaddlvq_u16(v.val[1]);}
#endif
    for(;i<n;++i){uint16_t v=uint16_t(pixels[i]);holes+=pixels[i]>>16u;std::memcpy(dst+i*2,&v,2);}out.holes+=holes;
    wgpuBufferUnmap(readback);++out.stripes;if(progress)progress(out.stripes,bands.size());
  }
  out.inferenceMs=Ms(phase);out.workspaceBytes=g.bytes;return out;
}
}
