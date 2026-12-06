# gst-plugins-rs NDI プラグインに静的リンクされる Rust クレート

`gstreamer/lib/gstreamer-1.0/gstndi.dll` は gst-plugins-rs の `gst-plugin-ndi` 0.15.4（タグ `gstreamer-1.28.9`、コミット 5d373ca6853603b5ca7a3167098c75847683d0b9、MPL-2.0）を Rust 1.96.0 でビルドした cdylib で、下表のクレートと Rust 標準ライブラリを静的に含みます。

一覧は同タグの `Cargo.lock` から `gst-plugin-ndi` の通常依存（Windows x64 MSVC 向け、ビルド依存・開発依存を除く）をたどって作成しました。Cargo の機能（feature）は Cerbero のビルドで統合されるため、任意依存（serde、serde_bytes、num-bigint、libm、futures-io など）は実際にはリンクされていない可能性があります。DLL 内のパス文字列で確認できたクレートには「DLL で確認」と付けています。手続きマクロ（proc-macro）はビルド時だけ実行され DLL に含まれませんが、生成コードの由来として記載しています。

crates.io のクレートは `Cargo.lock` の SHA-256 と一致したアーカイブから、Git 依存は `Cargo.lock` のコミットのアーカイブから、許諾原文をそのまま収録しています。

## anyhow 1.0.104（DLL で確認）

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `anyhow-1.0.104.crate`（SHA-256 330a5ed07fa54e4702c9d6c4174f74427fc0ef6e214bbd677ae50a5099946470）
- 作者（Cargo.toml）: David Tolnay <dtolnay@gmail.com>
- 原文: [LICENSE-APACHE](crates/anyhow-1.0.104/LICENSE-APACHE)、[LICENSE-MIT](crates/anyhow-1.0.104/LICENSE-MIT)

## atomic_refcell 0.1.14（DLL で確認）

- ライセンス: Apache-2.0 OR MIT
- 出典: crates.io `atomic_refcell-0.1.14.crate`（SHA-256 21e4227379beff4205943696e6c3e0cd809bacdf3f0edd6e3dd153e2269571a4）
- 表示: Copyright (c) 2022 Bobby Holley
- 原文: [LICENSE.APACHE](crates/atomic_refcell-0.1.14/LICENSE.APACHE)、[LICENSE.MIT](crates/atomic_refcell-0.1.14/LICENSE.MIT)

## bitflags 2.13.2

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `bitflags-2.13.2.crate`（SHA-256 3ded4057c258ba199e2d26386d3af3780957ecaee6c4ef4041c6b4b8b97c0b06）
- 表示: Copyright (c) 2014 The Rust Project Developers
- 原文: [LICENSE-APACHE](crates/bitflags-2.13.2/LICENSE-APACHE)、[LICENSE-MIT](crates/bitflags-2.13.2/LICENSE-MIT)

## byte-slice-cast 1.2.3

- ライセンス: MIT
- 出典: crates.io `byte-slice-cast-1.2.3.crate`（SHA-256 7575182f7272186991736b70173b0ea045398f984bf5ebbb3804736ce1330c9d）
- 表示: Copyright (c) 2017 Sebastian Dröge <sebastian@centricular.com>.
- 原文: [LICENSE](crates/byte-slice-cast-1.2.3/LICENSE)

## byteorder 1.5.0

- ライセンス: Unlicense OR MIT
- 出典: crates.io `byteorder-1.5.0.crate`（SHA-256 1fd0f2584146f6f2ef48085050886acf353beff7305ebd1ae69500e27c67f64b）
- 表示: Copyright (c) 2015 Andrew Gallant
- 原文: [COPYING](crates/byteorder-1.5.0/COPYING)、[LICENSE-MIT](crates/byteorder-1.5.0/LICENSE-MIT)、[UNLICENSE](crates/byteorder-1.5.0/UNLICENSE)

## cfg-if 1.0.5

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `cfg-if-1.0.5.crate`（SHA-256 4e7648175b45a9a48536d676f68d918270699102aa8dab5496df06904c914600）
- 表示: Copyright (c) 2014 Alex Crichton
- 原文: [LICENSE-APACHE](crates/cfg-if-1.0.5/LICENSE-APACHE)、[LICENSE-MIT](crates/cfg-if-1.0.5/LICENSE-MIT)

## data-encoding 2.11.1（DLL で確認）

