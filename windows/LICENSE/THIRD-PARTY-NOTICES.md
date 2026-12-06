# Windows 版の第三者通知

> English translation: [THIRD-PARTY-NOTICES.en.md](THIRD-PARTY-NOTICES.en.md)（英語訳。内容が異なる場合は、この日本語版が優先します）

対象は VidDeck（VTR-PON3 の派生版）の Windows x64 配布構成です。2026-12-04 に照合した第三者バイナリ 120 ファイル（GStreamer プラグイン 44 個を含む）のパス・SHA-256・ライセンス・原文への対応は [third-party-components.json](third-party-components.json) に記録しています。版やファイルが変わる場合には通知も更新します。

自作部分の MPL-2.0 / MIT / CC0-1.0 は [README.md](README.md) の範囲に適用します。以下のコードには各権利者の条件を適用します。著作権表示・免責・許諾文の原文は `third-party/` に収録し、出典とハッシュは [notice-provenance.json](third-party/notice-provenance.json) に記録しています。

## Qt 6.8.3

Copyright (C) The Qt Company Ltd. and other contributors.

Qt Core、Gui、Widgets、Network、Svg と対応する Windows / 画像 / TLS 等のプラグインを共有ライブラリとして使用し、LGPL-3.0-only を選択します。[LGPL 3 原文](third-party/qt/LGPL-3.0-only.txt)と、その条件が参照する [GPL 3 原文](third-party/qt/GPL-3.0-only.txt)を収録します。Qt の EntryPoint コードは [BSD-3-Clause](third-party/qt/BSD-3-Clause.txt) です。

- [Qt Base / Qt SVG 内包コードの著作権・版・原文一覧](third-party/qt/ATTRIBUTIONS.md)

FreeType は FTL を選択します。Parts of this software are copyright © The FreeType Project (www.freetype.org). All rights reserved. This software is based in part on the work of the Independent JPEG Group.

## GStreamer 1.28.9 とコーデック等

GStreamer Core、Base、Good、Bad、libav のうち、ファイル一覧に記録した共有ライブラリ・プラグイン・scanner を使用します。GStreamer の [LGPL 原文](third-party/gstreamer/COPYING)、各モジュールの著作権表示、依存ライブラリの原文を収録しています。プラグインの区分名だけでは条件を決めず、対象ファイルの表示と依存関係を照合しています。

このソフトウェアは FFmpeg プロジェクトのライブラリを LGPL version 2.1 or later の下で使用します。`gstlibav.dll` を通じた再生依存で、対象は `avcodec-61.dll`、`avfilter-10.dll`、`avformat-61.dll`、`avutil-59.dll`、`swresample-5.dll`、`swscale-8.dll` です。6 DLL の実行時ライセンス表示とビルド設定をファイル一覧へ記録しました。[FFmpeg の許諾条件](third-party/ffmpeg/LICENSE.md)、[LGPL 2.1 原文](third-party/ffmpeg/COPYING.LGPLv2.1)、[対応ソースと Cerbero の修正](THIRD-PARTY-SOURCES.md)を参照してください。FFmpeg は Fabrice Bellard の商標です。

`x264`、`gstx264.dll`、`ffmpeg.exe`、`ffprobe.exe` はこの配布物に含みません。H.264/AAC の自作テスト素材の許諾は CC0 で、デコーダーの条件とは対象が異なります。

依存ライブラリは GLib 2.82.4、graphene 1.10.8、libffi 3.2.9999.5、proxy-libintl 0.5、FFmpeg 7.1、bzip2 1.0.8、FLAC 1.4.3、libjpeg-turbo 3.1.0、libogg 1.3.5、libpng 1.6.56、libvorbis 1.3.7、mpg123 1.32.7、Opus 1.5.2、ORC 0.4.42、PCRE2 10.42、zlib 1.3.1 です（Cerbero 1.28.9 のレシピで照合）。Qt 内部に組み込まれる同名ライブラリは版が異なる場合があり、Qt の通知に分けています。

- `gstgl-1.0-0.dll` が使う graphene 1.10.8: Copyright 2014 Emmanuele Bassi. All rights reserved. MIT。[原文](third-party/graphene/LICENSE.txt)

## NDI 出力プラグイン（gst-plugins-rs）

