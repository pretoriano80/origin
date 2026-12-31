#!/bin/bash
# tests/run-all.sh : every test that needs nothing but a C compiler, SDL2's headers, libcurl and zlib, one after the other, and
# a list at the end of those that failed. SB_ASAN=1 builds them with AddressSanitizer and UBSan (the CI job does). Left out, as
# they need what a CI machine lacks: tests/best/run.sh (the web app's sources), tests/dts (a video and the Mac's libsbdts),
# tests/nuvio/app_test.sh (the whole app and xvfb), tests/recs --real (data saved by fetch.py), tests/tizen (a TV).
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; cd "$ROOT"
export OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
TESTS="a11y addons androidkeys androidmem anilist appleloc audiolang best/early.sh best/first.sh best/lang.sh best/rank.sh bidi catcache clockfmt collections contain convstat convwait discord eptag ext4 faces framestep fuzz gfxnest history hlsrw holdboost httpkeys i18n imgload imgpolicy instantseek iosfonts iptv lanstream layout libindex libopen libsync libwatch loadwatch logseal logurl metaask mkvidx netcap netproto nowplaying nuvio p2p party postcredits rdpar realtime recs reltime remember resume seek setbackup stallwatch startbuf statemirror statewrite stprof streamid subs swipe sysfont tedit textcase tizen-alt tizen-load tizenkeys tmcol touchmirror trackmem updinst upnext usbmnt usenet volwheel webos-load"
failed=""
TESTS="$TESTS awayload livetv reviews videos"
TESTS="$TESTS livewin piptone recentq"
TESTS="$TESTS trailerloc previews scriptsafe"
TESTS="$TESTS shortcuts sleeptimer downloads"
TESTS="$TESTS cachelimit hproxy_cache dcache torbox homecards dv7"
TESTS="$TESTS wetrakr_history_apply_queue wetrakr_history_manifest wetrakr_history_model wetrakr_history_ownership"
TESTS="$TESTS wetrakr_history_reconcile wetrakr_history_resolver wetrakr_history_state wetrakr_history_worker"
TESTS="$TESTS wetrakr_journal wetrakr_lib wetrakr_outbox wetrakr_progress wetrakr_scrobble wetrakr_sync_state"
for t in $TESTS; do
  case " ${SKIP:-} " in *" $t "*) echo "== $t: skipped"; continue;; esac
  s="tests/$t/run.sh"; case "$t" in */*.sh) s="tests/$t";; esac
  echo "::group::$t"; echo "== $s"; start=$SECONDS
  if bash "$s"; then r=ok; else r=FAILED; failed="$failed $t"; fi
  echo "== $t: $r ($((SECONDS - start)) s)"; echo "::endgroup::"
done
if [ -n "$failed" ]; then echo "FAILED:$failed"; exit 1; fi
echo "ALL TESTS PASSED"
