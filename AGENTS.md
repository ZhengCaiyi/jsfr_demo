# SR Demo repository guidance

This branch is a standalone Android SR demo. Keep only standard Camera2 RAW capture, JSR reconstruction, the reused general GPU RAW frontend/alignment/physical-lens controls, and original GCam MGC/HDRNet rendering. Do not add camera packages, model import/override mechanisms, training tools, alternate rendering models, or RAW redevelopment UI.

For UI changes, follow `.codex/skills/lutcam-ui-design-review/SKILL.md`: inspect and reuse the existing controls and every visible state before changing or adding icons.

Build both Release variants after changes to the shared build/configuration. Use `python3 tools/audit_demo.py` to audit source/resources and `--apk <apk>` to inspect the actual package. Export with `tools/export_demo.py`; never copy Git history, working-tree caches, build outputs or external backup material into a shared project.

Preserve the reusable general RAW/GPU, native image-memory and physical-lens infrastructure when removing unrelated technologies. Do not replace that infrastructure merely to simplify dependencies. Validate full-size real capture, save completion, optical lens routing and repeat captures before reporting a cleanup build as ready.
