package com.example.rawsoftwareisp;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.view.View;

/** Passive overlay in the camera panel's device coordinates. */
final class CameraLevelView extends View implements SensorEventListener {
    private final SensorManager manager;
    private final Sensor sensor;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private boolean listening, valid;
    private float x, y, z;
    CameraLevelView(Context context) {
        super(context);
        manager = (SensorManager) context.getSystemService(Context.SENSOR_SERVICE);
        Sensor gravity = manager.getDefaultSensor(Sensor.TYPE_GRAVITY);
        sensor = gravity != null ? gravity : manager.getDefaultSensor(Sensor.TYPE_ACCELEROMETER);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        paint.setStrokeCap(Paint.Cap.ROUND);
    }
    boolean available() { return sensor != null; }
    void setActive(boolean active) {
        active &= available();
        setVisibility(active ? VISIBLE : GONE);
        if (listening == active) return;
        listening = active; valid = false;
        if (active) manager.registerListener(this, sensor, 33333);
        else manager.unregisterListener(this);
        invalidate();
    }
    @Override protected void onDetachedFromWindow() { setActive(false); super.onDetachedFromWindow(); }
    @Override public void onAccuracyChanged(Sensor sensor, int accuracy) {}
    @Override public void onSensorChanged(SensorEvent event) {
        if (!listening) return;
        float weight = valid ? .18f : 1f;
        x += weight * (event.values[0] - x);
        y += weight * (event.values[1] - y);
        z += weight * (event.values[2] - z);
        valid = true;
        invalidate();
    }
    @Override protected void onDraw(Canvas canvas) {
        CameraLevelReading reading = valid ? CameraLevelReading.fromGravity(x,y,z) : null;
        if (reading == null) return;
        float d = getResources().getDisplayMetrics().density;
        float reference = (float) reading.reference;
        canvas.save(); canvas.translate(getWidth()/2f,getHeight()/2f);
        paint.setStrokeWidth(d); paint.setColor(0x88FFFFFF);
        canvas.save(); canvas.rotate(reference); canvas.drawLine(-44*d,0,44*d,0,paint); canvas.restore();
        canvas.rotate((float) reading.angle); paint.setColor(0xFFFFFFFF);
        canvas.drawLine(-27*d,0,27*d,0,paint); canvas.restore();
    }
}
