Third-party code in this app and its licences:
- libsbengine.so: the torrent engine github.com/NuvioMedia/nuvio-engine (GPL-3.0, torrent-engine-GPL-3.0.txt), patched (tools/engine/engine.patch in the source),
- Collections (src/core/collections.c, sb_source_def in src/core/stremio.c): logic ported from github.com/NuvioMedia/NuvioTVSmart (GPL-3.0).
  on libtorrent 2.0.12 (BSD, libtorrent-BSD.txt) and Boost 1.86 (Boost Software License 1.0, boost-BSL-1.0.txt).
- libseekpreview.so (Android and webOS), libseekpreview.dylib (macOS, iOS and tvOS): FFmpeg 7.1.1 (LGPL 2.1 or later, ffmpeg-LGPL-2.1.txt).
  See seek-preview-SOURCE.txt for source, configuration and rebuilding.
- libsbdts.so: the sound converter (tools/dts/sbdts.c) on FFmpeg 7.1.1 (LGPL 2.1 or later, ffmpeg-LGPL-2.1.txt), unmodified, built
  as described in ffmpeg-SOURCE.txt (tools/build-ffmpeg.sh); a shared library of its own, so it can be rebuilt and replaced.
- SHA-256 and AES (third_party/crypto): Brad Conte's crypto-algorithms, public domain (crypto-algorithms-public-domain.txt).
- P-256 key exchange (third_party/crypto/uecc): micro-ecc by Kenneth MacKay, BSD-2-Clause (micro-ecc-BSD-2-Clause.txt).
- FreeType, HarfBuzz, FriBidi, libass (ISC, 0.17.5), cJSON, stb, qrcodegen, libwebp, SDL2: their licences ship with their sources in third_party/.
- Language catalog display names include Unicode CLDR 48.0.0 data (Unicode License v3, cldr-Unicode-3.0.txt).
The Android build adds (tools/android/build-deps.sh fetches and pins them; they are not in third_party/):
- SDL 2.32.10 (zlib, sdl2-zlib.txt): libSDL2.so and its Java activity.
- curl 8.24.0 (curl licence, MIT-style, curl-MIT-like.txt): libcurl.so.
- Mbed TLS 3.6.8 (Apache-2.0, mbedtls-Apache-2.0.txt): inside libcurl.so.
- AndroidX Media3 1.5.0 / ExoPlayer and AndroidX Annotation (Apache-2.0, the same text as mbedtls-Apache-2.0.txt): the video player.
- libffmpegJNI.so (Android): Media3's FFmpeg audio decoder (decoder_ffmpeg, Apache-2.0) on FFmpeg 6.0 with the flac, alac,
  pcm_mulaw, pcm_alaw, mp3, aac, ac3, eac3, dca, mlp and truehd decoders, unmodified, as built by
  github.com/jellyfin/jellyfin-androidx-media (tag v1.5.0+1; Maven org.jellyfin.media3:media3-ffmpeg-decoder 1.5.0+1);
  GPL-3.0 as built (the text in torrent-engine-GPL-3.0.txt). Sources: that repository at that tag.
The Windows build adds (tools/windows/build-deps.sh fetches and pins them; they are not in third_party/):
- SDL 2.32.10 (sdl2-zlib.txt), curl 8.24.0 (curl-MIT-like.txt), Mbed TLS 3.6.8 (mbedtls-Apache-2.0.txt) and zlib 1.4
  (zlib licence, zlib-zlib.txt): linked into Origin.exe.
- The mingw-w64 runtime and winpthreads, linked into Origin.exe and libsbengine.dll (ZPL-2.1 and others, each file
  named in mingw-w64-runtime-copyright.txt).
- ANGLE (libEGL.dll, libGLESv2.dll), unmodified, as shipped in Electron 43.8.3: BSD-3-Clause, with the licences of
  the Chromium code inside it in LICENSES.chromium.html.gz (gzip; any browser opens the unpacked file).
