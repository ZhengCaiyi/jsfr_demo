#!/usr/bin/env python3
"""Export only the reviewed standalone source tree, never repository history."""
import argparse
import hashlib
import json
from pathlib import Path
import tempfile
import zipfile
from audit_demo import ROOT, source_files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    if output == ROOT or ROOT in output.parents:
        raise ValueError('Write exports outside the working tree')
    selected = source_files()
    inventory = {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in selected}
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=output.parent, suffix='.tmp', delete=False) as f:
        temporary = Path(f.name)
    try:
        with zipfile.ZipFile(temporary, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as z:
            for p in selected:
                z.write(p, 'sr-demo/' + p.relative_to(ROOT).as_posix())
            z.writestr('sr-demo/SOURCE_MANIFEST.json', json.dumps(inventory, indent=2) + '\n')
        with zipfile.ZipFile(temporary) as z:
            expected = {'sr-demo/' + p for p in inventory} | {'sr-demo/SOURCE_MANIFEST.json'}
            if set(z.namelist()) != expected:
                raise ValueError('ZIP inventory differs from allowlist')
            for rel, expected_sha in inventory.items():
                if hashlib.sha256(z.read('sr-demo/' + rel)).hexdigest() != expected_sha:
                    raise ValueError('ZIP content digest mismatch: ' + rel)
        temporary.replace(output)
    finally:
        temporary.unlink(missing_ok=True)
    print(json.dumps({'output': str(output), 'files': len(inventory), 'bytes': output.stat().st_size,
                      'sha256': hashlib.sha256(output.read_bytes()).hexdigest(),
                      'historyAndCachesIncluded': False}, indent=2))


if __name__ == '__main__':
    main()
