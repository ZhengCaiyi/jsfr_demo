#!/usr/bin/env python3
"""Audit the actual standalone source tree and optionally a built Android APK."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile

ROOT = Path(__file__).resolve().parents[1]
JAVA = {name + '.java' for name in (
    'MainActivity', 'SettingsActivity', 'CaptureEngine', 'CapturePreferences',
    'NativeBridge', 'CameraUi', 'DisplayText', 'PhotoSaveFormat', 'ZoomControlView',
    'ZoomPolicy', 'ViewfinderBackdrop', 'CameraLevelView', 'CameraLevelReading')}
CPP = {'CMakeLists.txt', 'native_bridge.cpp', 'common/asset_provider.h',
       'common/asset_provider.cpp', 'common/sha256.h', 'demo/raw_burst.h',
       'demo/process.h', 'demo/process.cpp', 'demo/alignment.cpp', 'demo/gpu_render.cpp', 'demo/gpu_render.h',
       'pipeline/burst_alignment.cpp', 'pipeline/burst_alignment.h', 'pipeline/alignment_proxy_internal.cpp', 'pipeline/alignment_proxy_internal.h',
       'pipeline/render_input.h', 'pipeline/google_mgc_inference.h',
       'pipeline/google_mgc_inference.cpp', 'pipeline/google_mgc_models_generated.h',
       'pipeline/google_mgc_tone.h', 'pipeline/google_mgc_tone.cpp',
       'jsfr/jsfr_graph.h', 'jsfr/jsfr_graph.cpp', 'jsfr/classic_graph.h',
       'jsfr/classic_graph.cpp', 'jsfr/classic_tables.cpp'}
FORBIDDEN = re.compile(r'bpam|sabre|spektrafilm|onnxruntime|RawDevelopment(?:Activity|Store|Controls|Dialogs)|CameraPackage(?:Cache|UpdateActivity)|HAS_INTERNAL_SETTINGS|debugMode', re.I)
TOP_FILES = {'AGENTS.md', 'README.md', 'NOTICE.md', 'docs/incidents/index.md',
             'docs/incidents/2026-12-05-demo-sr-export-regression.md', 'docs/incidents/2026-12-05-demo-physical-lenses.md', '.gitignore', 'CMakeLists.txt',
             '.codex/skills/lutcam-ui-design-review/SKILL.md',
             'build.gradle.kts', 'settings.gradle.kts', 'gradle.properties',
             'gradlew', 'gradlew.bat', 'demo_assets.json', 'app/build.gradle.kts',
             'app/proguard-rules.pro', 'tools/audit_demo.py', 'tools/export_demo.py',
             'tools/jsfr/prepare_android_runtime.py', 'tools/compile_demo_shaders.py'}
WEIGHT_FILES = {'google_mgc_original/weights.bin', 'jsfr/fast_k14_256.bin',
                'jsfr/classic_tables.bin', 'jsfr/classic.wgsl'}

def sha(data):
    return hashlib.sha256(data).hexdigest()


def files_under(root, relative):
    folder = root / relative
    return {p.relative_to(folder).as_posix(): p for p in folder.rglob('*') if p.is_file()}


def source_files(root=ROOT):
    java = files_under(root, 'app/src/main/java/com/example/rawsoftwareisp')
    cpp = files_under(root, 'app/src/main/cpp')
    if set(java) != JAVA:
        raise ValueError(f'Unexpected or missing Java files: {sorted(set(java) ^ JAVA)}')
    if set(cpp) != CPP:
        raise ValueError(f'Unexpected or missing native files: {sorted(set(cpp) ^ CPP)}')
    for p in [*java.values(), *cpp.values(), root / 'app/build.gradle.kts']:
        match = FORBIDDEN.search(p.read_text())
        if match:
            raise ValueError(f'Removed component remains in {p.relative_to(root)}: {match.group()}')
    for rel in ('app/src/main/kotlin', 'app/src/internalRelease', 'core', 'platform',
                'web', 'luts', 'deploy', 'tools/training_studio'):
        if (root / rel).exists():
            raise ValueError('Removed project subtree remains: ' + rel)
    if set(p.name for p in (root / 'app/src/main/assets').iterdir()) != {'google_mgc_original', 'jsfr', 'legal', 'gpu'}:
        raise ValueError('Unexpected asset root')
    manifest = json.loads((root / 'demo_assets.json').read_text())
    dependency_files = {p.relative_to(root).as_posix(): p
                        for rel in ('gradle',)
                        for p in (root / rel).rglob('*') if p.is_file()}
    if set(dependency_files) != set(manifest['public_dependency_files']):
        raise ValueError('Unexpected or missing public dependency file')
    for rel, expected in manifest['public_dependency_files'].items():
        if sha(dependency_files[rel].read_bytes()) != expected:
            raise ValueError('Public dependency changed without review: ' + rel)
    resources = files_under(root, 'app/src/main/res')
    if set(resources) != set(manifest['ui_resources']):
        raise ValueError('Unexpected or missing UI resource')
    for rel, expected in manifest['ui_resources'].items():
        if sha(resources[rel].read_bytes()) != expected:
            raise ValueError('UI resource changed without allowlist review: ' + rel)
    expected_main = {'AndroidManifest.xml'} | {'cpp/' + p for p in CPP} | {'java/com/example/rawsoftwareisp/' + p for p in JAVA} | {'res/' + p for p in resources} | {'assets/' + p for p in manifest['assets']}
    if set(files_under(root, 'app/src/main')) != expected_main:
        raise ValueError('Unexpected source subtree in main')
    test_files = set(files_under(root, 'app/src/androidTest'))
    if test_files - {'java/com/example/rawsoftwareisp/DemoSmokeInstrumentation.java'}:
        raise ValueError('Unexpected test fixtures or implementation')
    dependencies = root / 'third_party'
    if dependencies.exists() and set(p.name for p in dependencies.iterdir()) - {'wgpu_native_android'}:
        raise ValueError('Unexpected dependency subtree')
    assets = files_under(root, 'app/src/main/assets')
    if set(assets) != set(manifest['assets']):
        raise ValueError('Unexpected or missing packaged resource')
    for rel, expected in manifest['assets'].items():
        if sha(assets[rel].read_bytes()) != expected:
            raise ValueError('Asset identity changed: ' + rel)
    if set(manifest['reconstruction_and_rendering_assets']) != WEIGHT_FILES:
        raise ValueError('Model allowlist changed')
    if manifest['assets']['google_mgc_original/weights.bin'] != 'cd3449cc11894545af6022bc73d9a2b8be0af2c6f06bbc1bd0213317ffabd9f0':
        raise ValueError('GCam original identity changed')
    selected = [root / rel for rel in sorted(TOP_FILES)]
    for rel in ('app/src/main', 'app/src/androidTest', 'gradle'):
        selected += [p for p in (root / rel).rglob('*') if p.is_file()]
    if len(selected) != len(set(selected)):
        raise ValueError('Duplicate export input')
    for p in selected:
        if not p.is_file() or p.is_symlink():
            raise ValueError('Missing or symbolic export input: ' + str(p))
        if p.suffix.lower() in {'.apk', '.jks', '.keystore', '.pem', '.p12', '.dng'}:
            raise ValueError('Unexpected binary/private export input: ' + str(p))
        if root.resolve() not in p.resolve().parents:
            raise ValueError('Export input escapes source tree')
    return sorted(selected)


def audit_apk(apk, root=ROOT):
    manifest = json.loads((root / 'demo_assets.json').read_text())
    with zipfile.ZipFile(apk) as z:
        libraries = {p for p in z.namelist() if p.endswith('.so')}
        expected = {'lib/arm64-v8a/' + name for name in ('libsr_demo.so', 'libwgpu_native.so', 'libc++_shared.so')}
        if libraries != expected:
            raise ValueError('Unexpected native library set: ' + str(libraries ^ expected))
        assets = {p[len('assets/'):] for p in z.namelist() if p.startswith('assets/') and not p.endswith('/')}
        if assets != set(manifest['assets']):
            raise ValueError('APK contains unexpected/missing model or resource')
        for name in assets:
            if sha(z.read('assets/' + name)) != manifest['assets'][name]:
                raise ValueError('APK resource digest mismatch: ' + name)
        for name in z.namelist():
            if name.endswith(('.dex', '.so')):
                data = z.read(name)
                if FORBIDDEN.search(data.decode('latin1')):
                    raise ValueError('Removed implementation marker remains in ' + name)
        return {'apkSha256': sha(Path(apk).read_bytes()), 'apkBytes': Path(apk).stat().st_size,
                'nativeLibraries': sorted(libraries), 'assetCount': len(assets), 'status': 'passed'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--apk', type=Path)
    parser.add_argument('--report', type=Path)
    args = parser.parse_args()
    selected = source_files()
    report = {'sourceAudit': 'passed', 'exportFileCount': len(selected),
              'exportSourceBytes': sum(p.stat().st_size for p in selected)}
    if args.apk:
        report['apkAudit'] = audit_apk(args.apk)
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
