#!/bin/bash
# tests/setmap/run.sh : every setting made in src/screens/settings.c has one place in the pages (src/screens/setmap.c), and
# each place is some setting's. A row added there without a place is shown last on a page, under Other: this says so
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  "$ROOT/tests/setmap/setmap_test.c" "$ROOT/src/screens/setmap.c" -o "$OUT/setmap_test"
python3 - "$ROOT/src/screens/settings.c" > "$OUT/setmap_keys.txt" <<'P'
import re, sys
t = open(sys.argv[1], encoding="utf-8").read()
# set_s(&row, "key", ... and set_act(...): the key as written, or the words a key is made of (snprintf into k, dk)
keys = set(re.findall(r'\bset_(?:s|act)\(\s*[^,()]*(?:\([^()]*\)[^,()]*)?,\s*"([^"]+)"', t))
keys |= {k.replace("%s", "x") for k in re.findall(r'snprintf\(d?k, sizeof d?k, "((?:__)?\w+%s)"', t)}
keys |= set(re.findall(r'\? "(__\w+)" : "__\w+"', t)) | set(re.findall(r'\? "__\w+" : "(__\w+)"', t))
keys |= set(re.findall(r'kids_first\(nprof, "(\w+)"', t))
keys |= {"__pageHome", "__pageCatalogue"}
keys |= {"homeAddon", "homeOrder", "homeOf_x", "catalogueAddon", "catalogueOrder", "catalogueOf_x", "adOn_x",
         "recsLang3", "__profrm2"}
# the lists a row opens, and the row that opens Advanced: no setting of their own
keys -= {k for k in keys if k.endswith("Picker") or k in ("__cardTicks", "__svcTicks", "__fromTicks", "__tick", "__adv", "__homeTicks", "__ordPick")}
print("\n".join(sorted(keys)))
P
"$OUT/setmap_test" "$OUT/setmap_keys.txt"