`gstreamer/lib/gstreamer-1.0/gstndi.dll` は gst-plugins-rs 0.15.4（GStreamer 1.28.9 のタグ `gstreamer-1.28.9`、コミット 5d373ca6853603b5ca7a3167098c75847683d0b9）の NDI プラグインで、Mozilla Public License 2.0 です。作者は Ruben Gonzalez、Daniel Vilar、Sebastian Dröge ほか gst-plugins-rs の貢献者です（`Cargo.toml` の authors。ソースに個別の著作権表示はありません）。[MPL 2.0 原文](third-party/gst-plugins-rs/net/ndi/LICENSE-MPL-2.0)、対応ソースは [THIRD-PARTY-SOURCES.md](THIRD-PARTY-SOURCES.md) です。

このDLLは Rust 1.96.0 でビルドされ、glib・gstreamer-rs などの Rust クレートと Rust 標準ライブラリ（MIT / Apache-2.0 / ISC / Unlicense）を静的に含みます。クレートの版・著作権表示・原文は [CRATES.md](third-party/gst-plugins-rs/CRATES.md) にまとめています。NDI SDK・NDI Runtime は含まず、利用者がインストールした NDI Runtime を実行時に読み込みます。NDI® is a registered trademark of Vizrt NDI AB。

## 描画・Microsoft Runtime・インストーラー

- `opengl32sw.dll`: Mesa 11.2.2 / LLVM 3.6.2。Qt 配布元の署名済み llvmpipe バイナリと一致しています。[Mesa の原文](third-party/mesa/docs/license.html)、[コード内の通知](third-party/mesa/NOTICE-HEADERS.txt)、[LLVM の原文](third-party/llvm/LICENSE.TXT)を収録しています。
- Visual C++ Runtime 14.44.35211.0: © Microsoft Corporation. All rights reserved. Visual Studio 2022 Build Tools の `VC/Redist/MSVC/14.44.35112/x64/Microsoft.VC143.CRT` からの未改変ファイルです。[使用した Visual Studio の許諾原文](third-party/microsoft/Visual-Studio-2022-Community-License-EN.docx)、[Microsoft の再頒布一覧](https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution)を参照してください。
- `D3Dcompiler_47.dll` 6.3.9600.16384: Qt 配布物からの Windows 8.1 SDK 系再頒布ファイルです。[SDK 許諾原文](third-party/microsoft/Windows%208.1%20SDK%20License.rtf)を収録しています。
- `dxcompiler.dll` / `dxil.dll` 1.9.2602.17: Windows SDK 10.0.26100 の `Redist/D3D/x64` と一致する未改変ファイルです。[SDK 許諾原文](third-party/microsoft/Windows-10-SDK-license.rtf)と [DirectXShaderCompiler の第三者通知](third-party/microsoft/DirectXShaderCompiler-NOTICES.txt)を収録しています。
- セットアップ EXE は Inno Setup 6.7.3 を使用します。[Inno Setup License](third-party/inno-setup/LICENSE.txt)。Copyright (C) 1997-2026 Jordan Russell. Portions Copyright (C) 2000-2026 Martijn Laan.

Microsoft の SDK・開発ツール向け原文は、再頒布の根拠を示す参照資料です。自作 MPL コードや LGPL ライブラリの権利を、Microsoft の条件で置き換えるものではありません。

## ソースから移植したコード

- Stream Deck の USB HID プロトコル（`apps/desktop/streamdeck_protocol.h`）は python-elgato-streamdeck を参考に C++ で再実装したもので、`viddeck.exe` に含まれます。python-elgato-streamdeck, Copyright Dean Camera (www.fourwalledcubicle.com), https://github.com/abcminiuser/python-elgato-streamdeck 。[許諾文](third-party/python-elgato-streamdeck/LICENSE)（README では MIT と表記）。

## ファイル別に通知を読む

[ブラウザー用一覧](README.html)から、各コンポーネントの原文を直接開けます。共有ライブラリの交換方法は [README.md](README.md)、対応ソースは [THIRD-PARTY-SOURCES.md](THIRD-PARTY-SOURCES.md)を参照してください。

VidDeck のインストーラーには NDI® アドオンの VidDeck 版 1.1.0（`viddeck-network-video-addon`）を `addon-packages` のパッケージとして同梱します。本体には組み込まれず、「設定 → アドオン」で「インストール」ボタンを押し、パッケージの利用条件・通知に同意したときだけ導入されます。SDK、NDI Runtime・NDI Tools は含まれず、本体の MPL やアドオンの MIT で再許諾されません。NDI® is a registered trademark of Vizrt NDI AB（[ndi.video](https://ndi.video/)）。[同梱アドオンの条件・ソース案内](README.md#同梱アドオンviddeck-版)を参照してください。
