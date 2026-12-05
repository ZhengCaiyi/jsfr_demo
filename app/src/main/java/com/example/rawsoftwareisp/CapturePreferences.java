package com.example.rawsoftwareisp;
import android.content.Context;
import android.content.SharedPreferences;
final class CapturePreferences {
 static SharedPreferences get(Context context){return context.getSharedPreferences("sr_demo_settings",Context.MODE_PRIVATE);}
 static boolean sr(Context c){return get(c).getBoolean("sr",false);}
 static int mode(Context c){return get(c).getInt("sr_mode",1)==2?2:1;}
 static int frames(Context c){return !sr(c)?1:mode(c)==1?10:14;}
 static boolean retainRaw(Context c){return get(c).getBoolean("retain_raw",false);}
 private CapturePreferences(){}
}
