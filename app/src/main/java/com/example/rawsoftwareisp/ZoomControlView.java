package com.example.rawsoftwareisp;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.graphics.LinearGradient;
import android.graphics.Shader;
import android.widget.HorizontalScrollView;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Locale;

/** A compact optical-node strip and a drag-operated rotating dial, sharing one total zoom value. */
final class ZoomControlView extends FrameLayout {
    interface Listener { void onZoom(float zoom); void onFinish(); void onTemperature(int kelvin); void onExposure(float ev); }
    private final Listener listener;
    private final CameraUi ui;
    private final LinearLayout strip;
    private final HorizontalScrollView zoomScroller;
    private final Dial dial;
    private final Button current;
    private final ControlButton temperatureButton, exposureButton;
    private final FrameLayout adjustment;
    private final AdjustmentSlider slider;
    private final TextView adjustmentValue;
    private float captureOffset,effectiveEv;
    private int mode, kelvin;
    private float ev, minEv, maxEv, evStep = .1f;
    private boolean temperatureSupported;
    private final ArrayList<Button> points = new ArrayList<>();
    private ZoomPolicy policy = new ZoomPolicy(new float[]{1f});
    private float zoom=1f, mainEquivalentMm=0;
    private int labelRotation;
    private boolean expanded;
    private final ViewfinderBackdrop backdrop;
    private final LinearLayout shortcuts;
    private final Runnable autoCollapse = () -> setExpanded(false);
    ZoomControlView(Context context, FrameLayout finder, ViewfinderBackdrop backdrop, View flash, View facing, Listener listener) {
        super(context); this.listener=listener;this.backdrop=backdrop;ui=new CameraUi(context);
        setClipChildren(false);setClipToPadding(false);setPadding(dp(12),0,dp(12),0);
        strip=new LinearLayout(context);strip.setGravity(Gravity.CENTER);
        zoomScroller=new OpticalStrip(context);zoomScroller.setHorizontalScrollBarEnabled(false);zoomScroller.setFillViewport(false);
        GradientDrawable bg=new GradientDrawable();bg.setColor(0xD6101411);bg.setStroke(dp(1),0x30FFFFFF);bg.setCornerRadius(dp(24));
        strip.setPadding(dp(3),0,dp(3),0);
        zoomScroller.setHorizontalScrollBarEnabled(false);
        zoomScroller.setBackground(new android.graphics.drawable.InsetDrawable(bg, 0, dp(4), 0, dp(4)));
        zoomScroller.setPadding(dp(1),0,dp(1),0);
        zoomScroller.setClipToOutline(true);
        zoomScroller.addView(strip,new LinearLayout.LayoutParams(-2,-1));
        LayoutParams stripParams = new LayoutParams(-2,dp(44),Gravity.BOTTOM|Gravity.CENTER_HORIZONTAL);
        stripParams.bottomMargin=dp(16);
        // Reserve symmetric space so wide lens lists scroll clear of the night button.
        stripParams.leftMargin=stripParams.rightMargin=dp(58);
        finder.addView(zoomScroller,stripParams);
        backdrop.followZoomStrip(zoomScroller, dp(4));
        current=button();current.setOnClickListener(v->setExpanded(!expanded));
        dial=new Dial(context);dial.setVisibility(GONE);
        finder.addView(dial,new LayoutParams(-1,dp(180),Gravity.BOTTOM));
        temperatureButton=controlButton("thermometer");
        exposureButton=controlButton("sun");
        shortcuts=new LinearLayout(context);
        shortcuts.setGravity(Gravity.CENTER_VERTICAL);
        for(View key : new View[]{temperatureButton,flash,facing,exposureButton}){
            FrameLayout slot=new FrameLayout(context);
            slot.addView(key,new LayoutParams(dp(49),dp(49),Gravity.CENTER));
            shortcuts.addView(slot,new LinearLayout.LayoutParams(0,LayoutParams.MATCH_PARENT,1));
        }
        addView(shortcuts,new LayoutParams(-1,LayoutParams.MATCH_PARENT,Gravity.CENTER));
        temperatureButton.setOnClickListener(v->{
            if(mode==0){setMode(1);return;}
            if(mode==1)listener.onTemperature(0);else listener.onExposure(0);
            temperatureButton.announceForAccessibility(mode==1?"已恢复自动白平衡":"曝光补偿已归零");
        });
        exposureButton.setOnClickListener(v->setMode(mode==0?2:0));
        adjustment=new FrameLayout(context);
        slider=new AdjustmentSlider(context);
        adjustment.addView(slider,new LayoutParams(-1,dp(54),Gravity.TOP));
        adjustmentValue=new TextView(context);adjustmentValue.setTextSize(android.util.TypedValue.COMPLEX_UNIT_DIP,9);adjustmentValue.setIncludeFontPadding(false);adjustmentValue.setTextColor(ui.ink);
        adjustmentValue.setGravity(Gravity.LEFT|Gravity.CENTER_VERTICAL);
        adjustmentValue.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        LayoutParams valueParams=new LayoutParams(-2,dp(12),Gravity.TOP|Gravity.LEFT);
        valueParams.leftMargin=dp(62);valueParams.topMargin=dp(28);addView(adjustmentValue,valueParams);
        LayoutParams adjustmentParams=new LayoutParams(-1,dp(54),Gravity.CENTER);
        adjustmentParams.leftMargin=dp(53);adjustmentParams.rightMargin=dp(53);
        addView(adjustment,adjustmentParams);adjustment.setVisibility(GONE);
        setPolicy(policy,0);updateControls(0,0,0,0,.1f,false);
    }

