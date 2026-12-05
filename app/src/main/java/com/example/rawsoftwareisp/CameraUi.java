package com.example.rawsoftwareisp;

import android.content.Context;
import android.graphics.*;
import android.graphics.drawable.*;
import android.view.*;
import android.widget.*;
import java.io.InputStream;
import java.util.*;
import java.util.concurrent.*;

/** Native UI primitives; the capture pipeline and camera device stay in MainActivity. */
final class CameraUi {
  final Context context;
  final int bg, panel, ink, muted, line, soft, accent;
  CameraUi(Context context) {
    this.context = context;
    bg = 0xFF0C0E0D;
    panel = 0xFF1B1E1B;
    ink = 0xFFECEEE6;
    muted = 0xFFB5BBAE;
    line = 0xFF363C33;
    soft = 0xFF2B3029;
    accent = 0xFFE0B581;
  }

  static final int ACTIVE_YELLOW=0xFFFFD65C;

  GradientDrawable circle(int fill,int stroke) {
    GradientDrawable d=new GradientDrawable();
    d.setShape(GradientDrawable.OVAL);
    d.setColor(fill);
    d.setStroke(dp(1),stroke);
    return d;
  }

  int dp(float x) {
    return Math.round(x * context.getResources().getDisplayMetrics().density);
  }

  GradientDrawable shape(int color, int radius, int stroke) {
    GradientDrawable d = new GradientDrawable();
    d.setColor(color);
    d.setCornerRadius(dp(radius));
    if (stroke != 0) d.setStroke(dp(1), stroke);
    return d;
  }

  TextView text(String value, int size, int color) {
    TextView t = new TextView(context);
    t.setText(DisplayText.clean(value));
    t.setTextSize(size);
    t.setTextColor(color);
    t.setFontFeatureSettings("tnum");
    return t;
  }

  Button button(String value) {
    Button b = new Button(context);
    b.setText(DisplayText.clean(value));
    b.setTextSize(12);
    b.setTextColor(ink);
    b.setAllCaps(false);
    b.setStateListAnimator(null);
    b.setElevation(0);
    b.setMinWidth(0);
    b.setMinimumWidth(0);
    b.setMinHeight(0);
    b.setMinimumHeight(0);
    b.setPadding(dp(10), 0, dp(10), 0);
    b.setBackground(shape(soft, 9, 0));
    return b;
  }

  ImageButton icon(String name, String label) {
    ImageButton b = new ImageButton(context);
    b.setImageDrawable(new Glyph(name, ink));
    b.setScaleType(ImageView.ScaleType.FIT_CENTER);
    b.setContentDescription(DisplayText.clean(label));
    b.setBackgroundResource(android.R.drawable.list_selector_background);
    b.setPadding(dp(14), dp(14), dp(14), dp(14));
    return b;
  }

  void iconState(ImageButton button,String name,boolean active){
    button.setSelected(active);button.setAlpha(1f);
    if("timer".equals(name)){
      button.setImageResource(R.drawable.capture_timer);
      button.setColorFilter(ink);
    } else button.setImageDrawable(new Glyph(name,active?ink:muted));
    StateListDrawable background=new StateListDrawable();
    background.addState(new int[]{android.R.attr.state_pressed},shape(soft,10,0));
    background.addState(new int[]{},shape(active?soft:0x00000000,10,0));
    button.setBackground(new InsetDrawable(background,dp(7)));
    // Replacing the background can overwrite padding; retain the 20 dp icon viewport.
    button.setPadding(dp(14),dp(14),dp(14),dp(14));
  }

  void flashState(ImageButton button, boolean active, boolean supported) {
    button.setImageResource(active ? R.drawable.capture_zap : R.drawable.capture_zap_off);
    button.setColorFilter(active ? ACTIVE_YELLOW : ink);
    button.setBackground(circle(active ? 0xFF342D23 : panel,line));
    int inset=dp(active?12.5f:9.5f);
    button.setPadding(inset,inset,inset,inset);
    button.setAlpha(supported?1f:.35f);
    button.setContentDescription(!supported?"当前镜头不支持闪光灯":active?"闪光灯开启":"闪光灯关闭");
  }

