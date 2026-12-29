# How to build Bugdom

## The easy way: build.py (automated build script)

`build.py` can configure, build, and package the game from a fresh clone in a single command. It works on macOS, Windows, and Linux with Git, Python 3, CMake, and suitable C and C++ compilers installed.

```
git clone --recurse-submodules https://github.com/jm2/Bugdom.git
cd Bugdom
python3 build.py
```

With no step flags, `build.py` runs the complete pipeline, including packaging. To stop after compiling the executable, run:

```
python3 build.py --dependencies --configure --build
```

If you already cloned without `--recurse-submodules`, populate the pinned source dependencies with:

```
git submodule update --init --recursive
```

The repository pins SDL3 and Pomme as submodules. All platforms share the shader-based renderer: Windows and Linux require OpenGL 3.3 Core, macOS requires OpenGL 4.1 Core, and phones, tablets and Apple TV require OpenGL ES 3.0. The default build compiles the pinned `extern/SDL3` checkout on every platform, so it does not silently select a different system SDL release. When updating a gitlink, review the dependency's license files and keep `THIRD-PARTY-LICENSES.md` in sync.

The game's name, bundle identifier, version and mobile build numbers live in `version.properties`, which CMake, Gradle, the build scripts and the release workflow all read.

If you want to build the game **manually** instead, the rest of this document describes how to do just that on each of the big 3 desktop operating systems.

## How to build the game manually on macOS