- ライセンス: MIT
- 出典: crates.io `data-encoding-2.11.1.crate`（SHA-256 4583a4551df46e2792f82ceeac45e850d2e2d5debba0b91f102385cda5b11f06）
- 表示: Copyright (c) 2015-2020 Julien Cretin / Copyright (c) 2017-2020 Google Inc.
- 原文: [LICENSE](crates/data-encoding-2.11.1/LICENSE)

## either 1.18.0

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `either-1.18.0.crate`（SHA-256 252afb9ae5eaa683babdc6a068b3f5726eb19e05070c731f9b2a23a7c3e8ed34）
- 表示: Copyright (c) 2015
- 原文: [LICENSE-APACHE](crates/either-1.18.0/LICENSE-APACHE)、[LICENSE-MIT](crates/either-1.18.0/LICENSE-MIT)

## futures-channel 0.3.34

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `futures-channel-0.3.34.crate`（SHA-256 b1f9e3d69d39e4862ffed03ed071a76f9a13ba1d9109d355b0f0aa6b15e393c4）
- 表示: Copyright (c) 2016 Alex Crichton / Copyright (c) 2017 The Tokio Authors
- 原文: [LICENSE-APACHE](crates/futures-channel-0.3.34/LICENSE-APACHE)、[LICENSE-MIT](crates/futures-channel-0.3.34/LICENSE-MIT)

## futures-core 0.3.34

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `futures-core-0.3.34.crate`（SHA-256 92d699e522242e69e3003b94ecc1f960f3a5e015aa7c5d7486e65ad01dd94f5e）
- 表示: Copyright (c) 2016 Alex Crichton / Copyright (c) 2017 The Tokio Authors
- 原文: [LICENSE-APACHE](crates/futures-core-0.3.34/LICENSE-APACHE)、[LICENSE-MIT](crates/futures-core-0.3.34/LICENSE-MIT)

## futures-executor 0.3.34

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `futures-executor-0.3.34.crate`（SHA-256 031b47cf1a3c6cc8bc2fc76cd437f521619387907d469316e7c0bc278f1f5432）
- 表示: Copyright (c) 2016 Alex Crichton / Copyright (c) 2017 The Tokio Authors
- 原文: [LICENSE-APACHE](crates/futures-executor-0.3.34/LICENSE-APACHE)、[LICENSE-MIT](crates/futures-executor-0.3.34/LICENSE-MIT)

## futures-io 0.3.34

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `futures-io-0.3.34.crate`（SHA-256 53c0fa8157de1303bfffdaa1cc2a673bfffb60102f76b0ef4441659124373fed）
- 表示: Copyright (c) 2016 Alex Crichton / Copyright (c) 2017 The Tokio Authors
- 原文: [LICENSE-APACHE](crates/futures-io-0.3.34/LICENSE-APACHE)、[LICENSE-MIT](crates/futures-io-0.3.34/LICENSE-MIT)

## futures-macro 0.3.34（proc-macro）

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `futures-macro-0.3.34.crate`（SHA-256 9fb9654ba8355388abeb8dcb4fc62f511300867002afc858860463bdd9fe0c44）
- 表示: Copyright (c) 2016 Alex Crichton / Copyright (c) 2017 The Tokio Authors
- 原文: [LICENSE-APACHE](crates/futures-macro-0.3.34/LICENSE-APACHE)、[LICENSE-MIT](crates/futures-macro-0.3.34/LICENSE-MIT)

## futures-sink 0.3.34

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `futures-sink-0.3.34.crate`（SHA-256 1944426bf7d03f1d14f708785e4b33efd750b36d48a157b836b3efc15ede8e1d）
- 表示: Copyright (c) 2016 Alex Crichton / Copyright (c) 2017 The Tokio Authors
- 原文: [LICENSE-APACHE](crates/futures-sink-0.3.34/LICENSE-APACHE)、[LICENSE-MIT](crates/futures-sink-0.3.34/LICENSE-MIT)

## futures-task 0.3.34

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `futures-task-0.3.34.crate`（SHA-256 cd417de3d1d015fc3bfd2b1ea46dfc7bab72ef86f1cc7cc9c78e728b34a6d1fd）
- 表示: Copyright (c) 2016 Alex Crichton / Copyright (c) 2017 The Tokio Authors
- 原文: [LICENSE-APACHE](crates/futures-task-0.3.34/LICENSE-APACHE)、[LICENSE-MIT](crates/futures-task-0.3.34/LICENSE-MIT)

