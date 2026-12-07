# VidDeck licenses

> This is an English translation of [README.md](README.md); if they differ, the Japanese original prevails.

VidDeck is a fork (derivative version) of VTR-PON3, developed by Mr. Tetsu Suzuki (Pondashi). It is developed as a fork by TOSHIYA INOUE and is not an official Pondashi release.

- VidDeck modifications and additions: Copyright (c) 2026 TOSHIYA INOUE
- Original VTR-PON parts: Copyright (c) 2026 Tetsu Suzuki

The VidDeck modifications and additions are also offered under the same terms as the original VTR-PON, shown in the table below (MPL-2.0 for the application). The original copyright notices are not removed.

## Terms of the original VTR-PON

Copyright (c) 2026 Tetsu Suzuki

| Scope | Terms | Text |
| --- | --- | --- |
| Original (self-authored) parts of this repository other than the exceptions below, such as the application source, helper programs, tests, build scripts and documents | Mozilla Public License 2.0 (MPL-2.0) | [MPL-2.0.txt](MPL-2.0.txt) |
| The self-authored test patterns, their generators, previews and catalog under `assets/testpatterns/` | CC0 1.0 Universal | [CC0-1.0.txt](CC0-1.0.txt) |

The implementation and licenses of the add-ons are managed in their own independent repositories. The files in `apps/desktop/` used by the application for add-on management and for communicating with add-ons are under MPL-2.0.

This table is a license for the self-authored parts and does not relicense third-party code such as Qt, GStreamer or zlib. Refer to the third-party notices and their original license texts included with each distribution.

CC0 applies to the rights held by the rights holder. It does not waive standard names such as SMPTE, trademarks, fonts, codecs, the tools used, or rights held by third parties. It also does not apply to media or VST3 plug-ins added by users.

## Bundled add-ons (VidDeck editions)

The VidDeck installer bundles the VidDeck edition **1.1.0** of the NDI® add-on as a package in the `addon-packages` folder. It is not built into the application; it is installed only when the user presses its "Install" button in "Settings → Add-ons" and agrees to the terms of use and notices contained in the package. The SDK and NDI Runtime / NDI Tools are not bundled. VidDeck 1.29.0 removed the ATEM and DeckLink add-ons and the virtual camera.

The self-authored parts of the add-on (Copyright (c) 2026 Tetsu Suzuki) and the VidDeck modifications (Copyright (c) 2026 TOSHIYA INOUE) are under MIT. The ID and file name of the VidDeck edition is `viddeck-network-video-addon`; the table below shows the upstream repository it is based on. Code generated from the SDK is subject to the SDK notices, and the scope is explained in `licenses/` of the package (the original commit is recorded in `licenses/RELEASE-SOURCE.md`).

| Add-on | Original source | SDK used for generation | Software required for use |
| --- | --- | --- | --- |
| Network Video (NDI® compatible) 1.1.0 | [vtr-pon-network-video-addon](https://github.com/pondashicom/vtr-pon-network-video-addon) | NDI 6 SDK 6.4.0.2 | NDI 6 Runtime ([ndi.video](https://ndi.video/)) |

Use of the NDI add-on is subject to the conditions of section 3(d) of the NDI SDK License Agreement (also included in the add-on's `licenses/NDI-TERMS.md` and in the installer's license agreement). NDI® is a registered trademark of Vizrt NDI AB. For details, see [https://ndi.video/](https://ndi.video/). VidDeck and the add-on are not endorsed or warranted by NDI.

## Trademarks

Stream Deck and Elgato are trademarks of Corsair Memory, Inc. VidDeck controls the Stream Deck directly over USB, but is not endorsed or warranted by Corsair or Elgato. Roland is a trademark of Roland Corporation. VidDeck is not endorsed or warranted by Roland.

## Microsoft redistributable files

The bundled Microsoft redistributable files (Visual C++ runtime, D3Dcompiler_47.dll, dxcompiler.dll, dxil.dll) are subject to Microsoft's redistribution terms. Modification, and reverse engineering, disassembly or decompilation except to the extent permitted by law, are prohibited. Microsoft provides no warranty or support for these files. The Visual C++ runtime files are unmodified copies from the redistributable folder (Microsoft.VC143.CRT) of Visual Studio 2022 Build Tools, distributed under the Distributable Code terms of the Visual Studio Community 2022 license that applies to the author (an individual developer of an open-source project; see [third-party/microsoft](third-party/microsoft/)).

## Patents

VidDeck is distributed free of charge as open source. The bundled FFmpeg (LGPL) includes decoders such as H.264, HEVC and AAC. Patents exist for these formats, and depending on the country and the type of use (such as broadcasting or streaming for business), a patent license may be required. The distribution of VidDeck does not grant any patent license.

## Third-party code in the Windows distribution

- [Third-party notices and their scope](THIRD-PARTY-NOTICES.en.md)
- [Version-pinned third-party source locations and build modifications](THIRD-PARTY-SOURCES.en.md)
- [List of notices to open in a browser](README.en.html)

VidDeck uses shared libraries such as Qt and GStreamer. The VidDeck terms do not restrict the right to replace the LGPL libraries with compatible modified versions, or to perform the reverse engineering necessary to examine such modifications. Exit the application and replace the DLLs / plug-ins. Qt is placed next to the executable and in each plug-in directory, and GStreamer in `gstreamer/bin/` and `gstreamer/lib/gstreamer-1.0/`.

VidDeck is distributed at https://apps.fhs.co.jp/viddeck/. The VidDeck source is published on GitHub (https://github.com/toshiyaaa/VidDeck). The publication location and the commit corresponding to this distribution are recorded in `LOCAL-BUILD.txt`. This document also points to the [application source](https://github.com/pondashicom/vtr-pon/tree/main/3/windows) and [build instructions](https://github.com/pondashicom/vtr-pon/blob/main/3/windows/BUILDING.md) of the upstream VTR-PON it is based on, and to the [version-pinned third-party source locations](THIRD-PARTY-SOURCES.en.md).