    private ControlButton controlButton(String icon){
        ControlButton b=new ControlButton(getContext(),icon);b.setTextSize(android.util.TypedValue.COMPLEX_UNIT_DIP,10);b.setAllCaps(false);
        b.setMinWidth(0);b.setMinimumWidth(0);b.setMinHeight(0);b.setMinimumHeight(0);
        b.setPadding(0,0,0,0);b.setStateListAnimator(null);b.setLetterSpacing(0);return b;
    }
    private final class ControlButton extends Button {
        private android.graphics.drawable.Drawable artwork;
        private String icon;
        private final Paint labelPaint=new Paint(Paint.ANTI_ALIAS_FLAG);
        ControlButton(Context context,String icon){super(context);setIcon(icon);}
        void setIcon(String value){
            if(value.equals(icon))return;
            icon=value;
            int resource=switch(value){
                case "thermometer" -> R.drawable.capture_thermometer;
                case "sun" -> R.drawable.capture_sun;
                case "reset" -> R.drawable.capture_rotate_ccw;
                default -> R.drawable.capture_check;
            };
            artwork=getContext().getDrawable(resource).mutate();
        }
        @Override protected void onDraw(Canvas canvas){
            float cx=getWidth()/2f,cy=getHeight()/2f;
            artwork.setTint(getCurrentTextColor());
            boolean hasValue = getText().length() > 0;
            int halfSize = dp(hasValue ? 10 : 8);
            int iconCenterY = Math.round(cy) - (hasValue ? dp(7) : 0);
            artwork.setBounds(Math.round(cx)-halfSize,iconCenterY-halfSize,Math.round(cx)+halfSize,iconCenterY+halfSize);
            artwork.draw(canvas);
            labelPaint.setColor((this==temperatureButton ? kelvin!=0 : ev!=0) ? CameraUi.ACTIVE_YELLOW : getCurrentTextColor());labelPaint.setTextSize(getTextSize());
            labelPaint.setTypeface(getTypeface());labelPaint.setTextAlign(Paint.Align.CENTER);
            canvas.drawText(getText().toString(),cx,cy+dp(13.5f),labelPaint);
        }
    }
    private void setMode(int value){
        mode=value;setExpanded(false);
        adjustment.setVisibility(mode==0?GONE:VISIBLE);
        if(mode!=0){adjustment.setAlpha(0);adjustment.setTranslationY(dp(4));adjustment.animate().alpha(1).translationY(0).setDuration(140).start();}
    }
    void updateControls(int temperature,float exposure,float minimum,float maximum,float step,boolean supported){
        updateControls(temperature,exposure,minimum,maximum,step,supported,0,exposure);
    }
    void updateControls(int temperature,float exposure,float minimum,float maximum,float step,boolean supported,float offset,float effective){
        offset=0;effective=exposure;
        captureOffset=offset;effectiveEv=effective;
        kelvin=temperature;ev=exposure;minEv=minimum;maxEv=maximum;evStep=Math.max(.01f,step);temperatureSupported=supported;
        if((mode==1&&!supported)||(mode==2&&maximum<=minimum))setMode(0);
        refreshControls();
    }
    private void refreshControls(){
        if(temperatureButton==null)return;
        temperatureButton.setIcon(mode==0?"thermometer":"reset");
        exposureButton.setIcon(mode==0?"sun":"check");
        temperatureButton.setText(mode==0?(kelvin==0?"自动":kelvin+"K"):"");
        exposureButton.setText(mode==0?String.format(Locale.ROOT,"%+.1f",ev):"");
        temperatureButton.setContentDescription("色温，"+(kelvin==0?"自动":kelvin+" K")+"，轻点切换调节条");
        exposureButton.setContentDescription(captureOffset==0
                ?String.format(Locale.ROOT,"曝光 %+.1f EV，轻点切换调节条",ev)
                :String.format(Locale.ROOT,"用户曝光 %+.1f EV，镜头包 %+.1f EV，最终拍摄 %+.1f EV，轻点切换调节条",ev,captureOffset,effectiveEv));
        if(mode!=0){
            temperatureButton.setContentDescription(mode==1?"恢复自动白平衡":"曝光补偿归零");
            exposureButton.setContentDescription(mode==1?"确认白平衡并返回变焦":"确认曝光并返回变焦");
        }
        adjustmentValue.setVisibility(mode==0?GONE:VISIBLE);
        String label=mode==1?"白平衡 ":"曝光 ";
        String value=mode==1?(kelvin==0?"自动":kelvin+"K"):String.format(Locale.ROOT,"%+.1f EV",ev);
        android.text.SpannableString reading=new android.text.SpannableString(label+value);
        if(mode==1?kelvin!=0:ev!=0){
            reading.setSpan(new android.text.style.ForegroundColorSpan(CameraUi.ACTIVE_YELLOW),
                    label.length(),reading.length(),android.text.Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
        adjustmentValue.setText(reading);
        for(int i=1;i<=2;i++)shortcuts.getChildAt(i).setVisibility(mode==0?VISIBLE:GONE);
        for(int i:new int[]{0,3}){
            FrameLayout slot=(FrameLayout)shortcuts.getChildAt(i);
            LayoutParams lp=(LayoutParams)slot.getChildAt(0).getLayoutParams();
            int gravity=mode==0?Gravity.CENTER:(i==0?Gravity.LEFT:Gravity.RIGHT)|Gravity.CENTER_VERTICAL;
            int size = dp(mode == 0 ? 49 : 44);
            if (lp.gravity != gravity || lp.width != size) {
                lp.gravity = gravity;
                lp.width = lp.height = size;
                slot.getChildAt(0).setLayoutParams(lp);
            }
        }
        for(Button b:new Button[]{temperatureButton,exposureButton}){
            boolean selected=b==exposureButton && mode!=0;
            GradientDrawable bg=ui.circle(selected?ui.ink:ui.panel,selected?ui.ink:ui.line);
            b.setBackground(new android.graphics.drawable.InsetDrawable(bg,mode==0?0:dp(6)));
            b.setTextColor(selected?ui.panel:ui.ink);
            b.invalidate();
        }
        boolean canReset=mode==1?kelvin!=0:ev!=0;
        temperatureButton.setEnabled(isEnabled()&&(mode==0?temperatureSupported:canReset));
        exposureButton.setEnabled(isEnabled()&&(mode!=0||maxEv>minEv));
        temperatureButton.setAlpha(temperatureButton.isEnabled()?1f:.35f);exposureButton.setAlpha(exposureButton.isEnabled()?1f:.35f);
        slider.setContentDescription(mode==1?"手动色温，2000 至 10000 K":"曝光补偿");
        slider.invalidate();
    }
    private int dp(float v){return Math.round(v*getResources().getDisplayMetrics().density);}
    static String format(float ratio) {
        String s=String.format(Locale.ROOT,ratio<1?"%.2f":"%.1f",ratio);
        return s.replaceAll("0+$", "").replaceAll("\\.$", "")+"×";
    }
    private Button button(){
        Button b=new Button(getContext());b.setTextSize(android.util.TypedValue.COMPLEX_UNIT_DIP,12);b.setTypeface(android.graphics.Typeface.create("sans-serif",0));b.setAllCaps(false);b.setTextColor(ui.ink);
        b.setLetterSpacing(0);b.setTextScaleX(1.05f);
        b.setMinWidth(0);b.setMinimumWidth(0);b.setMinHeight(0);b.setMinimumHeight(0);b.setPadding(0,0,0,0);
        b.setBackgroundColor(0x00000000);b.setStateListAnimator(null);
        b.setOnLongClickListener(v->{beginGesture();return true;});return b;
    }
    void setLabelRotation(int degrees) {
        labelRotation=degrees;
        current.setRotation(degrees);
        temperatureButton.setRotation(degrees);exposureButton.setRotation(degrees);adjustmentValue.setRotation(degrees);
        for(Button point:points) point.setRotation(degrees);
        dial.invalidate();slider.invalidate();
    }
    void setPolicy(ZoomPolicy policy,float mainEquivalentMm){
        this.policy=policy;this.mainEquivalentMm=mainEquivalentMm;points.clear();strip.removeAllViews();
        for(float ratio:policy.opticalRatios){
            Button b=button();b.setTag(ratio);b.setOnClickListener(v->{
                if(!isEnabled())return;
                if(Math.abs(zoom-ratio)<.005f)setExpanded(!expanded);
                else {listener.onZoom(ratio);finishGesture();}
            });points.add(b);
        }
        update(zoom);
        setLabelRotation(labelRotation);
    }
    void update(float value){
        zoom=policy.clamp(value);strip.removeAllViews();int selected=policy.lensIndex(zoom);
        String displayed = format(zoom);
        boolean matchesNode = false;
        for(float ratio:policy.opticalRatios) if(format(ratio).equals(displayed)) matchesNode = true;
        for(int i=0;i<points.size();i++){
            Button button=points.get(i);float ratio=policy.opticalRatios[i];
            boolean active=format(ratio).equals(displayed);
            stylePoint(button,active?displayed:format(ratio),active);
            button.setContentDescription("光学焦段 "+format(ratio)+
                    (mainEquivalentMm>0?"，约 "+Math.round(ratio*mainEquivalentMm)+" 毫米":""));
            strip.addView(button,new LinearLayout.LayoutParams(dp(44),dp(44)));
            if(i==selected && !matchesNode){
                stylePoint(current,displayed,true);
                current.setContentDescription("当前倍率 "+displayed+"，展开变焦拨轮");
                strip.addView(current,new LinearLayout.LayoutParams(dp(44),dp(44)));
            }
        }
        dial.setContentDescription("变焦拨轮，当前 "+format(zoom)+"，范围 "+format(policy.minimum)+" 至 "+format(policy.maximum));dial.invalidate();
    }
    private void stylePoint(Button button,String label,boolean active){
        button.setText(label);button.setTextColor(active?0xFF151714:android.graphics.Color.WHITE);
        GradientDrawable circle=new GradientDrawable();circle.setShape(GradientDrawable.OVAL);
        circle.setColor(active?ui.ink:0x00000000);
        button.setBackground(new android.graphics.drawable.InsetDrawable(circle,dp(8),dp(8),dp(8),dp(8)));
        button.setPadding(0,0,0,0);button.setSingleLine(true);
        button.setSelected(active);button.setEnabled(isEnabled());
    }
    void setExpanded(boolean value){
        if(value && !isEnabled())return;removeCallbacks(autoCollapse);expanded=value;if(value)mode=0;zoomScroller.setVisibility(value?GONE:VISIBLE);if(adjustment!=null)adjustment.setVisibility(mode==0?GONE:VISIBLE);dial.setVisibility(value?VISIBLE:GONE);
        backdrop.invalidate();
        refreshControls();
    }
    void beginGesture(){mode=0;removeCallbacks(autoCollapse);setExpanded(true);}
    void finishGesture(){
        listener.onFinish();removeCallbacks(autoCollapse);
        if(expanded)postDelayed(autoCollapse,1000);
    }
    @Override protected void onDetachedFromWindow(){removeCallbacks(autoCollapse);super.onDetachedFromWindow();}

    @Override public void setEnabled(boolean enabled){super.setEnabled(enabled);dial.setEnabled(enabled);for(Button b:points)b.setEnabled(enabled);current.setEnabled(enabled);if(slider!=null){slider.setEnabled(enabled);refreshControls();}}
    /** A fitting strip scrubs zoom; a longer strip scrolls to reveal all optical stops. */
    private final class OpticalStrip extends HorizontalScrollView {
        private final int touchSlop;
        private float downX, downY, initialZoom;
        private boolean scrubbing;

        OpticalStrip(Context context) {
            super(context);
            touchSlop=ViewConfiguration.get(context).getScaledTouchSlop();
        }

        @Override public boolean onInterceptTouchEvent(MotionEvent e) {
            if (e.getActionMasked()==MotionEvent.ACTION_DOWN) {
                downX=e.getX();downY=e.getY();initialZoom=zoom;scrubbing=false;
            }
            if (!canScrollHorizontally(-1) && !canScrollHorizontally(1)
                    && ZoomControlView.this.isEnabled() && e.getActionMasked()==MotionEvent.ACTION_MOVE) {
                float delta=Math.abs(e.getX()-downX);
                if (delta>touchSlop && delta>Math.abs(e.getY()-downY)) {
                    scrubbing=true;
                    return true;
                }
            }
            return super.onInterceptTouchEvent(e);
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            if (!scrubbing) return super.onTouchEvent(e);
            if (e.getActionMasked()==MotionEvent.ACTION_MOVE) {
                listener.onZoom(policy.clamp((float)(initialZoom*Math.exp((downX-e.getX())/dp(95)))));
            } else if (e.getActionMasked()==MotionEvent.ACTION_UP || e.getActionMasked()==MotionEvent.ACTION_CANCEL) {
                scrubbing=false;
                finishGesture();
            }
            return true;
        }
    }

    /** A quiet, palette-aware scale; full width is reserved for dragging. */
    private final class AdjustmentSlider extends View {
        private final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG);
        AdjustmentSlider(Context context){super(context);setFocusable(true);setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);}
        private float value(){return mode==1?(kelvin==0?5000:kelvin):ev;}
        private float minimum(){return mode==1?2000:minEv;}
        private float maximum(){return mode==1?10000:maxEv;}
        private float position(float value){return dp(9)+(getWidth()-dp(18))*(value-minimum())/Math.max(.001f,maximum()-minimum());}
        @Override protected void onDraw(Canvas canvas){
            float left=dp(9),right=getWidth()-dp(9),y=getHeight()/2f;
            paint.setStyle(Paint.Style.FILL);paint.setColor(ui.line);
            if(mode==1)paint.setShader(new LinearGradient(left,y,right,y,new int[]{0xFF78A3D1,0xFFD9D9CC,0xFFDFAB6B},null,Shader.TileMode.CLAMP));
            canvas.drawRoundRect(left,y-dp(2),right,y+dp(2),dp(2),dp(2),paint);paint.setShader(null);
            if(mode==2){
                paint.setColor(ui.ink);float zero=position(0),current=position(ev);
                canvas.save();
                canvas.clipRect(Math.min(zero,current),y-dp(2),Math.max(zero,current),y+dp(2));
                canvas.drawRoundRect(left,y-dp(2),right,y+dp(2),dp(2),dp(2),paint);
                canvas.restore();
            }
            paint.setColor(ui.muted);
            float density = getResources().getDisplayMetrics().density;
            int count=mode==1?8:Math.max(2,Math.round((maxEv-minEv)*2));
            for(int i=0;i<=count;i++){
                float x=left+dp(Math.round(((right-left)/density-1)*i/count));
                canvas.drawRect(x,dp(34),x+dp(1),dp(i%2==0?39:37),paint);
            }
            paint.setColor(ui.muted);paint.setTextSize(dp(9));
            label(canvas,mode==1?"2000":String.format(Locale.ROOT,"%+.0f",minEv).replace('-','−'),left,Paint.Align.LEFT);
            label(canvas,mode==1?"10000":String.format(Locale.ROOT,"%+.0f",maxEv),right,Paint.Align.RIGHT);
            if(mode==2)label(canvas,"0",position(0),Paint.Align.CENTER);
            float x=position(value());paint.setStyle(Paint.Style.FILL);paint.setColor(0xFF242823);canvas.drawCircle(x,y,dp(9),paint);
            paint.setColor(ui.ink);canvas.drawCircle(x,y,dp(7),paint);
            if(mode==1&&kelvin==0){paint.setColor(ui.panel);canvas.drawCircle(x,y,dp(4),paint);}
        }
        private void label(Canvas canvas,String text,float x,Paint.Align align){
            paint.setTextAlign(align);canvas.save();canvas.rotate(labelRotation,x,dp(49));canvas.drawText(text,x,dp(49),paint);canvas.restore();
        }
        private void apply(float x){
            float fraction=Math.max(0,Math.min(1,(x-dp(9))/Math.max(1,getWidth()-dp(18))));
            float value=minimum()+fraction*(maximum()-minimum());
            if(mode==1)listener.onTemperature(Math.round(value/50)*50);
            else listener.onExposure(Math.max(minEv,Math.min(maxEv,Math.round(value/evStep)*evStep)));
        }
        @Override public boolean onTouchEvent(MotionEvent event){
            if(!isEnabled())return false;
            switch(event.getActionMasked()){
                case MotionEvent.ACTION_DOWN:getParent().requestDisallowInterceptTouchEvent(true);apply(event.getX());return true;
                case MotionEvent.ACTION_MOVE:apply(event.getX());return true;
                case MotionEvent.ACTION_UP:apply(event.getX());listener.onFinish();performClick();return true;
                case MotionEvent.ACTION_CANCEL:listener.onFinish();return true;
            }return true;
        }
        @Override public boolean performClick(){super.performClick();return true;}
        @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info){
            super.onInitializeAccessibilityNodeInfo(info);info.setClassName("android.widget.SeekBar");
            info.setRangeInfo(AccessibilityNodeInfo.RangeInfo.obtain(AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_FLOAT,minimum(),maximum(),value()));
            info.addAction(AccessibilityNodeInfo.ACTION_SCROLL_FORWARD);info.addAction(AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD);
            info.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SET_PROGRESS);
        }
        @Override public boolean performAccessibilityAction(int action,Bundle args){
            if(!isEnabled())return false;
            float next=value();
            if(action==AccessibilityNodeInfo.ACTION_SCROLL_FORWARD)next+=mode==1?50:evStep;
            else if(action==AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD)next-=mode==1?50:evStep;
            else if(action==AccessibilityNodeInfo.AccessibilityAction.ACTION_SET_PROGRESS.getId()&&args!=null)
                next=args.getFloat(AccessibilityNodeInfo.ACTION_ARGUMENT_PROGRESS_VALUE,next);
            else return super.performAccessibilityAction(action,args);
            next=Math.max(minimum(),Math.min(maximum(),next));
            if(mode==1)listener.onTemperature(Math.round(next/50)*50);else listener.onExposure(next);
            listener.onFinish();return true;
        }
    }
    private final class Dial extends View {
        private final int slop=ViewConfiguration.get(getContext()).getScaledTouchSlop();
        private final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG);
        private final ArrayList<float[]> hitPoints=new ArrayList<>();
        private float x,start;private boolean moved;
        Dial(Context context){super(context);setFocusable(true);setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);}
        @Override protected void onDraw(Canvas c){
            float w=getWidth(),r=w*.60f,cx=w/2,cy=r+dp(40);
            paint.setColor(ui.soft);paint.setStyle(Paint.Style.FILL);c.drawCircle(cx,cy,r,paint);
            paint.setColor(ui.line);paint.setStyle(Paint.Style.STROKE);paint.setStrokeWidth(dp(1));c.drawCircle(cx,cy,r,paint);
            for(int i=0;i<=100;i++){
                float ratio=(float)(policy.minimum*Math.pow(policy.maximum/policy.minimum,i/100f));
                double angle=Math.log(ratio/zoom)/Math.log(2)*Math.PI/6;
                if(Math.abs(angle)>1.3)continue;
                boolean major=i%5==0;paint.setColor(major?ui.ink:ui.muted);
                float a=r-dp(6),b=r-dp(major?20:13);
                c.drawLine(cx+a*(float)Math.sin(angle),cy-a*(float)Math.cos(angle),cx+b*(float)Math.sin(angle),cy-b*(float)Math.cos(angle),paint);
            }
            ArrayList<Float> labels=new ArrayList<>();for(float ratio:policy.opticalRatios)labels.add(ratio);
            for(float ratio:new float[]{2,7,policy.maximum}){
                boolean near=false;for(float v:labels)if(Math.abs(Math.log(ratio/v))<.25)near=true;
                if(!near && ratio>=policy.minimum && ratio<=policy.maximum)labels.add(ratio);
            }
            Collections.sort(labels);hitPoints.clear();paint.setStyle(Paint.Style.FILL);paint.setTextAlign(Paint.Align.CENTER);
            for(float ratio:labels){
                double angle=Math.log(ratio/zoom)/Math.log(2)*Math.PI/6;
                float px=cx+(r-dp(48))*(float)Math.sin(angle),py=cy-(r-dp(48))*(float)Math.cos(angle);
                if(Math.abs(angle)>1.26 || px<dp(22) || px>w-dp(22) || py>getHeight()-dp(20))continue;
                c.save();c.rotate((float)Math.toDegrees(angle)+labelRotation,px,py);paint.setTextSize(dp(13));paint.setColor(ui.ink);
                c.drawText(format(ratio),px,py,paint);
                if(mainEquivalentMm>0){paint.setTextSize(dp(11));paint.setColor(ui.muted);c.drawText(Math.round(mainEquivalentMm*ratio)+"mm",px,py+dp(16),paint);}
                c.restore();hitPoints.add(new float[]{px,py,ratio});
            }
            paint.setColor(ui.ink);paint.setStrokeWidth(dp(2));c.drawLine(cx,dp(39),cx,dp(62),paint);c.drawCircle(cx,dp(34),dp(3),paint);
            paint.setTextSize(dp(22));paint.setTextAlign(Paint.Align.CENTER);c.save();c.rotate(labelRotation,cx,dp(15));c.drawText(format(zoom),cx,dp(23),paint);c.restore();
        }
        @Override public boolean onTouchEvent(MotionEvent e){
            if(!isEnabled())return false;
            switch(e.getActionMasked()){
                case MotionEvent.ACTION_DOWN:removeCallbacks(autoCollapse);x=e.getX();start=zoom;moved=false;getParent().requestDisallowInterceptTouchEvent(true);return true;
                case MotionEvent.ACTION_MOVE:
                    if(Math.abs(e.getX()-x)>slop)moved=true;
                    if(moved)listener.onZoom(policy.clamp((float)(start*Math.exp((x-e.getX())/dp(95)))));return true;
                case MotionEvent.ACTION_UP:
                    if(!moved){for(float[] hit:hitPoints)if(Math.hypot(e.getX()-hit[0],e.getY()-hit[1])<dp(24)){listener.onZoom(hit[2]);break;}}
                    finishGesture();performClick();return true;
                case MotionEvent.ACTION_CANCEL:finishGesture();return true;
            }return true;
        }
        @Override public boolean performClick(){super.performClick();return true;}
        @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info){
            super.onInitializeAccessibilityNodeInfo(info);info.setClassName("android.widget.SeekBar");
            info.setRangeInfo(AccessibilityNodeInfo.RangeInfo.obtain(AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_FLOAT,policy.minimum,policy.maximum,zoom));
            info.addAction(AccessibilityNodeInfo.ACTION_SCROLL_FORWARD);info.addAction(AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD);
            info.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SET_PROGRESS);
        }
        @Override public boolean performAccessibilityAction(int action,Bundle args){
            if(!isEnabled())return false;
            if(action==AccessibilityNodeInfo.ACTION_SCROLL_FORWARD || action==AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD){
                listener.onZoom(policy.clamp(zoom*(action==AccessibilityNodeInfo.ACTION_SCROLL_FORWARD?1.05f:1/1.05f)));finishGesture();return true;}
            if(action==AccessibilityNodeInfo.AccessibilityAction.ACTION_SET_PROGRESS.getId() && args!=null){
                listener.onZoom(policy.clamp(args.getFloat(AccessibilityNodeInfo.ACTION_ARGUMENT_PROGRESS_VALUE,zoom)));finishGesture();return true;}
            return super.performAccessibilityAction(action,args);
        }
    }
}
