#include "pipeline/google_mgc_inference.h"
#include "common/sha256.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#ifdef __APPLE__
#include <Accelerate/Accelerate.h>
#endif

namespace raw_isp::pipeline::google_mgc {
namespace {
struct TensorSpec { std::vector<int> shape; int offset, count; };
struct NodeSpec { int code; std::vector<int> inputs; int output; std::array<int,8> options; };
struct ModelSpec { std::vector<TensorSpec> tensors; std::vector<NodeSpec> nodes; std::vector<int> inputs; int output; };
}
}
#include "pipeline/google_mgc_models_generated.h"
namespace raw_isp::pipeline::google_mgc {
namespace {
size_t Count(const std::vector<int>& shape) {
    size_t count=1; for(int n:shape) { if(n<=0) throw std::runtime_error("invalid model shape"); count*=static_cast<size_t>(n); } return count;
}
float Activated(float x,int activation) {
    if(activation==1) return std::max(x,0.0f);
    if(activation==3) return std::clamp(x,0.0f,6.0f);
    if(activation!=0) throw std::runtime_error("unsupported activation");
    return x;
}
void MatMul(const float* x,const float* w,float* y,int rows,int columns,int depth) {
#ifdef __APPLE__
    cblas_sgemm(CblasRowMajor,CblasNoTrans,CblasTrans,rows,columns,depth,1.0f,x,depth,w,depth,0.0f,y,columns);
#else
    for(int i=0;i<rows;++i) for(int j=0;j<columns;++j) {
        float v=0; for(int k=0;k<depth;++k) v+=x[i*depth+k]*w[j*depth+k]; y[i*columns+j]=v;
    }
#endif
}
void QuantizeHybrid(std::vector<float>* values,int mode) {
    if(!mode) return;
    const auto range=std::minmax_element(values->begin(),values->end());
    const float lo=std::min(*range.first,0.0f),hi=std::max(*range.second,0.0f);
    float scale; int zero=0;
    if(mode==2) {
        scale=(hi-lo)/255.0f;
        if(scale>0) zero=std::clamp(static_cast<int>(std::round(-128.0f-lo/scale)),-128,127);
    } else scale=std::max(-lo,hi)/127.0f;
    if(!(scale>0)) return;
    for(float& v:*values) v=(std::clamp(static_cast<int>(std::round(v/scale))+zero,-128,127)-zero)*scale;
}
std::vector<float> Execute(const ModelSpec& m,const std::vector<float>& weights,const std::vector<std::vector<float>>& inputs) {
    if(inputs.size()!=m.inputs.size()) throw std::runtime_error("model input count mismatch");
    std::vector<std::vector<float>> v(m.tensors.size());
    for(size_t i=0;i<v.size();++i) {
        const auto& t=m.tensors[i];
        if(t.offset>=0) {
            if(static_cast<size_t>(t.offset+t.count)>weights.size()) throw std::runtime_error("model weight bounds");
            v[i].assign(weights.begin()+t.offset,weights.begin()+t.offset+t.count);
        }
    }
    for(size_t i=0;i<inputs.size();++i) {
        if(inputs[i].size()!=Count(m.tensors[m.inputs[i]].shape)) throw std::runtime_error("model input shape mismatch");
        v[m.inputs[i]]=inputs[i];
    }
    for(const auto& n:m.nodes) {
        const auto& a=v.at(n.inputs[0]); const auto& ash=m.tensors[n.inputs[0]].shape;
        const auto& shape=m.tensors[n.output].shape; auto& out=v[n.output];
        out.resize(Count(shape));
        const auto& opt=n.options;
        if(n.code==3 || n.code==4) { // NHWC CONV_2D / DEPTHWISE_CONV_2D
            const auto& w=v[n.inputs[1]]; const auto& ws=m.tensors[n.inputs[1]].shape;
            const auto& bias=v[n.inputs[2]];
            const int ih=ash[1],iw=ash[2],ic=ash[3],oh=shape[1],ow=shape[2],oc=shape[3];
            const int kh=ws[1],kw=ws[2],sh=opt[1],sw=opt[2],dh=opt[3],dw=opt[4];
            const int ph=opt[0]==0 ? std::max(0,(oh-1)*sh+(kh-1)*dh+1-ih)/2 : 0;
            const int pw=opt[0]==0 ? std::max(0,(ow-1)*sw+(kw-1)*dw+1-iw)/2 : 0;
            if(n.code==3) {
                const int depth=kh*kw*ic;
                std::vector<float> patches(static_cast<size_t>(oh)*ow*depth);
                for(int y=0;y<oh;++y) for(int x=0;x<ow;++x) for(int ky=0;ky<kh;++ky) for(int kx=0;kx<kw;++kx) {
                    const int sy=y*sh+ky*dh-ph,sx=x*sw+kx*dw-pw;
                    float* dest=patches.data()+((y*ow+x)*kh*kw+ky*kw+kx)*ic;
                    if(sy>=0&&sx>=0&&sy<ih&&sx<iw) std::copy_n(a.data()+(sy*iw+sx)*ic,ic,dest);
                }
                MatMul(patches.data(),w.data(),out.data(),oh*ow,oc,depth);
                for(size_t i=0;i<out.size();++i) out[i]=Activated(out[i]+bias[i%oc],opt[5]);
            } else {
                if(opt[6]!=1 || oc!=ic) throw std::runtime_error("unsupported depth multiplier");
                for(int y=0;y<oh;++y) for(int x=0;x<ow;++x) for(int c=0;c<oc;++c) {
                    float sum=bias[c];
                    for(int ky=0;ky<kh;++ky) for(int kx=0;kx<kw;++kx) {
                        int sy=y*sh+ky*dh-ph,sx=x*sw+kx*dw-pw;
                        if(sy>=0&&sx>=0&&sy<ih&&sx<iw) sum+=a[(sy*iw+sx)*ic+c]*w[(ky*kw+kx)*oc+c];
                    }
                    out[(y*ow+x)*oc+c]=Activated(sum,opt[5]);
                }
            }
        } else if(n.code==9) { // FULLY_CONNECTED, including original hybrid input quantization
            auto x=a; QuantizeHybrid(&x,opt[0]);
            const auto& w=v[n.inputs[1]]; const auto& ws=m.tensors[n.inputs[1]].shape;
            const int columns=ws[0],depth=ws[1],rows=static_cast<int>(out.size())/columns;
            MatMul(x.data(),w.data(),out.data(),rows,columns,depth);
            for(size_t i=0;i<out.size();++i) out[i]=Activated(out[i]+(n.inputs[2]<0?0.0f:v[n.inputs[2]][i%columns]),opt[5]);
        } else if(n.code==14) { // LOGISTIC
            for(size_t i=0;i<a.size();++i) out[i]=1.0f/(1.0f+std::exp(-a[i]));
        } else if(n.code==18 || n.code==0) { // MUL / ADD, channel/scalar broadcast
            const auto& b=v[n.inputs[1]];
            if(a.size()!=out.size() || out.size()%b.size()) throw std::runtime_error("unsupported broadcast");
            for(size_t i=0;i<out.size();++i) out[i]=Activated(n.code==18?a[i]*b[i%b.size()]:a[i]+b[i%b.size()],opt[5]);
        } else if(n.code==2) { // CONCATENATION on final dimension
            if(opt[0]!=static_cast<int>(ash.size())-1) throw std::runtime_error("unsupported concat axis");
            size_t dest=0; const size_t rows=out.size()/shape.back();
            for(size_t row=0;row<rows;++row) for(int input:n.inputs) {
                const int channels=m.tensors[input].shape.back();
                std::copy_n(v[input].data()+row*channels,channels,out.data()+dest); dest+=channels;
            }
        } else if(n.code==22) out=a; // RESHAPE, no arithmetic
        else if(n.code==45 || n.code==100) { // STRIDED_SLICE / MIRROR_PAD
            const auto& p=v[n.inputs[1]];
            for(size_t index=0;index<out.size();++index) {
                size_t remainder=index,source=0,multiplier=1;
                for(int d=static_cast<int>(shape.size())-1;d>=0;--d) {
                    int coordinate=static_cast<int>(remainder%shape[d]); remainder/=shape[d];
                    if(n.code==45) {
                        int begin=(opt[0]&(1<<d))?0:static_cast<int>(p[d]);
                        if(begin<0) begin+=ash[d];
                        coordinate=begin+coordinate*static_cast<int>(v[n.inputs[3]][d]);
                    } else {
                        coordinate-=static_cast<int>(p[d*2]);
                        if(coordinate<0) coordinate=-coordinate-(opt[0]==1?1:0);
                        if(coordinate>=ash[d]) coordinate=2*ash[d]-coordinate-(opt[0]==1?1:2);
                    }
                    if(coordinate<0||coordinate>=ash[d]) throw std::runtime_error("slice/pad outside tensor");
                    source+=coordinate*multiplier; multiplier*=ash[d];
                }
                out[index]=a[source];
            }
        } else throw std::runtime_error("unsupported model operator");
        for(float x:out) if(!std::isfinite(x)) throw std::runtime_error("non-finite inference output");
    }
    return v[m.output];
}
}
bool Infer(const AssetProvider* assets,const std::string& model,const std::vector<std::vector<float>>& inputs,std::vector<float>* output,std::string* error) {
    try {
        if(!output||!error) return false;
        for(const auto& input:inputs) for(float value:input) if(!std::isfinite(value)) throw std::runtime_error("non-finite inference input");
        const auto bytes=ReadAssetBytes(assets,"google_mgc_original/weights.bin");
        if(bytes.size()!=kWeightCount*sizeof(float)) throw std::runtime_error("Google MGC weights missing or wrong size");
        if(raw_isp::Sha256(bytes)!="cd3449cc11894545af6022bc73d9a2b8be0af2c6f06bbc1bd0213317ffabd9f0")throw std::runtime_error("Original GCam weights identity mismatch");
        std::vector<float> weights(kWeightCount); std::memcpy(weights.data(),bytes.data(),bytes.size());
        const ModelSpec* spec=model=="short"?&kShortModel:model=="long"?&kLongModel:model=="portrait"?&kPortraitModel:(model=="hdrnet_original")?&kHdrnetModel:nullptr;
        if(!spec) throw std::runtime_error("unknown Google model");
        *output=Execute(*spec,weights,inputs);
        return true;
    } catch(const std::exception& e) { if(error)*error=e.what(); return false; }
}
}