## futures-util 0.3.34

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `futures-util-0.3.34.crate`（SHA-256 0d50a92467f8ba5dd6e3ee5d4bd04d73ab2e4e1c44474a0674821dfce14b79bc）
- 表示: Copyright (c) 2016 Alex Crichton / Copyright (c) 2017 The Tokio Authors
- 原文: [LICENSE-APACHE](crates/futures-util-0.3.34/LICENSE-APACHE)、[LICENSE-MIT](crates/futures-util-0.3.34/LICENSE-MIT)

## gio-sys 0.22.10

- ライセンス: MIT
- 出典: https://github.com/gtk-rs/gtk-rs-core（コミット 08a30b9cccafc82194cb24df13806a176f20b0ae）の `gio/sys`
- 原文: [LICENSE](crates/gio-sys-0.22.10/LICENSE)

## glib 0.22.10（DLL で確認）

- ライセンス: MIT
- 出典: https://github.com/gtk-rs/gtk-rs-core（コミット 08a30b9cccafc82194cb24df13806a176f20b0ae）の `glib`
- 表示: Copyrights in the gtk-rs Project project are retained by their contributors.
- 原文: [COPYRIGHT](crates/glib-0.22.10/COPYRIGHT)、[LICENSE](crates/glib-0.22.10/LICENSE)

## glib-macros 0.22.10（proc-macro）

- ライセンス: MIT
- 出典: https://github.com/gtk-rs/gtk-rs-core（コミット 08a30b9cccafc82194cb24df13806a176f20b0ae）の `glib-macros`
- 表示: Copyrights in the gtk-rs Project project are retained by their contributors.
- 原文: [COPYRIGHT](crates/glib-macros-0.22.10/COPYRIGHT)、[LICENSE](crates/glib-macros-0.22.10/LICENSE)

## glib-sys 0.22.10

- ライセンス: MIT
- 出典: https://github.com/gtk-rs/gtk-rs-core（コミット 08a30b9cccafc82194cb24df13806a176f20b0ae）の `glib/sys`
- 原文: [LICENSE](crates/glib-sys-0.22.10/LICENSE)

## gobject-sys 0.22.10

- ライセンス: MIT
- 出典: https://github.com/gtk-rs/gtk-rs-core（コミット 08a30b9cccafc82194cb24df13806a176f20b0ae）の `glib/gobject-sys`
- 原文: [LICENSE](crates/gobject-sys-0.22.10/LICENSE)

## gstreamer 0.25.3（DLL で確認）

- ライセンス: MIT OR Apache-2.0
- 出典: https://gitlab.freedesktop.org/gstreamer/gstreamer-rs（コミット 50d71e64ce6153a4dda06fc03f09eb2755fb9285）の `gstreamer`
- 表示: Copyrights in the gstreamer-rs project are retained by their contributors. No / copyright assignment is required to contribute to the gstreamer-rs project.
- 原文: [COPYRIGHT](crates/gstreamer-0.25.3/COPYRIGHT)、[LICENSE-APACHE](crates/gstreamer-0.25.3/LICENSE-APACHE)、[LICENSE-MIT](crates/gstreamer-0.25.3/LICENSE-MIT)

## gstreamer-audio 0.25.3（DLL で確認）

- ライセンス: MIT OR Apache-2.0
- 出典: https://gitlab.freedesktop.org/gstreamer/gstreamer-rs（コミット 50d71e64ce6153a4dda06fc03f09eb2755fb9285）の `gstreamer-audio`
- 表示: Copyrights in the gstreamer-rs project are retained by their contributors. No / copyright assignment is required to contribute to the gstreamer-rs project.
- 原文: [COPYRIGHT](crates/gstreamer-audio-0.25.3/COPYRIGHT)、[LICENSE-APACHE](crates/gstreamer-audio-0.25.3/LICENSE-APACHE)、[LICENSE-MIT](crates/gstreamer-audio-0.25.3/LICENSE-MIT)

## gstreamer-audio-sys 0.25.3

