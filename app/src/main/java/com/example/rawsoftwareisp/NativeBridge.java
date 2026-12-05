package com.example.rawsoftwareisp;
import android.content.res.AssetManager;
import android.graphics.Bitmap;
import java.nio.ByteBuffer;
final class NativeBridge {
 static {System.loadLibrary("sr_demo");}
 interface Progress {void onProgress(int value);}
 static final class Result {
  final Bitmap bitmap;final int width,height;final String report;
  Result(Bitmap bitmap,int width,int height,String report){this.bitmap=bitmap;this.width=width;this.height=height;this.report=report;}
 }
 static native Result render(AssetManager assets,ByteBuffer[] frames,long[] times,long[] exposures,int[] isos,
 int width,int height,int cfa,int white,float[] blacks,float[] wb,float[] matrix,float[] lens,int lensWidth,int lensHeight,int mode,Progress progress);
 private NativeBridge(){}
}
