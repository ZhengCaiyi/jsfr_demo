# Third-party notices

This standalone demo retains only the standard Android UI/camera capture path, the original GCam MGC/HDRNet rendering graphs, JSR reconstruction, and wgpu runtime. The general GPU RAW frontend, GCam GPU finish, alignment and Camera2 physical-lens handling are reused from the original application by the owner’s instruction; unrelated rendering and denoising modules are excluded.

- **wgpu-native v29.0.1.1**: MIT / Apache-2.0. The preparation script pins and validates the official Android archive. Upstream: https://github.com/gfx-rs/wgpu-native
- **GCam MGC/HDRNet**: original exported graph/weight identities are in `google_mgc_original/models.json`; arithmetic derives from the PhotonCamera MGC implementation. Source notices and Apache text are bundled under `legal/gcam`. The separate third-party model redistribution grant has not been established.
- **JSR / Jiangtherapee**, y-g-jiang: Classic reconstruction and Fast K14. Provenance and frozen asset hashes are bundled in `jsfr`. The upstream algorithm/weight redistribution license has not been established. Upstream: https://github.com/y-g-jiang/Jiangtherapee-Super-Resolution-World-Best

Retaining attribution and a source-code license does not certify redistribution rights for independently sourced binary model assets. This project has not been published by this cleanup task.
