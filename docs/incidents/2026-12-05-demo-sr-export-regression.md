# Full-size SR export regression

Status: `device_verified` for the connected HONOR BKQ-AN10, two consecutive real Classic outputs and regular JPG saving. Quantitative resolution gain and other devices are not certified by this check.

Observed: the cleanup version showed `Failed to allocate a 201326608 byte allocation`, with growth limit 402653184 bytes. Native reconstruction could finish, but transferring a 50MP int[] alongside the captured RAW arrays exhausted the Java heap. This differs from an earlier dark-scene registration fallback; that old successful-file report was stale after the allocation failure.

The initial cleanup had also replaced the original general GPU frontend with CPU LibRaw AHD. A real Classic capture after repairing only memory saved at 6144×8192 but took 21,509 ms; its report measured RAW decoding at 5,956 ms and SR GPU reconstruction at 1,652 ms.

Correction: after the owner clarified that general RAW/GPU code is reusable, extract the original four-stage joint reconstruction, GCam GPU gain/response and global subpixel registration. Keep only the required code. Camera2 RAW uses direct buffers; JNI returns a Bitmap via native pixels instead of a full-size Java int[]. LibRaw and its provisional OpenMP replacement are deleted. No removed rendering models, package loaders or multi-frame denoising implementation is restored.

Measured device validation: two actual ten-frame Classic captures saved 6144×8192 JPG, both reporting `srApplied=true`, at 8,514 and 8,511 ms from shutter to saved file. RAW GPU decoding measured 715/906 ms; SR GPU reconstruction 1,623/1,602 ms. Native totals were 7,358/6,288 ms. Inputs/time/thermal state differ from the CPU capture, so this is execution evidence and a performance observation, not a controlled same-input speed ratio. Actual files were visually reviewed for complete output and gross color defects.

Validation entry: `DemoSmokeInstrumentation` with `-e capture true -e repeatSr true`; independent noisy synthetic tests also exercise single/Classic/Fast. Shader source/SPIR-V identities are pinned and compilation is reproducibly checked. Later exports must retain the reusable general RAW/GPU frontend rather than replacing it to remove unrelated technologies.

A subsequent combined UI/capture rerun saw a dark low-texture input (metering logSceneBrightness -5.18), rejected registration and saved a 3072×4096 single-frame fallback. Its SR-success assertion failed; this run is not counted as a successful 2× capture. No Java pixel-array allocation failure recurred.