- ライセンス: MIT
- 出典: https://gitlab.freedesktop.org/gstreamer/gstreamer-rs（コミット 50d71e64ce6153a4dda06fc03f09eb2755fb9285）の `gstreamer-audio/sys`
- 表示: Copyrights in the gstreamer-rs project are retained by their contributors. No / copyright assignment is required to contribute to the gstreamer-rs project.
- 原文: [COPYRIGHT](crates/gstreamer-audio-sys-0.25.3/COPYRIGHT)、[LICENSE](crates/gstreamer-audio-sys-0.25.3/LICENSE)

## gstreamer-base 0.25.3（DLL で確認）

- ライセンス: MIT OR Apache-2.0
- 出典: https://gitlab.freedesktop.org/gstreamer/gstreamer-rs（コミット 50d71e64ce6153a4dda06fc03f09eb2755fb9285）の `gstreamer-base`
- 表示: Copyrights in the gstreamer-rs project are retained by their contributors. No / copyright assignment is required to contribute to the gstreamer-rs project.
- 原文: [COPYRIGHT](crates/gstreamer-base-0.25.3/COPYRIGHT)、[LICENSE-APACHE](crates/gstreamer-base-0.25.3/LICENSE-APACHE)、[LICENSE-MIT](crates/gstreamer-base-0.25.3/LICENSE-MIT)

## gstreamer-base-sys 0.25.3

- ライセンス: MIT
- 出典: https://gitlab.freedesktop.org/gstreamer/gstreamer-rs（コミット 50d71e64ce6153a4dda06fc03f09eb2755fb9285）の `gstreamer-base/sys`
- 表示: Copyrights in the gstreamer-rs project are retained by their contributors. No / copyright assignment is required to contribute to the gstreamer-rs project.
- 原文: [COPYRIGHT](crates/gstreamer-base-sys-0.25.3/COPYRIGHT)、[LICENSE](crates/gstreamer-base-sys-0.25.3/LICENSE)

## gstreamer-sys 0.25.3

- ライセンス: MIT
- 出典: https://gitlab.freedesktop.org/gstreamer/gstreamer-rs（コミット 50d71e64ce6153a4dda06fc03f09eb2755fb9285）の `gstreamer/sys`
- 表示: Copyrights in the gstreamer-rs project are retained by their contributors. No / copyright assignment is required to contribute to the gstreamer-rs project.
- 原文: [COPYRIGHT](crates/gstreamer-sys-0.25.3/COPYRIGHT)、[LICENSE](crates/gstreamer-sys-0.25.3/LICENSE)

## gstreamer-video 0.25.3（DLL で確認）

- ライセンス: MIT OR Apache-2.0
- 出典: https://gitlab.freedesktop.org/gstreamer/gstreamer-rs（コミット 50d71e64ce6153a4dda06fc03f09eb2755fb9285）の `gstreamer-video`
- 表示: Copyrights in the gstreamer-rs project are retained by their contributors. No / copyright assignment is required to contribute to the gstreamer-rs project.
- 原文: [COPYRIGHT](crates/gstreamer-video-0.25.3/COPYRIGHT)、[LICENSE-APACHE](crates/gstreamer-video-0.25.3/LICENSE-APACHE)、[LICENSE-MIT](crates/gstreamer-video-0.25.3/LICENSE-MIT)

## gstreamer-video-sys 0.25.3

- ライセンス: MIT
- 出典: https://gitlab.freedesktop.org/gstreamer/gstreamer-rs（コミット 50d71e64ce6153a4dda06fc03f09eb2755fb9285）の `gstreamer-video/sys`
- 表示: Copyrights in the gstreamer-rs project are retained by their contributors. No / copyright assignment is required to contribute to the gstreamer-rs project.
- 原文: [COPYRIGHT](crates/gstreamer-video-sys-0.25.3/COPYRIGHT)、[LICENSE](crates/gstreamer-video-sys-0.25.3/LICENSE)

## itertools 0.15.0

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `itertools-0.15.0.crate`（SHA-256 8b4baf93f58d4425749ca49a51c50ebab072c5df6994d08fed93541c331481dc）
- 表示: Copyright (c) 2015
- 原文: [LICENSE-APACHE](crates/itertools-0.15.0/LICENSE-APACHE)、[LICENSE-MIT](crates/itertools-0.15.0/LICENSE-MIT)

