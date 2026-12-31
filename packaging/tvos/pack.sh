#!/bin/bash
# packaging/tvos/pack.sh [--clean]: Origin for tvOS (Apple TV, tvOS 15 or later), compiled, then in OUT (default dist/):
#   TVOS_SLICE=device (default)  <appid>_<version>_tvos.ipa (+ .sha256): to sign with the user's own Apple ID and
#                                install (Xcode's Devices window, or a sideloading tool that does tvOS). Signed ad hoc
#                                here, only so that the app is whole: signing again replaces it.
#   TVOS_SLICE=simulator         Origin.app for Xcode's Apple TV simulator: xcrun simctl install booted dist/Origin.app
# Run on a Mac. Needs tools/apple/build-deps.sh tvos (or tvsimulator). The player is libmpv (MPVKit's, in
# Frameworks/libmpv.dylib, loaded at run time); there is no P2P engine. No icon either: tvOS wants a layered image set
# compiled by Xcode, which a plain script does not make; the app shows as a blank tile. There is no App Store build (the
# GPL and the store's terms do not go together, and signing needs a paid Apple developer account the project does not have).
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/../../tools/paths.sh"
[ "$(uname -s)" = Darwin ] || { echo "the iOS package is made on a Mac"; exit 1; }
export TVOS_SLICE="${TVOS_SLICE:-device}"
bash "$ROOT/tools/build.sh" tvos "$@"
V="$(tr -d '[:space:]' < "$ROOT/VERSION")"; B="$BUILD_ROOT/tvos-$TVOS_SLICE"; P="$BUILD_ROOT/tvos-pkg-$TVOS_SLICE"; A="$P/Payload/Origin.app"
OUT="${OUT:-$ROOT/dist}"; IBS="$IB/tvos"; [ "$TVOS_SLICE" = simulator ] && IBS="$IB/tvsimulator"
rm -rf "$P"; mkdir -p "$A/Frameworks" "$OUT"

# the binary, and the library it loads (libmpv with FFmpeg and the rest linked in); SDL, curl and OpenSSL are inside the binary
cp "$B/Origin" "$A/Origin"
strip -x "$A/Origin"
cp "$IBS"/Frameworks/*.dylib "$A/Frameworks/"
SEEK=tvos; [ "$TVOS_SLICE" = simulator ] && SEEK=tvsimulator
bash "$ROOT/tools/build-seek-preview.sh" "$SEEK" "$A/Frameworks"   # the pictures over the seek bar (core/seekpreview.c)

# what the app reads: assets, its version (update.c: appinfo.json beside the assets), the licences
python3 "$ROOT/tools/i18n-check.py" --stage-assets "$A/assets"
printf '{\n  "id": "%s",\n  "version": "%s",\n  "title": "Origin"\n}\n' "$APPID" "$V" > "$A/appinfo.json"
L="$A/licenses"; cp -R "$ROOT/third_party/licenses" "$L"
rm -rf "$L/dovi" "$L/mingw-w64-runtime-copyright.txt" "$L/mpv-SOURCE.txt" "$L/mpv-macos-SOURCE.txt" "$L/mpv-ios-SOURCE.txt"; cp "$ROOT/LICENSE" "$L/Origin-GPL-3.0.txt"

PLATFORM=AppleTVOS; [ "$TVOS_SLICE" = simulator ] && PLATFORM=AppleTVSimulator
sed -e "s/@VERSION@/$V/g" -e "s/@APPID@/$APPID/g" -e "s/@PLATFORM@/$PLATFORM/g" "$ROOT/packaging/tvos/Info.plist" > "$A/Info.plist"
printf 'APPL????' > "$A/PkgInfo"

# the icon: Assets.car, and the Info.plist keys that name it
IC="$P/icon"; mkdir -p "$IC"
xcrun actool "$ROOT/packaging/tvos/Assets.xcassets" --platform "$(echo "$PLATFORM" | tr 'A-Z' 'a-z')" --target-device tv \
  --minimum-deployment-target 15.0 --app-icon 'App Icon & Top Shelf Image' --output-format human-readable-text \
  --errors --warnings --output-partial-info-plist "$IC/icon.plist" --compile "$A" >/dev/null
[ -f "$A/Assets.car" ] || { echo "STOPPED: actool made no Assets.car"; exit 1; }
/usr/libexec/PlistBuddy -c "Merge $IC/icon.plist" "$A/Info.plist"

# signed ad hoc, the library first
for f in "$A"/Frameworks/*.dylib; do codesign --force --sign - --timestamp=none "$f"; done
codesign --force --sign - --timestamp=none "$A"
codesign --verify --strict --deep "$A"

# nothing outside the app or the system may be named in a library's links
for f in "$A/Origin" "$A"/Frameworks/*.dylib; do
  if otool -L "$f" | tail -n +2 | awk '{print $1}' | grep -vE '^(/usr/lib/|/System/Library/|@rpath/|@loader_path/|@executable_path/)'; then
    echo "STOPPED: $(basename "$f") links a library outside the app"; exit 1
  fi
done

if [ "$TVOS_SLICE" = simulator ]; then
  rm -rf "$OUT/Origin.app"; cp -R "$A" "$OUT/Origin.app"
  echo "  $OUT/Origin.app: xcrun simctl install booted $OUT/Origin.app"
else
  IPA="$OUT/${APPID}_${V}_tvos.ipa"; rm -f "$IPA"
  (cd "$P" && zip -qry "$IPA" Payload)
  (cd "$OUT" && shasum -a 256 "$(basename "$IPA")" > "$(basename "$IPA").sha256")
  ls -l "$IPA" | awk '{printf "  %-62s %6.1f MB\n", $NF, $5/1048576}'
fi
