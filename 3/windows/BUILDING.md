# Building VidDeck on Windows

VidDeck is a fork of VTR-PON3 (https://github.com/pondashicom/vtr-pon),
developed as a fork by TOSHIYA INOUE. This `3/windows/` tree builds the
Windows 11 x64 application, ZIP package and installer. Internal identifiers
(the `vtrpon` namespace, `VTRPON_*` options, the `vtr-pon` CMake target)
keep their upstream names; the built files are named `viddeck*`.

The NDI add-on is built from its own repository (a VidDeck branch of the
upstream add-on repository) as the `viddeck-network-video-addon` package
(`*.viddeckaddon`), and `scripts/build-windows-package.py
--addon-packages <folder>` bundles it with the installer. VidDeck 1.29.0
removed ATEM, DeckLink and the virtual camera; video goes out only to the
PC's displays (HDMI) and NDI.

VidDeck packages are made with `--local`
(`py -3 scripts/build-windows-package.py --local ...`), which needs a clean
checkout and records the commit and the source repository
(`release/source-repository.txt`) in `LICENSE/LOCAL-BUILD.txt`. The user
manual PDF is made with `scripts/build-manual.ps1` (Microsoft Edge) and must
be committed before packaging. After changing the third-party inventory, run
`py -3 scripts/update-license-html.py`.

The upstream text below still applies to the build itself.

## Prerequisites

- Visual Studio 2022 with the MSVC x64 C++ and Windows SDK components
- CMake 3.24 or newer, Ninja, and Python 3
- Qt 6.8 with Widgets, Network, and LinguistTools for MSVC 2022 x64
- GStreamer 1.28 x64 MSVC development and runtime packages, including
  `pkg-config.exe`
- Inno Setup 6 for installer generation

The checked VidDeck build used Qt 6.8.3, GStreamer 1.28.9, MSVC 19.44, and
Inno Setup 6.7.3. The package script also reads the matching VC++ runtime
from the installed Visual Studio toolchain. Use the same Qt and GStreamer
installations for compilation and packaging.

## Build and test

From an x64 Native Tools Command Prompt for Visual Studio 2022, change to the
root of this source tree (`3/windows`). Use a fresh `build/` directory; an old
`3/build` cache still points to the previous source location. Adjust the two installation paths for your machine:

```bat
set "QT_ROOT=C:\Qt-oss\6.8.3\msvc2022_64"
set "GST_ROOT=C:\Program Files\gstreamer\1.0\msvc_x86_64"
set "PATH=%CD%\build;%QT_ROOT%\bin;%GST_ROOT%\bin;%PATH%"
set "PKG_CONFIG_PATH=%GST_ROOT%\lib\pkgconfig"

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_PREFIX_PATH="%QT_ROOT%" -DPKG_CONFIG_EXECUTABLE="%GST_ROOT%\bin\pkg-config.exe"
cmake --build build --parallel 4
```

Before CTest or starting an executable, use `where Qt6Core.dll`,
`where Qt6Widgets.dll`, `where gstvideo-1.0-0.dll`, and
`where gstreamer-1.0-0.dll` in the **same prompt**. Confirm that Qt resolves
first from `build` or `%QT_ROOT%\bin`, and GStreamer from `%GST_ROOT%\bin`.
Then run the
release-relevant tests:

```bat
ctest --test-dir build --output-on-failure --output-junit "%CD%\build\release-tests.xml"
```

This includes return monitor routing/settings and the native Windows Roland
protocol/WinMM tests. When using the Visual Studio generator instead of Ninja,
build with `--config RelWithDebInfo` and test with `-C RelWithDebInfo` in the
same normal `build/` directory.

The test results check code paths and build dependencies. They do not establish
visible output, physical audio, device compatibility, or the installed app's
behavior on a PC without development tools.

## Create and inspect the Windows packages

Keep the same prompt and environment. The package script gathers audited Qt,
GStreamer, and VC++ runtime files from the installed toolchains:

The package script pins the third-party source index from this commit and writes
its SHA-256 into the payload source record. It does not add that record to this
source tree.

```bat
for /f %H in ('git rev-parse HEAD') do set "SOURCE_COMMIT=%H"
py -3 scripts\build-windows-package.py --source-commit "%SOURCE_COMMIT%"
py -3 scripts\verify-windows-package.py
py -3 scripts\build-windows-installer.py
```

The staging directory, ZIP, and installer are under `build/distribution/`.
Their names are `VidDeck-<version>-windows-x64.zip` and
`VidDeck-<version>-windows-x64-setup.exe`. The ZIP runs after full extraction;
it does not carry settings with it. Generated
files are outside source control. Check both SHA-256 values before transferring
the packages to a separate acceptance PC. The version comes from
`release/version.json`.

The package records its commit and the VidDeck source repository in
`LICENSE/LOCAL-BUILD.txt` (see above); the
[third-party source index](LICENSE/THIRD-PARTY-SOURCES.md) provides
version-pinned upstream source URLs and build patches.