## kstring 2.0.2

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `kstring-2.0.2.crate`（SHA-256 558bf9508a558512042d3095138b1f7b8fe90c5467d94f9f1da28b3731c5dbd1）
- 表示: Copyright (c) Individual contributors
- 原文: [LICENSE-APACHE](crates/kstring-2.0.2/LICENSE-APACHE)、[LICENSE-MIT](crates/kstring-2.0.2/LICENSE-MIT)

## libc 0.2.189

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `libc-0.2.189.crate`（SHA-256 3eaf3ede3fee6db1a4c2ee091bf8a8b4dccdc6d17f656fb07896ee72867612f2）
- 表示: Copyright (c) The Rust Project Developers
- 原文: [LICENSE-APACHE](crates/libc-0.2.189/LICENSE-APACHE)、[LICENSE-MIT](crates/libc-0.2.189/LICENSE-MIT)

## libloading 0.9.0

- ライセンス: ISC
- 出典: crates.io `libloading-0.9.0.crate`（SHA-256 754ca22de805bb5744484a5b151a9e1a8e837d5dc232c2d7d8c2e3492edc8b60）
- 表示: Copyright © 2015, Simonas Kazlauskas
- 原文: [LICENSE](crates/libloading-0.9.0/LICENSE)

## libm 0.2.16

- ライセンス: MIT
- 出典: crates.io `libm-0.2.16.crate`（SHA-256 b6d2cec3eae94f9f509c767b45932f1ada8350c4bdb85af2fcab4a3c14807981）
- 表示: Copyright (c) 2018 Jorge Aparicio / Copyright © 2005-2020 Rich Felker, et al. / Copyright © 1993,2004 Sun Microsystems or / Copyright © 2003-2011 David Schultz or / Copyright © 2003-2009 Steven G. Kargl or / Copyright © 2003-2009 Bruce D. Evans or / Copyright © 2008 Stephen L. Moshier or / Copyright © 2017-2018 Arm Limited
- 原文: [LICENSE.txt](crates/libm-0.2.16/LICENSE.txt)

## memchr 2.8.3

- ライセンス: Unlicense OR MIT
- 出典: crates.io `memchr-2.8.3.crate`（SHA-256 cf8baf1c55e62ffcace7a9f06f4bd9cd3f0c4beb022d3b367256b91b87513d98）
- 表示: Copyright (c) 2015 Andrew Gallant
- 原文: [COPYING](crates/memchr-2.8.3/COPYING)、[LICENSE-MIT](crates/memchr-2.8.3/LICENSE-MIT)、[UNLICENSE](crates/memchr-2.8.3/UNLICENSE)

## muldiv 1.0.1（DLL で確認）

- ライセンス: MIT
- 出典: crates.io `muldiv-1.0.1.crate`（SHA-256 956787520e75e9bd233246045d19f42fb73242759cc57fba9611d940ae96d4b0）
- 表示: Copyright (c) 2017 Sebastian Dröge <sebastian@centricular.com>.
- 原文: [LICENSE](crates/muldiv-1.0.1/LICENSE)

## num-bigint 0.4.8

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `num-bigint-0.4.8.crate`（SHA-256 c89e69e7e0f03bea5ef08013795c25018e101932225a656383bd384495ecc367）
- 表示: Copyright (c) 2014 The Rust Project Developers
- 原文: [LICENSE-APACHE](crates/num-bigint-0.4.8/LICENSE-APACHE)、[LICENSE-MIT](crates/num-bigint-0.4.8/LICENSE-MIT)

## num-integer 0.1.47（DLL で確認）

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `num-integer-0.1.47.crate`（SHA-256 7ce2d95d4b3734dc35aa2f45e1aa22cd416814592a4f9d9205e11affd5b8e10b）
- 表示: Copyright (c) 2014 The Rust Project Developers
- 原文: [LICENSE-APACHE](crates/num-integer-0.1.47/LICENSE-APACHE)、[LICENSE-MIT](crates/num-integer-0.1.47/LICENSE-MIT)

## num-rational 0.4.2（DLL で確認）

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `num-rational-0.4.2.crate`（SHA-256 f83d14da390562dca69fc84082e73e548e1ad308d24accdedd2720017cb37824）
- 表示: Copyright (c) 2014 The Rust Project Developers
- 原文: [LICENSE-APACHE](crates/num-rational-0.4.2/LICENSE-APACHE)、[LICENSE-MIT](crates/num-rational-0.4.2/LICENSE-MIT)

