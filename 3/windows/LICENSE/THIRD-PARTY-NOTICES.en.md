# Third-party notices for the Windows version

> This is an English translation of [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md); if they differ, the Japanese original prevails.

This covers the Windows x64 distribution of VidDeck (a derivative version of VTR-PON3). The paths, SHA-256 hashes, licenses and the mapping to the original texts of the 120 third-party binary files checked on 2026-12-04 (including 44 GStreamer plug-ins) are recorded in [third-party-components.json](third-party-components.json). When versions or files change, the notices are updated as well.

The MPL-2.0 / MIT / CC0-1.0 terms for the self-authored parts apply to the scope described in [README.en.md](README.en.md). The code below is subject to the terms of its respective rights holders. The original texts of the copyright notices, disclaimers and license texts are included in `third-party/`, and their origin and hashes are recorded in [notice-provenance.json](third-party/notice-provenance.json).

## Qt 6.8.3

Copyright (C) The Qt Company Ltd. and other contributors.

Qt Core, Gui, Widgets, Network, Svg and the corresponding Windows / image / TLS and other plug-ins are used as shared libraries, and LGPL-3.0-only is chosen. The [LGPL 3 original text](third-party/qt/LGPL-3.0-only.txt) and the [GPL 3 original text](third-party/qt/GPL-3.0-only.txt) referred to by its conditions are included. Qt's EntryPoint code is under [BSD-3-Clause](third-party/qt/BSD-3-Clause.txt).

- [List of copyrights, versions and original texts of code included in Qt Base / Qt SVG](third-party/qt/ATTRIBUTIONS.md)

For FreeType, the FTL is chosen. Parts of this software are copyright © The FreeType Project (www.freetype.org). All rights reserved. This software is based in part on the work of the Independent JPEG Group.

## GStreamer 1.28.9, codecs and related libraries

Of GStreamer Core, Base, Good, Bad and libav, the shared libraries, plug-ins and scanner recorded in the file list are used. The GStreamer [LGPL original text](third-party/gstreamer/COPYING), the copyright notices of each module and the original texts of the dependent libraries are included. The terms are not determined from the plug-in category names alone; the notices of the files concerned and their dependencies have been checked.

This software uses libraries from the FFmpeg project under the LGPL version 2.1 or later. They are a playback dependency through `gstlibav.dll`, and the files concerned are `avcodec-61.dll`, `avfilter-10.dll`, `avformat-61.dll`, `avutil-59.dll`, `swresample-5.dll` and `swscale-8.dll`. The runtime license strings and build configuration of the 6 DLLs have been recorded in the file list. See the [FFmpeg license terms](third-party/ffmpeg/LICENSE.md), the [LGPL 2.1 original text](third-party/ffmpeg/COPYING.LGPLv2.1), and the [corresponding source and Cerbero modifications](THIRD-PARTY-SOURCES.en.md). FFmpeg is a trademark of Fabrice Bellard.

`x264`, `gstx264.dll`, `ffmpeg.exe` and `ffprobe.exe` are not included in this distribution. The license of the self-made H.264/AAC test media is CC0, which covers a different subject from the terms of the decoders.

The dependent libraries are GLib 2.82.4, graphene 1.10.8, libffi 3.2.9999.5, proxy-libintl 0.5, FFmpeg 7.1, bzip2 1.0.8, FLAC 1.4.3, libjpeg-turbo 3.1.0, libogg 1.3.5, libpng 1.6.56, libvorbis 1.3.7, mpg123 1.32.7, Opus 1.5.2, ORC 0.4.42, PCRE2 10.42 and zlib 1.3.1 (checked against the Cerbero 1.28.9 recipes). Libraries of the same name built into Qt may be of different versions and are covered separately in the Qt notices.

- graphene 1.10.8, used by `gstgl-1.0-0.dll`: Copyright 2014 Emmanuele Bassi. All rights reserved. MIT. [Original text](third-party/graphene/LICENSE.txt)

## NDI output plug-in (gst-plugins-rs)