  void menuIconState(ImageButton button, String glyph, String label, boolean active) {
    button.setImageDrawable(new Glyph(glyph, active ? panel : muted));
    button.setSelected(active);
    button.setContentDescription(label);
    button.setTooltipText(label);
    StateListDrawable background = new StateListDrawable();
    background.addState(new int[]{android.R.attr.state_pressed}, shape(soft, 17, 0));
    background.addState(new int[]{}, shape(active ? ink : Color.TRANSPARENT, 17, 0));
    button.setBackground(new InsetDrawable(background,dp(7)));
    button.setPadding(dp(14),dp(14),dp(14),dp(14));
  }

  static final class Glyph extends Drawable {
    final String name;
    final Paint p = new Paint(3);

    Glyph(String name, int color) {
      this.name = name;
      p.setColor(color);
      p.setStyle(Paint.Style.STROKE);
      p.setStrokeWidth(1.5f);
      p.setStrokeCap(Paint.Cap.ROUND);
      p.setStrokeJoin(Paint.Join.ROUND);
    }

    void l(Canvas c, float a, float b, float x, float y) {
      c.drawLine(a, b, x, y, p);
    }

    @Override
    public void draw(Canvas canvas) {
      Rect b = getBounds();
      canvas.save();
      canvas.translate(b.left, b.top);
      if ("sr".equals(name) || "sr-off".equals(name)) {
        float size = Math.min(b.width(), b.height());
        canvas.translate((b.width()-size)/2f, (b.height()-size)/2f);
        canvas.scale(size/24f, size/24f);
      } else canvas.scale(b.width() / 24f, b.height() / 24f);
      switch (name) {
        case "sr-off":
        case "sr":
          int srLayer = canvas.saveLayer(0,0,24,24,null);
          // Match RAW's visible badge (32 x 19 dp, 1 dp stroke).
          // Text uses FILL; reset before every outline on repeated redraws.
          p.setStyle(Paint.Style.STROKE);
          p.setStrokeWidth(.6f);
          canvas.drawRoundRect(2.7f,6.6f,21.3f,17.4f,2.25f,2.25f,p);
          p.setStyle(Paint.Style.FILL);
          p.setTextSize(6.6f);
          p.setTypeface(android.graphics.Typeface.create("sans-serif-medium", android.graphics.Typeface.NORMAL));
          p.setTextAlign(Paint.Align.CENTER);
          canvas.drawText("SR",12,14.4f,p);
          p.setStyle(Paint.Style.STROKE);
          if ("sr-off".equals(name)) {
            // A transparent gap keeps the off slash readable through the letters.
            p.setStrokeWidth(1.6f);
            p.setXfermode(new android.graphics.PorterDuffXfermode(android.graphics.PorterDuff.Mode.CLEAR));
            l(canvas,1.65f,5.55f,22.35f,18.45f);
            p.setXfermode(null);
            p.setStrokeWidth(.6f);
            l(canvas,1.65f,5.55f,22.35f,18.45f);
          }
          canvas.restoreToCount(srLayer);
          break;
        case "night-off-slash":
          p.setStrokeWidth(.8f);l(canvas,7.7f,7.7f,16.3f,16.3f);break;
        case "level":
          l(canvas,2,12,8,12);l(canvas,16,12,22,12);
          l(canvas,12,3,12,7);l(canvas,12,17,12,21);
          canvas.drawCircle(12,12,4,p);
          break;
        case "gear":
          Path gear = new Path();
          for(int i=0;i<32;i++) {
            double a=i*Math.PI/16;
            float radius=i%4==1||i%4==2?10:7.8f;
            float x=12+radius*(float)Math.cos(a),y=12+radius*(float)Math.sin(a);
            if(i==0)gear.moveTo(x,y);else gear.lineTo(x,y);
          }
          gear.close();canvas.drawPath(gear,p);canvas.drawCircle(12,12,3,p);
          break;
        case "more":
          p.setStyle(Paint.Style.FILL);
          for (int x : new int[] {5,12,19}) canvas.drawCircle(x,12,1.6f,p);
          break;
        case "grid":
          for (int i = 1; i < 3; i++) {
            l(canvas, 3 + i * 6, 3, 3 + i * 6, 21);
            l(canvas, 3, 3 + i * 6, 21, 3 + i * 6);
          }
          canvas.drawRect(3, 3, 21, 21, p);
          break;
        case "timer":
          canvas.drawCircle(12, 13, 8, p);
          l(canvas, 10, 2, 14, 2);
          l(canvas, 12, 13, 12, 8);
          l(canvas, 12, 13, 16, 15);
          break;
        case "settings":
          for (int y : new int[] {6, 12, 18}) l(canvas, 3, y, 21, y);
          l(canvas, 8, 3, 8, 9);
          l(canvas, 16, 9, 16, 15);
          l(canvas, 10, 15, 10, 21);
          break;
        case "thermometer":
          canvas.drawRoundRect(9, 2, 15, 16, 3, 3, p);
          canvas.drawCircle(12, 18, 4, p);l(canvas,12,8,12,19);break;
        case "reset":
          canvas.drawArc(4,4,20,20,-180,315,false,p);
          l(canvas,4,6,4,12);l(canvas,4,12,10,12);break;
        case "check":
          l(canvas,4,12,10,18);l(canvas,10,18,20,6);break;
        case "sun":
          canvas.drawCircle(12,12,4,p);
          for(int i=0;i<8;i++){double a=i*Math.PI/4;l(canvas,12+7*(float)Math.cos(a),12+7*(float)Math.sin(a),12+10*(float)Math.cos(a),12+10*(float)Math.sin(a));}break;
        case "flash":
        case "flash-on":
        case "flash-off":
          Path path = new Path();
          path.moveTo(13, 2);
          path.lineTo(5, 13);
          path.lineTo(11, 13);
          path.lineTo(10, 22);
          path.lineTo(20, 10);
          path.lineTo(13, 10);
          path.close();
          if ("flash-on".equals(name)) p.setStyle(Paint.Style.FILL);
          canvas.drawPath(path, p);
          p.setStyle(Paint.Style.STROKE);
          if ("flash-off".equals(name)) l(canvas, 3, 3, 21, 21);
          break;
        case "photo":
          canvas.drawRoundRect(3, 3, 21, 21, 3, 3, p);
          canvas.drawCircle(8, 8, 2, p);
          l(canvas, 3, 18, 10, 11);
          l(canvas, 10, 11, 14, 15);
          l(canvas, 14, 15, 17, 12);
          l(canvas, 17, 12, 21, 16);
          break;
        case "back":
          l(canvas, 14, 5, 7, 12);
          l(canvas, 7, 12, 14, 19);
          break;
        case "return":
          l(canvas, 5, 5, 18, 18);
          l(canvas, 18, 18, 18, 9);
          l(canvas, 18, 18, 9, 18);
          break;
        case "switch":
          canvas.drawRoundRect(3, 6, 21, 19, 3, 3, p);
          l(canvas, 7, 11, 14, 11);
          l(canvas, 14, 11, 12, 9);
          l(canvas, 17, 15, 10, 15);
          l(canvas, 10, 15, 12, 17);
          break;
        default:
          canvas.drawRoundRect(3, 6, 21, 20, 3, 3, p);
          canvas.drawCircle(12, 13, 4, p);
          l(canvas, 8, 6, 9, 3);
          l(canvas, 9, 3, 15, 3);
          l(canvas, 15, 3, 16, 6);
      }
      canvas.restore();
    }

    @Override
    public void setAlpha(int alpha) {
      p.setAlpha(alpha);
      invalidateSelf();
    }

    @Override
    public void setColorFilter(ColorFilter f) {
      p.setColorFilter(f);
      invalidateSelf();
    }

    @Override
    public int getOpacity() {
      return PixelFormat.TRANSLUCENT;
    }
  }

  static final class Grid extends View {
    final Paint p = new Paint(3);

    Grid(Context c) {
      super(c);
      setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
      p.setColor(0x38FFFFFF);
      p.setStrokeWidth(c.getResources().getDisplayMetrics().density * .5f);
      setClickable(false);
    }

    @Override
    protected void onDraw(Canvas c) {
      for (int i = 1; i < 3; i++) {
        c.drawLine(getWidth() * i / 3f, 0, getWidth() * i / 3f, getHeight(), p);
        c.drawLine(0, getHeight() * i / 3f, getWidth(), getHeight() * i / 3f, p);
      }
    }
  }
}
