"""Build an app-local Windows candidate payload from the normal CMake build."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

from viddeck_codesign import sign_files, thumbprint_from, unsigned_pe_files



ROOT = Path(__file__).resolve().parents[1]
APP_FILES = (
    "viddeck.exe",
    "viddeck-pfl-output.exe",
    "viddeck-addon-manager.exe",
    "viddeck-addon-runtime-probe.exe",
)
# This list is intentionally explicit. Every selected plug-in is checked against
# the installed GStreamer package, including its reported license.
GST_ELEMENTS = (
    "playbin", "decodebin", "uridecodebin", "typefind", "filesrc",
    "filesink", "capsfilter", "queue", "tee", "valve",
    "videoconvert", "videoscale", "audioconvert", "audioresample",
    "scaletempo", "deinterlace", "volume", "level", "d3d11videosink", "d3d11convert",
    "d3d11upload", "d3d11testsrc", "d3d11overlay", "d3d11compositor",
    "wasapi2sink", "wasapi2src", "wasapisink", "mfvideosrc", "ksvideosrc",
    "autovideosink", "appsink", "imagefreeze", "pngdec",
    "jpegdec", "qtdemux", "h264parse", "avdec_h264", "avdec_aac",
    "avdec_vp9",
    "aacparse", "fakesink",
    "videotestsrc", "compositor", "audiomixer", "videorate",
    "matroskademux", "avidemux", "wavparse", "flacdec", "oggdemux",
    "vorbisdec", "opusdec", "mpegaudioparse", "mpg123audiodec",
    "id3demux",
    # Per-item Fill aspect mode (gst-plugins-good videocrop, LGPL).
    "aspectratiocrop",
    # VidDeck multi-output decks 2/3: GL upload, keystone shader and the
    # monitor sink (gst-plugins-base opengl, LGPL). Without these the extra
    # outputs fail with "no element glupload" in an installed build.
    "glupload", "glcolorconvert", "glshader", "glimagesink", "gldownload",
    # VidDeck 1.14.1: outputs 2/3 to NDI (gst-plugins-rs, MPL-2.0; the NDI
    # runtime itself is installed by the user), playbin's colour balance,
    # MPEG-TS media (AVCHD .mts / .m2ts; mpegpsdemux is left out, its license
    # reads "unknown") and the HEVC / MPEG-2 decoders. VidDeck 1.29.0 removed
    # DeckLink (decklinkvideosink and the 1080i field weaving, interlace).
    "ndisink", "videobalance",
    "tsdemux","mpegvideoparse", "h265parse",
    "avdec_h265", "avdec_mpeg2video", "avdec_ac3", "avdec_mp3",
    "d3d11h265dec",
)
# Typefind factories are plug-in features, not GstElement factories. Discoverer
# needs them before any playlist file can be classified.
GST_PLUGINS = ("typefindfunctions",)
# Startup and common audio playback depend on these. Keep this independent
# from GST_ELEMENTS so a missing entry fails before an installer is produced.
REQUIRED_ELEMENTS = (
    "playbin", "scaletempo", "deinterlace", "d3d11upload", "d3d11convert", "appsink",
    "audiomixer", "wasapi2sink", "id3demux",
)
DLL_LINE = re.compile(r"^\s*([A-Za-z0-9_.+-]+\.dll)\s*$", re.I | re.M)


def cache_value(cache: Path, name: str) -> str:
    match = re.search(rf"^{re.escape(name)}:[^=]*=(.*)$", cache.read_text(
        encoding="utf-8", errors="replace"), re.M)
    if not match or not match.group(1).strip():
        raise RuntimeError(f"Missing {name} in {cache}")
    return match.group(1).strip()


def run(args: list[str], env: dict[str, str]) -> str:
    result = subprocess.run(args, capture_output=True, text=True,
                            errors="replace", env=env)
    if result.returncode:
        raise RuntimeError(f"{' '.join(args)} failed ({result.returncode}):\n"
                           f"{result.stdout[-2000:]}\n{result.stderr[-2000:]}")
    return result.stdout


def copy(source: Path, destination: Path) -> Path:
    if not source.is_file():
        raise RuntimeError(f"Required input missing: {source}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, destination)
    return destination


def verify_packaged_gstreamer(stage: Path, gst_inspect: Path,
                              gst_discoverer: Path, gst_launch: Path,
                              smoke_media: list[Path],
                              sdk_env: dict[str, str]) -> None:
    """Exercise factories and media discovery using only the staged runtime."""
    gst_root = stage / "gstreamer"
    gst_bin = gst_root / "bin"
    scanner = gst_root / "libexec/gstreamer-1.0/gst-plugin-scanner.exe"
    # Running the SDK's copy would load SDK DLLs from its executable directory.
    # A temporary local copy exercises the same DLL/plugin paths as VTR-PON.
    local_inspect = gst_bin / "vtr-pon-package-gst-inspect.exe"
    local_discoverer = gst_bin / "vtr-pon-package-gst-discoverer.exe"
    local_launch = gst_bin / "vtr-pon-package-gst-launch.exe"
    copy(gst_inspect, local_inspect)
    copy(gst_discoverer, local_discoverer)
    copy(gst_launch, local_launch)
    try:
        with tempfile.TemporaryDirectory(prefix="vtr-pon-gst-check-") as scratch:
            id3_mp3 = Path(scratch) / "id3-smoke.mp3"
            run([str(gst_launch), "-q", "audiotestsrc", "num-buffers=24",
                 "!", "audioconvert", "!", "audioresample", "!",
                 "lamemp3enc", "!", "id3v2mux", "!", "filesink",
                 f"location={id3_mp3.as_posix()}"], sdk_env)
            if id3_mp3.read_bytes()[:3] != b"ID3":
                raise RuntimeError("Could not create ID3-tagged MP3 smoke fixture")
            env = dict(os.environ)
            env["PATH"] = os.pathsep.join((str(gst_bin),
                                            os.environ.get("SystemRoot", r"C:\Windows") + r"\System32",
                                            os.environ.get("SystemRoot", r"C:\Windows")))
            env.pop("GSTREAMER_1_0_ROOT_MSVC_X86_64", None)
            env["GST_PLUGIN_SYSTEM_PATH_1_0"] = str(gst_root / "lib/gstreamer-1.0")
            env["GST_PLUGIN_PATH_1_0"] = ""
            env["GST_PLUGIN_SCANNER"] = str(scanner)
            env["GST_REGISTRY_1_0"] = str(Path(scratch) / "registry.bin")
            for feature in (*GST_ELEMENTS, *GST_PLUGINS):
                run([str(local_inspect), feature], env)
            bundled_media = [stage / "assets/testpatterns/media" / name
                             for name in ("Aspect_Ratio_1080p30_20s.mp4",
                                          "Pink_Noise_48kHz_24bit_20s.wav",
                                          "Safety_Area_Pixel_Ruler_1080p30_20s.webm")]
            for media in (*bundled_media, id3_mp3, *smoke_media):
                result = run([str(local_discoverer), str(media)], env)
                if "Done discovering" not in result or "Duration:" not in result \
                        or "Missing plugins" in result:
                    raise RuntimeError(f"Packaged GStreamer could not discover {media}:\n"
                                       f"{result[-2000:]}")
            for media in (*bundled_media, id3_mp3):
                run([str(local_launch), "-q", "playbin",
                     f"uri={media.as_uri()}", "video-sink=fakesink",
                     "audio-sink=fakesink"], env)
            for name, decoder in (("aspect_ratio_preview.png", "pngdec"),
                                  ("safety_area_ruler_preview.jpg", "jpegdec")):
                image = stage / "assets/testpatterns/previews" / name
                run([str(local_launch), "-q", "filesrc",
                     f"location={image.as_posix()}", "!", decoder, "!",
                     "fakesink"], env)
    finally:
        local_inspect.unlink(missing_ok=True)
        local_discoverer.unlink(missing_ok=True)
        local_launch.unlink(missing_ok=True)


def verify_pe_imports(stage: Path, dumpbin: Path,
                      env: dict[str, str]) -> int:
    """Reject DLL imports absent from both the payload and Windows."""
    binaries = [path for path in stage.rglob("*")
                if path.suffix.lower() in (".exe", ".dll")]
    bundled = {path.name.lower() for path in binaries}
    windows = Path(os.environ.get("SystemRoot", r"C:\Windows"))
    missing: list[str] = []
    for binary in binaries:
        for name in set(DLL_LINE.findall(run(
                [str(dumpbin), "/dependents", str(binary)], env))):
            key = name.lower()
            if key in bundled or key.startswith(("api-ms-win-", "ext-ms-")):
                continue
            if (windows / "System32" / name).is_file() or \
                    (windows / name).is_file():
                continue
            missing.append(f"{binary.relative_to(stage)} -> {name}")
    if missing:
        raise RuntimeError("Unresolved packaged PE imports:\n" + "\n".join(missing))
    return len(binaries)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build")
    parser.add_argument("--distribution-dir", type=Path,
                        default=ROOT / "build" / "distribution")
    parser.add_argument("--smoke-media", type=Path, action="append", default=[],
                        help="Additional local media to discover with the packaged runtime")
    parser.add_argument("--addon-packages", type=Path,
                        default=ROOT.parent.parent / "viddeck-addons" / "packages",  # <source>\viddeck-addons
                        help="VidDeck add-on packages (*.viddeckaddon) to include in "
                             "addon-packages/ (installed from Settings > Add-ons)")
    parser.add_argument("--sign-thumbprint",
                        help="VidDeck 1.35.0: sign the VidDeck EXEs with this certificate "
                             "(default: VIDDECK_SIGN_THUMBPRINT; empty = unsigned)")
    parser.add_argument("--local", action="store_true",
                        help="Required for VidDeck: skip the pinned third-party hash audit "
                             "and mark the payload as a local build")
    args = parser.parse_args()
    missing_required = set(REQUIRED_ELEMENTS) - set(GST_ELEMENTS)
    if missing_required:
        raise RuntimeError(f"Missing required GStreamer elements: {sorted(missing_required)}")
    build = args.build_dir.resolve()
    distribution = args.distribution_dir.resolve()
    version = json.loads((ROOT / "release/version.json").read_text(
        encoding="utf-8"))["version"]
    if cache_value(build / "CMakeCache.txt", "VTRPON_APP_VERSION") != version:
        raise RuntimeError("Build version differs from release/version.json")
    local_commit = ""
    # VidDeck: only --local packages exist (the upstream public-release record,
    # which pointed at the VTR-PON repository, was removed in 1.29.0).
    if not args.local:
        raise RuntimeError("VidDeck packages are made with --local")
    if args.local:
        local_commit = run(["git", "-C", str(ROOT), "rev-parse", "HEAD"],
                           os.environ.copy()).strip()
        if run(["git", "-C", str(ROOT), "status", "--porcelain"], os.environ.copy()).strip():
            raise RuntimeError("Commit local changes before packaging a local build")
    base = f"VidDeck-{version}-windows-x64"
    stage = distribution / base
    archive = distribution / f"{base}.zip"
    if stage.exists() or archive.exists():
        raise RuntimeError(f"Candidate already exists: {stage} or {archive}")

    qt_dir = Path(cache_value(build / "CMakeCache.txt", "Qt6_DIR")).parents[2]
    gst_library_dirs = cache_value(build / "CMakeCache.txt", "GSTREAMER_LIBRARY_DIRS")
    gst_root = Path(gst_library_dirs.split(";")[0]).parent
    gst_bin = gst_root / "bin"
    gst_plugins = gst_root / "lib/gstreamer-1.0"
    gst_inspect = gst_bin / "gst-inspect-1.0.exe"
    gst_discoverer = gst_bin / "gst-discoverer-1.0.exe"
    gst_launch = gst_bin / "gst-launch-1.0.exe"
    scanner = gst_root / "libexec/gstreamer-1.0/gst-plugin-scanner.exe"
    compiler = Path(cache_value(build / "CMakeCache.txt", "CMAKE_CXX_COMPILER"))
    dumpbin = compiler.with_name("dumpbin.exe")
    windeployqt = qt_dir / "bin/windeployqt.exe"
    redist_root = compiler.parents[6] / "Redist/MSVC"
    crt_dirs = sorted(redist_root.glob("*/x64/Microsoft.VC143.CRT"))
    if not crt_dirs:
        raise RuntimeError(f"MSVC x64 redistributable DLLs not found: {redist_root}")
    crt_dir = crt_dirs[-1]
    for required in (gst_inspect, gst_discoverer, gst_launch, scanner, dumpbin,
                     windeployqt,
                     crt_dir / "vcruntime140.dll"):
        if not required.is_file():
            raise RuntimeError(f"Required tool/runtime missing: {required}")

    env = dict(os.environ)
    env["PATH"] = os.pathsep.join((str(qt_dir / "bin"), str(gst_bin),
                                    env.get("PATH", "")))
    stage.mkdir(parents=True)
    roots: list[Path] = []
    for name in APP_FILES:
        roots.append(copy(build / name, stage / name))
    shutil.copytree(ROOT / "assets/testpatterns", stage / "assets/testpatterns")
    shutil.copytree(ROOT / "LICENSE", stage / "LICENSE")
    # VidDeck 1.22.0: the user manual (scripts/build-manual.ps1 makes the PDF).
    manual = ROOT / "docs/manual/VidDeck-Manual.pdf"
    if not manual.is_file():
        raise RuntimeError("docs/manual/VidDeck-Manual.pdf is missing; run scripts/build-manual.ps1")
    copy(manual, stage / "manual/VidDeck-Manual.pdf")
    # VidDeck: the add-ons are built from their own repositories and only
    # shipped here as packages; Settings > Add-ons installs them on request.
    # VidDeck 1.29.0: only the NDI add-on is bundled (ATEM and DeckLink were removed).
    addon_packages = sorted(args.addon_packages.glob(
        "viddeck-network-video-addon-*-windows-x64.viddeckaddon")) if args.addon_packages.is_dir() else []
    if not addon_packages:
        print(f"NOTE: no add-on packages in {args.addon_packages}", file=sys.stderr)
    for package in addon_packages:
        copy(package, stage / "addon-packages" / package.name)
    license_version = json.loads((stage / "LICENSE/third-party-components.json").read_text(
        encoding="utf-8"))["payloadVersion"]
    if license_version != version:
        raise RuntimeError("License inventory version differs from release/version.json")
    (stage / "viddeck-distribution.txt").write_text("VidDeck\n", encoding="ascii")
    if args.local:
        # VidDeck: the public source repository (MPL 2.0 section 3.2). One URL
        # on the first line of release/source-repository.txt; empty until the
        # repository is published, and then the build is not for distribution.
        repo_file = ROOT / "release/source-repository.txt"
        source_repository = (repo_file.read_text(encoding="utf-8").strip().splitlines() or [""])[0].strip() \
            if repo_file.is_file() else ""
        if source_repository:
            source_line = (f"Source code: {source_repository}\n"
                           f"Matching commit: {local_commit}\n")
        else:
            print("WARNING: release/source-repository.txt is empty. Do not distribute this "
                  "build until the VidDeck source is published.", file=sys.stderr)
            source_line = ("Source code: not yet published. This build is for testing only and\n"
                           "must not be distributed.\n")
        (stage / "LICENSE/LOCAL-BUILD.txt").write_text(
            "VidDeck (c) 2026 TOSHIYA INOUE is a fork of VTR-PON3, developed as a fork\n"
            "by TOSHIYA INOUE. It is not an official Pondashi release.\n"
            f"Version: {version}\nSource commit (local repository): {local_commit}\n"
            + source_line +
            "VidDeck is covered by MPL 2.0 (LICENSE/MPL-2.0.txt). If you give this\n"
            "build to others, make the corresponding source available to them.\n"
            "Third-party binaries were taken from the local Qt, GStreamer and MSVC\n"
            "installations; their files, versions and notices are recorded in\n"
            "LICENSE/third-party-components.json.\n",
            encoding="utf-8")

    for exe in roots:
        # VidDeck 1.14.4: PDF support was removed. Without --no-pdf windeployqt
        # still adds the qpdf image-format plug-in and Qt6Pdf.dll.
        run([str(windeployqt), "--no-translations", "--no-compiler-runtime",
             "--no-pdf", "--dir", str(stage), str(exe)], env)
    # VS developer shells may make windeployqt pick a newer system SDK DLL.
    # Pin the audited Qt redistribution whose hash is in the license inventory.
    deployed_d3d = stage / "d3dcompiler_47.dll"
    if deployed_d3d.exists():
        deployed_d3d.unlink()
    copy(qt_dir / "bin/D3Dcompiler_47.dll", stage / "D3Dcompiler_47.dll")

    plugin_records: list[dict[str, str]] = []
    required_plugin_records: list[dict[str, str]] = []
    plugin_paths: set[Path] = set()
    for feature in (*GST_ELEMENTS, *GST_PLUGINS):
        info = run([str(gst_inspect), feature], env)
        filename = re.search(r"^\s*Filename\s+(.+)$", info, re.M)
        license_name = re.search(r"^\s*License\s+(.+)$", info, re.M)
        if not filename or not license_name:
            raise RuntimeError(f"Cannot inspect GStreamer feature: {feature}")
        source = Path(filename.group(1).strip())
        license_text = license_name.group(1).strip()
        # VidDeck 1.14.1: the NDI sink is from gst-plugins-rs under MPL-2.0,
        # the license VidDeck itself ships (LICENSE/MPL-2.0.txt).
        allowed = ("LGPL", "LGPL-2.1", "BSD", "MIT") + (("MPL",) if feature == "ndisink" else ())
        if source.parent.resolve() != gst_plugins.resolve() or \
                license_text not in allowed:
            raise RuntimeError(f"Unexpected plug-in source/license: {feature}: "
                               f"{source} ({license_text})")
        plugin_paths.add(source)
        if feature in GST_PLUGINS:
            required_plugin_records.append({"name": feature, "file": source.name,
                                            "license": license_text})
        else:
            plugin_records.append({"element": feature, "plugin": source.name,
                                   "license": license_text})
    for source in sorted(plugin_paths):
        roots.append(copy(source,
                          stage / "gstreamer/lib/gstreamer-1.0" / source.name))
    roots.append(copy(scanner,
                      stage / "gstreamer/libexec/gstreamer-1.0" / scanner.name))

    # Follow PE imports of the app and selected plug-ins through the GStreamer
    # bin directory. This catches codec and support libraries without copying
    # the entire SDK or its unrelated plug-ins.
    seen: set[str] = set()
    queue = roots[:]
    while queue:
        binary = queue.pop()
        for name in DLL_LINE.findall(run([str(dumpbin), "/dependents", str(binary)], env)):
            key = name.lower()
            if key in seen:
                continue
            source = gst_bin / name
            if source.is_file():
                seen.add(key)
                queue.append(copy(source, stage / "gstreamer/bin" / source.name))

    # zlib is an eager import of the main EXE and add-on manager, so it must be
    # beside those EXEs before the app can set its private DLL search path.
    copy(gst_bin / "z-1.dll", stage / "z-1.dll")
    # D3D shader support is loaded at runtime rather than through PE imports.
    for name in ("dxcompiler.dll", "dxil.dll"):
        copy(build / name, stage / name)
    for dll in crt_dir.glob("*.dll"):
        copy(dll, stage / dll.name)

    license_args = [sys.executable, str(ROOT / "scripts/verify-release-licenses.py"),
                    "--stage", str(stage)]
    if args.local:
        print("LOCAL BUILD: skipped the pinned third-party binary audit", file=sys.stderr)
    else:
        run(license_args, env)
    pe_files_verified = verify_pe_imports(stage, dumpbin, env)
    # VidDeck 1.35.0: Authenticode signature on VidDeck's own EXEs; before the
    # manifest so its hashes match. VidDeck 1.35.3: also every other binary
    # without a signature (GStreamer, zlib, ...): Smart App Control blocks an
    # unsigned DLL with 0xc0e90002. Files already signed (Qt, MSVC) keep theirs.
    thumbprint = thumbprint_from(args.sign_thumbprint)
    if thumbprint:
        to_sign = unsigned_pe_files(stage)
        sign_files(to_sign, thumbprint)
        print(f"SIGNED: {len(to_sign)} files", file=sys.stderr)
        still_unsigned = unsigned_pe_files(stage)
        if still_unsigned:
            raise RuntimeError(f"Unsigned binaries remain: {still_unsigned}")
    else:
        print("WARNING: unsigned build. Windows 11 Smart App Control will refuse to "
              "run it; do not distribute.", file=sys.stderr)
    verify_packaged_gstreamer(stage, gst_inspect, gst_discoverer, gst_launch,
                              [path.resolve() for path in args.smoke_media], env)

    files = []
    for path in sorted(stage.rglob("*")):
        if path.is_file():
            files.append({"path": path.relative_to(stage).as_posix(),
                          "size": path.stat().st_size,
                          "sha256": hashlib.sha256(path.read_bytes()).hexdigest()})
    (stage / "payload-manifest.json").write_text(json.dumps({
        "version": version, "profile": "VidDeck",
        **({"localBuild": True, "sourceCommit": local_commit} if args.local else {}),
        "gstreamerElements": plugin_records,
        "gstreamerPlugins": required_plugin_records,
        "peFilesVerified": pe_files_verified, "signed": bool(thumbprint), "files": files,
    }, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    with zipfile.ZipFile(archive, "x", compression=zipfile.ZIP_DEFLATED,
                         compresslevel=6, allowZip64=True) as output:
        for path in sorted(stage.rglob("*")):
            if path.is_file():
                output.write(path, path.relative_to(stage).as_posix())
    print(json.dumps({"stage": str(stage), "zip": str(archive),
                      "files": len(files) + 1, "bytes": archive.stat().st_size},
                     ensure_ascii=False))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, ValueError, KeyError) as error:
        print(f"PACKAGE ERROR: {error}", file=sys.stderr)
        sys.exit(1)
