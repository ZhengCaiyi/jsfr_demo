package com.example.rawsoftwareisp;
import android.app.Activity;
import android.app.AlertDialog;
import android.os.Bundle;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.*;
public final class SettingsActivity extends Activity {
 private CameraUi ui;private LinearLayout root;
 @Override public void onCreate(Bundle state){super.onCreate(state);ui=new CameraUi(this);getWindow().setStatusBarColor(ui.bg);getWindow().setNavigationBarColor(ui.bg);showSettings();}
 private void toggle(LinearLayout card,String title,String description,String key,boolean initial){
  Toggle control=new Toggle(title,initial);control.setTag(key);titleRow(card,title,description,control);
  control.setOnClickListener(v->{control.setChecked(!control.checked);CapturePreferences.get(this).edit().putBoolean(key,control.checked).apply();});
 }
 private void showSettings(){
  initPage("设置","SR DEMO",v->finish());LinearLayout page=content();
  LinearLayout shooting=section(page,"拍摄");
  toggle(shooting,"JSFR-SR 超分","真实 RAW 连拍重建，成片宽高各 2 倍；适合有细节的静态场景。","sr",CapturePreferences.sr(this));
  line(shooting);TextView mode=text(CapturePreferences.mode(this)==1?"Classic 2× · 10 帧":"Fast K14 · 14 帧",12,ui.muted,true);mode.setPadding(dp(8),dp(12),dp(8),dp(12));mode.setTag("sr-mode");titleRow(shooting,"超分模式",null,mode);
  mode.setOnClickListener(v->new AlertDialog.Builder(this).setTitle("超分模式").setSingleChoiceItems(new String[]{"Classic 2× · 10 帧","Fast K14 · 14 帧"},CapturePreferences.mode(this)-1,(d,i)->{CapturePreferences.get(this).edit().putInt("sr_mode",i+1).apply();d.dismiss();showSettings();}).setNegativeButton("取消",null).show());
  line(shooting);toggle(shooting,"相机声音","拍摄时播放快门声。","sound",CapturePreferences.get(this).getBoolean("sound",true));
  line(shooting);toggle(shooting,"网格线",null,"grid",CapturePreferences.get(this).getBoolean("grid",false));
  line(shooting);toggle(shooting,"水平仪",null,"level",CapturePreferences.get(this).getBoolean("level",false));
  LinearLayout photos=section(page,"照片与原片");toggle(photos,"保留原片","同时保存本次拍摄的参考帧 DNG。","retain_raw",CapturePreferences.retainRaw(this));
  line(photos);TextView format=text(PhotoSaveFormat.selected(this).title,13,ui.ink,true);format.setPadding(dp(10),dp(12),dp(10),dp(12));format.setTag("photo-save-format");titleRow(photos,"成片保存格式",null,format);
  format.setOnClickListener(v->new AlertDialog.Builder(this).setTitle("保存格式").setSingleChoiceItems(new String[]{"JPG","HEIC"},PhotoSaveFormat.selected(this)==PhotoSaveFormat.HEIC?1:0,(d,i)->{
   if(i==1&&!PhotoSaveFormat.supportsHeic()){Toast.makeText(this,"此设备不支持 HEIC",Toast.LENGTH_SHORT).show();return;}
   CapturePreferences.get(this).edit().putString(PhotoSaveFormat.KEY,i==1?"heic":"jpg").apply();d.dismiss();showSettings();}).setNegativeButton("取消",null).show());
  LinearLayout rendering=section(page,"显影");titleRow(rendering,"GCam HDRNet + MGC","默认且唯一的显影模型。SR 关闭时显影单张 RAW；开启时先进行 RAW 超分，再使用相同显影。",null);
  LinearLayout about=section(page,"关于");titleRow(about,"SR Demo","Android · 1.0.0",null);TextView notices=text("开源组件与来源",13,ui.muted,true);notices.setPadding(0,dp(12),0,0);about.addView(notices);
  notices.setOnClickListener(v->new AlertDialog.Builder(this).setTitle("组件来源").setMessage("RAW 处理：通用 GPU 前端\n测光与影调：GCam MGC/HDRNet\n超分：JSR / Jiangtherapee\nGPU：wgpu-native\n许可和来源见项目 NOTICE.md 与 assets/legal 文件。").setPositiveButton("确定",null).show());
 }
    private int dp(float value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private GradientDrawable shape(int color, int radius, int stroke) {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(color);
        drawable.setCornerRadius(dp(radius));
        if (stroke != 0) drawable.setStroke(dp(1), stroke);
        return drawable;
    }

    private TextView text(String value, int sp, int color, boolean bold) {
        TextView view = new TextView(this);
        view.setText(DisplayText.clean(value));
        view.setTextSize(sp);
        view.setTextColor(color);
        if (bold) view.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        return view;
    }

    private void initPage(String title, String trail, View.OnClickListener backAction) {
        root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(ui.bg);
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            view.setPadding(0, insets.getSystemWindowInsetTop(), 0,
                    insets.getSystemWindowInsetBottom());
            return insets;
        });
        setContentView(root);
        LinearLayout bar = new LinearLayout(this);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setPadding(dp(16), 0, dp(20), 0);
        root.addView(bar, new LinearLayout.LayoutParams(-1, dp(58)));
        TextView back = text("‹", 32, ui.ink, false);
        back.setGravity(Gravity.CENTER);
        back.setContentDescription("返回");
        back.setOnClickListener(backAction);
        bar.addView(back, new LinearLayout.LayoutParams(dp(42), -1));
        TextView heading = text(title, 21, ui.ink, true);
        bar.addView(heading, new LinearLayout.LayoutParams(0, -2, 1));
        bar.addView(text(trail, 11, ui.muted, true));
        View divider = new View(this);
        divider.setBackgroundColor(ui.line);
        root.addView(divider, new LinearLayout.LayoutParams(-1, dp(1)));
    }

    private LinearLayout content() {
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setVerticalScrollBarEnabled(false);
        root.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(16), dp(14), dp(16), dp(26));
        scroll.addView(content);
        return content;
    }

    private LinearLayout section(LinearLayout content, String heading) {
        TextView label = text(heading, 11, ui.muted, true);
        label.setLetterSpacing(.11f);
        LinearLayout.LayoutParams labelParams = new LinearLayout.LayoutParams(-1, -2);
        labelParams.setMargins(dp(5), dp(3), 0, dp(8));
        content.addView(label, labelParams);
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(14), dp(14), dp(14), dp(14));
        card.setBackground(shape(ui.panel, 20, ui.line));
        LinearLayout.LayoutParams cardParams = new LinearLayout.LayoutParams(-1, -2);
        cardParams.bottomMargin = dp(15);
        content.addView(card, cardParams);
        return card;
    }

    private void subtitle(LinearLayout parent, String value) {
        TextView note = text(value, 12, ui.muted, false);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, -2);
        params.topMargin = dp(5);
        parent.addView(note, params);
    }

    private TextView hint(LinearLayout parent, String value) {
        TextView note = text(value, 11, ui.muted, false);
        note.setLineSpacing(dp(2), 1f);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, -2);
        params.topMargin = dp(10);
        parent.addView(note, params);
        return note;
    }

    private void line(LinearLayout parent) {
        View rule = new View(this);
        rule.setBackgroundColor(ui.line);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, dp(1));
        params.topMargin = dp(13);
        params.bottomMargin = dp(11);
        parent.addView(rule, params);
    }

    private void titleRow(LinearLayout card, String title, String description, View trailing) {
        LinearLayout row = new LinearLayout(this);
        row.setGravity(Gravity.CENTER_VERTICAL);
        card.addView(row, new LinearLayout.LayoutParams(-1, -2));
        LinearLayout titles = new LinearLayout(this);
        titles.setOrientation(LinearLayout.VERTICAL);
        row.addView(titles, new LinearLayout.LayoutParams(0, -2, 1));
        titles.addView(text(title, 16, ui.ink, true));
        if (description != null) subtitle(titles, description);
        if (trailing != null) row.addView(trailing);
    }

    private final class Toggle extends FrameLayout {
        private final View track;
        private final View thumb;
        private final String label;
        private boolean checked;

        Toggle(String label, boolean checked) {
            super(SettingsActivity.this);
            this.label = label;
            this.checked = checked;
            setClickable(true);
            setFocusable(true);
            track = new View(SettingsActivity.this);
            addView(track, new FrameLayout.LayoutParams(dp(44), dp(26), Gravity.CENTER));
            thumb = new View(SettingsActivity.this);
            addView(thumb, new FrameLayout.LayoutParams(dp(20), dp(20), Gravity.CENTER_VERTICAL));
            render();
        }

        void setChecked(boolean value) { checked = value; render(); }

        private void render() {
            track.setBackground(shape(checked ? ui.ink : ui.muted, 30, 0));
            thumb.setBackground(shape(ui.panel, 30, 0));
            FrameLayout.LayoutParams params = (FrameLayout.LayoutParams) thumb.getLayoutParams();
            params.leftMargin = dp(checked ? 23 : 5);
            thumb.setLayoutParams(params);
            setContentDescription(label + (checked ? "，已开启" : "，已关闭"));
        }

        @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info) {
            super.onInitializeAccessibilityNodeInfo(info);
            info.setClassName("android.widget.Switch");
            info.setCheckable(true);
            info.setChecked(checked);
        }

        @Override protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
            super.onMeasure(MeasureSpec.makeMeasureSpec(dp(50), MeasureSpec.EXACTLY),
                    MeasureSpec.makeMeasureSpec(dp(44), MeasureSpec.EXACTLY));
        }
    }
}
