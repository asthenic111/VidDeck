# VidDeck

![VidDeck: the controller window and its outputs (OUT 1 ON AIR, OUT 2 / OUT 3, Preview Output) on screens and NDI®](.github/hero.png)

VidDeck is a Windows 11 x64 playout application for live events and
productions: playlists of video, audio and still images, an EDIT preview,
fullscreen ON AIR output, multi-output (screens and NDI®), audio routing,
an NDI® add-on, Roland switcher, MIDI and Stream Deck control,
and primary/secondary redundancy. It runs only on x64 (Intel / AMD) PCs;
PCs with ARM CPUs are not supported.

VidDeck は Windows 11 x64 向けの映像送出アプリです。x64（Intel・AMD の CPU）の PC 専用で、ARM の CPU を搭載した PC には対応していません。

## Do not use VidDeck 1.36.4 or earlier / 1.36.4 以前は使用しないでください

**Use VidDeck 1.36.5 or later.** Earlier versions can make crackling noise
in the ON AIR sound and have other problems found in field tests. They are
no longer distributed. If an earlier version is installed on a PC, install
the latest version over it before the next show.

**Use VidDeck 1.36.6 or later.** Updating to 1.36.5 removes the NDI add-on.
After installing 1.36.6 over it, click Install for NDI in Settings > Add-ons.

**VidDeck 1.36.5 以降を使ってください。** それより前の版では、オンエアの音に
ブツブツとノイズが入るなど、実地の試験で見つかった問題があります。古い版の
配布は終了しました。古い版が入っている PC は、次の本番の前に最新版を上書き
インストールしてください。

**VidDeck 1.36.6 以降を使ってください。** 1.36.5 に更新すると NDI アドオンが
消えます。1.36.6 を上書きしたあと、設定 > アドオンで NDI の「インストール」を
押してください。

## A fork of VTR-PON3 / VTR-PON3 のフォーク

VidDeck is a **fork of [VTR-PON3](https://github.com/pondashicom/vtr-pon)**,
developed by Tetsu Suzuki (Pondashi). VidDeck is developed by TOSHIYA INOUE
**as a fork**. It is not an official Pondashi release, and
Pondashi does not support it. Please do not contact the VTR-PON developer
about VidDeck.

VidDeck は Tetsu Suzuki 氏（Pondashi）が開発した VTR-PON3 のフォーク（派生版）
です。TOSHIYA INOUE がフォークとして開発しています。Pondashi の公式配布物
ではなく、VidDeck について本家へのお問い合わせはご遠慮ください。

Only the Windows version is developed. The source is in [`windows`](windows).
The Mac version of VTR-PON3 is not part of VidDeck and is not included here.

Windows 版のみ開発しています。ソースは `windows` にあります。VTR-PON3 の Mac 版は
VidDeck に含まれず、このリポジトリにも入れていません。

## Download / ダウンロード

This repository holds the source code of the distributed build (the
version tag `viddeck-v<version>` matches the installer). Only the current
version is tagged; the source of earlier versions remains in the commit
history as a record. Installers are
distributed at **https://apps.fhs.co.jp/viddeck/** (download page / 配布ページ). The user
manual (English / 日本語) is installed with the application: **Help > User
Manual (PDF)**, also in [`windows/docs/manual`](windows/docs/manual).

The NDI® add-on is bundled with the installer and is installed from
**Settings > Add-ons**. The NDI 6 Runtime must be installed separately.
VidDeck 1.29.0 removed the ATEM and DeckLink add-ons and the virtual camera.

## License / ライセンス

- VidDeck: [Mozilla Public License 2.0](windows/LICENSE/MPL-2.0.txt).
  Copyright (c) 2026 TOSHIYA INOUE (VidDeck changes and additions);
  Copyright (c) 2026 Tetsu Suzuki (original VTR-PON code).
- Test patterns: [CC0 1.0](windows/LICENSE/CC0-1.0.txt).
- Add-ons: MIT, in their own repositories.
- Third-party components, sources and notices:
  [windows/LICENSE/README.md](windows/LICENSE/README.md).

NDI® is a registered trademark of Vizrt NDI AB (https://ndi.video/). Stream Deck
and Elgato are trademarks of Corsair Memory, Inc. Roland is a trademark of
Roland Corporation. VidDeck is not endorsed by any of them.

## Build / ビルド

See [windows/BUILDING.md](windows/BUILDING.md). In short: Visual Studio
2022 (C++), CMake, Ninja, Qt 6.8.3 (MSVC 2022 x64), GStreamer 1.28.9 (MSVC
x86_64), Python 3 and Inno Setup 6. The installer is made with
`scripts/build-windows-package.py --local` and Inno Setup; the user manual
PDF with `scripts/build-manual.ps1`.

## Contact / お問い合わせ

Issues and pull requests (code contributions) are not accepted on this
repository; pull requests are closed automatically (see CONTRIBUTING.md). For questions,
bug reports and source code requests, email **viddeck@fhs.fukuoka.jp**.

このリポジトリでは Issue とプルリクエスト（コードの修正の提案）を受け付けて
いません。プルリクエストは自動で閉じられます（CONTRIBUTING.md）。質問・不具合の
報告・ソースの請求は **viddeck@fhs.fukuoka.jp** へメールでご連絡ください。
