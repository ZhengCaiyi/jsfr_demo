package com.example.rawsoftwareisp;

import android.content.Context;
import android.graphics.Bitmap;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.os.Build;
import androidx.heifwriter.HeifWriter;
import java.io.*;

/** The file extension, media type and bytes always describe the same encoding. */
enum PhotoSaveFormat {
    JPG("jpg","image/jpeg","JPG"), HEIC("heic","image/heic","HEIC");
    static final String KEY="photo_save_format";
    final String extension,mime,title;
    PhotoSaveFormat(String extension,String mime,String title){this.extension=extension;this.mime=mime;this.title=title;}
    static PhotoSaveFormat selected(Context c){return "heic".equals(CapturePreferences.get(c).getString(KEY,"jpg"))?HEIC:JPG;}
    static PhotoSaveFormat forName(String name){return name!=null&&(name.toLowerCase(java.util.Locale.ROOT).endsWith(".heic")||name.toLowerCase(java.util.Locale.ROOT).endsWith(".heif"))?HEIC:JPG;}
    static boolean supportsHeic(){
        if(Build.VERSION.SDK_INT<28)return false;
        try{for(MediaCodecInfo codec:new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos())if(codec.isEncoder())for(String type:codec.getSupportedTypes())if(type.equalsIgnoreCase("video/hevc")||type.equalsIgnoreCase("image/vnd.android.heic"))return true;}catch(RuntimeException ignored){}
        return false;
    }
    File destination(File file){String name=file.getName();int dot=name.lastIndexOf('.');return new File(file.getParentFile(),(dot<0?name:name.substring(0,dot))+"."+extension);}
    void write(Bitmap bitmap,File output,int jpegQuality)throws IOException {
        File temporary=new File(output.getParentFile(),"."+output.getName()+"-"+java.util.UUID.randomUUID()+".tmp");
        try {
            if(this==HEIC){
                if(!supportsHeic())throw new IOException("此设备不支持 HEIC 编码，请在设置中选择 JPG");
                Encoder28.write(bitmap,temporary);
            }else try(FileOutputStream stream=new FileOutputStream(temporary)){
                if(!bitmap.compress(Bitmap.CompressFormat.JPEG,jpegQuality,stream))throw new IOException("JPG 编码失败");stream.getFD().sync();
            }
            if(temporary.length()==0||!temporary.renameTo(output))throw new IOException("无法提交照片文件");
        }finally{temporary.delete();}
    }
    private static final class Encoder28 {
        static void write(Bitmap bitmap,File output)throws IOException {
            try(HeifWriter writer=new HeifWriter.Builder(output.getAbsolutePath(),bitmap.getWidth(),bitmap.getHeight(),HeifWriter.INPUT_MODE_BITMAP)
                    .setQuality(90).setGridEnabled(true).setMaxImages(1).build()){
                writer.start();writer.addBitmap(bitmap);writer.stop(30_000);
            }catch(Exception error){throw new IOException("HEIC 编码失败："+error.getMessage(),error);}
        }
    }
}
