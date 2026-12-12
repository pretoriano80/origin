#!/bin/bash
# A release in two halves:
#   tools/release.sh build X.Y.Z               Linux or WSL: every package from empty folders, into dist/X.Y.Z/
#   tools/release.sh build X.Y.Z --only P      one platform's packages (webos, android, windows or tizen), the others'
#                                              files left as they are, and MANIFEST.P.sha256 (the commit, every file's
#                                              sha256): what the release workflow builds on each runner
#   tools/release.sh mac X.Y.Z                 on a Mac, from the same commit: the macOS DMG into dist/X.Y.Z/ (copy
#                                              it, its .sha256 and COMMIT.macos to the publishing machine's dist/X.Y.Z/;
#                                              build leaves them there)
#   tools/release.sh verify X.Y.Z              the release workflow's check before its draft: dist/X.Y.Z holds each
#                                              platform's MANIFEST.<platform>.sha256 (the Mac's too, unless NO_MAC=1), each
#                                              from this commit (or VERIFY_COMMIT), naming exactly that platform's files,
#                                              every file matching it and its .sha256
#   tools/release.sh list X.Y.Z                the release's file names, one a line (the Mac's unless NO_MAC=1)
#   tools/release.sh publish X.Y.Z NOTES.md    where git and gh are signed in: the checks, main pushed, one GitHub release
#                                              with every package as its own file
# Each platform's updater picks its own file from the release (src/platform/<target>/target.h, SB_PKG_KIND).
# GH_AS=<account>: gh switches to that account for the push and the release, and back to the one it was on afterwards.
# NO_MAC=1: publish without the macOS DMG (as 3.0.10 on); Macs keep the last release that had one.
# ANDROID_CERT_SHA256=<sha>: build checks the APKs against this certificate instead of the release one. Only for the
# release workflow's dry runs, which sign with a throwaway key: such APKs never install over a released one.
# Publish only when the maintainer says so.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/paths.sh"
CMD="${1:-}"; V="${2:-}"
SLUG="${REPO_SLUG:-betterstremio/origin}"
AUTHOR="${RELEASE_AUTHOR:-Better Stremio <better-stremio@users.noreply.github.com>}"
D="$ROOT/dist/$V"
die() { echo "STOPPED: $*"; exit 1; }
unset SB_DEV_LAUNCH   # a release never takes launch-parameter switches (tools/build.sh), even from a shell that set it for a test
[[ "$V" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || die "usage: tools/release.sh build|mac|verify|list|publish X.Y.Z [NOTES.md]"
g() {   # git for this checkout, also from WSL when the worktree's link is a Windows path
  if git -C "$ROOT" rev-parse >/dev/null 2>&1; then git -C "$ROOT" "$@"
  else git --git-dir="$(sed -n 's/^gitdir: //p' "$ROOT/.git" | sed -E 's#^([A-Za-z]):#/mnt/\L\1#')" --work-tree="$ROOT" "$@"; fi
}
FILES=("${APPID}_${V}_arm.ipk" "${APPID}_${V}_arm.ipk.sha256" "${APPID}_${V}_android-arm64.apk" "${APPID}_${V}_android-armv7.apk" "${APPID}_${V}_android.apk"
       "${APPID}_${V}_windows_setup.exe" "${APPID}_${V}_windows_setup.exe.sha256" "${APPID}_${V}_windows_portable.zip")
# phones (from 2.1.7, beta): the same APK as _android.apk under a name that says what it is for. The TV names stay as
# they are: installed apps find their update by them (src/core/update.c takes only <appid>_<x.y.z><SB_PKG_KIND>)
FILES+=("${APPID}_${V}_android-phone-beta.apk")
# Samsung TVs (from 3.0.0, preview): installed by hand with Apps2Samsung; the app only says a newer one is out
FILES+=("${APPID}_${V}_tizen-beta.tpk" "${APPID}_${V}_tizen-beta.tpk.sha256")
# Macs (from 3.0.2, beta): made on a Mac (mac below), so build does not make or check them; publish needs them
MAC_FILES=("${APPID}_${V}_macos-arm64.dmg" "${APPID}_${V}_macos-arm64.dmg.sha256")
# the same files, per platform (build --only)
WEBOS_FILES=("${FILES[@]:0:2}"); ANDROID_FILES=("${FILES[@]:2:3}" "${FILES[8]}"); WINDOWS_FILES=("${FILES[@]:5:3}"); TIZEN_FILES=("${FILES[@]:9:2}")

case "$CMD" in
build)
  ONLY=""; if [ "${3:-}" = --only ]; then ONLY="${4:-}"; fi
  case "$ONLY" in ""|webos|android|windows|tizen) ;; *) die "build X.Y.Z --only webos|android|windows|tizen";; esac
  want() { [ -z "$ONLY" ] || [ "$ONLY" = "$1" ]; }
  [ -z "$(g status --porcelain)" ] || die "uncommitted changes"
  [ "$(cat "$ROOT/VERSION")" = "$V" ] || die "VERSION says $(cat "$ROOT/VERSION"): commit the new version first"
  grep -q '^NUVIO_SUPABASE_URL=.' "$KEYS" && grep -q '^NUVIO_SUPABASE_ANON_KEY=.' "$KEYS" || die "no Nuvio settings in $KEYS: the packages would have no Nuvio sign-in"
  ! want android || [ -f "$ORIGIN_BUILD/keys/android-release.jks" ] || die "no Android release key: a new one would break every update"
  if want webos; then
    [ -d "$ORIGIN_BUILD/official/data" ] || die "no $ORIGIN_BUILD/official: the IPK takes its P2P and DTS libraries from it (tools/ci/setup.sh official)"
    dts="$(find "$ORIGIN_BUILD/official/data" -name libsbdts.so | head -1)"
    [ "$(sha256sum "$dts" | cut -c1-64)" = "$(cut -c1-64 "$ROOT/packaging/webos/libsbdts.sha256")" ] || die "$dts is not the DTS converter in packaging/webos/libsbdts.sha256"
    WENG="${ENGINE:-$ROOT/build/webos/libsbengine.so}"
    [ -f "$WENG" ] || die "no webOS P2P engine at $WENG: tools/build-engine.sh webos (or ENGINE=)"
  fi
  grep -q "\"version\": \"$V\"" "$ROOT/assets/whatsnew.json" || echo "note: assets/whatsnew.json is not $V, so no What's new card shows for this version"
  mkdir -p "$D"
  if [ -z "$ONLY" ]; then find "$D" -mindepth 1 ! -name "${MAC_FILES[0]}*" ! -name COMMIT.macos -exec rm -rf {} +   # (the Mac's files stay)
  else rm -f "$D/COMMIT" "$D/MANIFEST.$ONLY.sha256"; fi
  if want webos; then
    rm -f "$D"/*_arm.ipk*
    keep="$(mktemp)"; cp "$WENG" "$keep"   # (--clean empties the webOS build folder, which holds the engine when it is $ROOT/build)
    RELEASE=1 ENGINE="$keep" OUT="$D" bash "$ROOT/packaging/webos/pack.sh" --clean; rm -f "$keep"
  fi
  if want android; then
    rm -f "$D"/*.apk
    bash "$ROOT/tools/android/build-apk.sh" --clean
    for k in android-arm64 android-armv7 android; do cp "$BUILD_ROOT/android/apk/${APPID}_${V}_$k.apk" "$D/"; done
    cp "$D/${APPID}_${V}_android.apk" "$D/${APPID}_${V}_android-phone-beta.apk"
    cert="${ANDROID_CERT_SHA256:-$(tr -d '[:space:]' < "$ROOT/packaging/android/release-cert.sha256")}"
    for f in "$D"/*.apk; do
      got="$("${ANDROID_HOME:-$HOME/android-sdk}/build-tools/35.0.0/apksigner" verify --print-certs "$f" | grep -m1 'SHA-256' | sed 's/.*: //')"
      [ "$got" = "$cert" ] || die "$(basename "$f") is signed with another certificate: updates would not install over it"
    done
    for f in "$D"/*.apk; do   # the P2P engine of every CPU type the APK carries (the APK build only warns without it)
      case "$f" in *-arm64.apk) abis=arm64-v8a;; *-armv7.apk) abis=armeabi-v7a;; *) abis="arm64-v8a armeabi-v7a";; esac
      for a in $abis; do unzip -l "$f" "lib/$a/libsbengine.so" >/dev/null || die "$(basename "$f") has no lib/$a/libsbengine.so: tools/build-engine.sh android-$a"; done
    done
  fi
  if want windows; then rm -f "$D"/*_windows_*; OUT="$D" bash "$ROOT/packaging/windows/pack.sh" --clean; fi   # (setup, its .sha256, the portable zip)
  if want tizen; then rm -f "$D"/*.tpk*; OUT="$D" bash "$ROOT/packaging/tizen/pack.sh" --clean; fi   # (the TPK and its .sha256; needs the .NET 8 SDK, docs/tizen.md)
  case "$ONLY" in "") LIST=("${FILES[@]}");; webos) LIST=("${WEBOS_FILES[@]}");; android) LIST=("${ANDROID_FILES[@]}");;
    windows) LIST=("${WINDOWS_FILES[@]}");; tizen) LIST=("${TIZEN_FILES[@]}");; esac
  for f in "${LIST[@]}"; do [ -f "$D/$f" ] || die "missing $f"; done
  for f in "${LIST[@]}"; do case "$f" in *.sha256) [ "$(sha256sum "$D/${f%.sha256}" | cut -c1-64)" = "$(cut -c1-64 "$D/$f")" ] || die "${f%.sha256} does not match its .sha256";; esac; done
  if [ -n "$ONLY" ]; then   # (one platform: what the release workflow takes from each runner)
    { echo "# commit $(g rev-parse HEAD)"; (cd "$D" && sha256sum "${LIST[@]}"); } > "$D/MANIFEST.$ONLY.sha256"
    cat "$D/MANIFEST.$ONLY.sha256"; echo "built $ONLY $V"; exit 0
  fi
  g rev-parse HEAD > "$D/COMMIT"
  ls -l "$D" | awk 'NR>1 {printf "  %-48s %6.1f MB\n", $NF, $5/1048576}'
  echo "built $V from $(cut -c1-7 "$D/COMMIT"): check them, add the Mac's (tools/release.sh mac $V), then tools/release.sh publish $V NOTES.md"
  ;;
mac)
  [ "$(uname -s)" = Darwin ] || die "the macOS package is made on a Mac"
  [ -z "$(g status --porcelain)" ] || die "uncommitted changes"
  [ "$(cat "$ROOT/VERSION")" = "$V" ] || die "VERSION says $(cat "$ROOT/VERSION"): commit the new version first"
  grep -q '^NUVIO_SUPABASE_URL=.' "$KEYS" && grep -q '^NUVIO_SUPABASE_ANON_KEY=.' "$KEYS" || die "no Nuvio settings in $KEYS: the package would have no Nuvio sign-in"
  [ -f "$ROOT/build/mac/libsbengine.dylib" ] || die "no P2P engine: tools/build-engine.sh mac"
  mkdir -p "$D"; rm -f "$D/${MAC_FILES[0]}" "$D/${MAC_FILES[1]}" "$D/COMMIT.macos"
  OUT="$D" bash "$ROOT/packaging/macos/pack.sh" --clean
  for f in "${MAC_FILES[@]}"; do [ -f "$D/$f" ] || die "missing $f"; done
  g rev-parse HEAD > "$D/COMMIT.macos"
  { echo "# commit $(g rev-parse HEAD)"; (cd "$D" && shasum -a 256 "${MAC_FILES[@]}"); } > "$D/MANIFEST.macos.sha256"
  echo "built the Mac's $V from $(cut -c1-7 "$D/COMMIT.macos"): copy ${MAC_FILES[0]}, its .sha256 and COMMIT.macos to dist/$V where the release is published"
  ;;
verify)
  c="${VERIFY_COMMIT:-$(g rev-parse HEAD)}"; PLATS=(webos android windows tizen); [ "${NO_MAC:-}" = 1 ] || PLATS+=(macos)
  for p in "${PLATS[@]}"; do
    case "$p" in webos) LIST=("${WEBOS_FILES[@]}");; android) LIST=("${ANDROID_FILES[@]}");; windows) LIST=("${WINDOWS_FILES[@]}");;
      tizen) LIST=("${TIZEN_FILES[@]}");; macos) LIST=("${MAC_FILES[@]}");; esac
    m="$D/MANIFEST.$p.sha256"; [ -f "$m" ] || die "no MANIFEST.$p.sha256 in dist/$V"
    [ "$(sed -n 's/^# commit //p' "$m")" = "$c" ] || die "MANIFEST.$p.sha256 is from another commit"
    ! grep -v '^#' "$m" | grep -qvE '^[0-9a-f]{64}  [^ /]+$' || die "MANIFEST.$p.sha256 has a line that is not <sha256>  <name>"
    [ "$(grep -v '^#' "$m" | awk '{print $2}' | sort)" = "$(printf '%s\n' "${LIST[@]}" | sort)" ] ||
      die "MANIFEST.$p.sha256 does not list exactly the $p files"
    (cd "$D" && grep -v '^#' "$m" | sha256sum -c --strict --quiet -) || die "a $p file differs from MANIFEST.$p.sha256"
    for f in "${LIST[@]}"; do case "$f" in *.sha256) [ "$(sha256sum "$D/${f%.sha256}" | cut -c1-64)" = "$(cut -c1-64 "$D/$f")" ] || die "${f%.sha256} does not match its .sha256";; esac; done
  done
  echo "verified $V: ${PLATS[*]} from $(cut -c1-7 <<<"$c")"
  ;;
list)
  LIST=("${FILES[@]}"); [ "${NO_MAC:-}" = 1 ] || LIST+=("${MAC_FILES[@]}"); printf '%s\n' "${LIST[@]}"
  ;;
publish)
  NOTES="${3:-}"; [ -f "$NOTES" ] || die "no notes file"
  for f in "${FILES[@]}"; do [ -f "$D/$f" ] || die "missing dist/$V/$f: run build first"; done
  [ "$(cat "$D/COMMIT" 2>/dev/null)" = "$(g rev-parse HEAD)" ] || die "dist/$V was not built from this commit: run build again"
  if [ "${NO_MAC:-}" = 1 ]; then echo "NO_MAC=1: no macOS DMG in this release (Macs stay on the last one that had it)"
  else
    for f in "${MAC_FILES[@]}"; do [ -f "$D/$f" ] || die "missing dist/$V/$f: run tools/release.sh mac $V on a Mac and copy it here (or NO_MAC=1)"; done
    [ "$(cat "$D/COMMIT.macos" 2>/dev/null)" = "$(g rev-parse HEAD)" ] || die "the Mac's DMG was not built from this commit: run mac again"
    [ "$(sha256sum "$D/${MAC_FILES[0]}" | cut -c1-64)" = "$(cut -c1-64 "$D/${MAC_FILES[1]}")" ] || die "the Mac DMG does not match its .sha256"
    FILES+=("${MAC_FILES[@]}")
  fi
  [ -z "$(g status --porcelain)" ] || die "uncommitted changes"
  [ "$(sha256sum "$D/${FILES[0]}" | cut -c1-64)" = "$(cut -c1-64 "$D/${FILES[1]}")" ] || die "the IPK does not match its .sha256"
  [ "$(sha256sum "$D/${FILES[5]}" | cut -c1-64)" = "$(cut -c1-64 "$D/${FILES[6]}")" ] || die "the Windows setup does not match its .sha256"
  [ "$(sha256sum "$D/${FILES[9]}" | cut -c1-64)" = "$(cut -c1-64 "$D/${FILES[10]}")" ] || die "the Samsung TPK does not match its .sha256"
  # unsigned Windows files: Defender's machine-learning rules once took a build for a trojan, so nothing goes out
  # that Defender flags (rebuild, or report the false positive to Microsoft first)
  case "$(uname -s)" in MINGW*|MSYS*) bash "$ROOT/tools/windows/test/avscan.sh" "$D/${FILES[5]}" "$D/${FILES[7]}" || die "Defender flags a Windows file";;
    *) die "publish from Git Bash on Windows: the Windows files need a Defender scan first";; esac
  g fetch -q "https://github.com/$SLUG.git" main
  g merge-base --is-ancestor FETCH_HEAD HEAD || die "main on GitHub has commits that are not in this branch: merge them first"
  allowed="$(g show HEAD:.github/contributors)" || die "no .github/contributors"
  # the same range as the release workflow: every commit since the last release tag
  prev="$(g describe --tags --abbrev=0 --match 'v[0-9]*.[0-9]*.[0-9]*' HEAD 2>/dev/null || true)"; range="${prev:+$prev..}HEAD"
  log="$(g log "$range" --format='%an <%ae>%x09%cn <%ce>')" || die "git log failed"
  printf '%s\n' "$log" | bash "$ROOT/tools/check-authors.sh" "$AUTHOR" "$allowed" || die "a commit has an author or committer that is not allowed"
  msgs="$(g log "$range" --format=%B)" || die "git log failed"
  if grep -qiE 'co-authored|claude' <<< "$msgs"; then die "a commit message has an attribution line"; fi
  was="$(gh api user --jq .login)"
  trap 'gh auth switch -u "$was" >/dev/null 2>&1; echo "gh account: $(gh api user --jq .login)"' EXIT
  if [ -n "${GH_AS:-}" ]; then gh auth switch -u "$GH_AS" >/dev/null 2>&1; [ "$(gh api user --jq .login)" = "$GH_AS" ] || die "could not switch gh to $GH_AS"; fi
  g -c credential.helper= -c credential.helper='!gh auth git-credential' push "https://github.com/$SLUG.git" HEAD:refs/heads/main
  paths=(); for f in "${FILES[@]}"; do paths+=("$D/$f"); done
  gh release create "v$V" --repo "$SLUG" --target "$(g rev-parse HEAD)" --latest --title "Origin $V" --notes-file "$NOTES" "${paths[@]}"
  for f in "${FILES[@]}"; do
    d="$(gh api "repos/$SLUG/releases/tags/v$V" --jq ".assets[] | select(.name == \"$f\") | .digest")"
    [ "$d" = "sha256:$(sha256sum "$D/$f" | cut -c1-64)" ] && echo "ok $f" || echo "DIFFERS: $f ($d)"
  done
  # the webOS manifest and Homebrew listing on the website: the app checks it first, so a release without it is not seen
  # by TVs whose GitHub API allowance is used up. SITE=<clone of betterstremio/betterstremio.github.io>
  SITE="${SITE:-$ROOT/../site-publish}"
  if [ -d "$SITE/.git" ]; then
    bash "$ROOT/tools/webos-feed.sh" "$V" "$NOTES" "$SITE"
    git -C "$SITE" add webos updates
    git -C "$SITE" -c user.name="${AUTHOR% <*}" -c user.email="$(sed 's/.*<\(.*\)>/\1/' <<<"$AUTHOR")" commit -q -m "webOS listing + update files $V" || true
    git -C "$SITE" -c credential.helper= -c credential.helper='!gh auth git-credential' push -q "https://github.com/${SITE_SLUG:-betterstremio/betterstremio.github.io}.git" HEAD:main && echo "site: webOS listing $V pushed"
  else echo "NOTE: no site clone at $SITE: run tools/webos-feed.sh $V $NOTES <site> and push it, or TVs fall back to GitHub's API"; fi
  ;;
*) die "usage: tools/release.sh build|mac|verify|list|publish X.Y.Z [NOTES.md]";;
esac
