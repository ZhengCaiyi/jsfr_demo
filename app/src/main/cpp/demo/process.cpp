#include "process.h"
#include "pipeline/render_input.h"
#include "pipeline/google_mgc_tone.h"
#include "jsfr/jsfr_graph.h"
#include "jsfr/classic_graph.h"
#include "gpu_render.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace sr_demo {
namespace {
using raw_isp::ReadAssetBytes;
float LensGain(const Calibration& c,int channel,float u,float v){
 if(c.lens.empty())return 1;u=std::clamp(u,0.f,1.f)*(c.lensWidth-1);v=std::clamp(v,0.f,1.f)*(c.lensHeight-1);int x=int(u),y=int(v);float tx=u-x,ty=v-y;
 auto at=[&](int dx,int dy){return c.lens[(size_t(std::min(y+dy,c.lensHeight-1))*c.lensWidth+std::min(x+dx,c.lensWidth-1))*4+channel];};
 return (at(0,0)*(1-tx)+at(1,0)*tx)*(1-ty)+(at(0,1)*(1-tx)+at(1,1)*tx)*ty;
}


}
Result Process(const raw_isp::AssetProvider& assets,const std::vector<Frame>& frames,const Calibration& c,int mode,const std::function<void(int)>& progress) {
 const auto started=std::chrono::steady_clock::now();
 if(mode<0||mode>2)throw std::runtime_error("Invalid SR mode");
 if(c.width<256||c.height<256||(c.width&1)||(c.height&1)||size_t(c.width)*c.height>24000000||c.cfa<0||c.cfa>3||c.white<=0||c.white>65535||frames.empty()||frames.size()>14)throw std::runtime_error("Invalid capture geometry");
 if(!c.lens.empty()&&(c.lensWidth<2||c.lensHeight<2||c.lens.size()!=size_t(c.lensWidth)*c.lensHeight*4))throw std::runtime_error("Invalid lens shading map");
 for(float value:c.lens)if(!std::isfinite(value)||value<=0||value>32)throw std::runtime_error("Invalid lens gain");
 std::set<int64_t> ids;
 for(const auto& f:frames){if(f.raw.size()!=size_t(c.width)*c.height*2||f.timestamp<=0||!ids.insert(f.timestamp).second||f.iso<=0||f.exposure<=0)throw std::runtime_error("Invalid distinct RAW captures");for(float b:f.black)if(!std::isfinite(b)||b<0||b>=c.white)throw std::runtime_error("Invalid black levels");}
 Result out;out.width=c.width;out.height=c.height;std::vector<float> rgb;std::string report="renderer=gcam_mgc_hdrnet_original\nrawDecoder=reused_gpu_joint_green\nsrAlignment=reused_global_subpixel_translation\nsourceFrames="+std::to_string(frames.size())+"\n";
 for(size_t k=0;k<frames.size();k++)report+="sourceTimestamp"+std::to_string(k)+"="+std::to_string(frames[k].timestamp)+"\n";
 auto elapsed=[](auto start){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();};
 auto notify=[&](int value){if(progress)progress(value);};notify(1);
 if(mode){try {
  if(frames.size()!=size_t(mode==1?10:14))throw std::runtime_error("Wrong number of RAW frames");
  auto alignStart=std::chrono::steady_clock::now();auto shifts=AlignTranslations(frames,c);report+="srAlignmentMs="+std::to_string(elapsed(alignStart))+"\n";for(size_t k=0;k<shifts.size();k++)report+="srShift"+std::to_string(k)+"="+std::to_string(shifts[k].x)+","+std::to_string(shifts[k].y)+","+(shifts[k].valid?"accepted":"rejected")+"\n";notify(5);
  if(mode==1){
   raw_isp::jsfr::ClassicInput in;in.width=c.width;in.height=c.height;in.black=frames[0].black;
   raw_isp::jsfr::ConfigureClassicTables(in,ReadAssetBytes(&assets,"jsfr/classic_tables.bin"),frames[0].iso,c.white,c.cfa,c.wb);
   const int gx=c.width*2/64+2,gy=c.height*2/64+2;in.mesh.resize(size_t(10)*gx*gy*2);in.raw.resize(size_t(10)*c.width*c.height);int accepted=0;
   for(int k=0;k<10;k++){
    in.table[352+k]=shifts[k].valid?1:0;if(!shifts[k].valid)continue;accepted++;
    for(size_t q=0;q<size_t(gx)*gy;q++){const size_t at=(size_t(k)*gx*gy+q)*2;in.mesh[at]=2*shifts[k].x;in.mesh[at+1]=2*shifts[k].y;}
    const auto& f=frames[k];const float exposure=float(double(frames[0].exposure)*frames[0].iso/(double(f.exposure)*f.iso));
    for(size_t q=0;q<size_t(c.width)*c.height;q++){const int p=int(((q/c.width)&1)*2+(q% c.width&1));uint16_t v;std::memcpy(&v,f.raw.data()+q*2,2);in.raw[size_t(k)*c.width*c.height+q]=uint16_t(std::nearbyint(std::clamp((v-f.black[p])/(c.white-f.black[p])*exposure,0.f,1.f)*in.workWhite));}
   }
   if(accepted<6)throw std::runtime_error("At least six reliable translations required");
   auto wgsl=ReadAssetBytes(&assets,"jsfr/classic.wgsl");auto result=raw_isp::jsfr::RunClassicGraph(in,std::string(wgsl.begin(),wgsl.end()),[&](size_t a,size_t b){notify(5+int(80*a/b));});
   out.width=c.width*2;out.height=c.height*2;report+="srGpuMs="+std::to_string(result.inferenceMs)+"\nsrInitializeMs="+std::to_string(result.initializeMs)+"\n";auto decodeStart=std::chrono::steady_clock::now();rgb=DecodeRawGpu(assets,result.bayer,out.width,out.height,c,frames[0].black);report+="rawDecodeMs="+std::to_string(elapsed(decodeStart))+"\n";
   report+="srApplied=true\nsrMode=classic\nsrAcceptedFrames="+std::to_string(accepted)+"\n";
  }else{
   for(const auto& shift:shifts)if(!shift.valid||std::abs(shift.x)>16||std::abs(shift.y)>16)throw std::runtime_error("Fourteen reliable translations within sixteen RAW pixels required");
   raw_isp::jsfr::Graph graph(ReadAssetBytes(&assets,"jsfr/fast_k14_256.bin"));const int tile=graph.nativeSize(),halo=32,step=tile-2*halo,tw=tile*2;
   if(tile!=256)throw std::runtime_error("Unsupported graph tile");out.width=c.width*2;out.height=c.height*2;rgb.resize(size_t(out.width)*out.height*3);
   std::vector<float> raw(size_t(14)*tile*tile),flow(size_t(28)*tile*tile);size_t count=0,total=size_t((c.width+step-1)/step)*((c.height+step-1)/step);
   std::array<uint32_t,4> cfa{};for(int p=0;p<4;p++)cfa[p]=pattern[c.cfa][p];
   for(int y=0;y<c.height;y+=step)for(int x=0;x<c.width;x+=step){
    const int ox=std::clamp(x-halo,0,c.width-tile)&~1,oy=std::clamp(y-halo,0,c.height-tile)&~1;
    for(int k=0;k<14;k++)for(int yy=0;yy<tile;yy++)for(int xx=0;xx<tile;xx++){
     const auto& f=frames[k];const int phase=((oy+yy)&1)*2+((ox+xx)&1);uint16_t v;std::memcpy(&v,f.raw.data()+(size_t(oy+yy)*c.width+ox+xx)*2,2);const size_t q=(size_t(k)*tile+yy)*tile+xx;
     raw[q]=std::max(0.f,(v-f.black[phase])/(c.white-f.black[phase]));flow[q*2]=shifts[k].x;flow[q*2+1]=shifts[k].y;
    }
    const auto result=graph.run(raw,flow,cfa);const int cw=std::min(step,c.width-x)*2,ch=std::min(step,c.height-y)*2;
    for(int yy=0;yy<ch;yy++)for(int xx=0;xx<cw;xx++){const int dx=x*2+xx,dy=y*2+yy;const size_t from=size_t((y-oy)*2+yy)*tw+(x-ox)*2+xx,to=(size_t(dy)*out.width+dx)*3;
     for(int k=0;k<3;k++){const float u=(dx+.5f)/out.width,v=(dy+.5f)/out.height;float gain=k==1?.5f*(LensGain(c,1,u,v)+LensGain(c,2,u,v)):LensGain(c,k==0?0:3,u,v);rgb[to+k]=result[size_t(k)*tw*tw+from]*gain;}
    }
    notify(5+int(80*++count/total));
   }
   report+="srApplied=true\nsrMode=fast_k14\nsrAcceptedFrames=14\n";
  }
 }catch(const std::exception& e){rgb.clear();out.width=c.width;out.height=c.height;report+="srApplied=false\nsrReason="+std::string(e.what())+"\n";}}
 if(rgb.empty()){auto decodeStart=std::chrono::steady_clock::now();rgb=DecodeRawGpu(assets,frames[0].raw,c.width,c.height,c,frames[0].black);report+="rawDecodeMs="+std::to_string(elapsed(decodeStart))+"\n";if(!mode)report+="srApplied=false\nsrReason=off\n";}
 notify(88);
 raw_isp::graphics::RawRenderInput input;input.width=out.width;input.height=out.height;input.rowStride=out.width*2;input.cfaPattern=c.cfa;input.whiteLevel=c.white;
 input.whiteBalanceR=c.wb[0];input.whiteBalanceGEven=c.wb[1];input.whiteBalanceGOdd=c.wb[2];input.whiteBalanceB=c.wb[3];input.colorCorrectionMatrix=c.matrix;
 auto meter=input;meter.width=c.width;meter.height=c.height;meter.rowStride=c.width*2;meter.rawBytes=&frames[0].raw;
 for(int p=0;p<4;p++)meter.blackLevelPattern[p]=int(std::lround(frames[0].black[p]));
 meter.exposureTimeNs=frames[0].exposure;meter.sensitivityIso=frames[0].iso;meter.lensShadingMapAvailable=!c.lens.empty();meter.lensShadingMap=&c.lens;meter.lensShadingMapWidth=c.lensWidth;meter.lensShadingMapHeight=c.lensHeight;
 std::shared_ptr<const raw_isp::pipeline::GoogleMgcToneData> tone;std::string error;
 if(!raw_isp::pipeline::PrepareGoogleMgcTone(&assets,input,meter,rgb,&tone,&error))throw std::runtime_error(error);
 notify(94);
 auto finishStart=std::chrono::steady_clock::now();
 out.argb=FinishGpu(assets,rgb,out.width,out.height,c,*tone,mode!=2||report.find("srApplied=true") == std::string::npos);
 report+="gpuFinishMs="+std::to_string(elapsed(finishStart))+"\n";
 report+="output="+std::to_string(out.width)+"x"+std::to_string(out.height)+"\n"+tone->traceJson+"\ntotalMs="+std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count())+"\n";
 out.report=std::move(report);notify(100);return out;
}
}
