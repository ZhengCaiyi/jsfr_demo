package com.example.rawsoftwareisp;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Outline;
import android.graphics.RecordingCanvas;
import android.graphics.RenderEffect;
import android.graphics.RenderNode;
import android.graphics.Shader;
import android.os.Build;
import android.view.View;
import android.widget.FrameLayout;

/** The camera layers behind the finder controls. Only the zoom pill samples a blurred copy. */
final class ViewfinderBackdrop extends FrameLayout {
    private final ZoomBlur blur;
    private View strip;
    private int stripVerticalInset;

    ViewfinderBackdrop(Context context) {
        super(context);
        blur = Build.VERSION.SDK_INT >= 31 ? new ZoomBlur(getResources().getDisplayMetrics().density) : null;
    }

    void followZoomStrip(View view, int verticalInset) {
        stripVerticalInset = verticalInset;
        strip = view;
        view.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> invalidate());
    }

    @Override
    protected void dispatchDraw(Canvas canvas) {
        super.dispatchDraw(canvas);
        if (blur == null || strip == null || strip.getVisibility() != VISIBLE
                || strip.getWidth() == 0 || !canvas.isHardwareAccelerated()) return;
        blur.draw(canvas, this, strip, stripVerticalInset);
    }

    private void drawScene(Canvas canvas) {
        super.dispatchDraw(canvas);
    }

    @android.annotation.TargetApi(31)
    private static final class ZoomBlur {
        private final RenderNode patch = new RenderNode("Zoom backdrop");
        private final RenderNode capsule = new RenderNode("Zoom clip");
        private final Outline outline = new Outline();
        private final int overscan;

        ZoomBlur(float density) {
            float radius = 8 * density;
            overscan = (int) Math.ceil(3 * radius);
            patch.setRenderEffect(RenderEffect.createBlurEffect(radius, radius, Shader.TileMode.CLAMP));
            capsule.setClipToOutline(true);
        }

        void draw(Canvas canvas, ViewfinderBackdrop scene, View strip, int verticalInset) {
            int left = strip.getLeft(), top = strip.getTop() + verticalInset;
            int width = strip.getWidth(), height = strip.getHeight() - 2 * verticalInset;
            patch.setPosition(-overscan, -overscan, width + overscan, height + overscan);
            RecordingCanvas sample = patch.beginRecording();
            try {
                sample.translate(overscan - left, overscan - top);
                scene.drawScene(sample);
            } finally {
                patch.endRecording();
            }
            outline.setRoundRect(0, 0, width, height, height / 2f);
            capsule.setPosition(left, top, left + width, top + height);
            capsule.setOutline(outline);
            RecordingCanvas clipped = capsule.beginRecording();
            try {
                clipped.drawRenderNode(patch);
            } finally {
                capsule.endRecording();
            }
            canvas.drawRenderNode(capsule);
        }
    }
}
