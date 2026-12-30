# How to build Nanosaur 2

## The easy way: build.py (automated build script)

`build.py` can configure, build and package the game from a fresh clone in a single command. It works on macOS, Windows and Linux with Git, Python 3, CMake, and suitable C and C++ compilers installed.

```
git clone --recurse-submodules https://github.com/jm2/Nanosaur2.git
cd Nanosaur2
python3 build.py
```

With no step flags, `build.py` runs the complete pipeline, including packaging. To stop after compiling the executable, run:

```
python3 build.py --dependencies --configure --build
```

If you already cloned without `--recurse-submodules`, fetch the pinned source dependencies with:

```
git submodule update --init --recursive
```

The repository pins SDL3 and Pomme as submodules, and every build compiles the pinned `extern/SDL3` checkout, so it never silently picks up a different SDL release. All platforms share one renderer, which emulates the game's original fixed-function OpenGL on top of OpenGL 3.3 core (Windows, Linux), OpenGL 4.1 core (macOS) or OpenGL ES 3.0 (Android, iOS, tvOS). When updating a submodule, review the dependency's license files and keep [THIRD-PARTY-LICENSES.md](THIRD-PARTY-LICENSES.md) in sync.

If you want to build the game **manually** instead, the next sections describe how on each desktop operating system.

## How to build the game manually on macOS

