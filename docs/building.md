# Building

One codebase serves every platform, and each package carries only its own platform's code. `src/platform/<target>/target.h` says what a package has, and `tools/targets/<target>.sh` how it is compiled. Everything builds in Linux or WSL except the macOS, iOS and tvOS packages, which are made on a Mac (their shared code is in `src/platform/apple`); `tools/paths.sh` says where the toolchains, keys and build folders are.

```
tools/build.sh desktop                         # a development build for Linux, WSL or a Mac
tools/build.sh webos                           # the webOS app (needs the webOS toolchain)
packaging/webos/pack.sh                        # the webOS IPK

tools/android/build-deps.sh                    # Android: SDL2, Mbed TLS, curl for each ABI
tools/build-engine.sh android-arm64-v8a        # the P2P engine (also android-armeabi-v7a, android-x86)
tools/android/build-apk.sh                     # the release APKs: one per CPU type, and one with both
tools/android/build-apk.sh --dev               # a test build with x86 for the emulator

tools/windows/build-deps.sh                    # Windows: SDL2, curl with Schannel, ANGLE, libmpv, the Vulkan loader
tools/build-engine.sh windows                  # the P2P engine as libsbengine.dll
tools/build.sh windows                         # Origin.exe (mingw-w64)
packaging/windows/pack.sh                      # the Windows setup (NSIS) and portable zip
tools/macos/build-deps.sh                      # macOS, on a Mac: SDL2.framework, libmpv, OpenSSL for the engine
tools/build-engine.sh mac                      # the P2P engine as libsbengine.dylib
tools/build.sh macos                           # the Origin binary (Apple Silicon, macOS 11 or later)
packaging/macos/pack.sh                        # Origin.app in a DMG, signed ad hoc
MAC_ARCH=x86_64 packaging/macos/pack.sh        # the same for Intel Macs (its build-deps.sh and build-engine.sh with MAC_ARCH=x86_64 first)

tools/apple/build-deps.sh                        # iOS, on a Mac: SDL2 (with UIKit scenes), libmpv, OpenSSL, curl; device and simulator
tools/build.sh ios                             # the Origin binary (iOS 15 or later; IOS_SLICE=simulator for Xcode's simulator)
packaging/ios/pack.sh                          # the IPA to sideload (unsigned: AltStore, SideStore or Sideloadly sign it)
IOS_SLICE=simulator packaging/ios/pack.sh      # Origin.app for xcrun simctl install

tools/apple/build-deps.sh tvos                 # tvOS, on a Mac: the same libraries; libmpv is MPVKit's, linked into one dylib (about 400 MB fetched)
tools/build.sh tvos                            # the Origin binary (tvOS 15 or later; TVOS_SLICE=simulator for Xcode's simulator)
packaging/tvos/pack.sh                         # the IPA for an Apple TV (sign it with your own Apple ID)

tools/release.sh build X.Y.Z                   # every package from empty folders, into dist/X.Y.Z
tools/release.sh mac X.Y.Z                     # on a Mac, the same commit: the DMG, then copied into that dist/X.Y.Z
tools/release.sh ios X.Y.Z                     # on a Mac, the same commit: the iPhone and iPad IPA (tools/apple/build-deps.sh device first)
tools/release.sh tvos X.Y.Z                    # on a Mac, the same commit: the Apple TV IPA (tools/apple/build-deps.sh tvos first)
```

To publish from GitHub, open **Actions → Release → Run workflow** on `main`. Leave the version blank and select the bump (patch by default), then turn on **Make a release**. The workflow writes the new `VERSION` into the tagged source and generates notes from the previous published release. Approve the `release` environment after checking the build summary. For a dry run, leave **Make a release** off. **Try the signing** is a dry run whose Windows files get SignPath's test certificate; enter the version that is on `main` for it. Enter a version explicitly to use an already prepared `VERSION` and release notes from `main`.

Keys: the app's own service keys (Nuvio's server address and anon key, and the Trakt, TMDB and TV-login ones) are not in the repo. `tools/build.sh` reads them from the private file `$KEYS` (`origin-build/keys.env` in the folder beside this checkout by default, or in `~/origin-build` if you already have that one; see `tools/paths.sh`), plain `NAME=value` lines, and `tools/sbkeys.py` turns them into `build/<target>/sbkeys.h`:

```
NUVIO_SUPABASE_URL=...
NUVIO_SUPABASE_FALLBACK_URL=...
NUVIO_SUPABASE_ANON_KEY=...
DEVICE_LOGIN_WEB_BASE_URL=https://nuvio.tv/tv-login
TRAKT_CLIENT_ID=...
WETRAKR_CLIENT_ID=...
TMDB_API_KEY=...
```

All of them are optional: a service without its key is left out, or asks for your own key in Settings.

`DEVICE_LOGIN_WEB_BASE_URL` is the page that approves a sign-in with a code. Its ending picks which of Nuvio's two sign-ins is used: `/tv-login` or `/link`. Left out, it is `https://nuvio.tv/link` for Nuvio's own service, and `/tv-login` at `NUVIO_SUPABASE_URL` for a self-hosted server. [Nuvio sign-in with a code](nuvio-tv-login.md) has the details and what to check when it fails.

With `TMDB_API_KEY` in the file, the TMDB key rows are not shown in Settings. The keys in a package are only scrambled, not encrypted: whoever has the file can read them.