## num-traits 0.2.19

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `num-traits-0.2.19.crate`（SHA-256 071dfc062690e90b734c0b2273ce72ad0ffa95f0c74596bc250dcfd960262841）
- 表示: Copyright (c) 2014 The Rust Project Developers
- 原文: [LICENSE-APACHE](crates/num-traits-0.2.19/LICENSE-APACHE)、[LICENSE-MIT](crates/num-traits-0.2.19/LICENSE-MIT)

## option-operations 0.6.1

- ライセンス: MIT/Apache-2.0
- 出典: crates.io `option-operations-0.6.1.crate`（SHA-256 aca39cf52b03268400c16eeb9b56382ea3c3353409309b63f5c8f0b1faf42754）
- 作者（Cargo.toml）: François Laignel <fengalin@free.fr>
- 原文: [LICENSE-APACHE](crates/option-operations-0.6.1/LICENSE-APACHE)、[LICENSE-MIT](crates/option-operations-0.6.1/LICENSE-MIT)

## pastey 0.2.3（proc-macro）

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `pastey-0.2.3.crate`（SHA-256 2ee67f1008b1ba2321834326597b8e186293b049a023cdef258527550b9935b4）
- 作者（Cargo.toml）: Aditya Kumar <git@adityais.dev>, David Tolnay <dtolnay@gmail.com>
- 原文: [LICENSE-APACHE](crates/pastey-0.2.3/LICENSE-APACHE)、[LICENSE-MIT](crates/pastey-0.2.3/LICENSE-MIT)

## pin-project-lite 0.2.17

- ライセンス: Apache-2.0 OR MIT
- 出典: crates.io `pin-project-lite-0.2.17.crate`（SHA-256 a89322df9ebe1c1578d689c92318e070967d1042b512afbe49518723f4e6d5cd）
- 原文: [LICENSE-APACHE](crates/pin-project-lite-0.2.17/LICENSE-APACHE)、[LICENSE-MIT](crates/pin-project-lite-0.2.17/LICENSE-MIT)

## quick-xml 0.42.0（DLL で確認）

- ライセンス: MIT
- 出典: crates.io `quick-xml-0.42.0.crate`（SHA-256 41b1177fdf999d2321d3fb46ff47159d9c1fb9ad66a4879f8c50a0b504615e9b）
- 表示: Copyright (c) 2016 Johann Tuffe
- 原文: [LICENSE-MIT.md](crates/quick-xml-0.42.0/LICENSE-MIT.md)

## serde 1.0.229

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `serde-1.0.229.crate`（SHA-256 4148590afebada386688f18773da617792bf2ef03ffc1e4cbd2b1d45b023e0ba）
- 作者（Cargo.toml）: Erick Tryzelaar <erick.tryzelaar@gmail.com>, David Tolnay <dtolnay@gmail.com>
- 原文: [LICENSE-APACHE](crates/serde-1.0.229/LICENSE-APACHE)、[LICENSE-MIT](crates/serde-1.0.229/LICENSE-MIT)

## serde_bytes 0.11.19

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `serde_bytes-0.11.19.crate`（SHA-256 a5d440709e79d88e51ac01c4b72fc6cb7314017bb7da9eeff678aa94c10e3ea8）
- 作者（Cargo.toml）: David Tolnay <dtolnay@gmail.com>
- 原文: [LICENSE-APACHE](crates/serde_bytes-0.11.19/LICENSE-APACHE)、[LICENSE-MIT](crates/serde_bytes-0.11.19/LICENSE-MIT)

## serde_core 1.0.229

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `serde_core-1.0.229.crate`（SHA-256 67dca2c9c51e58a4791a4b1ed58308b39c64224d349a935ab5039aa360942a48）
- 作者（Cargo.toml）: Erick Tryzelaar <erick.tryzelaar@gmail.com>, David Tolnay <dtolnay@gmail.com>
- 原文: [LICENSE-APACHE](crates/serde_core-1.0.229/LICENSE-APACHE)、[LICENSE-MIT](crates/serde_core-1.0.229/LICENSE-MIT)

## serde_derive 1.0.229（proc-macro）

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `serde_derive-1.0.229.crate`（SHA-256 e7a5d71263a5a7d47b41f6b3f06ba276f10cc18b0931f1799f710578e2309348）
- 作者（Cargo.toml）: Erick Tryzelaar <erick.tryzelaar@gmail.com>, David Tolnay <dtolnay@gmail.com>
- 原文: [LICENSE-APACHE](crates/serde_derive-1.0.229/LICENSE-APACHE)、[LICENSE-MIT](crates/serde_derive-1.0.229/LICENSE-MIT)

