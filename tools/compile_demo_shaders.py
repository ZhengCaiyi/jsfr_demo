#!/usr/bin/env python3
"""Compile or verify the two extracted general RAW/GCam Vulkan shaders."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ndk', type=Path, required=True)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    candidates = list((args.ndk / 'shader-tools').glob('*/glslc'))
    if len(candidates) != 1:
        raise ValueError('Expected one NDK glslc binary')
    with tempfile.TemporaryDirectory(prefix='sr-demo-shaders-') as folder:
        for name in ('raw_joint', 'gcam_finish'):
            source = ROOT / 'app/src/main/assets/gpu' / (name + '.comp')
            output = Path(folder) / (name + '.spv')
            subprocess.run([str(candidates[0]), '--target-env=vulkan1.1', '-O', str(source), '-o', str(output)], check=True)
            packaged = source.with_suffix('.comp.spv')
            if args.check:
                if output.read_bytes() != packaged.read_bytes():
                    raise ValueError('Compiled shader differs: ' + name)
            else:
                packaged.write_bytes(output.read_bytes())
            print(('verified ' if args.check else 'compiled ') + name)

if __name__ == '__main__':
    main()
