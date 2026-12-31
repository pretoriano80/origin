#!/bin/bash
# The Android app's Java and manifest, compiled as the release compiles them (packaging/android: javac, the resources, R8
# with its rules), without the native libraries, the keys or a signature. Linux, a JDK 21 and an Android SDK with
# platforms;android-37.2 and build-tools;37.0.0 (ANDROID_HOME). The versions and checksums of SDL and Gradle are the
# release scripts' own.
#   tools/ci/android-java.sh [a folder to work in]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
W="${1:-$(mktemp -d)}"; mkdir -p "$W"
fetch() { # url sha256 file
  [ -f "$W/$3" ] || curl -fsSL --retry 5 --retry-all-errors --retry-delay 10 -o "$W/$3" "$1"
  echo "$2  $W/$3" | sha256sum -c - >/dev/null || { echo "checksum mismatch: $3"; exit 1; }
}
source "$ROOT/tools/native-versions.sh"
APK="$ROOT/tools/android/build-apk.sh"
GV="$(sed -n 's/^GV=\([0-9.]*\);.*/\1/p' "$APK")"; GSHA="$(sed -n 's/.*echo "\([0-9a-f]\{64\}\)  \$AB\/gradle.zip".*/\1/p' "$APK")"
[ -n "$GV" ] && [ -n "$GSHA" ] || { echo "no Gradle version in tools/android/build-apk.sh"; exit 1; }
fetch "https://github.com/libsdl-org/SDL/releases/download/release-$SDL_V/SDL2-$SDL_V.tar.gz" "$SDL_SHA256" sdl.tgz
fetch "https://services.gradle.org/distributions/gradle-$GV-bin.zip" "$GSHA" gradle.zip
[ -x "$W/gradle-$GV/bin/gradle" ] || unzip -qo "$W/gradle.zip" -d "$W"

# the project, staged as build-apk.sh stages it
G="$W/project"; rm -rf "$G"; mkdir -p "$G/app/build"
P="$ROOT/packaging/android"; cp "$P/settings.gradle" "$P/build.gradle" "$P/gradle.properties" "$G/"
cp "$P/app/build.gradle" "$P/app/proguard-rules.pro" "$G/app/"; cp -r "$P/app/src" "$G/app/"
tar -xf "$W/sdl.tgz" -C "$W" "SDL2-$SDL_V/android-project/app/src/main/java"
cp -r "$W/SDL2-$SDL_V/android-project/app/src/main/java" "$G/app/build/sdl-java"
# the pictures the manifest names, which the release draws from assets/: one pixel is enough here
R="$G/app/src/main/res"; mkdir -p "$R/mipmap-mdpi" "$R/drawable-xhdpi"
PX=iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==
for f in mipmap-mdpi/ic_launcher mipmap-mdpi/ic_launcher_foreground drawable-xhdpi/banner; do echo "$PX" | base64 -d > "$R/$f.png"; done
sed "s/\"version\": \"0.0.0\"/\"version\": \"$(cat "$ROOT/VERSION")\"/" "$ROOT/packaging/webos/appinfo.json" > "$W/appinfo.json"
echo "sdk.dir=$ANDROID_HOME" > "$G/local.properties"

cd "$G"
for i in 1 2 3; do # (Maven Central sometimes answers GitHub's runners with 429: what it gets wrong is told apart from ours)
  if SB_APPINFO="$W/appinfo.json" "$W/gradle-$GV/bin/gradle" --no-daemon -q ${GRADLE_TASKS:-minifyReleaseWithR8} 2>&1 | tee "$W/log"; then
    echo "ANDROID_JAVA_OK"; exit 0
  fi
  grep -qE "status code (429|5[0-9][0-9])|Could not (GET|resolve|download)" "$W/log" || exit 1
  sleep $((i * 30))
done
exit 1
