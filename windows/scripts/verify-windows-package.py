"""Verify the staged Windows payload and ZIP against their file manifest."""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import sys
import subprocess
import tempfile
import zipfile

from viddeck_codesign import pe_files, unsigned_pe_files, verify_files


ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--distribution-dir", type=Path,
                        default=ROOT / "build" / "distribution")
    args = parser.parse_args()
    version = json.loads((ROOT / "release/version.json").read_text(
        encoding="utf-8"))["version"]
    base = f"VidDeck-{version}-windows-x64"
    stage = args.distribution_dir.resolve() / base
    archive = args.distribution_dir.resolve() / f"{base}.zip"
    manifest = json.loads((stage / "payload-manifest.json").read_text(
        encoding="utf-8"))
    license_args = [sys.executable, str(ROOT / "scripts/verify-release-licenses.py"),
                    "--stage", str(stage)]
    local_build = manifest.get("localBuild") is True
    if json.loads((ROOT / "release/version.json").read_text(encoding="utf-8")).get("releaseReady"):
        license_args.append("--require-source-record")
    if local_build:
        # build-windows-package.py --local skips the official audited hashes.
        if not (stage / "LICENSE/LOCAL-BUILD.txt").is_file():
            raise RuntimeError("Local build payload lacks LICENSE/LOCAL-BUILD.txt")
        print("LOCAL BUILD: skipped the pinned third-party binary audit")
    else:
        subprocess.run(license_args, check=True)
    if manifest["version"] != version or manifest["profile"] != "VidDeck":
        raise RuntimeError("Manifest version/profile mismatch")
    license_version = json.loads((stage / "LICENSE/third-party-components.json").read_text(
        encoding="utf-8"))["payloadVersion"]
    if license_version != version:
        raise RuntimeError("License inventory version mismatch")
    required_elements = {"playbin", "scaletempo", "deinterlace",
                         "d3d11upload", "d3d11convert",
                         "appsink", "audiomixer", "wasapi2sink", "id3demux"}
    packaged_elements = {entry["element"] for entry in manifest["gstreamerElements"]}
    if not required_elements <= packaged_elements:
        raise RuntimeError(f"Missing required GStreamer elements: {required_elements - packaged_elements}")
    packaged_plugins = {entry["name"]: entry["file"]
                        for entry in manifest.get("gstreamerPlugins", [])}
    if packaged_plugins.get("typefindfunctions") != "gsttypefindfunctions.dll":
        raise RuntimeError("Missing GStreamer typefindfunctions plug-in")
    expected = {entry["path"]: entry for entry in manifest["files"]}
    actual = {path.relative_to(stage).as_posix() for path in stage.rglob("*")
              if path.is_file()} - {"payload-manifest.json"}
    if set(expected) != actual:
        raise RuntimeError(f"Payload file list mismatch: {set(expected) ^ actual}")
    for name, entry in expected.items():
        path = stage / name
        if path.stat().st_size != entry["size"] or \
                hashlib.sha256(path.read_bytes()).hexdigest() != entry["sha256"]:
            raise RuntimeError(f"Payload hash mismatch: {name}")
    with zipfile.ZipFile(archive) as zipped:
        if set(zipped.namelist()) != actual | {"payload-manifest.json"}:
            raise RuntimeError("ZIP file list mismatch")
        if zipped.testzip():
            raise RuntimeError("ZIP CRC failure")
        for name in actual | {"payload-manifest.json"}:
            if hashlib.sha256(zipped.read(name)).digest() != \
                    hashlib.sha256((stage / name).read_bytes()).digest():
                raise RuntimeError(f"ZIP content mismatch: {name}")
    if any(name.startswith(("audio-addons/", "switcher-addons/", "decklink-addons/",
                            "network-video-addons/", "virtual-camera/")) for name in actual):
        raise RuntimeError("Separately distributed add-on was included")
    bundled = [name for name in actual if name.startswith("addon-packages/")]
    if any(not name.startswith("addon-packages/viddeck-network-video-addon-") for name in bundled):
        raise RuntimeError(f"Only the NDI add-on package may be bundled: {sorted(bundled)}")
    for required in ("viddeck-addon-manager.exe", "viddeck-addon-runtime-probe.exe"):
        if required not in actual:
            raise RuntimeError(f"Missing add-on management file: {required}")
    # VidDeck 1.35.3: a signed payload has no unsigned binary at all, the DLLs
    # inside the bundled add-on packages included (Smart App Control).
    if manifest.get("signed"):
        binaries = pe_files(stage)
        unsigned = unsigned_pe_files(stage)
        if unsigned:
            raise RuntimeError(f"Unsigned binaries in a signed payload: {unsigned}")
        verify_files(binaries)
        with tempfile.TemporaryDirectory(prefix="viddeck-addon-check-") as scratch:
            for name in bundled:
                with zipfile.ZipFile(stage / name) as package:
                    for member in package.namelist():
                        if member.lower().endswith((".dll", ".exe")):
                            target = Path(scratch) / Path(name).stem / Path(member).name
                            target.parent.mkdir(parents=True, exist_ok=True)
                            target.write_bytes(package.read(member))
            addon_binaries = pe_files(Path(scratch))
            if bundled and not addon_binaries:
                raise RuntimeError("No binaries found in the bundled add-on packages")
            if unsigned_pe_files(Path(scratch)):
                raise RuntimeError("Unsigned binary in a bundled add-on package; "
                                   "sign it in viddeck-addons\\build-addons.cmd")
            if addon_binaries:
                verify_files(addon_binaries)
        print(f"Signatures verified: {len(binaries)} binaries, "
              f"{len(addon_binaries)} add-on binaries")
    print(f"Verified {len(actual) + 1} payload files and ZIP: {archive}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, ValueError, KeyError, zipfile.BadZipFile,
            subprocess.CalledProcessError) as error:
        print(f"VERIFY ERROR: {error}", file=sys.stderr)
        sys.exit(1)
