# VidDeck のライセンス

> English translation: [README.en.md](README.en.md)（英語訳。内容が異なる場合は、この日本語版が優先します）

VidDeck は、Tetsu Suzuki 氏（Pondashi）が開発した VTR-PON3 のフォーク（派生版）である。TOSHIYA INOUE がフォークとして開発しており、Pondashi の公式配布物ではない。

- VidDeck の変更・追加部分: Copyright (c) 2026 TOSHIYA INOUE
- 元の VTR-PON の部分: Copyright (c) 2026 Tetsu Suzuki

VidDeck の変更・追加部分にも、元の VTR-PON と同じ下表の条件（本体は MPL-2.0）を適用する。元の著作権表示は削除しない。

## 元の VTR-PON の条件

Copyright (c) 2026 Tetsu Suzuki

| 対象 | 条件 | 本文 |
| --- | --- | --- |
| このリポジトリの本体ソース、補助プログラム、テスト、ビルド用スクリプト、文書など、下記の例外を除く自作部分 | Mozilla Public License 2.0 (MPL-2.0) | [MPL-2.0.txt](MPL-2.0.txt) |
| `assets/testpatterns/` 以下の自作テストパターン、生成元、プレビュー、カタログ | CC0 1.0 Universal | [CC0-1.0.txt](CC0-1.0.txt) |

アドオンの実装とライセンスは各独立リポジトリで管理する。本体側のアドオン管理機能やアドオンとの通信に使う `apps/desktop/` のファイルは MPL-2.0 とする。

この表は自作部分に対する許諾であり、Qt、GStreamer、zlib などの第三者コードを再許諾しない。各配布物に収録する第三者通知とそのライセンス原文を参照。

CC0 は権利者が保有する権利について適用する。SMPTE 等の規格名、商標、フォント、コーデック、使用ツールや第三者が持つ権利まで放棄するものではない。利用者が追加した素材や VST3 プラグインにも適用しない。

## 同梱アドオン（VidDeck 版）

VidDeck のインストーラーには、NDI® アドオンの VidDeck 版 **1.1.0** を `addon-packages` フォルダーのパッケージとして同梱する。本体には組み込まず、「設定 → アドオン」で「インストール」ボタンを押し、パッケージに収録された利用条件・通知に同意したときだけ導入する。SDK、NDI Runtime・NDI Tools は同梱しない。VidDeck 1.29.0 で ATEM・DeckLink のアドオンと仮想カメラは廃止した。

アドオンの自作部分（Copyright (c) 2026 Tetsu Suzuki）と VidDeck の変更（Copyright (c) 2026 TOSHIYA INOUE）は MIT。VidDeck 版の ID・ファイル名は `viddeck-network-video-addon` で、下表は元にした本家のリポジトリ。SDK から生成したコードには SDK の通知を適用し、パッケージの `licenses/` で範囲を案内する（`licenses/RELEASE-SOURCE.md` に元のコミットを記録）。

| アドオン | 元のソース | 生成に使った SDK | 利用に必要なソフト |
| --- | --- | --- | --- |
| Network Video（NDI®対応）1.1.0 | [vtr-pon-network-video-addon](https://github.com/pondashicom/vtr-pon-network-video-addon) | NDI 6 SDK 6.4.0.2 | NDI 6 Runtime（[ndi.video](https://ndi.video/)） |

NDI アドオンの利用には NDI SDK 使用許諾契約 第 3(d) 項の条件（アドオンの `licenses/NDI-TERMS.md`、インストーラーの使用許諾にも掲載）が適用される。NDI® は Vizrt NDI AB の登録商標（NDI® is a registered trademark of Vizrt NDI AB）。詳しくは [https://ndi.video/](https://ndi.video/)。VidDeck とアドオンは NDI の推奨・保証を受けたものではない。

## 商標

Stream Deck と Elgato は Corsair Memory, Inc. の商標。VidDeck は Stream Deck を USB で直接制御するが、Corsair・Elgato の推奨・保証を受けたものではない。Roland は Roland Corporation の商標。VidDeck は Roland の推奨・保証を受けたものではない。

## Microsoft 再頒布ファイル

同梱の Microsoft 再頒布ファイル（Visual C++ ランタイム、D3Dcompiler_47.dll、dxcompiler.dll、dxil.dll）は Microsoft の再頒布条件に従う。改変、および法令で認められる範囲を除くリバースエンジニアリング・逆アセンブル・逆コンパイルを禁じる。Microsoft はこれらについて保証・サポートを行わない。Visual C++ ランタイムは Visual Studio 2022 Build Tools の再頒布用フォルダー（Microsoft.VC143.CRT）から変更せずに取り出したもので、作者（個人開発者・オープンソースプロジェクト）に適用される Visual Studio Community 2022 のライセンス（[third-party/microsoft](third-party/microsoft/)）の「頒布可能コード」の条件に基づいて同梱している。

## 特許

VidDeck はオープンソースとして無償で配布する。同梱の FFmpeg（LGPL）は H.264・HEVC・AAC などのデコーダーを含む。これらの方式には特許が存在し、国や利用形態（業務での放送・配信など）によっては特許のライセンスが必要になる場合がある。VidDeck の配布は特許のライセンスを付与するものではない。

## Windows 配布物の第三者コード

- [第三者通知と適用範囲](THIRD-PARTY-NOTICES.md)
- [版を固定した第三者ソースの取得先とビルド用の修正](THIRD-PARTY-SOURCES.md)
- [ブラウザーで開く通知一覧](README.html)

Qt、GStreamer 等の共有ライブラリを利用しています。LGPL ライブラリを互換の改変版に交換し、その改変を調べるために必要なリバースエンジニアリングを行う権利を、VidDeck の条件で制限しません。アプリを終了して DLL・プラグインを交換してください。Qt は実行ファイル横と各プラグインディレクトリ、GStreamer は `gstreamer/bin/` と `gstreamer/lib/gstreamer-1.0/` に置いています。

VidDeck の配布ページは https://apps.fhs.co.jp/viddeck/ 。ソースは GitHub（https://github.com/toshiyaaa/VidDeck）で公開する。公開先と、この配布物に対応するコミットは `LOCAL-BUILD.txt` に記載する。元にした本家 VTR-PON の[本体ソース](https://github.com/pondashicom/vtr-pon/tree/main/3/windows)と[ビルド手順](https://github.com/pondashicom/vtr-pon/blob/main/3/windows/BUILDING.md)、[第三者ソースの版固定取得先](THIRD-PARTY-SOURCES.md)を案内しています。