The Discord status (Settings > Playback on a Mac or a PC) is shown as Origin's own Discord application, whose id (public, not a key) is in `src/core/discord.c`. A build for another application sets `DISCORD_CLIENT_ID=...` in the same file or `SB_DISCORD_CLIENT_ID` in the environment (digits only); `0` leaves the switch out.

Without that file, or with placeholder values (an address ending in `.invalid`, an anon key under 20 characters), the build works but cannot sign in to Nuvio: the sign-in screens say so, nothing is sent to Nuvio, `[nuvio] this build has no Nuvio keys` is logged at start, and `tools/build.sh` ends with a warning. The real values are held only by the maintainers, in their private keys file; they never go in the repo, an issue or a pull request. The official release has them.

C tests: `SB_ASAN=1 bash tests/run-all.sh` builds and runs every test that needs only a compiler, SDL2's headers, libcurl and zlib, with AddressSanitizer and UBSan, and lists the ones that fail (the same command runs in `.github/workflows/tests.yml` on every pull request); one test alone is `bash tests/<dir>/run.sh`, `SB_ASAN=1` for the sanitizers. `tests/best/run.sh` (needs the web app's sources), `tests/dts` (a video) and `tests/nuvio/app_test.sh` (the whole app on xvfb) are run by hand. On a Mac, AddressSanitizer aborts in Homebrew SDL2's loader, so run `SKIP="nuvio subs" SB_ASAN=1 bash tests/run-all.sh` there.

For Android, the release build runs Gradle on JDK 21 and compiles Java 17 source and bytecode. Set `ANDROID_HOME` to your SDK directory and install the pinned packages with `sdkmanager "platforms;android-37.2" "build-tools;37.0.0" "ndk;30.0.16248370"`. Build the engine for both ARM ABIs before packaging a release.

Android tests on the emulator: `python tools/android/test/run.py --build` (after `tools/android/test/media.sh`). The script's header says what it needs.

Code style: the C code follows `.clang-format` at the repo root, with clang-format 19.1.7 (`pip install clang-format==19.1.7`). Run `tools/format.sh` before you commit; `tools/format.sh --check` lists the files that still need it. `third_party/` keeps its upstream style.

Samsung: see [the Samsung guide](tizen.md#build).

## The webOS app from an empty machine

Linux on x86-64 or arm64 (a VPS will do). It needs a C compiler, Git, curl, Python 3, `ar`, `xz`, Ninja and CMake 3.24 or later, which is newer than Ubuntu 22.04's.

```
tools/ci/setup.sh zig webos-sdk official       # the compiler, the SDK and the official IPK's libraries, into origin-build
ENGINE_OUT="$PWD/../origin-build/libsbengine.so" tools/build-engine.sh webos   # once: the P2P engine, kept beside them
packaging/webos/pack.sh --clean                # the IPK, in dist/
```

The IPK takes the engine from `ENGINE`, then from `build/webos`, then from `origin-build`. With none of them it packs the official 1.0.0 one and says so.

## Seek previews

Android, webOS, Windows, macOS, iOS and tvOS packaging builds the separate libseekpreview library with the target compiler.
The sound converter and seek decoder share FFmpeg 7.1.1 and its verified archive in
`$ORIGIN_BUILD/src`. A failed download or checksum tries the MacPorts mirror, which can be
overridden with `FFMPEG_MIRROR` (the directory containing the archive). Builds use separate
target and library directories under `$ORIGIN_BUILD/ffmpeg` or `FFMPEG_WORK`.
The preview build enables the Matroska and MOV/MP4 demuxers and H.264 and HEVC decoders. It is built for speed, not
size (`--enable-small` made a picture take up to three times as long).
The webOS build uses Cortex-A9 with the softfp ABI and an explicit NEON directive for the
assembler. On x86 and for Windows, install NASM or YASM for the external assembly routines (without one the decoders are
slower).
The app supplies the input through its own HTTP range reader.

A film stays open between previews: its container and index are read once (`sp_open_v2`, ahead of the first seek when
the setting is on), and each picture then reads its own key frame. The index of a two-hour MP4 film is 4 to 8 MB and
takes 18 to 30 MB of memory; at most 16 MB of it are read, and reading stops when less than 50 MB would be left. The app
asks the library how much memory a picture of the film takes (`sp_need_v2`) and shows none when that would leave the
device less than 50 MB. Measured on a Mac, the most one picture took:

| Film | Memory |
| --- | --- |
| HEVC 10-bit, 3840x2160 | 68 MB |
| HEVC 10-bit, 3840x1608 | 46 MB |
| H.264, 3840x2160 | 25 MB |
| HEVC, 1920x1080 | 19 MB |
| H.264, 1920x1080 | 10 MB |

For a desktop development build, run the following after building the app. Use `.so` on Linux.
The integration test needs SDL2 headers and an ffmpeg command with libx264 and libx265.

```sh
bash tools/build-seek-preview.sh desktop build/desktop
SB_ASAN=1 bash tests/seekpreview/run.sh build/desktop/libseekpreview.dylib
```

On hardware, try a remote seek with Instant seeking off, a pointer hover and a touch drag. Check low memory,
an origin ignoring ranges, switching episodes during a request and disabling previews before the next seek.
The numeric target and playback should work even if no thumbnail arrives. A remote's seek comes 1.2 s after the last press;
with previews on it waits up to 2.5 s more for a picture that is being made (`preview_holds`), and OK seeks at once. On a TV
with four Cortex-A55 cores a picture took 0.3 to 1 s for 1080p H.264 and HEVC, and 1.4 to 2.1 s for 4K 10-bit HEVC.
