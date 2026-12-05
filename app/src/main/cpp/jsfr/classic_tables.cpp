#include "classic_graph.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace raw_isp::jsfr {
void ConfigureClassicTables(ClassicInput& in,const std::vector<uint8_t>& bytes,int iso,int white,int cfa,const std::array<float,4>& wb){
  if(bytes.size()<12||std::memcmp(bytes.data(),"JSFRC001",8)||cfa<0||cfa>3||iso<=0||white<=0||white>65535)
    throw std::runtime_error("classic_invalid_tables_or_calibration");
  const auto word=[&](size_t i){int32_t v;if((i+1)*4>bytes.size())throw std::runtime_error("classic_truncated_tables");std::memcpy(&v,bytes.data()+i*4,4);return v;};
  const int n=word(2);
  if(n<2||n>256||bytes.size()!=12+3*256*4+size_t(n)*354*4)throw std::runtime_error("classic_table_schema");
  const auto knot=[&](int i){return word(3+3*256+size_t(i)*354);};
  for(int i=1;i<n;++i)if(knot(i)<=knot(i-1))throw std::runtime_error("classic_table_knots");
  const int key=std::clamp(int(std::nearbyint(256.*std::log2(std::max(50,iso)/100.))),knot(0),knot(n-1));
  int hi=0;while(knot(hi)<key)++hi;const int lo=(knot(hi)==key)?hi:hi-1;
  const auto field=[&](int i){
    const int32_t a=word(3+3*256+size_t(lo)*354+1+i),b=word(3+3*256+size_t(hi)*354+1+i);
    if(lo==hi)return a;
    const int64_t span=knot(hi)-knot(lo),v=int64_t(a)*(knot(hi)-key)+int64_t(b)*(key-knot(lo))+span/2;
    return int32_t(v>=0?v/span:-((-v+span-1)/span));
  };
  in.table.assign(352+in.frames,0);
  for(int i=256;i<352;++i)in.table[i]=field(i+1);
  const int sigma=field(0),lut=sigma==150?1:sigma==200?2:0;
  in.lutLimit=0;
  for(int i=0;i<256;++i){in.table[i]=word(3+lut*256+i);if(in.table[i])in.lutLimit=float(i+1);}
  if(in.lutLimit<=0)throw std::runtime_error("classic_empty_gaussian");
  const std::array<std::array<int,4>,4> patterns{{{0,1,1,2},{1,0,2,1},{1,2,0,1},{2,1,1,0}}};
  const auto pattern=patterns[size_t(cfa)];int red=0,blue=0,green=0;bool haveGreen=false;
  float minimum=16383.f;std::array<float,3> blacks{};std::array<int,3> counts{};
  for(int p=0;p<4;++p){
    if(!std::isfinite(in.black[p])||in.black[p]<0||in.black[p]>=white)throw std::runtime_error("classic_invalid_levels");
    minimum=std::min(minimum,float(white)-in.black[p]);blacks[pattern[p]]+=in.black[p];++counts[pattern[p]];
    if(pattern[p]==0)red=p;else if(pattern[p]==2)blue=p;else if(!haveGreen){green=p;haveGreen=true;}
  }
  in.workWhite=std::floor(minimum);
  if(in.workWhite<=0)throw std::runtime_error("classic_invalid_work_range");
  int bits=0;for(int v=white;v;v>>=1)++bits;const float unit=std::ldexp(1.f,14-bits);
  for(float v:wb)if(!std::isfinite(v)||v<=0)throw std::runtime_error("classic_invalid_white_balance");
  const float greenWb=.5f*(wb[1]+wb[2]);const std::array<float,3> gains{wb[0]/greenWb,1.f,wb[3]/greenWb};
  for(int c=0;c<3;++c){
    const int pedestal=4*int(std::floor((blacks[c]/counts[c])*unit*.25f));
    const int gain=std::clamp(int(std::floor(256*gains[c]+.5f)),256,2047);
    const float scale=(std::min(16383.f,white*unit)-pedestal)/in.workWhite;
    in.table[320+c]=pedestal;in.table[323+c]=gain;in.table[326+c]=524288/gain;
    std::memcpy(&in.table[329+c],&scale,4);
  }
  in.table[304]=256*in.table[324]/in.table[323];in.table[305]=256*in.table[324]/in.table[325];
  for(int p=0;p<4;++p)in.outputGain[p]=(white-in.black[p])/in.workWhite;
  in.cfaInfo=uint32_t(red|(blue<<2)|(((green>>1)^(green&1))<<4));
  for(int f=0;f<in.frames;++f)in.table[352+f]=1;
}
}
