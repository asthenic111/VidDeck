# 第三者ソースの取得先

> English translation: [THIRD-PARTY-SOURCES.en.md](THIRD-PARTY-SOURCES.en.md)（英語訳。内容が異なる場合は、この日本語版が優先します）

ここには実際に取得し SHA-256 を照合した版固定の上流アーカイブを示します（2026-12-04）。ソースをアプリのインストーラーへ入れる必要はありません。バイナリと対応するソースを、受領者が別途取得できるようにします。

## 配布版との対応

- ファイル名・版・ハッシュ・適用条件: [third-party-components.json](third-party-components.json)
- ソース URL・アーカイブ名・SHA-256: [third-party-sources.json](third-party-sources.json)
- Qt のソースは Qt 6.8.3 の公式配布ソースです。
- GStreamer と依存ライブラリは Cerbero 1.28.9 のレシピ・パッチを含めて対応ソースとします。下表の `cerbero` アーカイブに `recipes/`、設定、ビルド用スクリプト、README が入っています。上流 tarball と該当するレシピ・パッチを併せて取得してください。
- 特に FFmpeg は `ffmpeg-7.1.tar.xz` と Cerbero の `recipes/ffmpeg.recipe`、`recipes/ffmpeg/0001-Add-Meson-build.patch`、`recipes/ffmpeg/fix-textrels.patch` が対象です。配布 DLL は Meson で構築され、nonfree / version3 は無効、GPL オプションは無効です。DLL 自身が返す設定文字列もファイル一覧に保持しています。
- GStreamer のインストールに残る `share/versions.txt` は一部古いため、この表の版決定には単独では使っていません。
- NDI プラグイン `gstndi.dll`（MPL-2.0）の対応ソースは gst-plugins-rs のタグ `gstreamer-1.28.9`（コミット 5d373ca6853603b5ca7a3167098c75847683d0b9、DLL の版表示 `0.15.4-5d373ca68` と一致）です。Cerbero の `recipes/gst-plugins-rs.recipe` がこのタグを取得し、同梱の `Cargo.lock` どおりにクレートを取り込んでビルドします。Git 依存の glib（gtk-rs-core）と gstreamer-rs は `Cargo.lock` のコミットのアーカイブを下表に、crates.io のクレートは版と `Cargo.lock` の SHA-256 を [CRATES.md](third-party/gst-plugins-rs/CRATES.md) に示します。Rust 標準ライブラリは Rust 1.96.0（[rustc-1.96.0-src.tar.xz](https://static.rust-lang.org/dist/rustc-1.96.0-src.tar.xz)、公式 SHA-256 `b99ce16cdf0ecfc761b585ac84d131b46733465a02f8ecd0ff2de9713c62ee09`）です。
- Mesa / LLVM のアーカイブは `opengl32sw.dll` の版に対応する上流ソースです。Microsoft 再頒布 DLL の条件は第三者通知を参照してください。

## バイナリ配布時のソース提供

下表は対応ソースの版固定の上流取得先です。配布DLLに対応する版・SHA-256と、必要なCerberoのレシピ・修正を示します。VidDeck の配布ページは https://apps.fhs.co.jp/viddeck/ です。VidDeck 本体のソースは GitHub（https://github.com/toshiyaaa/VidDeck）で公開し、その URL と配布版に対応するコミットは梱包時に同梱する `LOCAL-BUILD.txt` に記録します。元にした本家 VTR-PON のソースは [pondashicom/vtr-pon](https://github.com/pondashicom/vtr-pon/tree/main/3/windows) です。

配布した版の第三者ライブラリについて、対応するソースと適用した修正を請求に応じて提供します。この申し出はその版の最終配布日から少なくとも3年間有効です。製品名・版・必要なライブラリ名を添えて VidDeck の配布者（株式会社福岡市民ホールサービス）`viddeck@fhs.fukuoka.jp` へご連絡ください。電子的な提供は無償とし、物理媒体での提供を求められた場合も提供実費を超える料金は請求しません。上流の取得先が利用できなくなった場合も、この窓口から請求できます。

公開ソースに含める `scripts/prepare-third-party-sources.py` で、下表のハッシュを照合して取得できます。`--archive` は必要な場合にだけローカルの集約ZIPを作成します。Cerbero の修正・ビルドスクリプトは上流の元アーカイブに含まれます。

```powershell
py -3 scripts/prepare-third-party-sources.py --cache-dir build/third-party-sources
```

共有ライブラリの交換: アプリを終了し、Qt は EXE 横と各プラグインディレクトリ、GStreamer は `gstreamer/bin/` と `gstreamer/lib/gstreamer-1.0/` の DLL を互換の改変版に交換してください。Qt の LGPL 3 / GStreamer 等の LGPL 2.1 と各原文が定める権利を尊重します。

## 版固定の上流アーカイブ

### bzip2 1.0.8

- 取得: [bzip2-1.0.8.tar.gz](https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz)
- SHA-256: `ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269`
- ビルド: Cerbero 1.28.9 の `recipes/bzip2.recipe` とそのレシピが列挙するパッチ。

### cerbero 1.28.9

- 取得: [cerbero-1.28.9.tar.gz](https://codeload.github.com/GStreamer/cerbero/tar.gz/refs/tags/1.28.9)
- SHA-256: `9828ad201be3a6a81ba8478e98c3262df656ea1b4e4fdb66fc25fd474408359b`

### ffmpeg 7.1

- 取得: [ffmpeg-7.1.tar.xz](https://ffmpeg.org/releases/ffmpeg-7.1.tar.xz)
- SHA-256: `40973d44970dbc83ef302b0609f2e74982be2d85916dd2ee7472d30678a7abe6`
- ビルド: Cerbero 1.28.9 の `recipes/ffmpeg.recipe` とそのレシピが列挙するパッチ。

### flac 1.4.3

- 取得: [flac-1.4.3.tar.xz](https://downloads.xiph.org/releases/flac/flac-1.4.3.tar.xz)
- SHA-256: `6c58e69cd22348f441b861092b825e591d0b822e106de6eb0ee4d05d27205b70`
- ビルド: Cerbero 1.28.9 の `recipes/flac.recipe` とそのレシピが列挙するパッチ。

### glib 2.82.4

- 取得: [glib-2.82.4.tar.xz](https://download.gnome.org/sources/glib/2.82/glib-2.82.4.tar.xz)
- SHA-256: `37dd0877fe964cd15e9a2710b044a1830fb1bd93652a6d0cb6b8b2dff187c709`
- ビルド: Cerbero 1.28.9 の `recipes/glib.recipe` とそのレシピが列挙するパッチ。

### graphene 1.10.8

- 取得: [graphene-1.10.8.tar.gz](https://github.com/ebassi/graphene/archive/1.10.8.tar.gz)
- SHA-256: `922dc109d2dc5dc56617a29bd716c79dd84db31721a8493a13a5f79109a4a4ed`
- ビルド: Cerbero 1.28.9 の `recipes/graphene.recipe` とそのレシピが列挙するパッチ。

### gst-libav 1.28.9

- 取得: [gst-libav-1.28.9.tar.xz](https://gstreamer.freedesktop.org/src/gst-libav/gst-libav-1.28.9.tar.xz)
- SHA-256: `4b3df21fa70972a80891d2298cf32c14a62c3db4483d545c7ac018230399186b`

### gst-plugins-bad 1.28.9

- 取得: [gst-plugins-bad-1.28.9.tar.xz](https://gstreamer.freedesktop.org/src/gst-plugins-bad/gst-plugins-bad-1.28.9.tar.xz)
- SHA-256: `4a4e0b7bf84f868378c48f143a7ac3a98923b488a5b74f1a35ba46bc3c43f6b1`

### gst-plugins-base 1.28.9

- 取得: [gst-plugins-base-1.28.9.tar.xz](https://gstreamer.freedesktop.org/src/gst-plugins-base/gst-plugins-base-1.28.9.tar.xz)
- SHA-256: `c1fda668b520e6aef763c0eb962c032c9fe52bce322e8b00c69b4e9e847bddc1`

### gst-plugins-good 1.28.9

- 取得: [gst-plugins-good-1.28.9.tar.xz](https://gstreamer.freedesktop.org/src/gst-plugins-good/gst-plugins-good-1.28.9.tar.xz)
- SHA-256: `e518cd97483706a252e95e60312a22d23dec6f5e7673af6f5bde719c3a9ca7f4`

### gst-plugins-rs 0.15.4 (gstreamer-1.28.9 / 5d373ca6853603b5ca7a3167098c75847683d0b9)

- 取得: [gst-plugins-rs-gstreamer-1.28.9.tar.gz](https://gitlab.freedesktop.org/gstreamer/gst-plugins-rs/-/archive/gstreamer-1.28.9/gst-plugins-rs-gstreamer-1.28.9.tar.gz)
- SHA-256: `b7560160850558d9fc3a85a57cec44914ae3be832ce8dc0eb966b4064d6b7ae9`
- ビルド: Cerbero 1.28.9 の `recipes/gst-plugins-rs.recipe` とそのレシピが列挙するパッチ。

### gstreamer 1.28.9

- 取得: [gstreamer-1.28.9.tar.xz](https://gstreamer.freedesktop.org/src/gstreamer/gstreamer-1.28.9.tar.xz)
- SHA-256: `6dbf744f583131a34845cc641e803843766a9ba80ce00378a9043fd6d8d5fb38`

### gstreamer-rs 0.25.3 (50d71e64ce6153a4dda06fc03f09eb2755fb9285)

- 取得: [gstreamer-rs-50d71e64ce6153a4dda06fc03f09eb2755fb9285.tar.gz](https://gitlab.freedesktop.org/gstreamer/gstreamer-rs/-/archive/50d71e64ce6153a4dda06fc03f09eb2755fb9285/gstreamer-rs-50d71e64ce6153a4dda06fc03f09eb2755fb9285.tar.gz)
- SHA-256: `2cdc53461fbbe79100bd7b8862ecc3cf3534e5d4e549c2c94f5d473d7190a031`

### gtk-rs-core 0.22.10 (08a30b9cccafc82194cb24df13806a176f20b0ae)

- 取得: [gtk-rs-core-08a30b9cccafc82194cb24df13806a176f20b0ae.tar.gz](https://codeload.github.com/gtk-rs/gtk-rs-core/tar.gz/08a30b9cccafc82194cb24df13806a176f20b0ae)
- SHA-256: `617d6d58301e9c61ae9f3179db2f89438378ce14fa808e65bf79cff6911dc9f1`

### libffi 3.2.9999.5

- 取得: [libffi-3.2.9999.5.tar.bz2](https://gitlab.freedesktop.org/gstreamer/meson-ports/libffi/-/archive/meson-3.2.9999.5/libffi-meson-3.2.9999.5.tar.bz2)
- SHA-256: `b4d403932a8860589e571300e807e40bb4f7d9d2630c8ec19c29fb9e7b0fd227`
- ビルド: Cerbero 1.28.9 の `recipes/libffi.recipe` とそのレシピが列挙するパッチ。

### libjpeg-turbo 3.1.0

- 取得: [libjpeg-turbo-3.1.0.tar.gz](https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.0/libjpeg-turbo-3.1.0.tar.gz)
- SHA-256: `9564c72b1dfd1d6fe6274c5f95a8d989b59854575d4bbee44ade7bc17aa9bc93`
- ビルド: Cerbero 1.28.9 の `recipes/libjpeg-turbo.recipe` とそのレシピが列挙するパッチ。

### libogg 1.3.5

- 取得: [libogg-1.3.5.tar.xz](https://downloads.xiph.org/releases/ogg/libogg-1.3.5.tar.xz)
- SHA-256: `c4d91be36fc8e54deae7575241e03f4211eb102afb3fc0775fbbc1b740016705`
- ビルド: Cerbero 1.28.9 の `recipes/libogg.recipe` とそのレシピが列挙するパッチ。

### libpng 1.6.56

- 取得: [libpng-1.6.56.tar.xz](https://downloads.sourceforge.net/libpng/libpng-1.6.56.tar.xz)
- SHA-256: `f7d8bf1601b7804f583a254ab343a6549ca6cf27d255c302c47af2d9d36a6f18`
- ビルド: Cerbero 1.28.9 の `recipes/libpng.recipe` とそのレシピが列挙するパッチ。

### libvorbis 1.3.7

- 取得: [libvorbis-1.3.7.tar.xz](https://downloads.xiph.org/releases/vorbis/libvorbis-1.3.7.tar.xz)
- SHA-256: `b33cc4934322bcbf6efcbacf49e3ca01aadbea4114ec9589d1b1e9d20f72954b`
- ビルド: Cerbero 1.28.9 の `recipes/libvorbis.recipe` とそのレシピが列挙するパッチ。

### llvm 3.6.2

- 取得: [llvm-3.6.2.src.tar.xz](https://releases.llvm.org/3.6.2/llvm-3.6.2.src.tar.xz)
- SHA-256: `f60dc158bfda6822de167e87275848969f0558b3134892ff54fced87e4667b94`

### mesa 11.2.2

- 取得: [mesa-11.2.2.tar.xz](https://archive.mesa3d.org/older-versions/11.x/11.2.2/mesa-11.2.2.tar.xz)
- SHA-256: `40e148812388ec7c6d7b6657d5a16e2e8dabba8b97ddfceea5197947647bdfb4`

### mpg123 1.32.7

- 取得: [mpg123-1.32.7.tar.bz2](https://downloads.sourceforge.net/mpg123/mpg123-1.32.7.tar.bz2)
- SHA-256: `3c8919243707951cac0e3c39bbf28653bcaffc43c98ff16801a27350db8f0f21`
- ビルド: Cerbero 1.28.9 の `recipes/mpg123.recipe` とそのレシピが列挙するパッチ。

### opus 1.5.2

- 取得: [opus-1.5.2.tar.gz](https://downloads.xiph.org/releases/opus/opus-1.5.2.tar.gz)
- SHA-256: `65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1`
- ビルド: Cerbero 1.28.9 の `recipes/opus.recipe` とそのレシピが列挙するパッチ。

### orc 0.4.42

- 取得: [orc-0.4.42.tar.xz](https://gstreamer.freedesktop.org/src/orc/orc-0.4.42.tar.xz)
- SHA-256: `7ec912ab59af3cc97874c456a56a8ae1eec520c385ec447e8a102b2bd122c90c`
- ビルド: Cerbero 1.28.9 の `recipes/orc.recipe` とそのレシピが列挙するパッチ。

### pcre2 10.42

- 取得: [pcre2-10.42.tar.bz2](https://github.com/PhilipHazel/pcre2/releases/download/pcre2-10.42/pcre2-10.42.tar.bz2)
- SHA-256: `8d36cd8cb6ea2a4c2bb358ff6411b0c788633a2a45dabbf1aeb4b701d1b5e840`
- ビルド: Cerbero 1.28.9 の `recipes/pcre2.recipe` とそのレシピが列挙するパッチ。

### proxy-libintl 0.5

- 取得: [proxy-libintl-0.5.tar.gz](https://github.com/frida/proxy-libintl/archive/refs/tags/0.5.tar.gz)
- SHA-256: `f7a1cbd7579baaf575c66f9d99fb6295e9b0684a28b095967cfda17857595303`
- ビルド: Cerbero 1.28.9 の `recipes/proxy-libintl.recipe` とそのレシピが列挙するパッチ。

### qtbase 6.8.3

- 取得: [qtbase-everywhere-src-6.8.3.tar.xz](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtbase-everywhere-src-6.8.3.tar.xz)
- SHA-256: `56001b905601bb9023d399f3ba780d7fa940f3e4861e496a7c490331f49e0b80`

### qtsvg 6.8.3

- 取得: [qtsvg-everywhere-src-6.8.3.tar.xz](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtsvg-everywhere-src-6.8.3.tar.xz)
- SHA-256: `35eb516460f00f264eb504baa253432384351cf23fb9980a5857190e8deef438`

### zlib 1.3.1

- 取得: [zlib-1.3.1.tar.gz](https://zlib.net/fossils/zlib-1.3.1.tar.gz)
- SHA-256: `9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23`
- ビルド: Cerbero 1.28.9 の `recipes/zlib.recipe` とそのレシピが列挙するパッチ。