- libmpv-2.dll: mpv and FFmpeg, unmodified, as built by github.com/shinchiro/mpv-winbuild-cmake (release 20261110, mpv
  git a61f6c3abd); GPL-3.0 as built (the text in torrent-engine-GPL-3.0.txt). Sources: mpv-SOURCE.txt.
- libsbengine.dll: the torrent engine above, built for Windows with tools/engine/windows.patch as well.
- libseekpreview.dll: FFmpeg 7.1.1, unmodified, LGPL-2.1 or later (seek-preview-SOURCE.txt, ffmpeg-LGPL-2.1.txt), with the
  mingw-w64 runtime above linked in.
- fallback/vulkan-1.dll: the Khronos Vulkan loader 1.4.304 (github.com/KhronosGroup/Vulkan-Loader), unmodified,
  Apache-2.0 (the same text as mbedtls-Apache-2.0.txt). Loaded only on a PC without a Vulkan loader of its own.
The Samsung Tizen build adds:
- The native backend and .NET host picker from github.com/stremio-origin/tizen at fdd1e6a30dfc42f19c845fe9ae1d9b09beda2311,
  GPL-3.0, with changes for Origin. The legacy host (packaging/tizen/Program.cs) is adapted from Nuvio Legacy,
  github.com/iqui27/nuvio-native-legacy, copyright its authors, GPL-3.0, modified.
- SDL 2.30.12 (sdl2-zlib.txt) and zlib 1.3.1 (zlib-zlib.txt), built by tools/build-tizen-deps.sh and linked into
  libstremioorigin.so. The torrent engine above is built for ARMv7 soft-float and shipped as libsbengine.so.
The macOS build adds (tools/macos/build-deps.sh fetches and pins them; they are not in third_party/):
- SDL 2.32.10 (sdl2-zlib.txt): SDL2.framework, unmodified, as SDL releases it.
- libmpv.dylib with FFmpeg and the libraries it loads: mpv 0.36.0, unmodified, as built by
  github.com/media-kit/libmpv-darwin-build (release v0.7.3, "video-full"); LGPL-2.1 or later as built
  (ffmpeg-LGPL-2.1.txt). Sources: mpv-macos-SOURCE.txt.
- libsbengine.dylib: the torrent engine above, built for macOS, with OpenSSL 3 (Apache-2.0, the same text as
  mbedtls-Apache-2.0.txt) linked in.
The iOS and tvOS builds add (tools/apple/build-deps.sh fetches and pins them; they are not in third_party/):
- SDL 2.32.10 (sdl2-zlib.txt), modified by tools/apple/sdl-uiscene.patch (the UIScene life cycle iOS 26 asks for), linked
  into the app.
- OpenSSL 3.5.10 (Apache-2.0, the same text as mbedtls-Apache-2.0.txt) and curl 8.24.0 (curl-MIT-like.txt), linked into
  the app.
- On iOS, libmpv.dylib with FFmpeg and the libraries it loads: mpv 0.36.0, unmodified, as built by
  github.com/media-kit/libmpv-darwin-build (release v0.7.3, "video-full"); LGPL-2.1 or later as built
  (ffmpeg-LGPL-2.1.txt). Sources: mpv-ios-SOURCE.txt.
- On tvOS, libmpv.dylib: mpv 0.41.0 and FFmpeg n9.0.2, with libass, libplacebo, MoltenVK and the others they need, linked
  into one library by tools/apple/build-deps.sh from the unmodified static libraries of github.com/mpvkit/MPVKit (release
  1.1.0-n9.0.2, the LGPL build); LGPL 2.1 or later for mpv, LGPL 3 or later for FFmpeg (ffmpeg-LGPL-2.1.txt,
  LGPL-3.0.txt). Sources: mpv-tvos-SOURCE.txt.
The app itself is GPL-3.0.