1. Install the prerequisites:
    - Xcode (preferably the latest version)
    - [CMake](https://formulae.brew.sh/formula/cmake) 3.21+ (installing via Homebrew is recommended)
1. Clone the repo **recursively**:
    ```
    git clone --recurse-submodules https://github.com/jm2/Bugdom.git
    cd Bugdom
    ```
1. Prep the Xcode project:
    ```
    cmake -G Xcode -S . -B build
    ```
1. Now you can open `build/Bugdom.xcodeproj` in Xcode, or you can just go ahead and build the game:
    ```
    cmake --build build --config RelWithDebInfo
    ```
1. The game gets built in `build/RelWithDebInfo/Bugdom.app`. Enjoy!

## How to build the game manually on Windows

1. Install the prerequisites:
    - Visual Studio 2026 with the C++ toolchain (Visual Studio 2022 also works: pass `-G "Visual Studio 17 2022"` instead)
    - [CMake](https://cmake.org/download/) 4.2+ (needed for the Visual Studio 2026 generator)
1. Clone the repo **recursively**:
    ```
    git clone --recurse-submodules https://github.com/jm2/Bugdom.git
    cd Bugdom
    ```
1. Prep the Visual Studio solution:
    ```
    cmake -G "Visual Studio 18 2026" -A x64 -S . -B build
    ```
1. Now you can open `build/Bugdom.sln` in Visual Studio, or you can just go ahead and build the game:
    ```
    cmake --build build --config Release
    ```
1. The game gets built in `build/Release/Bugdom.exe`. Enjoy!

## How to build the game manually on Linux et al.

1. Install the prerequisites from your package manager:
    - C17 and C++20 compilers
    - CMake 3.21+
    - `pkg-config`
    - OpenGL development libraries (e.g. "libgl1-mesa-dev" on Ubuntu)
    - SDL's optional backend libraries (X11, Wayland, ALSA, PulseAudio, …); the list the CI installs on Ubuntu is in `.github/workflows/FullCompileCheck.yml`
1. Clone the repo **recursively**:
    ```
    git clone --recurse-submodules https://github.com/jm2/Bugdom.git
    cd Bugdom
    ```
1. Build the game:
    ```
    cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build
    ```
    SDL3 is built from the `extern/SDL3` submodule by default. Distribution packagers can
    opt into an installed SDL with `-DBUILD_SDL_FROM_SOURCE=OFF`; the installed package
    must provide a compatible `SDL3Config.cmake`.
    If you'd like to enable runtime sanitizers, append `-DSANITIZE=1` to the **first** `cmake` call above.
    `-DBUGDOM_USE_GLES3=ON` builds the OpenGL ES 3.0 renderer that phones use, for testing it on a desktop.
1. The game gets built in `build/Bugdom`. Enjoy!

## How to build for mobile (iOS / tvOS / Android)

The mobile and TV builds are produced by dedicated scripts (they are **not** part of `build.py`). They target **sideloading / GitHub Releases**, not the App Store or Google Play. Every platform builds the same pinned `extern/SDL3` checkout.

### iOS / tvOS (macOS with Xcode 15+ required)

```
./build_ios.sh  simulator    # or: device
./build_tvos.sh simulator    # or: device
```

A device build can be packaged as a sideloadable **unsigned** artifact:

```
PACKAGE=1 CODE_SIGNING_ALLOWED=NO ./build_ios.sh  device   # -> Bugdom-<ver>-ios-unsigned.ipa
PACKAGE=1 CODE_SIGNING_ALLOWED=NO ./build_tvos.sh device   # -> Bugdom-<ver>-tvos-unsigned.zip
```

The unsigned `.ipa` / `.app` must be re-signed (AltStore / Sideloadly, or your own Apple ID in Xcode) before it will install on hardware. `build_ios.sh` fetches and SHA-256 verifies prebuilt ANGLE Metal XCFrameworks from `jm2/angle-ios` into the gitignored `cache/angle-ios/` directory (set `ANGLE_IOS_DIR` to override with a local directory); tvOS uses Apple's native OpenGL ES 3.0 framework. See [iOSBuild/README.md](iOSBuild/README.md) for the full iOS walkthrough, manual CMake steps, and troubleshooting.

On tvOS the system may purge the app's Caches folder, so saved games, preferences and high scores are also mirrored into the app's user defaults and restored at launch.

### Android (Android SDK + NDK 29.0.14206865 required)

```
./build_android.sh           # builds x86_64 + arm64-v8a, then assembles a debug APK
./build_android.sh run       # also installs + launches on a connected device/emulator
```

`JAVA_HOME`, `ANDROID_HOME`, and the pinned NDK are auto-detected from a standard Android Studio install; set them explicitly if the build can't find them. The wrapper requires Ninja. Environment knobs: `ABIS="arm64-v8a"` limits which supported ABIs are built, `GRADLE_TASK=assembleRelease` selects a different Gradle assembly task, and `SKIP_GRADLE=1` provides a local native-only compile check. Pull-request CI assembles and lints both arm64-v8a Debug and x86_64 Release APKs.

The APK carries the `Data` folder as assets; on first launch, and whenever the packaged content changes, the game copies it to app-private storage (see `src/System/AssetExtract.cpp`).

### Launcher art

The phone, tablet and Apple TV icons, the Android TV banner and the tvOS top-shelf images are generated from Rollie's icon (`packaging/Bugdom512.png`) and renders of the game's own title scene. To regenerate them on Linux after building the desktop game:

```
python3 Tools/make_platform_art.py build/Bugdom
```

## CI and releases

`.github/workflows/FullCompileCheck.yml` runs on every pull request and push to `master`: desktop builds with unit tests (Linux GCC/Clang/ARM64, Windows VS2026, macOS), sanitizer and OpenGL ES smoke runs on Linux, iOS and tvOS device and simulator builds, and Android Debug/Release APKs with lint.

`.github/workflows/ReleaseBuilds.yml` starts production builds when a `vMAJOR.MINOR.PATCH` tag is pushed and requires the Android keystore secrets. The tag must match `GAME_VERSION` in `version.properties`, and the newest `<release>` in `packaging/io.jor.bugdom.appdata.xml` must list that version. Every build must succeed before a complete, checksummed artifact bundle is uploaded to a draft GitHub Release; publication happens only after downloading and verifying every draft asset. Failed builds or uploads leave no public incomplete release. Re-run the failed workflow to retry; already public releases are never overwritten. For macOS, it uses Developer-ID signing + notarization when all six Apple secrets are configured, and falls back to an ad-hoc-signed, un-notarized `-unsigned.dmg` disk image when none are set (the release notes disclose its ad-hoc signing and lack of notarization); a partial Apple secret set fails the release instead of silently downgrading. Manual workflow runs are smoke builds and label credential-dependent outputs as **unsigned**. The iOS and tvOS jobs intentionally emit unsigned sideload artifacts that must be re-signed before installation on hardware.

To cut a release: bump `GAME_VERSION` (and `ANDROID_VERSION_CODE` / `APPLE_BUILD_NUMBER`) in `version.properties`, add the release to `CHANGELOG.md` and the AppStream metainfo, merge, then push the tag (`git tag v1.3.5 && git push origin v1.3.5`).

| Secret | Used for |
|--------|----------|
| `APPLE_CODE_SIGN_IDENTITY` | macOS `.app` codesigning identity |
| `APPLE_DEVELOPER_CERTIFICATE_P12_BASE64` / `…_PASSWORD` | macOS signing certificate (base64 `.p12` + password) |
| `APPLE_NOTARIZATION_USERNAME` / `…_PASSWORD` | macOS notarization (notarytool) |
| `APPLE_DEVELOPMENT_TEAM` | macOS notarization team ID |
| `ANDROID_SIGNING_KEY` | base64 Android release keystore |
| `ANDROID_KEY_ALIAS` / `ANDROID_KEYSTORE_PASSWORD` / `ANDROID_KEY_PASSWORD` | Android keystore alias + passwords |

(Note: `SECRETS.md` in the repo root documents in-game cheat codes, **not** these CI secrets.)

## Licensing packaged builds

Distributions must include both [LICENSE.md](LICENSE.md) and [THIRD-PARTY-LICENSES.md](THIRD-PARTY-LICENSES.md). The latter contains the notices for the pinned SDL3 and Pomme sources, the SDL Android glue, the controller database and the iOS ANGLE binaries. A system-provided SDL package remains subject to that package's own license-distribution rules.

## Tests

`ctest --test-dir build` runs the unit tests (touch-control layout, renderer math, Android asset extraction and build wrapper, version metadata, release publisher) and, on Linux, the headless smoke runs.

The smoke runs (`python3 Tests/StartupSmokeTests.py build/Bugdom`) start the real game under SDL's offscreen video and dummy audio drivers, load every level and menu screen, render a few dozen frames and exit cleanly, failing on any shader, GL or sanitizer error. `--touch` forces the on-screen controls on and `--cursor` draws the gamepad menu cursor that phones and the Apple TV use; `--dump-dir DIR` saves each final frame. The `BUGDOM_SMOKE_*` environment hooks behind them are listed in `src/Headers/smoketest.h`.
