#!/bin/bash
# tests/run-all.sh : every test that needs nothing but a C compiler, SDL2's headers, libcurl and zlib, one after the other, and
# a list at the end of those that failed. A new tests/<name>/run.sh is found by itself. SB_ASAN=1 builds them with
# AddressSanitizer and UBSan (the CI job does). Left out, as they need what a CI machine lacks: tests/best/run.sh (the web app's
# sources), tests/dts (a video and the Mac's libsbdts), tests/seekpreview (ffmpeg and a decoder to try), tests/nuvio/app_test.sh
# (the whole app and xvfb), tests/recs --real (data saved by fetch.py), tests/tizen (a TV).
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; cd "$ROOT"
export OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
TESTS="" failed=""
for s in tests/*/run.sh tests/best/*.sh; do
  case "$s" in tests/best/run.sh | tests/dts/run.sh | tests/seekpreview/run.sh) continue;; esac
  s="${s#tests/}"; TESTS="$TESTS ${s%/run.sh}"
done
for t in $TESTS; do
  case " ${SKIP:-} " in *" $t "*) echo "== $t: skipped"; continue;; esac
  s="tests/$t/run.sh"; case "$t" in */*.sh) s="tests/$t";; esac
  echo "::group::$t"; echo "== $s"; start=$SECONDS
  if bash "$s"; then r=ok; else r=FAILED; failed="$failed $t"; fi
  echo "== $t: $r ($((SECONDS - start)) s)"; echo "::endgroup::"
done
if [ -n "$failed" ]; then echo "FAILED:$failed"; exit 1; fi
echo "ALL TESTS PASSED"
