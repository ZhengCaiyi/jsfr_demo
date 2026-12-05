# Physical lenses disappeared during cleanup

Status: `device_verified` for HONOR BKQ-AN10.

Observed: the demo offered only 1×, although the original application exposed ultrawide and telephoto. The rewritten enumeration used only CameraManager.getCameraIdList(), which omits physical cameras belonging to a public logical camera.

Correction: enumerate getPhysicalCameraIds(), select each usable RAW sensor, bind preview and RAW OutputConfiguration to that physical ID, request the physical camera and consume its own timestamped metadata. Use the selected sensor's characteristics, focal length and remaining lens-shading map. Existing optical controls are reused. No camera/style package is involved.

Actual validation: UI nodes 0.56× / 1× / 3.7× restored. Main RAW uses logical 0 / physical 2 (~23.06 mm equivalent). An actual 0.56× photo used physical 4 (~12.81 mm), saved 3024×4032. An actual 3.7× photo used physical 5 (~85.02 mm), saved 3072×4080. Files decode and their different fields of view were visually reviewed. This checks actual capture routing, beyond merely drawing the buttons.

Validation entry: DemoSmokeInstrumentation with `-e lenses true`. Other hardware depends on the physical RAW outputs exposed by its standard Camera2 implementation.
