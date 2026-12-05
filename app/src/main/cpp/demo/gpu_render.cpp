#include "gpu_render.h"
#include <vulkan/vulkan.h>
#include <arm_neon.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
namespace sr_demo { namespace {
void check(VkResult r){if(r!=VK_SUCCESS)throw std::runtime_error("RAW GPU error "+std::to_string(r));}
struct alignas(16) Params {
 uint32_t w,h;float black,white;std::array<float,4> blacks;uint32_t cfa,flags;std::array<float,4> wb;float gain;uint32_t matrixAvailable;std::array<float,9> matrix;
 uint32_t lensWidth,lensHeight,pad;std::array<std::array<float,4>,32> gamma;
};static_assert(sizeof(Params)==624);
struct Buffer {
 VkDevice device;VkBuffer buffer{};VkDeviceMemory memory{};VkDeviceSize size;void* mapped=nullptr;
 Buffer(VkDevice d,VkPhysicalDevice physical,VkDeviceSize bytes,VkBufferUsageFlags usage):device(d),size(std::max<VkDeviceSize>(bytes,16)){try{
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};info.size=size;info.usage=usage;info.sharingMode=VK_SHARING_MODE_EXCLUSIVE;check(vkCreateBuffer(d,&info,nullptr,&buffer));
  VkMemoryRequirements req{};vkGetBufferMemoryRequirements(d,buffer,&req);VkPhysicalDeviceMemoryProperties props{};vkGetPhysicalDeviceMemoryProperties(physical,&props);
  uint32_t type=UINT32_MAX;const auto wanted=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  for(uint32_t i=0;i<props.memoryTypeCount;i++)if((req.memoryTypeBits&(1u<<i))&&(props.memoryTypes[i].propertyFlags&wanted)==wanted){type=i;if(props.memoryTypes[i].propertyFlags&VK_MEMORY_PROPERTY_HOST_CACHED_BIT)break;}
  if(type==UINT32_MAX)throw std::runtime_error("RAW GPU requires coherent host memory");VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=req.size;allocation.memoryTypeIndex=type;
  check(vkAllocateMemory(d,&allocation,nullptr,&memory));check(vkBindBufferMemory(d,buffer,memory,0));check(vkMapMemory(d,memory,0,size,0,&mapped));
 }catch(...){if(buffer)vkDestroyBuffer(device,buffer,nullptr);if(memory)vkFreeMemory(device,memory,nullptr);throw;}
 }
 ~Buffer(){if(mapped)vkUnmapMemory(device,memory);if(buffer)vkDestroyBuffer(device,buffer,nullptr);if(memory)vkFreeMemory(device,memory,nullptr);}
};
struct Frame {
 std::array<std::unique_ptr<Buffer>,8> buffers;int w=0,h=0;bool decoded=false;
};
struct Gpu {
 VkInstance instance{};VkPhysicalDevice physical{};VkDevice device{};VkQueue queue{};uint32_t family=0;VkDescriptorSetLayout layout{};VkPipelineLayout pipelineLayout{};VkPipeline decode{},finish{};VkCommandPool commands{};VkDescriptorPool descriptors{};VkDescriptorSet set{};
 std::unique_ptr<Frame> frame;
 Gpu()=default;
 void initialize(const raw_isp::AssetProvider& assets){
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.pApplicationName="SR Demo";app.apiVersion=VK_API_VERSION_1_1;VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};info.pApplicationInfo=&app;check(vkCreateInstance(&info,nullptr,&instance));
  uint32_t n=0;check(vkEnumeratePhysicalDevices(instance,&n,nullptr));std::vector<VkPhysicalDevice> devices(n);check(vkEnumeratePhysicalDevices(instance,&n,devices.data()));
  for(auto candidate:devices){uint32_t count=0;vkGetPhysicalDeviceQueueFamilyProperties(candidate,&count,nullptr);std::vector<VkQueueFamilyProperties> q(count);vkGetPhysicalDeviceQueueFamilyProperties(candidate,&count,q.data());for(uint32_t i=0;i<count;i++)if(q[i].queueFlags&VK_QUEUE_COMPUTE_BIT){physical=candidate;family=i;break;}if(physical)break;}
  if(!physical)throw std::runtime_error("No RAW GPU compute device");float priority=1;VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;check(vkCreateDevice(physical,&di,nullptr,&device));vkGetDeviceQueue(device,family,0,&queue);
  std::array<VkDescriptorSetLayoutBinding,8> bindings{};for(uint32_t i=0;i<8;i++)bindings[i]={i,i==2?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};li.bindingCount=8;li.pBindings=bindings.data();check(vkCreateDescriptorSetLayout(device,&li,nullptr,&layout));
  VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT,0,16};VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};pi.setLayoutCount=1;pi.pSetLayouts=&layout;pi.pushConstantRangeCount=1;pi.pPushConstantRanges=&push;check(vkCreatePipelineLayout(device,&pi,nullptr,&pipelineLayout));
  decode=pipeline(assets,"gpu/raw_joint.comp.spv");finish=pipeline(assets,"gpu/gcam_finish.comp.spv");
  VkCommandPoolCreateInfo ci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};ci.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;ci.queueFamilyIndex=family;check(vkCreateCommandPool(device,&ci,nullptr,&commands));
  VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,7},{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1}};VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pool.maxSets=1;pool.poolSizeCount=2;pool.pPoolSizes=sizes;check(vkCreateDescriptorPool(device,&pool,nullptr,&descriptors));VkDescriptorSetAllocateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};si.descriptorPool=descriptors;si.descriptorSetCount=1;si.pSetLayouts=&layout;check(vkAllocateDescriptorSets(device,&si,&set));
 }
 VkPipeline pipeline(const raw_isp::AssetProvider& assets,const char* name){auto code=raw_isp::ReadAssetBytes(&assets,name);std::vector<uint32_t> words((code.size()+3)/4);std::memcpy(words.data(),code.data(),code.size());VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};mi.codeSize=code.size();mi.pCode=words.data();VkShaderModule module{};check(vkCreateShaderModule(device,&mi,nullptr,&module));VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};ci.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};ci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;ci.stage.module=module;ci.stage.pName="main";ci.layout=pipelineLayout;VkPipeline result{};VkResult status=vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&ci,nullptr,&result);vkDestroyShaderModule(device,module,nullptr);check(status);return result;}
 ~Gpu(){if(device)vkDeviceWaitIdle(device);frame.reset();if(decode)vkDestroyPipeline(device,decode,nullptr);if(finish)vkDestroyPipeline(device,finish,nullptr);if(descriptors)vkDestroyDescriptorPool(device,descriptors,nullptr);if(commands)vkDestroyCommandPool(device,commands,nullptr);if(pipelineLayout)vkDestroyPipelineLayout(device,pipelineLayout,nullptr);if(layout)vkDestroyDescriptorSetLayout(device,layout,nullptr);if(device)vkDestroyDevice(device,nullptr);if(instance)vkDestroyInstance(instance,nullptr);}
 void buffer(int binding,size_t bytes){frame->buffers[binding]=std::make_unique<Buffer>(device,physical,bytes,binding==2?VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT:VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);}
 void bind(){std::array<VkDescriptorBufferInfo,8> infos{};std::array<VkWriteDescriptorSet,8> writes{};for(int i=0;i<8;i++){if(!frame->buffers[i])buffer(i,16);auto& b=*frame->buffers[i];infos[i]={b.buffer,0,b.size};writes[i]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};writes[i].dstSet=set;writes[i].dstBinding=i;writes[i].descriptorCount=1;writes[i].descriptorType=i==2?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;writes[i].pBufferInfo=&infos[i];}vkUpdateDescriptorSets(device,8,writes.data(),0,nullptr);}
 VkCommandBuffer begin(VkPipeline pipeline){check(vkResetCommandPool(device,commands,0));VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ai.commandPool=commands;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ai.commandBufferCount=1;VkCommandBuffer cmd{};check(vkAllocateCommandBuffers(device,&ai,&cmd));VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;check(vkBeginCommandBuffer(cmd,&bi));vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipelineLayout,0,1,&set,0,nullptr);return cmd;}
 static void barrier(VkCommandBuffer cmd,VkPipelineStageFlags stage=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT){VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;barrier.dstAccessMask=stage==VK_PIPELINE_STAGE_HOST_BIT?VK_ACCESS_HOST_READ_BIT:VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,stage,0,1,&barrier,0,nullptr,0,nullptr);}
 void submit(VkCommandBuffer cmd){barrier(cmd,VK_PIPELINE_STAGE_HOST_BIT);check(vkEndCommandBuffer(cmd));VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};si.commandBufferCount=1;si.pCommandBuffers=&cmd;VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence fence{};check(vkCreateFence(device,&fi,nullptr,&fence));check(vkQueueSubmit(queue,1,&si,fence));check(vkWaitForFences(device,1,&fence,VK_TRUE,UINT64_MAX));vkDestroyFence(device,fence,nullptr);vkFreeCommandBuffers(device,commands,1,&cmd);}
 Params parameters(int w,int h,const Calibration& c,const std::array<float,4>& black){Params p{};p.w=w;p.h=h;p.white=c.white;p.blacks=black;p.cfa=c.cfa;p.wb=c.wb;p.gain=1;p.matrixAvailable=1;p.matrix=c.matrix;p.lensWidth=c.lensWidth;p.lensHeight=c.lensHeight;p.gamma=raw_isp::pipeline::GoogleMgcStandardGammaSegments();return p;}
 void start(int w,int h,const Calibration& c,const std::array<float,4>& black){frame=std::make_unique<Frame>();frame->w=w;frame->h=h;buffer(2,sizeof(Params));auto p=parameters(w,h,c,black);std::memcpy(frame->buffers[2]->mapped,&p,sizeof(p));buffer(7,c.lens.size()*4);if(!c.lens.empty())std::memcpy(frame->buffers[7]->mapped,c.lens.data(),c.lens.size()*4);}
};
std::mutex mutex;std::unique_ptr<Gpu> context;
Gpu& gpu(const raw_isp::AssetProvider& assets){if(!context){auto candidate=std::make_unique<Gpu>();candidate->initialize(assets);context=std::move(candidate);}return *context;}
}
std::vector<float> DecodeRawGpu(const raw_isp::AssetProvider& assets,const std::vector<uint8_t>& raw,int w,int h,const Calibration& c,const std::array<float,4>& black){
 std::lock_guard<std::mutex> lock(mutex);auto& g=gpu(assets);g.start(w,h,c,black);const size_t count=size_t(w)*h;
 g.buffer(0,raw.size());std::memcpy(g.frame->buffers[0]->mapped,raw.data(),raw.size());g.buffer(1,count*8);const size_t scratch=size_t(w)*std::min(h,144)*8;g.buffer(3,scratch);g.buffer(4,scratch);g.bind();auto cmd=g.begin(g.decode);
 for(uint32_t core=0;core<uint32_t(h);core+=128){uint32_t start=core>8?core-8:0,rows=std::min(uint32_t(h),core+136)-start;for(uint32_t stage=0;stage<4;stage++){uint32_t push[]={stage,start,rows,core};vkCmdPushConstants(cmd,g.pipelineLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,16,push);vkCmdDispatch(cmd,(w+15)/16,(rows+15)/16,1);Gpu::barrier(cmd);}}
 g.submit(cmd);g.frame->decoded=true;std::vector<float> rgb(count*3);const auto* source=static_cast<const uint16_t*>(g.frame->buffers[1]->mapped);size_t i=0;
 for(;i+4<=count;i+=4){const auto values=vld4_u16(source+i*4);float32x4x3_t out{{vcvt_f32_f16(vreinterpret_f16_u16(values.val[0])),vcvt_f32_f16(vreinterpret_f16_u16(values.val[1])),vcvt_f32_f16(vreinterpret_f16_u16(values.val[2]))}};vst3q_f32(rgb.data()+i*3,out);}
 // All supported RAW dimensions are even, so the SIMD loop covers every pixel.
 if(i!=count)throw std::runtime_error("GPU RGB unpack geometry");return rgb;
}
std::vector<uint32_t> FinishGpu(const raw_isp::AssetProvider& assets,const std::vector<float>& rgb,int w,int h,const Calibration& c,const raw_isp::pipeline::GoogleMgcToneData& tone,bool cached){
 std::lock_guard<std::mutex> lock(mutex);auto& g=gpu(assets);const size_t count=size_t(w)*h;
 if(!cached||!g.frame||g.frame->w!=w||g.frame->h!=h||!g.frame->decoded){g.start(w,h,c,{});g.buffer(1,count*8);auto* output=static_cast<uint16_t*>(g.frame->buffers[1]->mapped);for(size_t i=0;i<count;i+=4){auto in=vld3q_f32(rgb.data()+i*3);uint16x4x4_t packed{{vreinterpret_u16_f16(vcvt_f16_f32(in.val[0])),vreinterpret_u16_f16(vcvt_f16_f32(in.val[1])),vreinterpret_u16_f16(vcvt_f16_f32(in.val[2])),vdup_n_u16(0)}};vst4_u16(output+i*4,packed);}static_cast<Params*>(g.frame->buffers[2]->mapped)->flags=1;}
 g.buffer(5,tone.shaderData.size()*4);std::memcpy(g.frame->buffers[5]->mapped,tone.shaderData.data(),tone.shaderData.size()*4);g.buffer(6,count*4);g.bind();auto cmd=g.begin(g.finish);vkCmdDispatch(cmd,(w+15)/16,(h+15)/16,1);g.submit(cmd);std::vector<uint32_t> result(count);std::memcpy(result.data(),g.frame->buffers[6]->mapped,count*4);g.frame.reset();return result;
}
}
