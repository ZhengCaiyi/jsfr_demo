# Android SR Demo

A minimal Android Camera2 RAW super-resolution demo. The main camera screen and regular settings use the existing UI controls. Rendering is fixed to the **original GCam MGC + HDRNet** route. There are no camera/style packages, model importers, development-mode settings, alternate rendering models or RAW redevelopment pages.

## Pipeline

Camera2 captures actual, timestamped Bayer RAW frames. With SR off, one reference is decoded. With SR on, either Classic 2× (ten captured observations, at least six reliable global translations) or Fast K14 (fourteen distinct, aligned observations) reconstructs at twice the native width and height. Failed registration falls back explicitly to the single reference; a normal photo is not labeled as successful SR.

The original general global subpixel translation estimator is reused. It is not a homography/local-flow estimator. Keep the scene static and detailed. The Fast K14 dark-noise conditioning is zero. The underlying JSR backends and their limitations are described in their bundled provenance files.

Bayer decoding reuses the original application's **GPU joint-green reconstruction**. The owner authorized reuse of the general RAW/GPU frontend, alignment and physical-lens handling. The standalone GPU renderer extracts only that frontend and the GCam gain-table finish; excluded rendering and filtering modules are absent. Camera2's remaining lens-shading map is applied once. Captured white balance and color matrix precede the original GCam gain table and display response. Fast K14's camera-linear RGB uses the same GCam finish. RAW frames use direct native buffers; the output returns an Android Bitmap without a full-resolution Java pixel array. Logical-camera physical outputs restore the optical ultrawide/main/telephoto nodes when the device exposes them. This is a standalone demo, not a pixel-identical copy of another application's complete ISP.

The only rendering weight archive is `google_mgc_original/weights.bin`, SHA-256 `cd3449cc11894545af6022bc73d9a2b8be0af2c6f06bbc1bd0213317ffabd9f0`. The three MGC exposure graphs are byte-identical to the corresponding prefix of the original archive; HDRNet uses the original graph/weights. JSR's frozen network and Classic tables are reconstruction assets, not alternate camera rendering models.

## Build

Requirements: JDK 21, Android SDK 35, build-tools 36.0.0, NDK 26.1.10909125, CMake 3.22.1, Python 3 and network access for the pinned public wgpu-native runtime download. The runtime archive checksum is verified by its preparation script.

```sh
./gradlew :app:assembleInternalRelease :app:assembleRelease
```

- Product ID: `com.example.jsfrdemo`; unsigned Release needs your own distribution signing configuration.
- Local verification ID: `com.example.jsfrdemo.internal`; optimized, non-debuggable, locally signed and installed alongside other apps.
- Both editions have the same regular feature set. No debug-mode selector exists.

The SR button is immediately left of RAW. On is yellow with no slash; off is white with a slash; its background remains transparent while pressed. Settings controls the same preference. RAW retention saves only the captured reference DNG; it does not add a redevelopment interface. Photos are saved to `Pictures/SRDemo`, with a local copy and optional reference DNG in the app's external `captures` directory. Flash uses a single frame. Preview is the Android system preview; rendering is applied to saved photos.

## Validation and clean export

```sh
python3 tools/audit_demo.py
python3 tools/audit_demo.py --apk app/build/outputs/apk/internalRelease/app-internalRelease.apk
python3 tools/export_demo.py --output /path/outside/the/repository/sr-demo.zip
```

The device instrumentation exercises all three native routes with independent synthetic RAW observations and checks the shared toolbar/settings toggle, including pressed screenshots:

```sh
./gradlew :app:assembleInternalReleaseAndroidTest
adb install -r app/build/outputs/apk/internalRelease/app-internalRelease.apk
adb install -r app/build/outputs/apk/androidTest/internalRelease/app-internalRelease-androidTest.apk
adb shell pm grant com.example.jsfrdemo.internal android.permission.CAMERA
adb shell am instrument -w -e ui true com.example.jsfrdemo.internal.test/com.example.rawsoftwareisp.DemoSmokeInstrumentation
```

Add `-e capture true -e repeatSr true -e lenses true` to check real single-frame/Classic photos, repeat full-size SR and the connected HONOR's 0.56×/3.7× physical outputs. Keep a bright, detailed static scene. On BKQ-AN10, the reused GPU route saved two consecutive 6144×8192 Classic photos with `srApplied=true`, both at about 8.51 seconds from shutter to saved photo. Ultrawide/main/telephoto RAW used physical IDs 4/2/5 and saved actual photos. This verifies execution and output geometry, not a quantitative proof of resolution gain. The previous CPU replacement took 21.51 seconds after its Java-array allocation failure was fixed; these captures used different inputs/times and are not a controlled whole-pipeline A/B benchmark.

The two GLSL kernels are extracted from the original general RAW/GCam implementation. Their source and compiled SPIR-V are pinned in the asset allowlist. Verify shader reproducibility after edits with `python3 tools/compile_demo_shaders.py --ndk "$ANDROID_HOME/ndk/26.1.10909125" --check`.

The exporter uses a source allowlist, rejects symlinks/unexpected files and verifies the resulting ZIP. It includes no `.git`, development environments, build/cache folders, APKs, phone photos, training records or external backups. **Do not share this worktree or its Git history directly:** historical commits in the parent repository still contain removed implementation and assets. Export the current sanitized file tree instead, then initialize a new repository if desired.

See `NOTICE.md` and bundled third-party licenses/provenance. The presence of a public release download does not itself establish a redistribution grant; review the upstream JSR terms before publishing a derived distribution.
