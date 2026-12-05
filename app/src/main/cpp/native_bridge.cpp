#include <jni.h>
#include <android/asset_manager_jni.h>
#include <android/bitmap.h>
#include "demo/process.h"
#include <cstring>
#include <stdexcept>
namespace {
template<class T>void copyArray(JNIEnv* env,jfloatArray values,T& out){
 if(!values||env->GetArrayLength(values)!=jsize(out.size()))throw std::runtime_error("Calibration shape mismatch");
 env->GetFloatArrayRegion(values,0,jsize(out.size()),out.data());
}
}
extern "C" JNIEXPORT jobject JNICALL Java_com_example_rawsoftwareisp_NativeBridge_render(
 JNIEnv* env,jclass,jobject manager,jobjectArray raws,jlongArray times,jlongArray exposures,jintArray isos,
 jint width,jint height,jint cfa,jint white,jfloatArray blacks,jfloatArray wb,jfloatArray matrix,
 jfloatArray lens,jint lensWidth,jint lensHeight,jint mode,jobject progress){
 try{
  const int n=env->GetArrayLength(raws);
  if(n<1||n>14||env->GetArrayLength(times)!=n||env->GetArrayLength(exposures)!=n||env->GetArrayLength(isos)!=n||env->GetArrayLength(blacks)!=4*n)throw std::runtime_error("RAW burst metadata shape mismatch");
  if(width<256||height<256||int64_t(width)*height>24000000)throw std::runtime_error("Unsupported sensor dimensions");
  sr_demo::Calibration c;c.width=width;c.height=height;c.cfa=cfa;c.white=white;c.lensWidth=lensWidth;c.lensHeight=lensHeight;
  copyArray(env,wb,c.wb);copyArray(env,matrix,c.matrix);
  if(lens){const int size=env->GetArrayLength(lens);if(size>262144)throw std::runtime_error("Lens map too large");c.lens.resize(size);env->GetFloatArrayRegion(lens,0,size,c.lens.data());}
  std::vector<jlong> ids(n),exp(n);std::vector<jint> iso(n);std::vector<float> black(size_t(n)*4);
  env->GetLongArrayRegion(times,0,n,ids.data());env->GetLongArrayRegion(exposures,0,n,exp.data());env->GetIntArrayRegion(isos,0,n,iso.data());env->GetFloatArrayRegion(blacks,0,n*4,black.data());
  std::vector<sr_demo::Frame> frames(n);
  for(int k=0;k<n;k++){
   jobject bytes=env->GetObjectArrayElement(raws,k);
   const auto* data=static_cast<const uint8_t*>(env->GetDirectBufferAddress(bytes));
   if(!data||env->GetDirectBufferCapacity(bytes)!=int64_t(width)*height*2)throw std::runtime_error("Packed direct RAW size mismatch");
   auto& f=frames[k];f.raw.assign(data,data+size_t(width)*height*2);env->DeleteLocalRef(bytes);
   f.timestamp=ids[k];f.exposure=exp[k];f.iso=iso[k];for(int p=0;p<4;p++)f.black[p]=black[k*4+p];
  }
  const auto provider=raw_isp::MakeAndroidAssetProvider(AAssetManager_fromJava(env,manager));
  jmethodID callback=nullptr;if(progress){jclass cls=env->GetObjectClass(progress);callback=env->GetMethodID(cls,"onProgress","(I)V");env->DeleteLocalRef(cls);}
  auto result=sr_demo::Process(provider,frames,c,mode,[&](int value){if(callback){env->CallVoidMethod(progress,callback,value);if(env->ExceptionCheck())throw std::runtime_error("Progress callback failed");}});
  jclass bitmapClass=env->FindClass("android/graphics/Bitmap"),configClass=env->FindClass("android/graphics/Bitmap$Config");
  jfieldID configField=env->GetStaticFieldID(configClass,"ARGB_8888","Landroid/graphics/Bitmap$Config;");
  jobject config=env->GetStaticObjectField(configClass,configField);
  jmethodID create=env->GetStaticMethodID(bitmapClass,"createBitmap","(IILandroid/graphics/Bitmap$Config;)Landroid/graphics/Bitmap;");
  jobject bitmap=env->CallStaticObjectMethod(bitmapClass,create,result.width,result.height,config);
  if(!bitmap||env->ExceptionCheck())return nullptr;
  AndroidBitmapInfo info{};void* pixels=nullptr;
  if(AndroidBitmap_getInfo(env,bitmap,&info)!=ANDROID_BITMAP_RESULT_SUCCESS||info.format!=ANDROID_BITMAP_FORMAT_RGBA_8888||AndroidBitmap_lockPixels(env,bitmap,&pixels)!=ANDROID_BITMAP_RESULT_SUCCESS)throw std::runtime_error("Bitmap allocation failed");
  for(int y=0;y<result.height;y++){
   auto* row=reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(pixels)+size_t(y)*info.stride);
   for(int x=0;x<result.width;x++){uint32_t p=result.argb[size_t(y)*result.width+x];row[x]=(p&0xff00ff00u)|((p&255u)<<16)|((p>>16)&255u);}
  }
  AndroidBitmap_unlockPixels(env,bitmap);
  jclass cls=env->FindClass("com/example/rawsoftwareisp/NativeBridge$Result");
  jmethodID constructor=env->GetMethodID(cls,"<init>","(Landroid/graphics/Bitmap;IILjava/lang/String;)V");
  auto text=env->NewStringUTF(result.report.c_str());auto out=env->NewObject(cls,constructor,bitmap,result.width,result.height,text);
  env->DeleteLocalRef(bitmap);env->DeleteLocalRef(config);env->DeleteLocalRef(configClass);env->DeleteLocalRef(bitmapClass);env->DeleteLocalRef(text);env->DeleteLocalRef(cls);return out;
 }catch(const std::exception& e){if(!env->ExceptionCheck()){auto cls=env->FindClass("java/lang/RuntimeException");env->ThrowNew(cls,e.what());}return nullptr;}
}