`gstreamer/lib/gstreamer-1.0/gstndi.dll` is the NDI plug-in of gst-plugins-rs 0.15.4 (tag `gstreamer-1.28.9` of GStreamer 1.28.9, commit 5d373ca6853603b5ca7a3167098c75847683d0b9) and is under the Mozilla Public License 2.0. Its authors are Ruben Gonzalez, Daniel Vilar, Sebastian Dröge and other contributors to gst-plugins-rs (the authors in `Cargo.toml`; the source has no individual copyright notices). See the [MPL 2.0 original text](third-party/gst-plugins-rs/net/ndi/LICENSE-MPL-2.0); the corresponding source is in [THIRD-PARTY-SOURCES.en.md](THIRD-PARTY-SOURCES.en.md).

This DLL is built with Rust 1.96.0 and statically contains Rust crates such as glib and gstreamer-rs and the Rust standard library (MIT / Apache-2.0 / ISC / Unlicense). The versions, copyright notices and original texts of the crates are collected in [CRATES.md](third-party/gst-plugins-rs/CRATES.md). The NDI SDK and NDI Runtime are not included; the NDI Runtime installed by the user is loaded at run time. NDI® is a registered trademark of Vizrt NDI AB.

## Rendering, Microsoft Runtime and installer

- `opengl32sw.dll`: Mesa 11.2.2 / LLVM 3.6.2. It matches the signed llvmpipe binary from the Qt distribution. The [Mesa original text](third-party/mesa/docs/license.html), the [notices in the code](third-party/mesa/NOTICE-HEADERS.txt) and the [LLVM original text](third-party/llvm/LICENSE.TXT) are included.
- Visual C++ Runtime 14.44.35211.0: © Microsoft Corporation. All rights reserved. Unmodified files from `VC/Redist/MSVC/14.44.35112/x64/Microsoft.VC143.CRT` of Visual Studio 2022 Build Tools. See the [original license text of the Visual Studio used](third-party/microsoft/Visual-Studio-2022-Community-License-EN.docx) and [Microsoft's redistribution list](https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution).
- `D3Dcompiler_47.dll` 6.3.9600.16384: a Windows 8.1 SDK redistributable file taken from the Qt distribution. The [SDK license original text](third-party/microsoft/Windows%208.1%20SDK%20License.rtf) is included.
- `dxcompiler.dll` / `dxil.dll` 1.9.2602.17: unmodified files matching `Redist/D3D/x64` of Windows SDK 10.0.26100. The [SDK license original text](third-party/microsoft/Windows-10-SDK-license.rtf) and the [third-party notices of DirectXShaderCompiler](third-party/microsoft/DirectXShaderCompiler-NOTICES.txt) are included.
- The setup EXE uses Inno Setup 6.7.3. [Inno Setup License](third-party/inno-setup/LICENSE.txt). Copyright (C) 1997-2026 Jordan Russell. Portions Copyright (C) 2000-2026 Martijn Laan.

The original Microsoft texts for SDKs and development tools are reference material showing the basis for redistribution. They do not replace the rights under the self-authored MPL code or the LGPL libraries with Microsoft's terms.

## Code ported from source

- The Stream Deck USB HID protocol (`apps/desktop/streamdeck_protocol.h`) is a C++ reimplementation based on python-elgato-streamdeck and is contained in `viddeck.exe`. python-elgato-streamdeck, Copyright Dean Camera (www.fourwalledcubicle.com), https://github.com/abcminiuser/python-elgato-streamdeck . [License text](third-party/python-elgato-streamdeck/LICENSE) (described as MIT in its README).

## Reading the notices per file

From the [browser list](README.en.html), the original texts of each component can be opened directly. For how to replace the shared libraries, see [README.en.md](README.en.md); for the corresponding source, see [THIRD-PARTY-SOURCES.en.md](THIRD-PARTY-SOURCES.en.md).

The VidDeck installer bundles the VidDeck edition 1.1.0 of the NDI® add-on (`viddeck-network-video-addon`) as a package in `addon-packages`. It is not built into the application; it is installed only when the user presses its "Install" button in "Settings → Add-ons" and agrees to the terms of use and notices of the package. The SDK and NDI Runtime / NDI Tools are not included and are not relicensed under the MPL of the application or the MIT of the add-on. NDI® is a registered trademark of Vizrt NDI AB ([ndi.video](https://ndi.video/)).
