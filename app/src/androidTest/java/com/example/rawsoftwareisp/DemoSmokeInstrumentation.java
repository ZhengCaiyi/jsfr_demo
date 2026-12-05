package com.example.rawsoftwareisp;
import android.app.*;
import android.content.*;
import android.graphics.*;
import android.os.*;
import android.view.*;
import java.io.*;
import java.nio.file.Files;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.*;
import java.util.concurrent.atomic.AtomicBoolean;
import org.json.JSONObject;

/** Explicit device validation of the standalone project; no external RAW fixtures. */
public final class DemoSmokeInstrumentation extends Instrumentation {
 private Bundle args;private File evidence;
 @Override public void onCreate(Bundle arguments){super.onCreate(arguments);args=arguments;start();}
 private static void require(boolean value,String reason){if(!value)throw new AssertionError(reason);}
 private void save(String name,JSONObject value)throws Exception{Files.write(new File(evidence,name).toPath(),value.toString(2).getBytes(java.nio.charset.StandardCharsets.UTF_8));}
 private Activity screen(String name){return startActivitySync(new Intent().setClassName(getTargetContext(),"com.example.rawsoftwareisp."+name).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));}
 private View byDescription(View view,String text){CharSequence description=view.getContentDescription();if(description!=null&&text.contentEquals(description))return view;if(view instanceof ViewGroup){ViewGroup group=(ViewGroup)view;for(int i=0;i<group.getChildCount();i++){View found=byDescription(group.getChildAt(i),text);if(found!=null)return found;}}return null;}
 private void screenshot(String name)throws Exception{Bitmap b=getUiAutomation().takeScreenshot();require(b!=null,"No screenshot");try(FileOutputStream f=new FileOutputStream(new File(evidence,name))){b.compress(Bitmap.CompressFormat.PNG,100,f);}finally{b.recycle();}}
 private void uiStates()throws Exception{
  SharedPreferences prefs=getTargetContext().getSharedPreferences("sr_demo_settings",Context.MODE_PRIVATE);
  prefs.edit().putBoolean("sr",false).commit();Activity camera=screen("MainActivity");
  try{
   waitForIdleSync();SystemClock.sleep(1000);View sr=camera.getWindow().getDecorView().findViewWithTag("jsfr-sr-toolbar");require(sr!=null,"SR toolbar missing");
   runOnMainSync(()->require(!sr.isSelected(),"Off state mismatch"));screenshot("sr-off-released.png");
   int[] location=new int[2];runOnMainSync(()->sr.getLocationOnScreen(location));float x=location[0]+sr.getWidth()/2f,y=location[1]+sr.getHeight()/2f;long down=SystemClock.uptimeMillis();
   sendPointerSync(MotionEvent.obtain(down,down,MotionEvent.ACTION_DOWN,x,y,0));SystemClock.sleep(150);screenshot("sr-off-pressed.png");
   sendPointerSync(MotionEvent.obtain(down,SystemClock.uptimeMillis(),MotionEvent.ACTION_UP,x,y,0));waitForIdleSync();
   require(prefs.getBoolean("sr",false),"Toolbar did not enable shared setting");runOnMainSync(()->require(sr.isSelected(),"On state mismatch"));screenshot("sr-on-released.png");
   down=SystemClock.uptimeMillis();sendPointerSync(MotionEvent.obtain(down,down,MotionEvent.ACTION_DOWN,x,y,0));SystemClock.sleep(150);screenshot("sr-on-pressed.png");sendPointerSync(MotionEvent.obtain(down,SystemClock.uptimeMillis(),MotionEvent.ACTION_CANCEL,x,y,0));
   Activity settings=screen("SettingsActivity");try{runOnMainSync(()->settings.getWindow().getDecorView().findViewWithTag("sr").performClick());require(!prefs.getBoolean("sr",true),"Settings did not disable shared setting");}finally{runOnMainSync(settings::finish);}
   waitForIdleSync();runOnMainSync(()->require(!sr.isSelected(),"Toolbar did not refresh after Settings"));screenshot("sr-settings-disabled.png");
  }finally{runOnMainSync(camera::finish);}
 }
 private JSONObject synthetic(int mode)throws Exception {
  int width=256,height=256,n=mode==0?1:mode==1?10:14;ByteBuffer[] frames=new ByteBuffer[n];long[] times=new long[n],exposures=new long[n];int[] isos=new int[n];float[] blacks=new float[n*4];Random random=new Random(20261205);
  for(int k=0;k<n;k++){
   frames[k]=ByteBuffer.allocateDirect(width*height*2).order(ByteOrder.LITTLE_ENDIAN);
   times[k]=1000000L+k*33333333L;exposures[k]=10_000_000;isos[k]=200;Arrays.fill(blacks,k*4,k*4+4,64);
   for(int y=0;y<height;y++)for(int x=0;x<width;x++){
    double value=.12+.035*Math.sin(x*.17+y*.09)+.025*Math.cos(x*.033-y*.13)+((x>123&&y>78)? .07:0)+random.nextGaussian()*.0004;
    int phase=(y&1)*2+(x&1);value*=phase==0?.6:phase==3?.7:1;
    int raw=64+(int)Math.round(value*(4095-64));int q=(y*width+x)*2;frames[k].putShort(q,(short)raw);
   }
  }
  long started=SystemClock.elapsedRealtime();NativeBridge.Result output=NativeBridge.render(getTargetContext().getAssets(),frames,times,exposures,isos,width,height,0,4095,blacks,new float[]{1.8f,1,1,1.5f},new float[]{1,0,0,0,1,0,0,0,1},new float[]{1.1f,1.05f,1.04f,1.15f,1.04f,1.02f,1.03f,1.1f,1.08f,1.03f,1.04f,1.12f,1.12f,1.07f,1.06f,1.18f},2,2,mode,null);
  int expected=mode==0?256:512;require(output.width==expected&&output.height==expected,"Synthetic SR did not produce doubled dimensions: "+output.report);
  HashSet<Integer> colors=new HashSet<>();int[] row=new int[output.width];for(int y=0;y<output.height;y++){output.bitmap.getPixels(row,0,output.width,0,y,output.width,1);for(int pixel:row)colors.add(pixel);}output.bitmap.recycle();require(colors.size()>32,"Renderer produced a flat image");
  if(mode>0)require(output.report.contains("srApplied=true\n"),output.report);
  JSONObject result=new JSONObject().put("domain","independent noisy synthetic RAW observations, not an actual camera capture").put("mode",mode).put("width",output.width).put("height",output.height).put("distinctColors",colors.size()).put("elapsedMs",SystemClock.elapsedRealtime()-started).put("report",output.report);save("synthetic-"+mode+".json",result);return result;
 }
 private View byPrefix(View view,String text){CharSequence d=view.getContentDescription();if(d!=null&&d.toString().startsWith(text))return view;if(view instanceof ViewGroup){ViewGroup g=(ViewGroup)view;for(int i=0;i<g.getChildCount();i++){View found=byPrefix(g.getChildAt(i),text);if(found!=null)return found;}}return null;}
 private JSONObject capture(int mode)throws Exception{return capture(mode,null);}
 private JSONObject capture(int mode,String focal)throws Exception{
  SharedPreferences prefs=getTargetContext().getSharedPreferences("sr_demo_settings",Context.MODE_PRIVATE);prefs.edit().putBoolean("sr",mode>0).putInt("sr_mode",Math.max(1,mode)).putBoolean("retain_raw",false).putInt("timer",0).putString("photo_save_format","jpg").remove("last_error").commit();
  String previous=prefs.getString("last_file","");Activity camera=screen("MainActivity");
  try{
   AtomicBoolean ready=new AtomicBoolean();long deadline=SystemClock.elapsedRealtime()+60_000;
   while(SystemClock.elapsedRealtime()<deadline){runOnMainSync(()->{View button=byDescription(camera.getWindow().getDecorView(),"拍摄 RAW 照片");ready.set(button!=null&&button.isEnabled()&&camera.hasWindowFocus());});if(ready.get())break;SystemClock.sleep(250);}
   require(ready.get(),"Camera/shutter not ready");
   if(focal!=null){runOnMainSync(()->{View button=byPrefix(camera.getWindow().getDecorView(),"光学焦段 "+focal);require(button!=null,"Optical lens missing: "+focal);button.performClick();});ready.set(false);deadline=SystemClock.elapsedRealtime()+30_000;while(SystemClock.elapsedRealtime()<deadline){runOnMainSync(()->ready.set(byDescription(camera.getWindow().getDecorView(),"拍摄 RAW 照片").isEnabled()));if(ready.get())break;SystemClock.sleep(100);}require(ready.get(),"Physical RAW lens not ready: "+focal);}
   SystemClock.sleep(2000);screenshot(mode==0?"camera-off.png":"camera-on.png");long start=SystemClock.elapsedRealtime();
   runOnMainSync(()->byDescription(camera.getWindow().getDecorView(),"拍摄 RAW 照片").performClick());deadline=start+1_800_000;
   while(SystemClock.elapsedRealtime()<deadline){
    String error=prefs.getString("last_error","");require(error.isEmpty(),error);String path=prefs.getString("last_file","");
    if(!path.isEmpty()&&!path.equals(previous)&&new File(path).isFile()){
     File reportFile=new File(getTargetContext().getExternalFilesDir(null),"captures/last_capture.txt");
     if(!reportFile.isFile()){SystemClock.sleep(200);continue;}
     String report=new String(Files.readAllBytes(reportFile.toPath()),java.nio.charset.StandardCharsets.UTF_8);
     if(!report.contains("saved="+new File(path).getName())){SystemClock.sleep(200);continue;}
     BitmapFactory.Options bounds=new BitmapFactory.Options();bounds.inJustDecodeBounds=true;BitmapFactory.decodeFile(path,bounds);require(bounds.outWidth>0&&bounds.outHeight>0,"Photo cannot be decoded");
     require(report.contains("renderer=gcam_mgc_hdrnet_original"),"Wrong default renderer");if(mode>0)require(report.contains("srApplied=true\n"),"Actual SR fallback: "+report);
     JSONObject result=new JSONObject().put("mode",mode).put("photo",path).put("width",bounds.outWidth).put("height",bounds.outHeight).put("elapsedMs",SystemClock.elapsedRealtime()-start).put("report",report);save("capture-"+mode+(focal==null?"":"-"+focal)+".json",result);return result;
    }
    SystemClock.sleep(500);
   }
   throw new AssertionError("Actual capture timed out");
  }finally{runOnMainSync(camera::finish);}
 }
 @Override public void onStart(){Bundle result=new Bundle();try{
  require(getTargetContext().getPackageName().equals("com.example.jsfrdemo.internal"),"Use the isolated demo internal Release package");
  evidence=new File(getTargetContext().getExternalFilesDir(null),"demo_validation");require(evidence.isDirectory()||evidence.mkdirs(),"Evidence directory failed");
  JSONObject report=new JSONObject().put("package",getTargetContext().getPackageName());
  if(args==null||!args.containsKey("skipSynthetic"))for(int mode=0;mode<=2;mode++)report.put("synthetic"+mode,synthetic(mode));
  if(args!=null&&args.containsKey("ui")){uiStates();report.put("uiSharedToggleAndPressStates","passed");}
  Activity settings=screen("SettingsActivity");try{runOnMainSync(()->require(settings.getWindow().getDecorView().findViewWithTag("sr")!=null,"Regular SR setting missing"));screenshot("settings.png");}finally{runOnMainSync(settings::finish);}
  if(args!=null&&args.containsKey("capture")){
   JSONObject off=capture(0),on=capture(1);require(on.getInt("width")==2*off.getInt("width")&&on.getInt("height")==2*off.getInt("height"),"Actual output is not doubled");report.put("off",off).put("on",on);if(args.containsKey("repeatSr"))report.put("onRepeat",capture(1));
  }
  if(args!=null&&args.containsKey("lenses")){JSONObject wide=capture(0,"0.56×"),tele=capture(0,"3.7×");require(!wide.getString("report").equals(tele.getString("report")),"Lens reports identical");report.put("ultrawide",wide).put("telephoto",tele);}
  report.put("status","passed");save("report.json",report);result.putString("stream","PASS: standalone SR demo validation\n"+report.toString()+"\n");finish(Activity.RESULT_OK,result);
 }catch(Throwable error){try{if(evidence!=null)save("failure.json",new JSONObject().put("error",android.util.Log.getStackTraceString(error)));}catch(Exception ignored){}result.putString("stream","FAIL: "+android.util.Log.getStackTraceString(error));finish(Activity.RESULT_CANCELED,result);}}
}
