# Release builds

`.github/workflows/build-release.yml` builds and packages these targets on pushes,
pull requests and manual dispatches:

| Platform | Architecture | Qt | Package |
| --- | --- | --- | --- |
| Ubuntu 22.04 | x64 | 5.15.2 | AppImage |
| Windows 2022 / VS2022 | x64, x86 | 5.15.2 / MSVC2019 ABI | ZIP |
| macOS 15 Intel | x64 | 5.15.2 | DMG |
| macOS 15 Apple Silicon | arm64 | 6.5.3 | DMG |

All jobs build **Release**, run CTest, and upload the packaged file. A `v*` tag
also uploads all five packages and `SHA256SUMS` to a draft GitHub release, only
after every build succeeds. Review the draft before publishing. macOS bundles
are ad-hoc signed, without Apple Developer ID signing or notarization.
The minimum macOS version is 10.15 for Intel and 11.0 for Apple Silicon.

Initialize dependencies with `git submodule update --init --recursive`.
Set `QT_ROOT_DIR` to the Qt kit directory containing `bin` and `lib/cmake`.
The scripts also accept the historical `ENV_QT_PATH` version directory. On Linux,
unset both variables to use a system Qt installation. No script deletes other
architectures' outputs or rewrites the source-tree CMake cache.

```bash
# Linux (Qt Widgets, Network, Multimedia, X11Extras and Qt Test required)
ci/linux/build_for_linux.sh Release -DQTSCRCPY_BUILD_TESTS=ON
ctest --test-dir build/linux-Release -C Release --output-on-failure
ci/linux/package_appimage.sh Release

# macOS: x64 or arm64, matching the installed Qt kit
ci/mac/build_for_mac.sh Release arm64 -DQTSCRCPY_BUILD_TESTS=ON
ci/mac/publish_for_mac.sh ../build arm64 Release
ci/mac/package_for_mac.sh
```

```bat
rem Windows, with VS2022 installed; x64 or x86
set QTSCRCPY_BUILD_TESTS=ON
ci\win\build_for_win.bat Release x64
ci\win\publish_for_win.bat x64 ..\build\QtScrcpy Release
```

Build trees are under `build/`; binaries and runtime files are under
`output/<architecture>/Release/`. Unix scripts accept `QTSCRCPY_BUILD_DIR` and
`CMAKE_BUILD_PARALLEL_LEVEL` overrides. Windows accepts the same environment
variables. Packaging fails if deployment fails; choose a fresh destination for
Windows/macOS staging. Linux packaging requires `curl`, ImageMagick, `patchelf`,
and network access to linuxdeploy's continuous tools; it uses extraction mode
and does not require FUSE or a privileged container.
Use the official Qt kit from the CI matrix for AppImage packaging. Deepin's
system Qt adds nested plugin directories that linuxdeploy-plugin-qt cannot scan.

`python ci/generate-version.py` uses the current release tag, then the nearest
reachable `vMAJOR.MINOR.PATCH` tag, then the checked-in `QtScrcpy/appversion`.
Prerelease suffixes remain in package names while CMake receives the numeric
version. A repository with no tags keeps its valid checked-in version.
