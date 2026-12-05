package com.example.rawsoftwareisp;

import android.Manifest;
import android.app.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.graphics.*;
import android.graphics.drawable.*;
import android.hardware.camera2.*;
import android.media.MediaActionSound;
import android.os.*;
import android.provider.MediaStore;
import android.net.Uri;
import android.util.Range;
import android.view.*;
import android.widget.*;
import java.io.*;
import java.nio.ByteBuffer;
import java.util.*;
import java.util.concurrent.*;

/** Camera UI retained for the standalone RAW SR / GCam rendering demo. */
public final class MainActivity extends Activity {
 private CameraUi ui;private CaptureEngine engine;private TextureView preview;private FrameLayout screen,finder,finderSlot;private LinearLayout panel;
 private ImageButton srButton,rawButton,timerButton,moreButton,flashButton,facingButton;private Button shutter;private ImageView thumbnail;private TextView status;private CameraUi.Grid grid;private CameraLevelView level;private ZoomControlView zoomControl;
 private final ExecutorService worker=Executors.newSingleThreadExecutor();private final Handler main=new Handler(Looper.getMainLooper());
 private final MediaActionSound sound=new MediaActionSound();private final ArrayList<View> controls=new ArrayList<>();
 private List<CaptureEngine.Lens> lenses=Collections.emptyList();private ZoomPolicy zoomPolicy=new ZoomPolicy(new float[]{1});private CaptureEngine.Lens lens;private CameraCharacteristics camera;
 private float zoom=1,ev;private int kelvin,facing=CameraCharacteristics.LENS_FACING_BACK,countdown;private boolean ready,resumed,busy,flash;
 private Uri lastPhoto;private int rotation=90;private File lastFile;
 @Override public void onCreate(Bundle state){
  super.onCreate(state);ui=new CameraUi(this);engine=new CaptureEngine(this);getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON|WindowManager.LayoutParams.FLAG_FULLSCREEN);
  getWindow().setNavigationBarColor(Color.TRANSPARENT);if(Build.VERSION.SDK_INT>=29)getWindow().setNavigationBarContrastEnforced(false);
  if(Build.VERSION.SDK_INT>=30)getWindow().setDecorFitsSystemWindows(false);else getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION|View.SYSTEM_UI_FLAG_FULLSCREEN);
  setContentView(buildUi());restorePhoto();sound.load(MediaActionSound.SHUTTER_CLICK);
  ArrayList<String> permissions=new ArrayList<>();if(checkSelfPermission(Manifest.permission.CAMERA)!=PackageManager.PERMISSION_GRANTED)permissions.add(Manifest.permission.CAMERA);
  if(Build.VERSION.SDK_INT<=28&&checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)!=PackageManager.PERMISSION_GRANTED)permissions.add(Manifest.permission.WRITE_EXTERNAL_STORAGE);
  if(!permissions.isEmpty())requestPermissions(permissions.toArray(new String[0]),10);
 }
 private int dp(float value){return ui.dp(value);}
 private View buildUi(){
  screen=new FrameLayout(this);screen.setBackgroundColor(ui.bg);panel=new LinearLayout(this);panel.setOrientation(LinearLayout.VERTICAL);screen.addView(panel,new FrameLayout.LayoutParams(-1,-1,Gravity.CENTER));
  screen.setOnApplyWindowInsetsListener((v,insets)->{v.setPadding(insets.getSystemWindowInsetLeft(),insets.getSystemWindowInsetTop(),insets.getSystemWindowInsetRight(),insets.getSystemWindowInsetBottom());layoutPanel();return insets;});screen.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob)->layoutPanel());
  LinearLayout toolbar=new LinearLayout(this);toolbar.setGravity(Gravity.CENTER_VERTICAL);toolbar.setPadding(dp(10),0,dp(10),0);toolbar.addView(new View(this),new LinearLayout.LayoutParams(0,1,1));
  srButton=ui.icon("sr-off","JSFR-SR 超分，关闭");srButton.setTag("jsfr-sr-toolbar");srButton.setBackgroundColor(Color.TRANSPARENT);srButton.setPadding(0,dp(2),0,dp(2));
  srButton.setOnClickListener(v->{if(busy||countdown>0)return;CapturePreferences.get(this).edit().putBoolean("sr",!CapturePreferences.sr(this)).apply();refresh();});toolbar.addView(srButton,new LinearLayout.LayoutParams(dp(60),dp(44)));controls.add(srButton);
  rawButton=new ImageButton(this);rawButton.setTag("raw-save-toolbar");rawButton.setBackgroundColor(Color.TRANSPARENT);rawButton.setScaleType(ImageView.ScaleType.FIT_CENTER);rawButton.setPadding(0,dp(10),0,dp(10));
  rawButton.setOnClickListener(v->{CapturePreferences.get(this).edit().putBoolean("retain_raw",!CapturePreferences.retainRaw(this)).apply();refresh();});toolbar.addView(rawButton,new LinearLayout.LayoutParams(dp(60),dp(44)));controls.add(rawButton);
  timerButton=ui.icon("timer","定时拍摄关闭");timerButton.setOnClickListener(v->{int timer=CapturePreferences.get(this).getInt("timer",0);CapturePreferences.get(this).edit().putInt("timer",timer==0?3:timer==3?10:0).apply();refresh();});LinearLayout.LayoutParams key=new LinearLayout.LayoutParams(dp(44),dp(44));key.leftMargin=dp(4);toolbar.addView(timerButton,key);controls.add(timerButton);
  moreButton=ui.icon("more","更多拍摄选项");moreButton.setImageResource(R.drawable.capture_ellipsis);moreButton.setColorFilter(ui.ink);moreButton.setOnClickListener(v->more());toolbar.addView(moreButton,key);controls.add(moreButton);panel.addView(toolbar,new LinearLayout.LayoutParams(-1,dp(54)));
  finderSlot=new FrameLayout(this);finderSlot.setPadding(dp(12),0,dp(12),0);finder=new FrameLayout(this);finder.setBackground(ui.shape(Color.BLACK,5,0));finder.setClipToOutline(true);finderSlot.addView(finder,new FrameLayout.LayoutParams(-1,-1,Gravity.CENTER));panel.addView(finderSlot,new LinearLayout.LayoutParams(-1,0,1));
  ViewfinderBackdrop backdrop=new ViewfinderBackdrop(this);finder.addView(backdrop,new FrameLayout.LayoutParams(-1,-1));preview=new TextureView(this);backdrop.addView(preview,new FrameLayout.LayoutParams(-1,-1));
  preview.setSurfaceTextureListener(new TextureView.SurfaceTextureListener(){public void onSurfaceTextureAvailable(SurfaceTexture value,int w,int h){openCamera();}public void onSurfaceTextureSizeChanged(SurfaceTexture value,int w,int h){}public boolean onSurfaceTextureDestroyed(SurfaceTexture value){engine.close();ready=false;return true;}public void onSurfaceTextureUpdated(SurfaceTexture value){}});
  grid=new CameraUi.Grid(this);finder.addView(grid,new FrameLayout.LayoutParams(-1,-1));level=new CameraLevelView(this);finder.addView(level,new FrameLayout.LayoutParams(-1,-1));
  status=ui.text("",12,Color.WHITE);status.setPadding(dp(10),dp(6),dp(10),dp(6));status.setBackgroundColor(0x99000000);status.setVisibility(View.GONE);FrameLayout.LayoutParams label=new FrameLayout.LayoutParams(-2,-2,Gravity.TOP|Gravity.CENTER_HORIZONTAL);label.topMargin=dp(8);label.leftMargin=label.rightMargin=dp(8);finder.addView(status,label);
  flashButton=ui.icon("flash-off","闪光灯关闭");flashButton.setOnClickListener(v->{flash=!flash;refresh();});controls.add(flashButton);
  facingButton=ui.icon("switch","切换前后摄像头");facingButton.setImageResource(R.drawable.capture_switch_camera);facingButton.setBackground(ui.circle(ui.panel,ui.line));facingButton.setColorFilter(ui.ink);facingButton.setPadding(dp(11),dp(11),dp(11),dp(11));facingButton.setOnClickListener(v->switchFacing());controls.add(facingButton);
  zoomControl=new ZoomControlView(this,finder,backdrop,flashButton,facingButton,new ZoomControlView.Listener(){public void onZoom(float value){setZoom(value);}public void onFinish(){}public void onTemperature(int value){kelvin=value;updateControls();}public void onExposure(float value){ev=value;updateControls();}});panel.addView(zoomControl,new LinearLayout.LayoutParams(-1,dp(110)));controls.add(zoomControl);
  ScaleGestureDetector scale=new ScaleGestureDetector(this,new ScaleGestureDetector.SimpleOnScaleGestureListener(){public boolean onScale(ScaleGestureDetector value){if(!busy)setZoom(zoom*value.getScaleFactor());return true;}public boolean onScaleBegin(ScaleGestureDetector value){return !busy;}});preview.setOnTouchListener((v,event)->{scale.onTouchEvent(event);if(event.getActionMasked()==MotionEvent.ACTION_UP)v.performClick();return true;});
  LinearLayout bottom=new LinearLayout(this);bottom.setGravity(Gravity.CENTER_VERTICAL);bottom.setPadding(dp(12),0,dp(12),0);FrameLayout left=new FrameLayout(this),right=new FrameLayout(this),capture=new FrameLayout(this);bottom.addView(left,new LinearLayout.LayoutParams(0,-1,1));bottom.addView(capture,new LinearLayout.LayoutParams(0,dp(76),2));bottom.addView(right,new LinearLayout.LayoutParams(0,-1,1));
  thumbnail=new ImageView(this);thumbnail.setScaleType(ImageView.ScaleType.CENTER_CROP);thumbnail.setImageDrawable(new CameraUi.Glyph("photo",ui.muted));thumbnail.setBackground(ui.shape(ui.panel,14,0));thumbnail.setClipToOutline(true);thumbnail.setContentDescription("最近照片，轻点查看大图");thumbnail.setOnClickListener(v->viewPhoto());left.addView(thumbnail,new FrameLayout.LayoutParams(dp(54),dp(54),Gravity.CENTER));
  shutter=ui.button("");shutter.setContentDescription("拍摄 RAW 照片");GradientDrawable fill=new GradientDrawable();fill.setShape(GradientDrawable.OVAL);fill.setColor(ui.ink);GradientDrawable ring=new GradientDrawable();ring.setShape(GradientDrawable.OVAL);ring.setColor(ui.bg);ring.setStroke(dp(1),ui.ink);LayerDrawable layers=new LayerDrawable(new Drawable[]{ring,fill});layers.setLayerInset(1,dp(6),dp(6),dp(6),dp(6));shutter.setBackground(layers);shutter.setOnClickListener(v->requestCapture());capture.addView(shutter,new FrameLayout.LayoutParams(dp(76),dp(76),Gravity.CENTER));
  LinearLayout cameraLabel=new LinearLayout(this);cameraLabel.setOrientation(LinearLayout.VERTICAL);cameraLabel.setGravity(Gravity.CENTER);ImageView icon=new ImageView(this);icon.setImageDrawable(new CameraUi.Glyph("camera",ui.ink));cameraLabel.addView(icon,new LinearLayout.LayoutParams(dp(42),dp(34)));TextView title=ui.text("GCam",12,ui.ink);title.setGravity(Gravity.CENTER);cameraLabel.addView(title);cameraLabel.setContentDescription("GCam HDRNet + MGC，默认显影");right.addView(cameraLabel,new FrameLayout.LayoutParams(dp(64),dp(60),Gravity.CENTER));
  LinearLayout.LayoutParams base=new LinearLayout.LayoutParams(-1,dp(76));base.bottomMargin=dp(16);panel.addView(bottom,base);refresh();setBusy(false);return screen;
 }
 private void layoutPanel(){if(screen==null||panel==null)return;int w=screen.getWidth()-screen.getPaddingLeft()-screen.getPaddingRight(),h=screen.getHeight()-screen.getPaddingTop()-screen.getPaddingBottom();if(w<=0||h<=0)return;int desired=Math.min(h,dp(256)+Math.round((w-dp(24))*4f/3));FrameLayout.LayoutParams p=(FrameLayout.LayoutParams)panel.getLayoutParams();if(p.width!=w||p.height!=desired){p.width=w;p.height=desired;p.gravity=Gravity.CENTER;panel.setLayoutParams(p);}}
 @Override protected void onResume(){super.onResume();resumed=true;refresh();openCamera();}
 @Override protected void onPause(){resumed=false;level.setActive(false);engine.close();ready=false;super.onPause();}
 @Override protected void onDestroy(){main.removeCallbacksAndMessages(null);engine.release();worker.shutdown();sound.release();super.onDestroy();}
 @Override public void onRequestPermissionsResult(int request,String[] permissions,int[] results){super.onRequestPermissionsResult(request,permissions,results);openCamera();}
 private void openCamera(){if(!resumed||preview==null||!preview.isAvailable()||checkSelfPermission(Manifest.permission.CAMERA)!=PackageManager.PERMISSION_GRANTED)return;ready=false;shutter.setEnabled(false);
  try{
   lenses=engine.lenses(facing);if(lenses.isEmpty()){showStatus("当前方向没有支持 RAW 的摄像头");return;}
   int primary=0;for(int i=1;i<lenses.size();i++)if(Math.abs(lenses.get(i).equivalent-24)<Math.abs(lenses.get(primary).equivalent-24))primary=i;
   float basis=lenses.get(primary).equivalent;float[] ratios=new float[lenses.size()];for(int i=0;i<ratios.length;i++)ratios[i]=lenses.get(i).equivalent/basis;zoomPolicy=new ZoomPolicy(ratios);zoom=zoomPolicy.clamp(zoom);zoomControl.setPolicy(zoomPolicy,basis);zoomControl.update(zoom);lens=lenses.get(zoomPolicy.lensIndex(zoom));
   engine.open(lens,preview.getSurfaceTexture(),new CaptureEngine.Listener(){public void ready(CameraCharacteristics value){runOnUiThread(()->{if(!resumed)return;camera=value;Integer sensor=value.get(CameraCharacteristics.SENSOR_ORIENTATION);rotation=sensor==null?90:sensor;ready=true;updateControls();setBusy(busy);if(!busy)status.setVisibility(View.GONE);});}public void error(String message){runOnUiThread(()->{ready=false;setBusy(false);showStatus(message);});}});
  }catch(Exception error){showStatus(error.getMessage());}
 }
 private void switchFacing(){if(busy)return;int next=facing==CameraCharacteristics.LENS_FACING_BACK?CameraCharacteristics.LENS_FACING_FRONT:CameraCharacteristics.LENS_FACING_BACK;try{if(engine.lenses(next).isEmpty()){showStatus("另一侧摄像头不支持 RAW");return;}facing=next;zoom=1;openCamera();}catch(Exception error){showStatus(error.getMessage());}}
 private void setZoom(float value){if(busy)return;zoom=zoomPolicy.clamp(value);zoomControl.update(zoom);if(!lenses.isEmpty()&&lens!=lenses.get(zoomPolicy.lensIndex(zoom))){openCamera();return;}updateControls();}
 private void updateControls(){if(camera==null)return;Range<Integer> range=camera.get(CameraCharacteristics.CONTROL_AE_COMPENSATION_RANGE);android.util.Rational step=camera.get(CameraCharacteristics.CONTROL_AE_COMPENSATION_STEP);float unit=step==null?.1f:step.floatValue();float low=range==null?0:range.getLower()*unit,high=range==null?0:range.getUpper()*unit;zoomControl.updateControls(kelvin,ev,low,high,unit,true);engine.controls(zoomPolicy.cropRatio(zoom),ev,kelvin);refresh();}
 private void refresh(){if(srButton==null)return;boolean sr=CapturePreferences.sr(this),raw=CapturePreferences.retainRaw(this);srButton.setImageDrawable(new CameraUi.Glyph(sr?"sr":"sr-off",sr?CameraUi.ACTIVE_YELLOW:ui.ink));srButton.setSelected(sr);srButton.setContentDescription("JSFR-SR 超分，"+(sr?"开启":"关闭"));rawButton.setImageResource(raw?R.drawable.capture_raw:R.drawable.capture_raw_off);rawButton.setSelected(raw);rawButton.setContentDescription("保存 RAW 原片，"+(raw?"开启":"关闭"));
  int timer=CapturePreferences.get(this).getInt("timer",0);timerButton.setImageResource(R.drawable.capture_timer);timerButton.setColorFilter(timer>0?CameraUi.ACTIVE_YELLOW:ui.ink);timerButton.setContentDescription(timer==0?"定时拍摄关闭":timer+"秒定时拍摄");
  grid.setVisibility(CapturePreferences.get(this).getBoolean("grid",false)?View.VISIBLE:View.GONE);level.setActive(resumed&&CapturePreferences.get(this).getBoolean("level",false));boolean supported=camera!=null&&Boolean.TRUE.equals(camera.get(CameraCharacteristics.FLASH_INFO_AVAILABLE));if(!supported)flash=false;ui.flashState(flashButton,flash,supported);
 }
 private void more(){
  LinearLayout content=new LinearLayout(this);content.setGravity(Gravity.CENTER);content.setPadding(dp(6),dp(6),dp(6),dp(6));content.setBackground(ui.shape(ui.panel,16,ui.line));
  PopupWindow popup=new PopupWindow(content,-2,-2,true);popup.setBackgroundDrawable(ui.shape(ui.panel,16,ui.line));popup.setOutsideTouchable(true);popup.setElevation(dp(8));
  ImageButton lines=ui.icon("grid","网格线"),horizon=ui.icon("level","水平仪"),settings=ui.icon("gear","进入设置");
  Runnable states=()->{ui.menuIconState(lines,"grid","网格线",CapturePreferences.get(this).getBoolean("grid",false));ui.menuIconState(horizon,"level","水平仪",CapturePreferences.get(this).getBoolean("level",false));ui.menuIconState(settings,"gear","进入设置",false);};
  for(ImageButton button:new ImageButton[]{lines,horizon,settings})content.addView(button,new LinearLayout.LayoutParams(dp(48),dp(48)));
  lines.setOnClickListener(v->{CapturePreferences.get(this).edit().putBoolean("grid",!CapturePreferences.get(this).getBoolean("grid",false)).apply();refresh();states.run();});
  horizon.setOnClickListener(v->{CapturePreferences.get(this).edit().putBoolean("level",!CapturePreferences.get(this).getBoolean("level",false)).apply();refresh();states.run();});
  settings.setOnClickListener(v->{popup.dismiss();startActivity(new Intent(this,SettingsActivity.class));});states.run();popup.showAsDropDown(moreButton,-dp(112),dp(4));
 }

 private void setBusy(boolean value){busy=value;for(View v:controls)v.setEnabled(!value);shutter.setEnabled(!value&&ready);if(camera!=null&&!Boolean.TRUE.equals(camera.get(CameraCharacteristics.FLASH_INFO_AVAILABLE)))flashButton.setEnabled(false);}
 private void showStatus(String message){status.setText(message==null?"处理失败":message);status.setVisibility(View.VISIBLE);}
 private void requestCapture(){if(busy||!ready||countdown>0)return;int timer=CapturePreferences.get(this).getInt("timer",0);if(timer==0){capture();return;}countdown=timer;setBusy(true);Runnable tick=new Runnable(){public void run(){if(!resumed){countdown=0;setBusy(false);return;}if(countdown==0){capture();return;}showStatus(String.valueOf(countdown--));main.postDelayed(this,1000);}};tick.run();}
 private void capture(){
  CapturePreferences.get(this).edit().remove("last_error").apply();
  setBusy(true);showStatus("正在拍摄…");if(CapturePreferences.get(this).getBoolean("sound",true))sound.play(MediaActionSound.SHUTTER_CLICK);
  final CaptureEngine.Lens shotLens=lens;final int mode=CapturePreferences.sr(this)&&!flash?CapturePreferences.mode(this):0,count=mode==0?1:mode==1?10:14,turn=rotation;final float crop=zoomPolicy.cropRatio(zoom);final boolean front=facing==CameraCharacteristics.LENS_FACING_FRONT;final PhotoSaveFormat format=PhotoSaveFormat.selected(this);
  File directory=new File(getExternalFilesDir(null),"captures");if(!directory.isDirectory()&&!directory.mkdirs()){setBusy(false);showStatus("无法创建照片目录");return;}
  engine.shoot(count,CapturePreferences.retainRaw(this),directory,flash,new CaptureEngine.ShotListener(){
   public void error(String message){CapturePreferences.get(MainActivity.this).edit().putString("last_error",message==null?"Capture failed":message).apply();runOnUiThread(()->{setBusy(false);showStatus(message);});}
   public void captured(List<CaptureEngine.Frame> frames,int width,int height,int cfa,int white,float[] wb,float[] matrix,float[] lens,int lw,int lh,File dng){worker.execute(()->{
    try{
     int n=frames.size();ByteBuffer[] raw=new ByteBuffer[n];long[] times=new long[n],exposures=new long[n];int[] iso=new int[n];float[] blacks=new float[n*4];for(int i=0;i<n;i++){CaptureEngine.Frame f=frames.get(i);raw[i]=f.raw;times[i]=f.timestamp;exposures[i]=f.exposure;iso[i]=f.iso;System.arraycopy(f.black,0,blacks,i*4,4);}frames.clear();
     NativeBridge.Result result=NativeBridge.render(getAssets(),raw,times,exposures,iso,width,height,cfa,white,blacks,wb,matrix,lens,lw,lh,n==count?mode:0,value->{if(!isDestroyed())runOnUiThread(()->showStatus((mode==0?"正在显影":"SR 正在处理")+" · "+value+"%"));});
     Bitmap image=result.bitmap;
     if(crop>1.001f){int cw=Math.max(1,Math.round(image.getWidth()/crop)),ch=Math.max(1,Math.round(image.getHeight()/crop));Bitmap cut=Bitmap.createBitmap(image,(image.getWidth()-cw)/2,(image.getHeight()-ch)/2,cw,ch);if(cut!=image)image.recycle();image=cut;}
     Matrix transform=new Matrix();transform.postRotate(turn);if(front)transform.postScale(-1,1);Bitmap oriented=Bitmap.createBitmap(image,0,0,image.getWidth(),image.getHeight(),transform,true);if(oriented!=image)image.recycle();image=oriented;
     File file=new File(directory,"IMG_"+System.currentTimeMillis()+"."+format.extension);format.write(image,file,95);Uri uri=publish(file,format);lastPhoto=uri;lastFile=file;
     CapturePreferences.get(MainActivity.this).edit().putString("last_file",file.getAbsolutePath()).putString("last_uri",uri==null?"":uri.toString()).apply();
     try(FileWriter writer=new FileWriter(new File(directory,"last_capture.txt"))){writer.write(result.report);writer.write("cameraLogicalId="+shotLens.id+"\ncameraPhysicalId="+shotLens.physicalId+"\ncameraEquivalentMm="+shotLens.equivalent+"\n");writer.write("saved="+file.getName()+"\nwidth="+image.getWidth()+"\nheight="+image.getHeight()+"\n");}
     int side=512;Bitmap thumb=Bitmap.createScaledBitmap(image,Math.max(1,image.getWidth()*side/Math.max(image.getWidth(),image.getHeight())),Math.max(1,image.getHeight()*side/Math.max(image.getWidth(),image.getHeight())),true);if(thumb!=image)image.recycle();
     final boolean applied=result.report.contains("srApplied=true\n");runOnUiThread(()->{thumbnail.setImageBitmap(thumb);setBusy(false);showStatus(mode==0?"照片已保存":applied?"SR 超分照片已保存":"SR 未应用，已保存单张照片");});
    }catch(Throwable error){CapturePreferences.get(MainActivity.this).edit().putString("last_error",String.valueOf(error)).apply();runOnUiThread(()->{setBusy(false);showStatus("照片处理失败："+error.getMessage());});}
   });}
  });
 }
 private Uri publish(File file,PhotoSaveFormat format)throws IOException {
  ContentValues values=new ContentValues();values.put(MediaStore.Images.Media.DISPLAY_NAME,file.getName());values.put(MediaStore.Images.Media.MIME_TYPE,format.mime);values.put(MediaStore.Images.Media.DATE_TAKEN,System.currentTimeMillis());
  if(Build.VERSION.SDK_INT>=29){values.put(MediaStore.Images.Media.RELATIVE_PATH,"Pictures/SRDemo");values.put(MediaStore.Images.Media.IS_PENDING,1);}else{File publicDirectory=new File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_PICTURES),"SRDemo");if(!publicDirectory.isDirectory()&&!publicDirectory.mkdirs())throw new IOException("无法创建相册目录");values.put(MediaStore.Images.Media.DATA,new File(publicDirectory,file.getName()).getAbsolutePath());}
  Uri uri=getContentResolver().insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI,values);if(uri==null)throw new IOException("无法创建相册照片");
  try(InputStream input=new FileInputStream(file);OutputStream output=getContentResolver().openOutputStream(uri)){if(output==null)throw new IOException("相册不可写");byte[] buffer=new byte[65536];int n;while((n=input.read(buffer))>=0)output.write(buffer,0,n);}
  catch(IOException error){getContentResolver().delete(uri,null,null);throw error;}
  if(Build.VERSION.SDK_INT>=29){values.clear();values.put(MediaStore.Images.Media.IS_PENDING,0);getContentResolver().update(uri,values,null,null);}return uri;
 }
 private void restorePhoto(){String path=CapturePreferences.get(this).getString("last_file",""),uri=CapturePreferences.get(this).getString("last_uri","");if(!path.isEmpty()){lastFile=new File(path);BitmapFactory.Options options=new BitmapFactory.Options();options.inSampleSize=8;Bitmap bitmap=BitmapFactory.decodeFile(path,options);if(bitmap!=null)thumbnail.setImageBitmap(bitmap);}if(!uri.isEmpty())lastPhoto=Uri.parse(uri);}
 private void viewPhoto(){if(lastPhoto!=null){try{startActivity(new Intent(Intent.ACTION_VIEW).setDataAndType(lastPhoto,"image/*").addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION));return;}catch(ActivityNotFoundException ignored){}}if(lastFile!=null){BitmapFactory.Options options=new BitmapFactory.Options();options.inSampleSize=4;Bitmap image=BitmapFactory.decodeFile(lastFile.getAbsolutePath(),options);ImageView view=new ImageView(this);view.setImageBitmap(image);view.setAdjustViewBounds(true);new AlertDialog.Builder(this).setView(view).setPositiveButton("关闭",null).show();}}
}
