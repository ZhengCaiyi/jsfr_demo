#include "jsfr_graph.h"
#include <webgpu/wgpu.h>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstring>
#include <mutex>
#include <stdexcept>

namespace raw_isp::jsfr {
namespace {
std::string String(WGPUStringView value) {
  return value.data ? std::string(value.data,value.length == WGPU_STRLEN ? std::strlen(value.data) : value.length) : "";
}
WGPUStringView View(const std::string& value) { return {value.data(),value.size()}; }
struct Reader {
  const std::vector<uint8_t>& bytes; size_t offset=0;
  const uint8_t* read(size_t size) {
    if(size>bytes.size()-offset)throw std::runtime_error("truncated_jsfr_graph");
    const auto* p=bytes.data()+offset;offset+=size;return p;
  }
  uint32_t u32() { uint32_t value;std::memcpy(&value,read(4),4);return value; }
};
}
struct Graph::Impl {
  bool profile=false;
  GraphTiming timing;
  WGPUQuerySet queries=nullptr;
  WGPUBuffer queryResolve=nullptr;
  WGPUInstance instance=nullptr;WGPUAdapter adapter=nullptr;WGPUDevice device=nullptr;WGPUQueue queue=nullptr;
  std::vector<WGPUBuffer> buffers;
  std::vector<uint32_t> sizes;
  std::vector<WGPUComputePipeline> pipelines;
  struct Stage {uint32_t pipeline;WGPUBindGroup bind;std::array<uint32_t,3> groups;};
  std::vector<Stage> stages;
  WGPUBuffer readback=nullptr;
  int native=0;uint64_t workspace=0;
  std::array<uint32_t,6> dynamic{};
  std::vector<uint8_t> parameters;
  std::mutex mutex;std::string error;
  ~Impl() {
    if(device)wgpuDevicePoll(device,true,nullptr);
    if(queries)wgpuQuerySetRelease(queries);
    if(queryResolve){wgpuBufferDestroy(queryResolve);wgpuBufferRelease(queryResolve);}
    for(auto& stage:stages)wgpuBindGroupRelease(stage.bind);
    for(auto pipeline:pipelines)wgpuComputePipelineRelease(pipeline);
    if(readback){wgpuBufferDestroy(readback);wgpuBufferRelease(readback);}
    for(auto buffer:buffers){wgpuBufferDestroy(buffer);wgpuBufferRelease(buffer);}
    if(queue)wgpuQueueRelease(queue);
    if(device)wgpuDeviceRelease(device);
    if(adapter)wgpuAdapterRelease(adapter);
    if(instance)wgpuInstanceRelease(instance);
  }
  void check() {std::lock_guard<std::mutex> lock(mutex);if(!error.empty())throw std::runtime_error(error);}
  void initialize() {
    WGPUInstanceExtras extras{};
    extras.chain.sType=static_cast<WGPUSType>(WGPUSType_InstanceExtras);
#if defined(__ANDROID__)
    extras.backends=WGPUInstanceBackend_Vulkan;
#else
    extras.backends=WGPUInstanceBackend_All;
#endif
    auto descriptor=WGPU_INSTANCE_DESCRIPTOR_INIT;descriptor.nextInChain=&extras.chain;
    instance=wgpuCreateInstance(&descriptor);
    if(!instance)throw std::runtime_error("jsfr_webgpu_instance_failed");
    auto options=WGPU_REQUEST_ADAPTER_OPTIONS_INIT;options.powerPreference=WGPUPowerPreference_HighPerformance;
    auto callback=WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
    callback.mode=WGPUCallbackMode_AllowSpontaneous;callback.userdata1=this;
    callback.callback=[](WGPURequestAdapterStatus status,WGPUAdapter value,WGPUStringView message,void* user,void*) {
      auto& self=*static_cast<Impl*>(user);self.adapter=value;
      if(status!=WGPURequestAdapterStatus_Success)self.error="jsfr_adapter: "+String(message);
    };
    wgpuInstanceRequestAdapter(instance,&options,callback);
    // wgpu-native's adapter/device requests complete synchronously. This is a
    // pinned native ABI, not the browser WebGPU callback implementation.
    if(!adapter){check();throw std::runtime_error("jsfr_adapter_unavailable");}
    auto deviceDescriptor=WGPU_DEVICE_DESCRIPTOR_INIT;
    const WGPUFeatureName timestampFeature=WGPUFeatureName_TimestampQuery;
    if(profile) {
      if(!wgpuAdapterHasFeature(adapter,timestampFeature))throw std::runtime_error("jsfr_timestamps_unavailable");
      deviceDescriptor.requiredFeatureCount=1;deviceDescriptor.requiredFeatures=&timestampFeature;
    }
    deviceDescriptor.uncapturedErrorCallbackInfo.userdata1=this;
    deviceDescriptor.uncapturedErrorCallbackInfo.callback=[](WGPUDevice const*,WGPUErrorType,WGPUStringView message,void* user,void*) {
      auto& self=*static_cast<Impl*>(user);std::lock_guard<std::mutex> lock(self.mutex);self.error="jsfr_gpu: "+String(message);
    };
    auto deviceCallback=WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
    deviceCallback.mode=WGPUCallbackMode_AllowSpontaneous;deviceCallback.userdata1=this;
    deviceCallback.callback=[](WGPURequestDeviceStatus status,WGPUDevice value,WGPUStringView message,void* user,void*) {
      auto& self=*static_cast<Impl*>(user);self.device=value;
      if(status!=WGPURequestDeviceStatus_Success)self.error="jsfr_device: "+String(message);
    };
    wgpuAdapterRequestDevice(adapter,&deviceDescriptor,deviceCallback);
    if(!device){check();throw std::runtime_error("jsfr_device_unavailable");}
    queue=wgpuDeviceGetQueue(device);check();
  }
};

Graph::Graph(const std::vector<uint8_t>& archive,bool profile):p_(std::make_unique<Impl>()) {
  auto& p=*p_;Reader reader{archive};
  p.profile=profile;
  if(std::memcmp(reader.read(8),"JSFRG001",8))throw std::runtime_error("invalid_jsfr_graph_magic");
  p.native=int(reader.u32());const auto nb=reader.u32(),np=reader.u32(),ns=reader.u32();
  if((p.native!=32 && p.native!=128 && p.native!=256)||nb>512||np>128||ns>256)throw std::runtime_error("invalid_jsfr_graph_schema");
  for(auto& value:p.dynamic){value=reader.u32();if(value>=nb)throw std::runtime_error("invalid_jsfr_dynamic_binding");}
  p.initialize();
  for(uint32_t i=0;i<nb;++i) {
    const auto size=reader.u32(),usage=reader.u32(),initialized=reader.u32();
    if(!size || size%4 || size>128u*1024*1024 || initialized>size || initialized%4)throw std::runtime_error("invalid_jsfr_buffer");
    auto descriptor=WGPU_BUFFER_DESCRIPTOR_INIT;descriptor.size=size;descriptor.usage=usage|WGPUBufferUsage_CopyDst;
    const auto* data=reader.read(initialized);
    auto buffer=wgpuDeviceCreateBuffer(p.device,&descriptor);p.check();
    if(!buffer)throw std::runtime_error("jsfr_buffer_allocation_failed");
    p.buffers.push_back(buffer);p.sizes.push_back(size);p.workspace+=size;
    if(initialized)wgpuQueueWriteBuffer(p.queue,buffer,0,data,initialized);
    if(i==p.dynamic[4])p.parameters.assign(data,data+initialized);
  }
  if(p.parameters.size()!=64)throw std::runtime_error("invalid_jsfr_parameters");
  for(uint32_t i=0;i<np;++i) {
    const auto size=reader.u32();if(size>131072)throw std::runtime_error("invalid_jsfr_shader_size");
    const auto* text=reader.read(size);const std::string code(reinterpret_cast<const char*>(text),size);
    auto source=WGPU_SHADER_SOURCE_WGSL_INIT;source.code=View(code);
    auto descriptor=WGPU_SHADER_MODULE_DESCRIPTOR_INIT;descriptor.nextInChain=&source.chain;
    auto module=wgpuDeviceCreateShaderModule(p.device,&descriptor);p.check();
    auto pipelineDescriptor=WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    pipelineDescriptor.compute.module=module;pipelineDescriptor.compute.entryPoint={"main",4};
    auto pipeline=wgpuDeviceCreateComputePipeline(p.device,&pipelineDescriptor);
    wgpuShaderModuleRelease(module);p.check();
    if(!pipeline)throw std::runtime_error("jsfr_pipeline_creation_failed");p.pipelines.push_back(pipeline);
  }
  for(uint32_t i=0;i<ns;++i) {
    const auto pipeline=reader.u32(),count=reader.u32();
    if(pipeline>=np||count>8)throw std::runtime_error("invalid_jsfr_stage");
    std::array<uint32_t,3> groups{};for(auto& g:groups){g=reader.u32();if(!g||g>65535)throw std::runtime_error("invalid_jsfr_dispatch");}
    std::vector<WGPUBindGroupEntry> entries(count,WGPU_BIND_GROUP_ENTRY_INIT);
    for(uint32_t j=0;j<count;++j){const auto b=reader.u32();if(b>=nb)throw std::runtime_error("invalid_jsfr_binding");
      entries[j].binding=j;entries[j].buffer=p.buffers[b];entries[j].size=p.sizes[b];}
    auto layout=wgpuComputePipelineGetBindGroupLayout(p.pipelines[pipeline],0);
    auto descriptor=WGPU_BIND_GROUP_DESCRIPTOR_INIT;descriptor.layout=layout;descriptor.entryCount=count;descriptor.entries=entries.data();
    auto bind=wgpuDeviceCreateBindGroup(p.device,&descriptor);wgpuBindGroupLayoutRelease(layout);p.check();
    p.stages.push_back({pipeline,bind,groups});
  }
  if(reader.offset!=archive.size())throw std::runtime_error("trailing_jsfr_graph_data");
  if(profile) {
    auto q=WGPU_QUERY_SET_DESCRIPTOR_INIT;q.type=WGPUQueryType_Timestamp;q.count=ns*2;
    p.queries=wgpuDeviceCreateQuerySet(p.device,&q);p.check();
    auto b=WGPU_BUFFER_DESCRIPTOR_INIT;b.size=ns*2*sizeof(uint64_t);
    b.usage=WGPUBufferUsage_QueryResolve|WGPUBufferUsage_CopySrc;
    p.queryResolve=wgpuDeviceCreateBuffer(p.device,&b);p.check();
  }
  auto descriptor=WGPU_BUFFER_DESCRIPTOR_INIT;descriptor.size=p.sizes[p.dynamic[5]]+(profile?ns*2*sizeof(uint64_t):0);
  descriptor.usage=WGPUBufferUsage_MapRead|WGPUBufferUsage_CopyDst;
  p.readback=wgpuDeviceCreateBuffer(p.device,&descriptor);p.check();
}
Graph::~Graph()=default;
const GraphTiming& Graph::timing()const{return p_->timing;}
int Graph::nativeSize()const{return p_->native;}
uint64_t Graph::workspaceBytes()const{return p_->workspace;}
std::string Graph::deviceName()const {
  auto info=WGPU_ADAPTER_INFO_INIT;wgpuAdapterGetInfo(p_->adapter,&info);
  auto result=String(info.device);wgpuAdapterInfoFreeMembers(info);return result;
}
std::vector<float> Graph::run(const std::vector<float>& raw,const std::vector<float>& flow,const std::array<uint32_t,4>& cfa) {
  auto& p=*p_;const auto area=size_t(p.native)*p.native;
  using Clock=std::chrono::steady_clock;
  auto mark=Clock::now();
  const auto elapsed=[&](){auto now=Clock::now();const double ms=std::chrono::duration<double,std::milli>(now-mark).count();mark=now;return ms;};
  p.timing={};
  if(raw.size()!=14*area||flow.size()!=28*area)throw std::runtime_error("jsfr_requires_fourteen_actual_raw_tiles");
  for(float v:raw)if(!std::isfinite(v))throw std::runtime_error("nonfinite_jsfr_raw");
  for(float v:flow)if(!std::isfinite(v))throw std::runtime_error("nonfinite_jsfr_flow");
  auto order=cfa;std::sort(order.begin(),order.end());if(order!=std::array<uint32_t,4>{0,1,1,2})throw std::runtime_error("invalid_jsfr_cfa");
  std::memcpy(p.parameters.data()+48,cfa.data(),16);
  std::array<float,56> shifts{};for(int k=0;k<14;++k){shifts[k*4+2]=float(p.native);shifts[k*4+3]=float(p.native);}
  p.timing.validateMs=elapsed();
  const auto upload=[&](int slot,const void* data,size_t size){if(size!=p.sizes[p.dynamic[slot]])throw std::runtime_error("jsfr_upload_size_mismatch");wgpuQueueWriteBuffer(p.queue,p.buffers[p.dynamic[slot]],0,data,size);};
  upload(0,raw.data(),raw.size()*4);upload(1,flow.data(),flow.size()*4);
  upload(2,shifts.data(),sizeof(shifts));upload(3,shifts.data(),sizeof(shifts));upload(4,p.parameters.data(),p.parameters.size());
  p.timing.uploadMs=elapsed();
  auto encoder=wgpuDeviceCreateCommandEncoder(p.device,nullptr);
  for(size_t i=0;i<p.stages.size();++i) {
    const auto& stage=p.stages[i];
    auto descriptor=WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    auto timestamps=WGPU_PASS_TIMESTAMP_WRITES_INIT;
    if(p.profile){timestamps.querySet=p.queries;timestamps.beginningOfPassWriteIndex=uint32_t(i*2);timestamps.endOfPassWriteIndex=uint32_t(i*2+1);descriptor.timestampWrites=&timestamps;}
    auto pass=wgpuCommandEncoderBeginComputePass(encoder,&descriptor);
    wgpuComputePassEncoderSetPipeline(pass,p.pipelines[stage.pipeline]);
    wgpuComputePassEncoderSetBindGroup(pass,0,stage.bind,0,nullptr);
    wgpuComputePassEncoderDispatchWorkgroups(pass,stage.groups[0],stage.groups[1],stage.groups[2]);
    wgpuComputePassEncoderEnd(pass);wgpuComputePassEncoderRelease(pass);
  }
  const auto bytes=p.sizes[p.dynamic[5]];
  wgpuCommandEncoderCopyBufferToBuffer(encoder,p.buffers[p.dynamic[5]],0,p.readback,0,bytes);
  const size_t queryBytes=p.profile?p.stages.size()*2*sizeof(uint64_t):0;
  if(p.profile){wgpuCommandEncoderResolveQuerySet(encoder,p.queries,0,uint32_t(p.stages.size()*2),p.queryResolve,0);wgpuCommandEncoderCopyBufferToBuffer(encoder,p.queryResolve,0,p.readback,bytes,queryBytes);}
  auto command=wgpuCommandEncoderFinish(encoder,nullptr);wgpuCommandEncoderRelease(encoder);
  wgpuQueueSubmit(p.queue,1,&command);wgpuCommandBufferRelease(command);p.check();
  p.timing.encodeMs=elapsed();
  struct MapResult{bool done=false;WGPUMapAsyncStatus status{};std::string message;} mapped;
  auto callback=WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;callback.mode=WGPUCallbackMode_AllowSpontaneous;callback.userdata1=&mapped;
  callback.callback=[](WGPUMapAsyncStatus status,WGPUStringView message,void* user,void*){auto& result=*static_cast<MapResult*>(user);result.status=status;result.message=String(message);result.done=true;};
  wgpuBufferMapAsync(p.readback,WGPUMapMode_Read,0,bytes+queryBytes,callback);wgpuDevicePoll(p.device,true,nullptr);p.check();
  p.timing.waitMs=elapsed();
  if(!mapped.done||mapped.status!=WGPUMapAsyncStatus_Success)throw std::runtime_error("jsfr_readback: "+mapped.message);
  std::vector<float> output(bytes/4);
  const auto* data=wgpuBufferGetConstMappedRange(p.readback,0,bytes+queryBytes);
  if(!data){wgpuBufferUnmap(p.readback);throw std::runtime_error("jsfr_readback_unavailable");}
  std::memcpy(output.data(),data,bytes);
  if(p.profile) {
    const auto* values=reinterpret_cast<const uint64_t*>(static_cast<const uint8_t*>(data)+bytes);
    const double period=wgpuQueueGetTimestampPeriod(p.queue);
    for(size_t i=0;i<p.stages.size();++i){p.timing.stageGpuMs.push_back(double(values[i*2+1]-values[i*2])*period/1e6);p.timing.stagePipelines.push_back(p.stages[i].pipeline);}
  }
  wgpuBufferUnmap(p.readback);
  for(float v:output)if(!std::isfinite(v))throw std::runtime_error("nonfinite_jsfr_output");
  p.timing.readbackMs=elapsed();
  return output;
}
}
