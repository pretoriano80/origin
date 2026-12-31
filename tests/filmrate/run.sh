#!/bin/bash
# tests/filmrate/run.sh : the film's frame rate for the TV's own (FilmRate.java, plain Java: no Android SDK needed)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}/filmrate"
if ! javac -version >/dev/null 2>&1; then echo "skipped: no JDK here"; exit 0; fi
rm -rf "$OUT"; mkdir -p "$OUT"
javac -Xlint:-options -d "$OUT" "$ROOT/packaging/android/app/src/main/java/tv/stremioorigin/app/FilmRate.java" "$ROOT/tests/filmrate/FilmRateTest.java"
java -cp "$OUT" tv.stremioorigin.app.FilmRateTest
