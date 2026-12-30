#!/bin/sh
# An EXT4 USB drive for Origin, on a rooted TV: webOS can read one, but does not mount it for apps. The app runs this as
# root through the Homebrew Channel (src/platform/webos/ext4_webos.c), only once the viewer has allowed it in Settings > Playback.
#   ext4-drive.sh adopt             what an earlier version left at the TV's start-up: was it allowed? If not, it is removed
#   ext4-drive.sh mount UID GID PID the one EXT4 partition, mounted where the app looks for drives, for the app alone,
#                                   and unmounted once the app (that process) is gone
#   ext4-drive.sh remove [cache]    unmounted again, and nothing of Origin left on the TV; cache: also what it kept there
# Nothing is installed on the TV, no drive is formatted, and on the drive only Origin's own folder is touched. The last
# line says how it ended: ORIGIN_EXT4=<state>. It always ends with 0, as the Homebrew Channel drops the text otherwise.
PATH=/usr/sbin:/usr/bin:/sbin:/bin
export PATH
umask 077

APP=io.github.betterstremio.origin
TMP=/var/palm/jail/$APP/tmp
HBC=/var/lib/webosbrew
LOCK=/var/run/origin-ext4.lock
CLAIM=/var/run/origin-ext4.app # the process the drive is mounted for: "PID start"
PARTS='/dev/sd[a-z]*[0-9]'
CACHE=$APP-cache
KEEP=origin-settings.json # the settings saved by hand (Settings > About) are not a cache

say() { echo "$*"; }
end() {
  echo "ORIGIN_EXT4=$1"
  exit 0
}

[ "$(id -u 2>/dev/null)" = 0 ] || end noroot
# a mount must be made where the TV's own programs are, or the app would not see it
if [ "$(readlink /proc/self/ns/mnt)" != "$(readlink /proc/1/ns/mnt)" ]; then
  if [ "$ORIGIN_EXT4_NS" != 1 ] && command -v nsenter >/dev/null 2>&1; then
    ORIGIN_EXT4_NS=1
    export ORIGIN_EXT4_NS
    exec nsenter -t 1 -m -- /bin/sh "$0" "$@"
  fi
  say "this runs apart from the TV's own mounts"
  end namespace
fi

# ---- what versions up to 4.1.1 added: two links in the Homebrew Channel's start-up folder, a permission file, two logs
old_allowed() {
  F=$HBC/origin-usb-rw-enabled
  [ -f "$F" ] && [ ! -L "$F" ] && [ "$(stat -c %u:%a "$F")" = 0:600 ] && [ "$(cat "$F")" = I_APPROVE_EXTERNAL_USB_RW ]
}
old_remove() {
  [ -d "$HBC" ] && [ ! -L "$HBC" ] || return 0
  for N in 60-origin-usb 65-origin-usb-mount; do
    L=$HBC/init.d/$N
    [ -L "$L" ] || continue
    case "$(readlink "$L")" in
    */applications/$APP/scripts/$N) rm -f "$L" && say "removed the start-up link $N" ;;
    esac
  done
  for N in origin-usb-rw-enabled origin-usb-diagnostic.log origin-usb-mount.log; do
    [ -f "$HBC/$N" ] || [ -L "$HBC/$N" ] || continue
    rm -f "$HBC/$N" && say "removed $N"
  done
}

real_dir() { [ -d "$1" ] && [ ! -L "$1" ]; }
our_mounts() { awk -v t="$TMP/usb/" 'index($1, "/dev/") == 1 && index($2, t) == 1 && $3 == "ext4" { print $1, $2 }' /proc/mounts; }
# unmounted, a file still open in it or not (it then goes with that file), and the empty folders with it. Never rm -r here
let_go() {
  umount "$1" 2>/dev/null || umount -l "$1" || return 1
  say "unmounted ${1##*/}"
  rmdir "$1" "${1%/*}" "$TMP/usb" 2>/dev/null
  return 0
}
started() { sed 's/.*) //' "/proc/$1/stat" 2>/dev/null | cut -d ' ' -f 20; } # a PID can be used again: this cannot
# the drive stays mounted only while the app runs: nothing of it is left in the app's folders if the app is uninstalled
guard() {
  case "$1" in "" | *[!0-9]*) return ;; esac
  [ "$(awk '$1 == "Uid:" { print $2 }' "/proc/$1/status" 2>/dev/null)" = "$2" ] || { say "process $1 is not the app's: the drive stays until a restart"; return; }
  WHO="$1 $(started "$1")"
  [ "$(cat "$CLAIM" 2>/dev/null)" = "$WHO" ] && return
  echo "$WHO" >"$CLAIM" || return
  setsid /bin/sh "$0" guard "$1" </dev/null >/dev/null 2>&1 9>&- &
}
do_guard() {
  WHO=$(cat "$CLAIM" 2>/dev/null)
  while [ "$1 $(started "$1")" = "$WHO" ]; do sleep 3; done
  exec 9>"$LOCK"
  flock 9
  [ "$(cat "$CLAIM" 2>/dev/null)" = "$WHO" ] || exit 0 # opened again meanwhile, or switched off
  our_mounts | while read -r _ M; do let_go "$M"; done
  rm -f "$CLAIM"
  exit 0
}

