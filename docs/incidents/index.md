# SR Demo incidents

| Symptom | Verified cause/correction | Status | Case |
| --- | --- | --- | --- |
| Full-size SR slow and fails with Java heap allocation | CPU frontend replacement plus full-size Java arrays; reuse general GPU RAW/GCam and native buffers/Bitmap | device_verified for two full-size Classic photos; performance not controlled A/B | [SR export regression](2026-12-05-demo-sr-export-regression.md) |
| Only 1× lens remains | Public camera enumeration omitted logical-camera physical outputs; restore physical output routing and metadata | device_verified: actual ultrawide/main/telephoto photos, IDs 4/2/5 | [Physical lens enumeration](2026-12-05-demo-physical-lenses.md) |
