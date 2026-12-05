The owner explicitly authorized reuse of the original application's general RAW/GPU and physical-camera infrastructure in the SR demo.

raw_joint.comp extracts its four-stage joint reconstruction kernel, with the same candidate/selection arithmetic and 128-row core/8-row halo. The descriptor layout is reduced to the needed fields; packed Bayer input and the remaining Camera2 lens-shading map are handled directly.

gcam_finish.comp extracts the GCam gain-curve interpolation, standard response and output dither. Its only color path is camera WB/CCM followed by the original GCam MGC/HDRNet table. No alternate camera rendering/model selection or post-merge filtering is included.

SPIR-V is compiled with NDK 26.1.10909125 glslc, -O --target-env=vulkan1.1. Source and binary identities are pinned by demo_assets.json. tools/compile_demo_shaders.py --check verifies reproducibility.