do_mount() {
  case "$1$2" in *[!0-9]*) end usage ;; esac
  [ -n "$1" ] && [ -n "$2" ] || end usage
  old_remove
  awk '$NF == "ext4" { f = 1 } END { exit !f }' /proc/filesystems || end nokernel
  for D in "${TMP%/tmp}" "$TMP"; do real_dir "$D" || end nojail; done
  awk -v m="$TMP" '$2 == m && $3 == "tmpfs" { f = 1 } END { exit !f }' /proc/mounts || end nojail

  our_mounts | while read -r D M; do [ -b "$D" ] || let_go "$M"; done # (pulled out while in use)
  PART= COUNT=0
  for P in $PARTS; do
    [ -b "$P" ] && [ "$(blkid -s TYPE -o value "$P" 2>/dev/null)" = ext4 ] || continue
    PART=$P COUNT=$((COUNT + 1))
  done
  [ $COUNT -gt 0 ] || end none
  [ $COUNT = 1 ] || end many

  NAME=${PART##*/}
  DISK=$(echo "$NAME" | sed 's/[0-9]*$//')
  USB=$TMP/usb MNT=$TMP/usb/$DISK/$NAME
  AT=$(awk -v d="$PART" '$1 == d { print $2 }' /proc/mounts)
  MADE=0
  if [ -n "$AT" ]; then
    for A in $AT; do [ "$A" = "$MNT" ] || { say "$NAME is mounted at $A"; end elsewhere; }; done
  else
    for D in "$USB" "$USB/$DISK" "$MNT"; do
      [ -e "$D" ] || [ -L "$D" ] || mkdir "$D" || end failed
      real_dir "$D" || end failed
      chmod 755 "$D"
    done
    [ -z "$(ls -A "$MNT")" ] || { say "$MNT is not empty"; end failed; }
    mount -n -t ext4 -o rw,noatime,nodev,nosuid,noexec,errors=remount-ro "$PART" "$MNT" || end failed
    MADE=1
    say "mounted $NAME"
  fi
  awk -v m="$MNT" '$2 == m && ("," $4 ",") ~ /,rw,/ { f = 1 } END { exit !f }' /proc/mounts || undo readonly

  # the app's own folder on it. A reinstalled app can have another user id: the folder is still its own
  R=$MNT/$CACHE
  if [ ! -e "$R" ] && [ ! -L "$R" ]; then
    mkdir "$R" && chown "$1:$2" "$R" || undo readonly
  fi
  real_dir "$R" || undo folder
  [ "$(stat -c %u "$R")" = "$1" ] || { say "the folder had another owner" && chown -hR "$1:$2" "$R"; } || undo readonly
  [ "$(stat -c %a "$R")" = 700 ] || chmod 700 "$R" || undo readonly
  guard "$3" "$1"
  end ok
}
undo() { # a mount of this run that turned out to be of no use
  [ $MADE = 0 ] || umount "$MNT"
  end "$1"
}

do_remove() {
  old_remove
  our_mounts | {
    LEFT=0
    while read -r _ M; do
      R=$M/$CACHE
      if [ "$1" = cache ] && real_dir "$R"; then
        for F in "$R"/* "$R"/.[!.]*; do
          [ "${F##*/}" = "$KEEP" ] || rm -rf "$F"
        done
        rmdir "$R" 2>/dev/null
        say "what was kept on the drive is deleted"
      fi
      let_go "$M" || LEFT=1
    done
    [ $LEFT = 0 ]
  } || end inuse
  rm -f "$CLAIM"
  end off
}

[ "$1" = guard ] && do_guard "$2"
if (: >"$LOCK") 2>/dev/null && command -v flock >/dev/null 2>&1; then
  exec 9>"$LOCK"
  flock -n 9 || end busy
fi
case "$1" in
adopt)
  old_allowed && end allowed
  old_remove
  end off
  ;;
mount) do_mount "$2" "$3" "$4" ;;
remove) do_remove "$2" ;;
esac
end usage
