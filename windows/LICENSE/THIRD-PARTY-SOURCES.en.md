# Third-party source locations

> This is an English translation of [THIRD-PARTY-SOURCES.md](THIRD-PARTY-SOURCES.md); if they differ, the Japanese original prevails.

This lists the version-pinned upstream archives that were actually downloaded and whose SHA-256 hashes were checked (2026-12-04). The source does not need to be included in the application installer. The source corresponding to the binaries is made available so that recipients can obtain it separately.

## Correspondence with the distributed version

- File names, versions, hashes and applicable terms: [third-party-components.json](third-party-components.json)
- Source URLs, archive names and SHA-256: [third-party-sources.json](third-party-sources.json)
- The Qt source is the official source distribution of Qt 6.8.3.
- For GStreamer and its dependent libraries, the corresponding source includes the Cerbero 1.28.9 recipes and patches. The `cerbero` archive in the table below contains `recipes/`, the configuration, the build scripts and the README. Obtain the upstream tarballs together with the relevant recipes and patches.
- In particular, for FFmpeg this means `ffmpeg-7.1.tar.xz` and Cerbero's `recipes/ffmpeg.recipe`, `recipes/ffmpeg/0001-Add-Meson-build.patch` and `recipes/ffmpeg/fix-textrels.patch`. The distributed DLLs are built with Meson, with nonfree / version3 disabled and the GPL options disabled. The configuration strings returned by the DLLs themselves are also kept in the file list.
- `share/versions.txt` left in the GStreamer installation is partly outdated, so it is not used on its own to determine the versions in this table.
- The corresponding source of the NDI plug-in `gstndi.dll` (MPL-2.0) is the gst-plugins-rs tag `gstreamer-1.28.9` (commit 5d373ca6853603b5ca7a3167098c75847683d0b9, matching the DLL's version string `0.15.4-5d373ca68`). Cerbero's `recipes/gst-plugins-rs.recipe` fetches this tag and builds it, pulling in the crates as specified by the included `Cargo.lock`. For the Git dependencies glib (gtk-rs-core) and gstreamer-rs, the archives of the commits in `Cargo.lock` are listed in the table below; for the crates from crates.io, the versions and the SHA-256 from `Cargo.lock` are given in [CRATES.md](third-party/gst-plugins-rs/CRATES.md). The Rust standard library is Rust 1.96.0 ([rustc-1.96.0-src.tar.xz](https://static.rust-lang.org/dist/rustc-1.96.0-src.tar.xz), official SHA-256 `b99ce16cdf0ecfc761b585ac84d131b46733465a02f8ecd0ff2de9713c62ee09`).
- The Mesa / LLVM archives are the upstream sources corresponding to the version of `opengl32sw.dll`. For the terms of the Microsoft redistributable DLLs, see the third-party notices.

## Source availability for binary distribution

The table below shows the version-pinned upstream locations of the corresponding source. It gives the versions and SHA-256 corresponding to the distributed DLLs, and the necessary Cerbero recipes and modifications. VidDeck is distributed at https://apps.fhs.co.jp/viddeck/. The source of VidDeck itself is published on GitHub (https://github.com/toshiyaaa/VidDeck); that URL and the commit corresponding to the distributed version are recorded in `LOCAL-BUILD.txt`, which is included at packaging time. The source of the upstream VTR-PON it is based on is [pondashicom/vtr-pon](https://github.com/pondashicom/vtr-pon/tree/main/3/windows).

For the third-party libraries of a distributed version, the corresponding source and the modifications applied will be provided on request. This offer is valid for at least three years from the last distribution date of that version. Please contact the distributor of VidDeck (Fukuoka Shimin Hall Service, Inc.) at `viddeck@fhs.fukuoka.jp`, stating the product name, the version and the names of the libraries you need. Electronic provision is free of charge, and if provision on physical media is requested, no fee exceeding the actual cost of providing it will be charged. Requests can also be made through this contact if the upstream locations become unavailable.

With `scripts/prepare-third-party-sources.py`, included in the published source, the archives can be downloaded with the hashes in the table below verified. `--archive` creates a local combined ZIP only when needed. The Cerbero modifications and build scripts are contained in the original upstream archive.

```powershell
py -3 scripts/prepare-third-party-sources.py --cache-dir build/third-party-sources
```

Replacing the shared libraries: exit the application and replace the DLLs, for Qt next to the EXE and in each plug-in directory, and for GStreamer in `gstreamer/bin/` and `gstreamer/lib/gstreamer-1.0/`, with compatible modified versions. The rights granted by the LGPL 3 of Qt, the LGPL 2.1 of GStreamer and others, and their respective original texts, are respected.

## Version-pinned upstream archives

### bzip2 1.0.8

- Download: [bzip2-1.0.8.tar.gz](https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz)
- SHA-256: `ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269`
- Build: `recipes/bzip2.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### cerbero 1.28.9

- Download: [cerbero-1.28.9.tar.gz](https://codeload.github.com/GStreamer/cerbero/tar.gz/refs/tags/1.28.9)
- SHA-256: `9828ad201be3a6a81ba8478e98c3262df656ea1b4e4fdb66fc25fd474408359b`

### ffmpeg 7.1

- Download: [ffmpeg-7.1.tar.xz](https://ffmpeg.org/releases/ffmpeg-7.1.tar.xz)
- SHA-256: `40973d44970dbc83ef302b0609f2e74982be2d85916dd2ee7472d30678a7abe6`
- Build: `recipes/ffmpeg.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### flac 1.4.3

- Download: [flac-1.4.3.tar.xz](https://downloads.xiph.org/releases/flac/flac-1.4.3.tar.xz)
- SHA-256: `6c58e69cd22348f441b861092b825e591d0b822e106de6eb0ee4d05d27205b70`
- Build: `recipes/flac.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### glib 2.82.4

- Download: [glib-2.82.4.tar.xz](https://download.gnome.org/sources/glib/2.82/glib-2.82.4.tar.xz)
- SHA-256: `37dd0877fe964cd15e9a2710b044a1830fb1bd93652a6d0cb6b8b2dff187c709`
- Build: `recipes/glib.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### graphene 1.10.8

- Download: [graphene-1.10.8.tar.gz](https://github.com/ebassi/graphene/archive/1.10.8.tar.gz)
- SHA-256: `922dc109d2dc5dc56617a29bd716c79dd84db31721a8493a13a5f79109a4a4ed`
- Build: `recipes/graphene.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### gst-libav 1.28.9

- Download: [gst-libav-1.28.9.tar.xz](https://gstreamer.freedesktop.org/src/gst-libav/gst-libav-1.28.9.tar.xz)
- SHA-256: `4b3df21fa70972a80891d2298cf32c14a62c3db4483d545c7ac018230399186b`

### gst-plugins-bad 1.28.9

- Download: [gst-plugins-bad-1.28.9.tar.xz](https://gstreamer.freedesktop.org/src/gst-plugins-bad/gst-plugins-bad-1.28.9.tar.xz)
- SHA-256: `4a4e0b7bf84f868378c48f143a7ac3a98923b488a5b74f1a35ba46bc3c43f6b1`

### gst-plugins-base 1.28.9

- Download: [gst-plugins-base-1.28.9.tar.xz](https://gstreamer.freedesktop.org/src/gst-plugins-base/gst-plugins-base-1.28.9.tar.xz)
- SHA-256: `c1fda668b520e6aef763c0eb962c032c9fe52bce322e8b00c69b4e9e847bddc1`

### gst-plugins-good 1.28.9

- Download: [gst-plugins-good-1.28.9.tar.xz](https://gstreamer.freedesktop.org/src/gst-plugins-good/gst-plugins-good-1.28.9.tar.xz)
- SHA-256: `e518cd97483706a252e95e60312a22d23dec6f5e7673af6f5bde719c3a9ca7f4`

### gst-plugins-rs 0.15.4 (gstreamer-1.28.9 / 5d373ca6853603b5ca7a3167098c75847683d0b9)

- Download: [gst-plugins-rs-gstreamer-1.28.9.tar.gz](https://gitlab.freedesktop.org/gstreamer/gst-plugins-rs/-/archive/gstreamer-1.28.9/gst-plugins-rs-gstreamer-1.28.9.tar.gz)
- SHA-256: `b7560160850558d9fc3a85a57cec44914ae3be832ce8dc0eb966b4064d6b7ae9`
- Build: `recipes/gst-plugins-rs.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### gstreamer 1.28.9

- Download: [gstreamer-1.28.9.tar.xz](https://gstreamer.freedesktop.org/src/gstreamer/gstreamer-1.28.9.tar.xz)
- SHA-256: `6dbf744f583131a34845cc641e803843766a9ba80ce00378a9043fd6d8d5fb38`

### gstreamer-rs 0.25.3 (50d71e64ce6153a4dda06fc03f09eb2755fb9285)

- Download: [gstreamer-rs-50d71e64ce6153a4dda06fc03f09eb2755fb9285.tar.gz](https://gitlab.freedesktop.org/gstreamer/gstreamer-rs/-/archive/50d71e64ce6153a4dda06fc03f09eb2755fb9285/gstreamer-rs-50d71e64ce6153a4dda06fc03f09eb2755fb9285.tar.gz)
- SHA-256: `2cdc53461fbbe79100bd7b8862ecc3cf3534e5d4e549c2c94f5d473d7190a031`

### gtk-rs-core 0.22.10 (08a30b9cccafc82194cb24df13806a176f20b0ae)

- Download: [gtk-rs-core-08a30b9cccafc82194cb24df13806a176f20b0ae.tar.gz](https://codeload.github.com/gtk-rs/gtk-rs-core/tar.gz/08a30b9cccafc82194cb24df13806a176f20b0ae)
- SHA-256: `617d6d58301e9c61ae9f3179db2f89438378ce14fa808e65bf79cff6911dc9f1`

### libffi 3.2.9999.5

- Download: [libffi-3.2.9999.5.tar.bz2](https://gitlab.freedesktop.org/gstreamer/meson-ports/libffi/-/archive/meson-3.2.9999.5/libffi-meson-3.2.9999.5.tar.bz2)
- SHA-256: `b4d403932a8860589e571300e807e40bb4f7d9d2630c8ec19c29fb9e7b0fd227`
- Build: `recipes/libffi.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### libjpeg-turbo 3.1.0

- Download: [libjpeg-turbo-3.1.0.tar.gz](https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.0/libjpeg-turbo-3.1.0.tar.gz)
- SHA-256: `9564c72b1dfd1d6fe6274c5f95a8d989b59854575d4bbee44ade7bc17aa9bc93`
- Build: `recipes/libjpeg-turbo.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### libogg 1.3.5

- Download: [libogg-1.3.5.tar.xz](https://downloads.xiph.org/releases/ogg/libogg-1.3.5.tar.xz)
- SHA-256: `c4d91be36fc8e54deae7575241e03f4211eb102afb3fc0775fbbc1b740016705`
- Build: `recipes/libogg.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### libpng 1.6.56

- Download: [libpng-1.6.56.tar.xz](https://downloads.sourceforge.net/libpng/libpng-1.6.56.tar.xz)
- SHA-256: `f7d8bf1601b7804f583a254ab343a6549ca6cf27d255c302c47af2d9d36a6f18`
- Build: `recipes/libpng.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### libvorbis 1.3.7

- Download: [libvorbis-1.3.7.tar.xz](https://downloads.xiph.org/releases/vorbis/libvorbis-1.3.7.tar.xz)
- SHA-256: `b33cc4934322bcbf6efcbacf49e3ca01aadbea4114ec9589d1b1e9d20f72954b`
- Build: `recipes/libvorbis.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### llvm 3.6.2

- Download: [llvm-3.6.2.src.tar.xz](https://releases.llvm.org/3.6.2/llvm-3.6.2.src.tar.xz)
- SHA-256: `f60dc158bfda6822de167e87275848969f0558b3134892ff54fced87e4667b94`

### mesa 11.2.2

- Download: [mesa-11.2.2.tar.xz](https://archive.mesa3d.org/older-versions/11.x/11.2.2/mesa-11.2.2.tar.xz)
- SHA-256: `40e148812388ec7c6d7b6657d5a16e2e8dabba8b97ddfceea5197947647bdfb4`

### mpg123 1.32.7

- Download: [mpg123-1.32.7.tar.bz2](https://downloads.sourceforge.net/mpg123/mpg123-1.32.7.tar.bz2)
- SHA-256: `3c8919243707951cac0e3c39bbf28653bcaffc43c98ff16801a27350db8f0f21`
- Build: `recipes/mpg123.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### opus 1.5.2

- Download: [opus-1.5.2.tar.gz](https://downloads.xiph.org/releases/opus/opus-1.5.2.tar.gz)
- SHA-256: `65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1`
- Build: `recipes/opus.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### orc 0.4.42

- Download: [orc-0.4.42.tar.xz](https://gstreamer.freedesktop.org/src/orc/orc-0.4.42.tar.xz)
- SHA-256: `7ec912ab59af3cc97874c456a56a8ae1eec520c385ec447e8a102b2bd122c90c`
- Build: `recipes/orc.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### pcre2 10.42

- Download: [pcre2-10.42.tar.bz2](https://github.com/PhilipHazel/pcre2/releases/download/pcre2-10.42/pcre2-10.42.tar.bz2)
- SHA-256: `8d36cd8cb6ea2a4c2bb358ff6411b0c788633a2a45dabbf1aeb4b701d1b5e840`
- Build: `recipes/pcre2.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### proxy-libintl 0.5

- Download: [proxy-libintl-0.5.tar.gz](https://github.com/frida/proxy-libintl/archive/refs/tags/0.5.tar.gz)
- SHA-256: `f7a1cbd7579baaf575c66f9d99fb6295e9b0684a28b095967cfda17857595303`
- Build: `recipes/proxy-libintl.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.

### qtbase 6.8.3

- Download: [qtbase-everywhere-src-6.8.3.tar.xz](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtbase-everywhere-src-6.8.3.tar.xz)
- SHA-256: `56001b905601bb9023d399f3ba780d7fa940f3e4861e496a7c490331f49e0b80`

### qtsvg 6.8.3

- Download: [qtsvg-everywhere-src-6.8.3.tar.xz](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtsvg-everywhere-src-6.8.3.tar.xz)
- SHA-256: `35eb516460f00f264eb504baa253432384351cf23fb9980a5857190e8deef438`

### zlib 1.3.1

- Download: [zlib-1.3.1.tar.gz](https://zlib.net/fossils/zlib-1.3.1.tar.gz)
- SHA-256: `9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23`
- Build: `recipes/zlib.recipe` of Cerbero 1.28.9 and the patches listed by that recipe.