1. Install the prerequisites:
    - Xcode (preferably the latest version)
    - [CMake](https://formulae.brew.sh/formula/cmake) 3.21+ (installing via Homebrew is recommended)
    - Python 3, for the tests (or pass `-DBUILD_TESTING=OFF` to the first `cmake` call to skip them)
1. Clone the repo **recursively**:
    ```
    git clone --recurse-submodules https://github.com/jm2/Nanosaur2.git
    cd Nanosaur2
    ```
1. Prep the Xcode project:
    ```
    cmake -G Xcode -S . -B build
    ```
1. Now you can open `build/Nanosaur2.xcodeproj` in Xcode, or you can just go ahead and build the game:
    ```
    cmake --build build --config RelWithDebInfo
    ```
1. The game gets built in `build/RelWithDebInfo/Nanosaur2.app`. Enjoy!

## How to build the game manually on Windows

1. Install the prerequisites:
    - Visual Studio 2026 with the C++ toolchain (Visual Studio 2022 also works: pass `-G "Visual Studio 17 2022"` instead)
    - [CMake](https://cmake.org/download/) 4.2+ (needed for the Visual Studio 2026 generator)
    - Python 3, for the tests (or pass `-DBUILD_TESTING=OFF` to the first `cmake` call to skip them)
1. Clone the repo **recursively**:
    ```
    git clone --recurse-submodules https://github.com/jm2/Nanosaur2.git
    cd Nanosaur2
    ```
1. Prep the Visual Studio solution:
    ```
    cmake -G "Visual Studio 18 2026" -A x64 -S . -B build
    ```
    (`build.py` doesn't name a generator, so CMake uses the newest Visual Studio installed.)
1. Now you can open `build/Nanosaur2.sln` in Visual Studio, or you can just go ahead and build the game:
    ```
    cmake --build build --config Release
    ```
1. The game gets built in `build/Release/Nanosaur2.exe`. Enjoy!

## How to build the game manually on Linux et al.

1. Install the prerequisites from your package manager:
    - C17 and C++20 compilers
    - CMake 3.21+
    - Python 3, for the tests (or pass `-DBUILD_TESTING=OFF` to the first `cmake` call to skip them)
    - OpenGL development libraries (e.g. "libgl1-mesa-dev" on Ubuntu)
    - The development packages for the SDL backends you want (X11, Wayland, PipeWire, PulseAudio, ...). `.github/workflows/FullCompileCheck.yml` lists the full set for Ubuntu.
1. Clone the repo **recursively**:
    ```
    git clone --recurse-submodules https://github.com/jm2/Nanosaur2.git
    cd Nanosaur2
    ```
1. Build the game:
    ```
    cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build
    ```
    - SDL3 is built from the `extern/SDL3` submodule by default. Distribution packagers can use an installed SDL instead with `-DBUILD_SDL_FROM_SOURCE=OFF`; it must provide a compatible `SDL3Config.cmake`.
    - To render through OpenGL ES 3.0 (the renderer the mobile builds use), append `-DN2_USE_GLES3=ON` to the **first** `cmake` call.
    - To enable runtime sanitizers, append `-DSANITIZE=1` to the **first** `cmake` call.
1. The game gets built in `build/Nanosaur2`. Enjoy!

## How to build for mobile (iOS / tvOS / Android)

The mobile and TV builds come from dedicated scripts, **not** `build.py`. They are meant for sideloading and GitHub Releases, not the App Store or Google Play. Every platform builds the same pinned `extern/SDL3` checkout.

### iOS / tvOS (macOS with Xcode 15+ required)

```
./build_ios.sh  simulator    # or: device
./build_tvos.sh simulator    # or: device
```

A device build can be packaged as a sideloadable **unsigned** artifact:

```
PACKAGE=1 CODE_SIGNING_ALLOWED=NO ./build_ios.sh  device   # -> Nanosaur2-<ver>-ios-unsigned.ipa
PACKAGE=1 CODE_SIGNING_ALLOWED=NO ./build_tvos.sh device   # -> Nanosaur2-<ver>-tvos-unsigned.zip
```

The unsigned `.ipa` / `.app` must be re-signed (AltStore, Sideloadly, or your own Apple ID in Xcode) before it will install on hardware. iOS renders through ANGLE on Metal: `build_ios.sh` downloads prebuilt ANGLE XCFrameworks from `jm2/angle-ios`, checks their SHA-256 and caches them in the gitignored `cache/angle-ios/` directory (set `ANGLE_IOS_DIR` to use a local copy instead). tvOS uses Apple's OpenGL ES 3.0 framework. See [iOSBuild/README.md](iOSBuild/README.md) for the full iOS walkthrough, manual CMake steps and troubleshooting.

The app icons, Android TV banner and tvOS top shelf images are generated from the game's own artwork by `tools/generate_platform_icons.py` (needs Pillow).

### Android (Android SDK + NDK 29.0.14206865 required)

```
./build_android.sh           # builds x86_64 + arm64-v8a, then assembles a debug APK
./build_android.sh run       # also installs + launches on a connected device/emulator
```

`JAVA_HOME`, `ANDROID_HOME` and the pinned NDK are auto-detected from a standard Android Studio install; set them explicitly if the build can't find them. Both wrappers need Ninja and use the same CMake generator, so switching between them keeps incremental builds. Windows users can run `build_android.ps1`, which enforces the same SDK, NDK and staging rules.

Environment variables:
- `ABIS="arm64-v8a"` limits which supported ABIs are built.
- `GRADLE_TASK=assembleRelease` selects a different Gradle task.
- `SKIP_GRADLE=1` compiles the native code only.

On first launch, and after an update, the game copies its data out of the APK. A content hash decides when this is needed, so an update that keeps the same version number still replaces stale files.

## Touch controls

On a touchscreen (phone, tablet, or a desktop or laptop touchscreen), an on-screen overlay appears when the screen is touched and hides again on keyboard, mouse or gamepad input:

- **Menus:** tapping selects. A Back button appears in the top-left corner whenever the menu can go back.
- **Flying:** the left thumb steers with a stick (pitch and yaw). The right thumb has Fire (showing the current weapon), Jetpack, Next Weapon and Drop. Pause and Camera are at the top. In single player, the map and lives move to the top of the screen while the overlay is up.

**Settings > Controls > Touch Controls** chooses Auto or Off, a fixed or floating stick, opacity and size. The page only appears on devices with a touchscreen.

## Releasing from this fork

`.github/workflows/ReleaseBuilds.yml` builds every platform when a `vMAJOR.MINOR.PATCH` tag is pushed. Before tagging:

1. Set `GAME_VERSION` in `version.properties` (and bump `ANDROID_VERSION_CODE` / `APPLE_BUILD_NUMBER`).
1. Give that version a `## vX.Y.Z (date)` entry in [CHANGELOG.md](CHANGELOG.md).
1. Add it as the newest `<release>` in `packaging/io.jor.nanosaur2.appdata.xml`.

The tag must match `GAME_VERSION`.

**Publication.** Every build must succeed before the complete, checksummed set of files (with `SHA256SUMS.txt`) is uploaded to a draft GitHub Release. The release is published only after every draft file has been downloaded again and verified. A failed build or upload leaves no public, incomplete release: re-run the failed workflow to retry. A public release is never overwritten.

**Manual runs.** Starting the workflow by hand builds everything without publishing; outputs that would need credentials are labelled **unsigned**.

**Signing:**
- **Android:** releases require the keystore secrets below.
- **macOS:** with all six Apple secrets, the app is signed with Developer ID and notarized. With none, it is ad-hoc signed and shipped as `-unsigned.dmg`, and the release notes say so. A partial set fails the release rather than silently downgrading.
- **iOS and tvOS:** the builds are always unsigned and must be re-signed before installation.

| Secret | Used for |
|--------|----------|
| `APPLE_CODE_SIGN_IDENTITY` | macOS `.app` / SDL codesigning identity |
| `APPLE_DEVELOPER_CERTIFICATE_P12_BASE64` / `…_PASSWORD` | macOS signing certificate (base64 `.p12` + password) |
| `APPLE_NOTARIZATION_USERNAME` / `…_PASSWORD` | macOS notarization (notarytool) |
| `APPLE_DEVELOPMENT_TEAM` | macOS notarization team ID |
| `ANDROID_SIGNING_KEY` | base64 Android release keystore |
| `ANDROID_KEY_ALIAS` / `ANDROID_KEYSTORE_PASSWORD` / `ANDROID_KEY_PASSWORD` | Android keystore alias + passwords |

(`SECRETS.md` in the repo root documents in-game cheat codes, **not** these CI secrets.)

## Licensing packaged builds

Distributions must include both [LICENSE.md](LICENSE.md) and [THIRD-PARTY-LICENSES.md](THIRD-PARTY-LICENSES.md). The latter has the notices for the pinned SDL3 and Pomme sources, ANGLE (iOS), and the vendored support code and data. A system-provided SDL package stays subject to that package's own license terms.

## Tests

With a build configured (testing is on by default), `ctest --test-dir build --output-on-failure` runs these unit tests:
- the renderer's matrix math and refresh-rate pacing;
- the touch-control layout and input;
- Android asset extraction and both Android build wrappers;
- the release publisher;
- version metadata consistency.

`python3 Tests/StartupSmokeTests.py build/Nanosaur2 --touch` runs the real game. It needs a display (use `xvfb-run` on a headless machine). It boots the game, flies every level, and then drives the touch controls with scripted taps: pause, resume, and steering with the stick. `--compare OTHER_BUILD` also checks that a second build, such as one with `-DN2_USE_GLES3=ON`, draws every level like the first. Build both with the same compiler and build type.

The developer options behind these tests:
- `--level N` starts directly in a level.
- `--smoke-test-frames N` exits after N frames.
- `--smoke-screenshot PATH` saves the last frame as a BMP.
- `--smoke-touch-preview fixed|floating|menu` shows the touch overlay.
- `--smoke-touch-tap FRAME:X:Y[:HOLD]` or `FRAME:CONTROL[:HOLD]` injects a touchscreen tap. `CONTROL` is `pause`, `back`, `fire`, `jetpack`, `drop`, `next`, `camera` or `stick`.

Smoke runs use a fixed timestep, so one binary renders the same frames every time.
