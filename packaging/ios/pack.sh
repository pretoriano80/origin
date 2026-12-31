#!/bin/bash
# packaging/ios/pack.sh [--clean]: Origin for iOS (iPhone and iPad, iOS 15 or later), compiled, then in OUT (default dist/):
#   IOS_SLICE=device (default)  <appid>_<version>_ios.ipa (+ .sha256): the file the user sideloads with AltStore,
#                               SideStore or Sideloadly, which sign it with the user's own Apple ID; the app's updater
#                               looks for it (SB_PKG_KIND). Signed ad hoc here, only so that the app is whole: the
#                               sideloading tool replaces the signature.
#   IOS_SLICE=simulator         Origin.app for Xcode's simulator: xcrun simctl install booted dist/Origin.app
# Run on a Mac. Needs tools/apple/build-deps.sh <slice>. No P2P engine yet: this package hides torrents, plays every other
# stream. There is no App Store build, nor a TestFlight one (this project's licence, the GPL, and the store's terms do
# not go together, and signing needs a paid Apple developer account the project does not have).
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/../../tools/paths.sh"
[ "$(uname -s)" = Darwin ] || { echo "the iOS package is made on a Mac"; exit 1; }
export IOS_SLICE="${IOS_SLICE:-device}"
bash "$ROOT/tools/build.sh" ios "$@"
V="$(tr -d '[:space:]' < "$ROOT/VERSION")"; B="$BUILD_ROOT/ios-$IOS_SLICE"; P="$BUILD_ROOT/ios-pkg-$IOS_SLICE"; A="$P/Payload/Origin.app"
OUT="${OUT:-$ROOT/dist}"; IBS="$IB/$IOS_SLICE"
rm -rf "$P"; mkdir -p "$A/Frameworks" "$OUT"

# the binary, and the libraries it loads (libmpv and its own); SDL, curl and OpenSSL are inside the binary
cp "$B/Origin" "$A/Origin"
strip -x "$A/Origin"
cp "$IBS"/Frameworks/*.dylib "$A/Frameworks/"
SEEK=ios; [ "$IOS_SLICE" = simulator ] && SEEK=iossimulator
bash "$ROOT/tools/build-seek-preview.sh" "$SEEK" "$A/Frameworks"   # the pictures over the seek bar (core/seekpreview.c)

# what the app reads: assets, its version (update.c: appinfo.json beside the assets), the licences
python3 "$ROOT/tools/i18n-check.py" --stage-assets "$A/assets"
printf '{\n  "id": "%s",\n  "version": "%s",\n  "title": "Origin"\n}\n' "$APPID" "$V" > "$A/appinfo.json"
L="$A/licenses"; cp -R "$ROOT/third_party/licenses" "$L"
rm -rf "$L/dovi" "$L/mingw-w64-runtime-copyright.txt" "$L/mpv-SOURCE.txt" "$L/mpv-macos-SOURCE.txt" "$L/mpv-tvos-SOURCE.txt"; cp "$ROOT/LICENSE" "$L/Origin-GPL-3.0.txt"

# the icons, from the 256-pixel PNG every package uses (iPhone 60 pt at 2x and 3x, iPad 76 and 83.5 pt at 2x)
for spec in "AppIcon60x60@2x:120" "AppIcon60x60@3x:180" "AppIcon76x76@2x:152" "AppIcon83.5x83.5@2x:167"; do
  sips -z "${spec#*:}" "${spec#*:}" "$ROOT/assets/icon.png" --out "$A/${spec%%:*}.png" >/dev/null
done

PLATFORM=iPhoneOS; [ "$IOS_SLICE" = simulator ] && PLATFORM=iPhoneSimulator

# the launch screen's colour: Info.plist's UILaunchScreen can only name a colour that is in an asset catalog (without
# one iOS shows white until the app's first frame), so the one colour, the page's own, is compiled into Assets.car
xcrun actool "$ROOT/packaging/ios/Assets.xcassets" --compile "$A" --platform "$(echo "$PLATFORM" | tr A-Z a-z)" \
  --minimum-deployment-target 15.0 --target-device iphone --target-device ipad --output-format human-readable-text >/dev/null
[ -s "$A/Assets.car" ] || { echo "STOPPED: actool made no Assets.car"; exit 1; }
sed -e "s/@VERSION@/$V/g" -e "s/@APPID@/$APPID/g" -e "s/@PLATFORM@/$PLATFORM/g" "$ROOT/packaging/ios/Info.plist" > "$A/Info.plist"
printf 'APPL????' > "$A/PkgInfo"

# signed ad hoc, the libraries first
for f in "$A"/Frameworks/*.dylib; do codesign --force --sign - --timestamp=none "$f"; done
codesign --force --sign - --timestamp=none "$A"
codesign --verify --strict --deep "$A"

# nothing outside the app or the system may be named in a library's links
for f in "$A/Origin" "$A"/Frameworks/*.dylib; do
  if otool -L "$f" | tail -n +2 | awk '{print $1}' | grep -vE '^(/usr/lib/|/System/Library/|@rpath/|@loader_path/|@executable_path/)'; then
    echo "STOPPED: $(basename "$f") links a library outside the app"; exit 1
  fi
done

if [ "$IOS_SLICE" = simulator ]; then
  rm -rf "$OUT/Origin.app"; cp -R "$A" "$OUT/Origin.app"
  echo "  $OUT/Origin.app: xcrun simctl install booted $OUT/Origin.app"
else
  IPA="$OUT/${APPID}_${V}_ios.ipa"; rm -f "$IPA"
  (cd "$P" && zip -qry "$IPA" Payload)
  (cd "$OUT" && shasum -a 256 "$(basename "$IPA")" > "$(basename "$IPA").sha256")
  ls -l "$IPA" | awk '{printf "  %-62s %6.1f MB\n", $NF, $5/1048576}'
fi