## slab 0.4.12

- ライセンス: MIT
- 出典: crates.io `slab-0.4.12.crate`（SHA-256 0c790de23124f9ab44544d7ac05d60440adc586479ce501c1d6d7da3cd8c9cf5）
- 表示: Copyright (c) 2019 Carl Lerche
- 原文: [LICENSE](crates/slab-0.4.12/LICENSE)

## smallvec 1.16.1（DLL で確認）

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `smallvec-1.16.1.crate`（SHA-256 ba467056f1b547ed52077911161fc86985becbc60e8e1857c8a144dab0def891）
- 表示: Copyright (c) 2018 The Servo Project Developers
- 原文: [LICENSE-APACHE](crates/smallvec-1.16.1/LICENSE-APACHE)、[LICENSE-MIT](crates/smallvec-1.16.1/LICENSE-MIT)

## static_assertions 1.1.0

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `static_assertions-1.1.0.crate`（SHA-256 a2eb9349b6444b326872e140eb1cf5e7c522154d69e7a0ffb0fb81c06b37543f）
- 表示: Copyright (c) 2017 Nikolai Vazquez
- 原文: [LICENSE-APACHE](crates/static_assertions-1.1.0/LICENSE-APACHE)、[LICENSE-MIT](crates/static_assertions-1.1.0/LICENSE-MIT)

## thiserror 2.0.20

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `thiserror-2.0.20.crate`（SHA-256 ec86235f5fcc2a73650310756d2ac5b138a5780bbbdfae3eeccec992c435ba4f）
- 作者（Cargo.toml）: David Tolnay <dtolnay@gmail.com>
- 原文: [LICENSE-APACHE](crates/thiserror-2.0.20/LICENSE-APACHE)、[LICENSE-MIT](crates/thiserror-2.0.20/LICENSE-MIT)

## thiserror-impl 2.0.20（proc-macro）

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `thiserror-impl-2.0.20.crate`（SHA-256 bc04cd3e1236dd4a98afca4569f2deb3f120e5422a4023be2cb683f8486292af）
- 作者（Cargo.toml）: David Tolnay <dtolnay@gmail.com>
- 原文: [LICENSE-APACHE](crates/thiserror-impl-2.0.20/LICENSE-APACHE)、[LICENSE-MIT](crates/thiserror-impl-2.0.20/LICENSE-MIT)

## windows-link 0.2.1

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `windows-link-0.2.1.crate`（SHA-256 f0805222e57f7521d6a62e36fa9163bc891acd422f971defe97d64e70d0a4fe5）
- 表示: Copyright (c) Microsoft Corporation.
- 原文: [license-apache-2.0](crates/windows-link-0.2.1/license-apache-2.0)、[license-mit](crates/windows-link-0.2.1/license-mit)

## windows-sys 0.61.2

- ライセンス: MIT OR Apache-2.0
- 出典: crates.io `windows-sys-0.61.2.crate`（SHA-256 ae137229bcbd6cdf0f7b80a31df61766145077ddf49416a728b02cb3921ff3fc）
- 表示: Copyright (c) Microsoft Corporation.
- 原文: [license-apache-2.0](crates/windows-sys-0.61.2/license-apache-2.0)、[license-mit](crates/windows-sys-0.61.2/license-mit)

## Rust 標準ライブラリ 1.96.0（DLL で確認）

- ライセンス: MIT OR Apache-2.0
- 出典: rust-lang/rust コミット ac68faa20c58cbccd01ee7208bf3b6e93a7d7f96（Rust 1.96.0、DLL 内のパス文字列から特定）
- 表示: Copyright (c) The Rust Project Contributors
- 原文: [COPYRIGHT](rust-std/COPYRIGHT)、[LICENSE-MIT](rust-std/LICENSE-MIT)、[LICENSE-APACHE](rust-std/LICENSE-APACHE)
- 標準ライブラリが使う外部クレート（rustc-demangle 0.1.27 は DLL で確認。ほかは同コミットの `library/Cargo.lock` を参照）も MIT OR Apache-2.0 などの許諾で、詳細は Rust 配布物の `COPYRIGHT-library.html` にあります。
