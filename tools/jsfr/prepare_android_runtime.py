"""Fetch the pinned, optimized arm64 wgpu-native runtime used by JSFR."""
import argparse
import hashlib
from pathlib import Path
import shutil
import urllib.request
import zipfile

VERSION = "v29.0.1.1"
SHA256 = "721741f1b05a20c1738166bedf7a5efb2ba4b382da689526d3fc33de22bdd573"
URL = f"https://github.com/gfx-rs/wgpu-native/releases/download/{VERSION}/wgpu-android-aarch64-release.zip"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--archive", type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    archive = args.archive or args.output / "runtime.zip"
    if not archive.is_file():
        temporary = archive.with_suffix(".download")
        with urllib.request.urlopen(URL, timeout=60) as source, temporary.open("wb") as dest:
            shutil.copyfileobj(source, dest)
        temporary.replace(archive)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
        raise ValueError("wgpu-native release checksum mismatch")
    with zipfile.ZipFile(archive) as bundle:
        for name in ("include/webgpu/webgpu.h", "include/webgpu/wgpu.h", "lib/libwgpu_native.so"):
            dest = args.output / name
            data = bundle.read(name)
            if not dest.is_file() or hashlib.sha256(dest.read_bytes()).digest() != hashlib.sha256(data).digest():
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(data)
    # IMPORTED_NO_SONAME intentionally links by -l name. AGP then needs an
    # explicit jniLibs input rather than inferring this library from a path.
    packaged = args.output / "jni/arm64-v8a/libwgpu_native.so"
    packaged.parent.mkdir(parents=True, exist_ok=True)
    data = (args.output / "lib/libwgpu_native.so").read_bytes()
    if not packaged.is_file() or packaged.read_bytes() != data:
        packaged.write_bytes(data)
    (args.output / "version.txt").write_text(f"{VERSION}\narchive_sha256={SHA256}\n")


if __name__ == "__main__":
    main()
