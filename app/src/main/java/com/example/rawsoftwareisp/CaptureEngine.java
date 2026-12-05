package com.example.rawsoftwareisp;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.ImageFormat;
import android.graphics.Rect;
import android.graphics.SurfaceTexture;
import android.hardware.camera2.*;
import android.hardware.camera2.params.*;
import android.media.Image;
import android.media.ImageReader;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Range;
import android.util.Size;
import android.view.Surface;
import java.io.*;
import java.nio.ByteBuffer;
import java.util.*;

/** Standard Camera2 preview and distinct RAW burst acquisition. */
final class CaptureEngine {
 interface Listener {void ready(CameraCharacteristics camera);void error(String message);}
 interface ShotListener {void captured(List<Frame> frames,int width,int height,int cfa,int white,float[] wb,float[] matrix,float[] lens,int lensWidth,int lensHeight,File dng);void error(String message);}
 static final class Lens {
  final String id,physicalId;final int facing;final float equivalent,logicalRatio;
  Lens(String id,String physicalId,int facing,float equivalent,float logicalRatio){this.id=id;this.physicalId=physicalId;this.facing=facing;this.equivalent=equivalent;this.logicalRatio=logicalRatio;}
  String sensorId(){return physicalId.isEmpty()?id:physicalId;}
 }
 static final class Frame {
  final ByteBuffer raw;final long timestamp,exposure;final int iso;final float[] black;
  Frame(ByteBuffer raw,long timestamp,long exposure,int iso,float[] black){this.raw=raw;this.timestamp=timestamp;this.exposure=exposure;this.iso=iso;this.black=black;}
 }
 private final Context context;private final CameraManager manager;private final HandlerThread thread;private final Handler handler;
 private CameraDevice device;private CameraCaptureSession session;private ImageReader reader;private Surface previewSurface;
 private CameraCharacteristics camera,logicalCamera;private Lens selectedLens;private CaptureRequest.Builder preview;private CaptureResult latest;
 private final LinkedHashMap<Long,CaptureResult> results=new LinkedHashMap<>();
 private final HashMap<Long,Image> waiting=new HashMap<>();
 private final ArrayList<Frame> frames=new ArrayList<>();private ShotListener shot;private int wanted,width,height,generation;
 private boolean saveRaw;private File outputDirectory,savedDng;private float zoom=1,ev;private int kelvin;
 private Listener listener;
 CaptureEngine(Context context){this.context=context;manager=(CameraManager)context.getSystemService(Context.CAMERA_SERVICE);thread=new HandlerThread("sr-demo-camera");thread.start();handler=new Handler(thread.getLooper());}
 private static float equivalent(CameraCharacteristics c){
  float[] f=c.get(CameraCharacteristics.LENS_INFO_AVAILABLE_FOCAL_LENGTHS);android.util.SizeF sensor=c.get(CameraCharacteristics.SENSOR_INFO_PHYSICAL_SIZE);
  return f!=null&&f.length>0&&sensor!=null?f[0]*43.2666f/(float)Math.hypot(sensor.getWidth(),sensor.getHeight()):24;
 }
 private static boolean rawCamera(CameraCharacteristics c,int facing){
  Integer direction=c.get(CameraCharacteristics.LENS_FACING);int[] caps=c.get(CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES);StreamConfigurationMap map=c.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
  return direction!=null&&direction==facing&&caps!=null&&Arrays.stream(caps).anyMatch(v->v==CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES_RAW)&&map!=null&&map.getOutputSizes(ImageFormat.RAW_SENSOR)!=null;
 }
 List<Lens> lenses(int facing)throws CameraAccessException {
  ArrayList<Lens> out=new ArrayList<>();Set<String> publicIds=new HashSet<>(Arrays.asList(manager.getCameraIdList())),seen=new HashSet<>();
  for(String id:new TreeSet<>(publicIds)){
   CameraCharacteristics logical=manager.getCameraCharacteristics(id);if(!rawCamera(logical,facing))continue;boolean physicalFound=false;
   if(Build.VERSION.SDK_INT>=29)for(String physical:new TreeSet<>(logical.getPhysicalCameraIds()))try{
    CameraCharacteristics sensor=manager.getCameraCharacteristics(physical);if(!rawCamera(sensor,facing))continue;physicalFound=true;
    if(seen.add(physical)){boolean standalone=publicIds.contains(physical);out.add(new Lens(standalone?physical:id,standalone?"":physical,facing,equivalent(sensor),standalone?1:equivalent(sensor)/equivalent(logical)));}
   }catch(CameraAccessException|IllegalArgumentException ignored){}
   if(!physicalFound&&seen.add(id))out.add(new Lens(id,"",facing,equivalent(logical),1));
  }
  out.sort(Comparator.comparingDouble(v->v.equivalent));return out;
 }
 void open(Lens lens,SurfaceTexture texture,Listener listener){this.listener=listener;handler.post(()->{selectedLens=lens;openOnThread(lens.id,texture);});}
 private void openOnThread(String id,SurfaceTexture texture){
  closeOnThread();final int ticket=++generation;
  try{
   logicalCamera=manager.getCameraCharacteristics(id);camera=manager.getCameraCharacteristics(selectedLens.sensorId());StreamConfigurationMap map=camera.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
   Size raw=Arrays.stream(map.getOutputSizes(ImageFormat.RAW_SENSOR)).filter(v->(long)v.getWidth()*v.getHeight()<=24_000_000&&v.getWidth()>=256&&v.getHeight()>=256).max(Comparator.comparingLong(v->(long)v.getWidth()*v.getHeight())).orElseThrow(()->new IOException("没有支持的 RAW 尺寸"));
   width=raw.getWidth();height=raw.getHeight();
   Size display=Arrays.stream(map.getOutputSizes(SurfaceTexture.class)).filter(v->v.getWidth()<=1920&&v.getHeight()<=1440).min(Comparator.comparingDouble(v->Math.abs((double)v.getWidth()/v.getHeight()-(double)width/height)*10000+Math.abs(v.getWidth()-1280))).orElse(new Size(1280,960));
   texture.setDefaultBufferSize(display.getWidth(),display.getHeight());previewSurface=new Surface(texture);
   reader=ImageReader.newInstance(width,height,ImageFormat.RAW_SENSOR,4);reader.setOnImageAvailableListener(this::onImage,handler);
   if(context.checkSelfPermission(Manifest.permission.CAMERA)!=PackageManager.PERMISSION_GRANTED)throw new IOException("需要相机权限");
   manager.openCamera(id,new CameraDevice.StateCallback(){
    @Override public void onOpened(CameraDevice value){if(ticket!=generation){value.close();return;}device=value;configure(ticket);}
    @Override public void onDisconnected(CameraDevice value){value.close();if(ticket==generation)fail("相机已断开");}
    @Override public void onError(CameraDevice value,int code){value.close();if(ticket==generation)fail("相机错误 "+code);}
   },handler);
  }catch(Exception error){fail(error.getMessage());}
 }
 private void configure(int ticket){try{
  preview=request(CameraDevice.TEMPLATE_PREVIEW);preview.addTarget(previewSurface);applyControls(preview);
  CameraCaptureSession.StateCallback state=new CameraCaptureSession.StateCallback(){
   @Override public void onConfigured(CameraCaptureSession value){if(ticket!=generation){value.close();return;}session=value;try{session.setRepeatingRequest(preview.build(),callback,handler);listener.ready(camera);}catch(Exception error){fail(error.getMessage());}}
   @Override public void onConfigureFailed(CameraCaptureSession value){if(ticket==generation)fail("相机无法配置 RAW 流");}
  };
  if(Build.VERSION.SDK_INT>=28&&!selectedLens.physicalId.isEmpty()){
   OutputConfiguration display=new OutputConfiguration(previewSurface),raw=new OutputConfiguration(reader.getSurface());display.setPhysicalCameraId(selectedLens.physicalId);raw.setPhysicalCameraId(selectedLens.physicalId);
   device.createCaptureSession(new SessionConfiguration(SessionConfiguration.SESSION_REGULAR,Arrays.asList(display,raw),command->handler.post(command),state));
  }else device.createCaptureSession(Arrays.asList(previewSurface,reader.getSurface()),state,handler);
 }catch(Exception error){fail(error.getMessage());}}
 private final CameraCaptureSession.CaptureCallback callback=new CameraCaptureSession.CaptureCallback(){
  @Override public void onCaptureCompleted(CameraCaptureSession session,CaptureRequest request,TotalCaptureResult result){
   if(session!=CaptureEngine.this.session)return;
   CaptureResult metadata=result;
   if(Build.VERSION.SDK_INT>=28&&!selectedLens.physicalId.isEmpty()){
    metadata=result.getPhysicalCameraResults().get(selectedLens.physicalId);if(metadata==null)return;
   }
   latest=metadata;Long time=metadata.get(CaptureResult.SENSOR_TIMESTAMP);if(time==null)return;
   results.put(time,metadata);while(results.size()>40)results.remove(results.keySet().iterator().next());
   Image image=waiting.remove(time);if(image!=null)consume(image,metadata);
  }
  @Override public void onCaptureFailed(CameraCaptureSession session,CaptureRequest request,CaptureFailure failure){if(session==CaptureEngine.this.session&&shot!=null)finishShot("RAW 采集失败");}
 };
 private void onImage(ImageReader source){Image image=null;try{
  image=source.acquireNextImage();if(image==null)return;
  if(shot==null){image.close();return;}
  CaptureResult result=results.get(image.getTimestamp());
  if(result==null){waiting.put(image.getTimestamp(),image);return;}
  consume(image,result);
 }catch(Exception error){if(image!=null)image.close();finishShot(error.getMessage());}}
 private void consume(Image image,CaptureResult result){try{
  if(shot==null)return;
  Image.Plane plane=image.getPlanes()[0];ByteBuffer source=plane.getBuffer().duplicate();ByteBuffer raw=ByteBuffer.allocateDirect(width*height*2);int stride=plane.getRowStride(),pixel=plane.getPixelStride();
  for(int y=0;y<height;y++){
   if(pixel==2){source.position(y*stride);source.limit(y*stride+width*2);raw.put(source);source.limit(source.capacity());}else for(int x=0;x<width;x++){int q=y*stride+x*pixel;raw.put((y*width+x)*2,source.get(q));raw.put((y*width+x)*2+1,source.get(q+1));}
  }
  Long exposure=result.get(CaptureResult.SENSOR_EXPOSURE_TIME);Integer iso=result.get(CaptureResult.SENSOR_SENSITIVITY);
  if(exposure==null||iso==null)throw new IOException("RAW 缺少实际曝光信息");
  float[] black=new float[4];BlackLevelPattern pattern=camera.get(CameraCharacteristics.SENSOR_BLACK_LEVEL_PATTERN);
  if(pattern==null)throw new IOException("RAW 缺少黑电平");for(int p=0;p<4;p++)black[p]=pattern.getOffsetForIndex(p&1,p>>1);
  float[] dynamic=result.get(CaptureResult.SENSOR_DYNAMIC_BLACK_LEVEL);if(dynamic!=null&&dynamic.length==4)black=dynamic.clone();
  if(frames.isEmpty()&&saveRaw){savedDng=new File(outputDirectory,"RAW_"+System.currentTimeMillis()+".dng");try(DngCreator creator=new DngCreator(camera,result);FileOutputStream out=new FileOutputStream(savedDng)){creator.writeImage(out,image);}catch(Exception error){savedDng.delete();savedDng=null;}}
  raw.rewind();frames.add(new Frame(raw,image.getTimestamp(),exposure,iso,black));
  if(frames.size()>=wanted)finishShot(null);
 }catch(Exception error){finishShot(error.getMessage());}finally{image.close();}}
 void shoot(int count,boolean keepRaw,File directory,boolean flash,ShotListener listener){handler.post(()->{
  if(device==null||session==null||latest==null||shot!=null){listener.error("相机准备中");return;}
  shot=listener;wanted=count;saveRaw=keepRaw;outputDirectory=directory;savedDng=null;frames.clear();
  try{
   ArrayList<CaptureRequest> requests=new ArrayList<>();
   for(int i=0;i<count;i++){
    CaptureRequest.Builder b=request(CameraDevice.TEMPLATE_STILL_CAPTURE);b.addTarget(reader.getSurface());b.addTarget(previewSurface);applyControls(b);
    int[] capabilities=camera.get(CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES);
    if(!flash&&capabilities!=null&&Arrays.stream(capabilities).anyMatch(v->v==CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES_MANUAL_SENSOR)){
     b.set(CaptureRequest.CONTROL_AE_MODE,CaptureRequest.CONTROL_AE_MODE_OFF);b.set(CaptureRequest.SENSOR_EXPOSURE_TIME,latest.get(CaptureResult.SENSOR_EXPOSURE_TIME));b.set(CaptureRequest.SENSOR_SENSITIVITY,latest.get(CaptureResult.SENSOR_SENSITIVITY));b.set(CaptureRequest.SENSOR_FRAME_DURATION,latest.get(CaptureResult.SENSOR_FRAME_DURATION));
    }else if(flash)b.set(CaptureRequest.CONTROL_AE_MODE,CaptureRequest.CONTROL_AE_MODE_ON_ALWAYS_FLASH);
    else if(Boolean.TRUE.equals(camera.get(CameraCharacteristics.CONTROL_AE_LOCK_AVAILABLE)))b.set(CaptureRequest.CONTROL_AE_LOCK,true);
    Float distance=latest.get(CaptureResult.LENS_FOCUS_DISTANCE);if(distance!=null){b.set(CaptureRequest.CONTROL_AF_MODE,CaptureRequest.CONTROL_AF_MODE_OFF);b.set(CaptureRequest.LENS_FOCUS_DISTANCE,distance);}
    requests.add(b.build());
   }
   session.captureBurst(requests,callback,handler);handler.postDelayed(()->{if(shot==listener)finishShot("RAW 连拍超时");},15_000);
  }catch(Exception error){finishShot(error.getMessage());}
 });}
 private void finishShot(String error){
  ShotListener done=shot;if(done==null)return;shot=null;
  ArrayList<Frame> captured=new ArrayList<>(frames);frames.clear();
  for(Image pending:waiting.values())pending.close();waiting.clear();
  if(error!=null&&captured.isEmpty()){done.error(error);return;}
  if(captured.isEmpty()){done.error("未取得 RAW");return;}
  CaptureResult reference=results.get(captured.get(0).timestamp);if(reference==null)reference=latest;
  Integer cfa=camera.get(CameraCharacteristics.SENSOR_INFO_COLOR_FILTER_ARRANGEMENT),white=camera.get(CameraCharacteristics.SENSOR_INFO_WHITE_LEVEL);
  Integer dynamicWhite=reference.get(CaptureResult.SENSOR_DYNAMIC_WHITE_LEVEL);if(dynamicWhite!=null&&dynamicWhite>0)white=dynamicWhite;
  if(cfa==null||cfa>3||white==null){done.error("需要标准 Bayer RAW 相机");return;}
  RggbChannelVector gains=reference.get(CaptureResult.COLOR_CORRECTION_GAINS);float[] wb=gains==null?new float[]{1,1,1,1}:new float[]{gains.getRed(),gains.getGreenEven(),gains.getGreenOdd(),gains.getBlue()};
  float[] matrix={1,0,0,0,1,0,0,0,1};ColorSpaceTransform transform=reference.get(CaptureResult.COLOR_CORRECTION_TRANSFORM);if(transform!=null)for(int y=0;y<3;y++)for(int x=0;x<3;x++)matrix[y*3+x]=transform.getElement(x,y).floatValue();
  LensShadingMap shading=reference.get(CaptureResult.STATISTICS_LENS_SHADING_CORRECTION_MAP);float[] lens=null;int lw=0,lh=0;
  if(shading!=null){lw=shading.getColumnCount();lh=shading.getRowCount();lens=new float[lw*lh*4];shading.copyGainFactors(lens,0);}
  done.captured(captured,width,height,cfa,white,wb,matrix,lens,lw,lh,savedDng);
 }
 void controls(float zoom,float ev,int kelvin){handler.post(()->{this.zoom=Math.max(1,zoom);this.ev=ev;this.kelvin=kelvin;if(preview!=null&&session!=null){try{applyControls(preview);session.setRepeatingRequest(preview.build(),callback,handler);}catch(Exception error){fail(error.getMessage());}}});}
 private CaptureRequest.Builder request(int template)throws CameraAccessException{
  return Build.VERSION.SDK_INT>=28&&!selectedLens.physicalId.isEmpty()?device.createCaptureRequest(template,Collections.singleton(selectedLens.physicalId)):device.createCaptureRequest(template);
 }
 private void applyControls(CaptureRequest.Builder b){
  int[] afModes=camera.get(CameraCharacteristics.CONTROL_AF_AVAILABLE_MODES);boolean continuous=afModes!=null&&Arrays.stream(afModes).anyMatch(v->v==CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_PICTURE);
  b.set(CaptureRequest.CONTROL_AF_MODE,continuous?CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_PICTURE:CaptureRequest.CONTROL_AF_MODE_OFF);b.set(CaptureRequest.CONTROL_AWB_MODE,CaptureRequest.CONTROL_AWB_MODE_AUTO);b.set(CaptureRequest.STATISTICS_LENS_SHADING_MAP_MODE,CaptureRequest.STATISTICS_LENS_SHADING_MAP_MODE_ON);
  android.util.Rational step=camera.get(CameraCharacteristics.CONTROL_AE_COMPENSATION_STEP);Range<Integer> range=camera.get(CameraCharacteristics.CONTROL_AE_COMPENSATION_RANGE);if(step!=null&&step.floatValue()>0&&range!=null)b.set(CaptureRequest.CONTROL_AE_EXPOSURE_COMPENSATION,range.clamp(Math.round(ev/step.floatValue())));
  if(Build.VERSION.SDK_INT>=30&&!selectedLens.physicalId.isEmpty()){
   Range<Float> ratios=logicalCamera.get(CameraCharacteristics.CONTROL_ZOOM_RATIO_RANGE);
   if(ratios!=null)b.set(CaptureRequest.CONTROL_ZOOM_RATIO,ratios.clamp(selectedLens.logicalRatio*zoom));
  }else{
   Rect active=camera.get(CameraCharacteristics.SENSOR_INFO_ACTIVE_ARRAY_SIZE);if(active!=null){int w=Math.round(active.width()/zoom)&~1,h=Math.round(active.height()/zoom)&~1;int x=(active.centerX()-w/2)&~1,y=(active.centerY()-h/2)&~1;b.set(CaptureRequest.SCALER_CROP_REGION,new Rect(x,y,x+w,y+h));}
  }
  if(kelvin>0){
   double t=kelvin/100.0;float red=(float)(t<=66?255:329.698727446*Math.pow(t-60,-.1332047592));float blue=(float)(t>=66?255:t<=19?0:138.5177312231*Math.log(t-10)-305.0447927307);float green=(float)(t<=66?99.4708025861*Math.log(t)-161.1195681661:288.1221695283*Math.pow(t-60,-.0755148492));
   b.set(CaptureRequest.CONTROL_AWB_MODE,CaptureRequest.CONTROL_AWB_MODE_OFF);b.set(CaptureRequest.COLOR_CORRECTION_MODE,CaptureRequest.COLOR_CORRECTION_MODE_TRANSFORM_MATRIX);b.set(CaptureRequest.COLOR_CORRECTION_GAINS,new RggbChannelVector(Math.max(1,255/Math.max(32,red)),Math.max(1,255/Math.max(32,green)),Math.max(1,255/Math.max(32,green)),Math.max(1,255/Math.max(32,blue))));
  }
 }
 private void fail(String reason){if(listener!=null)listener.error(reason==null?"相机不可用":reason);}
 void close(){handler.post(this::closeOnThread);}
 private void closeOnThread(){generation++;if(shot!=null){shot.error("相机已关闭");shot=null;}frames.clear();for(Image image:waiting.values())image.close();waiting.clear();results.clear();latest=null;
  if(session!=null){session.close();session=null;}if(device!=null){device.close();device=null;}if(reader!=null){reader.close();reader=null;}if(previewSurface!=null){previewSurface.release();previewSurface=null;}preview=null;
 }
 void release(){handler.post(()->{closeOnThread();thread.quitSafely();});}
}
