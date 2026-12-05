package com.example.rawsoftwareisp;

final class CameraLevelReading {
    final double angle, reference;
    final boolean aligned;
    private CameraLevelReading(double angle) {
        this.angle = angle;
        reference = Math.floor(angle / 90 + .5) * 90;
        aligned = Math.abs(angle-reference) <= 1.2;
    }
    static CameraLevelReading fromGravity(double x, double y, double z) {
        double magnitude = Math.sqrt(x*x+y*y+z*z);
        if (!Double.isFinite(magnitude) || magnitude < .001 || Math.hypot(x,y) < magnitude*.25) return null;
        return new CameraLevelReading(Math.toDegrees(Math.atan2(x,y)));
    }
}
